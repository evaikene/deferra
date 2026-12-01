#include "application.hpp"
#include "byte_buffer.hpp"
#include "database.hpp"
#include "json.hpp"
#include "privileges_priv.hpp"
#include "process.hpp"
#include "sqlite/sqlite_driver.hpp"
#include "support/temporary_directory.hpp"
#include "text_validation.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <grp.h>
#include <memory>
#include <optional>
#include <pwd.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

using namespace jb::core;
using namespace std::chrono_literals;

template <typename Predicate>
void until(Application& app, Predicate predicate)
{
    auto const deadline = std::chrono::steady_clock::now() + 8s;
    while (!predicate() && std::chrono::steady_clock::now() < deadline) {
        REQUIRE(app.process_events(EventFlag::All, 20) != ProcessEventsResult::Failed);
    }
    REQUIRE(predicate());
}

/// The process owns all callbacks borrowing this fixture; it is destroyed before their captures.
struct Daemon {
    explicit Daemon(Application& application)
        : app{application}
    {}

    void launch(std::filesystem::path const&         database,
                std::filesystem::path const&         socket,
                std::optional<std::filesystem::path> config = std::nullopt)
    {
        process = std::make_unique<Process>();
        process->standard_error.connect(&app, [&](ByteBuffer const& bytes) { log.append(as_string_view(bytes)); });
        process->finished.connect(&app, [&](ProcessExit const& value) { exit = value; });
        auto arguments =
            std::vector<std::string>{"--no-config", "--database", database.string(), "--socket", socket.string()};
        if (config) {
            arguments[0] = "--config";
            arguments.insert(arguments.begin() + 1, config->string());
        }
        if (::geteuid() == 0) {
            arguments.emplace_back("--allow-root-daemon");
        }
        REQUIRE(process->start({.executable = JOBUD_EXECUTABLE, .arguments = std::move(arguments), .timeout = 15s}));
    }

    void ready()
    {
        until(app, [&] { return exit || log.find("jobud.ready") != std::string::npos; });
        INFO(log);
        REQUIRE_FALSE(exit);
    }

    void failed(std::string const& code)
    {
        until(app, [&] { return exit.has_value(); });
        INFO(log);
        REQUIRE(exit->kind == ProcessExitKind::Exited);
        CHECK(exit->exit_code == 1);
        CHECK(log.find(code) != std::string::npos);
        CHECK(log.find("jobud.ready") == std::string::npos);
        CHECK(log.find("jobud.recovery.completed") == std::string::npos);
    }

    void stop(int signal = SIGTERM)
    {
        REQUIRE(process->process_id());
        REQUIRE(::kill(static_cast<pid_t>(*process->process_id()), signal) == 0);
        until(app, [&] { return exit.has_value(); });
        if (signal == SIGTERM) {
            CHECK(exit->kind == ProcessExitKind::Exited);
            CHECK(exit->exit_code == 0);
        }
        else {
            CHECK(exit->kind == ProcessExitKind::Signaled);
            CHECK(exit->signal_number == signal);
        }
        process.reset();
    }

    Application&               app;
    std::string                log;
    std::optional<ProcessExit> exit;
    std::unique_ptr<Process>   process;
};

auto metadata(std::filesystem::path const& path) -> struct stat {
    struct stat value{};
    REQUIRE(::lstat(path.c_str(), &value) == 0);
    return value;

}

auto event_fields(std::string const& output, std::string_view format, std::string_view name) -> JsonValue::Object
{
    auto const event = output.find(name);
    REQUIRE(event != std::string::npos);
    auto const previous = output.rfind('\n', event);
    auto const begin    = previous == std::string::npos ? 0U : previous + 1U;
    auto const end      = output.find('\n', event);
    REQUIRE(end != std::string::npos);
    auto line = std::string_view{output}.substr(begin, end - begin);
    if (format == "text") {
        auto const fields = line.find(" fields=");
        REQUIRE(fields != std::string_view::npos);
        line.remove_prefix(fields + 8U);
    }
    auto parsed = parse_json(line);
    REQUIRE(parsed);
    return format == "text" ? parsed->as_object() : parsed->as_object().at("fields").as_object();
}

auto provisioned(char const* variable) -> std::string

{
    auto const* value = std::getenv(variable);
    if (::geteuid() != 0 || value == nullptr) {
        SKIP("socket administrative-group access requires root and explicitly provisioned disposable identities");
    }
    return value;
}

auto run_probe(Application& app, std::vector<std::string> arguments) -> int
{
    Process                    process;
    std::optional<ProcessExit> exit;
    process.finished.connect(&app, [&](ProcessExit const& value) { exit = value; });
    REQUIRE(
        process.start({.executable = JOBUD_ENDPOINT_TEST_HELPER, .arguments = std::move(arguments), .timeout = 5s}));
    until(app, [&] { return exit.has_value(); });
    REQUIRE(exit->kind == ProcessExitKind::Exited);
    REQUIRE(exit->exit_code);
    return *exit->exit_code;
}

void check_socket_events(std::string const&                          log,
                         std::filesystem::path const&                socket,
                         std::optional<std::filesystem::path> const& config,
                         std::string_view                            mode)
{
    auto const bound        = metadata(socket);
    auto const group_access = mode == "0660";
    auto const requested    = event_fields(log, "json", "jobud.configuration.loaded");
    CHECK(requested.at("source").as_string() == (config ? "file" : "compiled_defaults"));
    CHECK(requested.at("socket_path").as_string() == socket.string());
    CHECK(requested.at("socket_mode").as_string() == mode);
    if (config) {
        CHECK(requested.at("config_path").as_string() == config->string());
    }
    else {
        CHECK_FALSE(requested.contains("config_path"));
    }

    auto const ready = event_fields(log, "json", "jobud.ready");
    CHECK(S_ISSOCK(bound.st_mode));
    CHECK(bound.st_uid == ::geteuid());
    CHECK(bound.st_gid == ::getegid());
    CHECK((bound.st_mode & 07777) == (group_access ? 0660 : 0600));
    CHECK(ready.at("socket_path").as_string() == socket.string());
    CHECK(ready.at("socket_mode").as_string() == mode);
    CHECK(ready.at("socket_uid").as_uint() == bound.st_uid);
    CHECK(ready.at("socket_gid").as_uint() == bound.st_gid);
    CHECK(ready.at("runtime_directory_mode").as_string() == "0750");
    CHECK(ready.at("group_access").as_bool() == group_access);
}

void write_private_config(std::filesystem::path const& path, std::string_view contents)
{
    std::ofstream output{path};
    output << contents;
    output.close();
    REQUIRE(output);
    REQUIRE(::chmod(path.c_str(), 0600) == 0);
}

void provision_directory(std::filesystem::path const& path, mode_t mode)
{
    REQUIRE(std::filesystem::create_directory(path));
    REQUIRE(::chmod(path.c_str(), mode) == 0);
}

void check_daemon_umask(Daemon const& daemon)
{
    REQUIRE(daemon.process->process_id());
    std::ifstream status{fmt::format("/proc/{}/status", *daemon.process->process_id())};
    std::string   line;
    while (std::getline(status, line)) {
        if (line.starts_with("Umask:")) {
            CHECK(line.substr(line.find_first_not_of(" \t", 6)) == "0077");
            return;
        }
    }
    FAIL("Missing Umask in live daemon status");
}

void check_private_file(std::filesystem::path const& path)
{
    CAPTURE(path);
    auto const file = metadata(path);
    CHECK(S_ISREG(file.st_mode));
    CHECK((file.st_mode & 07777) == 0600);
    CHECK(file.st_uid == ::geteuid());
}

auto rejected_group_start(Application& app, std::filesystem::path const& root) -> JsonValue::Object
{
    auto const runtime = root / "runtime";
    auto const socket  = runtime / "daemon.sock";
    auto const before  = metadata(runtime);

    Daemon daemon{app};
    daemon.launch(root / "state" / "jobs.db", socket, root / "daemon.ini");
    daemon.failed("jobud.path.unsafe");
    CHECK(std::filesystem::is_empty(runtime));

    auto const after = metadata(runtime);
    CHECK(after.st_dev == before.st_dev);
    CHECK(after.st_ino == before.st_ino);
    CHECK(after.st_mode == before.st_mode);
    CHECK(after.st_uid == before.st_uid);
    CHECK(after.st_gid == before.st_gid);

    auto fields = event_fields(daemon.log, "json", "jobud.failed");
    CHECK(fields.at("resource").as_string() == "runtime_directory");
    CHECK(fields.at("path").as_string() == runtime.string());
    return fields;
}

} // namespace

TEST_CASE("Daemon reports requested and observed socket access in a provisioned directory", "[jobud][endpoint]")
{
    bool const  group_access = GENERATE(false, true);
    Application app{0, nullptr};

    // Group access requires traversal through every ancestor, including the temporary root.
    jb::test::TemporaryDirectory directory{"/tmp", static_cast<std::filesystem::perms>(0750)};
    auto const                   socket = directory.path() / "jobud.sock";
    std::string_view const       mode   = group_access ? "0660" : "0600";

    std::optional<std::filesystem::path> config;
    if (group_access) {
        config = directory.path() / "daemon.ini";
        // An explicit CLI socket path takes precedence over the file.
        std::ofstream{*config} << "socket.mode = 0660\nsocket.path = /unused.sock\n";
        REQUIRE(::chmod(config->c_str(), 0600) == 0);
    }

    Daemon daemon{app};
    daemon.launch(directory.path() / "state" / "jobs.db", socket, config);
    daemon.ready();
    check_socket_events(daemon.log, socket, config, mode);
    daemon.stop();
}

TEST_CASE("Restarting with only socket.mode changed applies and revokes group access", "[jobud][endpoint][integration]")
{
    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{"/tmp", static_cast<std::filesystem::perms>(0750)};
    auto const                   config   = directory.path() / "daemon.ini";
    auto const                   socket   = directory.path() / "runtime" / "daemon.sock";
    auto const                   database = directory.path() / "state" / "jobs.db";
    provision_directory(socket.parent_path(), 0750);
    provision_directory(database.parent_path(), 0700);

    // Keep the installed-style paths across clean restarts, with fresh process and log state per start.
    for (std::string const mode : {"0600", "0660", "0600"}) {
        CAPTURE(mode);
        write_private_config(config, fmt::format("socket.mode = {}\n", mode));
        Daemon daemon{app};
        daemon.launch(database, socket, config);
        daemon.ready();

        check_daemon_umask(daemon);
        REQUIRE(run_probe(app, {socket.string()}) == 0);
        check_socket_events(daemon.log, socket, config, mode);

        auto const runtime = metadata(socket.parent_path());
        CHECK((runtime.st_mode & 07777) == 0750);
        CHECK(runtime.st_uid == ::geteuid());
        CHECK(runtime.st_gid == ::getegid());
        auto const state = metadata(database.parent_path());
        CHECK((state.st_mode & 07777) == 0700);
        CHECK(state.st_uid == ::geteuid());
        check_private_file(socket.string() + ".lock");
        for (auto const* suffix : {"", ".lock", "-wal", "-shm"}) {
            check_private_file(database.string() + suffix);
        }

        daemon.stop();
        CHECK_FALSE(std::filesystem::exists(socket));
    }
}

TEST_CASE("Group socket startup refuses a private runtime directory", "[jobud][endpoint][integration]")
{
    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{"/tmp", static_cast<std::filesystem::perms>(0750)};
    provision_directory(directory.path() / "runtime", 0700);
    auto const config = directory.path() / "daemon.ini";
    write_private_config(config, "socket.mode = 0660\n");

    auto const fields = rejected_group_start(app, directory.path());
    CHECK(fields.at("reason").as_string() == "leaf_owner_or_mode");
    CHECK(fields.at("actual_mode").as_string() == "0700");
    CHECK(fields.at("required_mode").as_string() == "0750");
    CHECK(fields.at("action").as_string().find("RuntimeDirectoryMode=0750") != std::string::npos);
}

TEST_CASE("Daemon endpoint competition rejects another database before creation", "[jobud][endpoint][integration]")
{
    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const                   socket = directory.path() / "daemon.sock";
    Daemon                       first{app};
    first.launch(directory.path() / "first.sqlite", socket);
    first.ready();
    auto const socket_inode = metadata(socket).st_ino;
    auto const lock_inode   = metadata(socket.string() + ".lock").st_ino;

    Daemon     second{app};
    auto const second_database = directory.path() / "second.sqlite";
    second.launch(second_database, socket);
    second.failed("jobud.socket.in_use");
    CHECK_FALSE(std::filesystem::exists(second_database));
    CHECK(metadata(socket).st_ino == socket_inode);
    CHECK(metadata(socket.string() + ".lock").st_ino == lock_inode);
    first.stop();
    CHECK_FALSE(std::filesystem::exists(socket));
    CHECK(metadata(socket.string() + ".lock").st_ino == lock_inode);
}

TEST_CASE("Daemon restarts the same endpoint after clean stop or SIGKILL", "[jobud][endpoint][integration]")
{
    auto const                   signal = GENERATE(SIGTERM, SIGKILL);
    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const                   socket   = directory.path() / "daemon.sock";
    auto const                   database = directory.path() / "daemon.sqlite";
    Daemon                       first{app};
    first.launch(database, socket);
    first.ready();
    auto const lock_inode = metadata(socket.string() + ".lock").st_ino;
    first.stop(signal);
    CHECK(std::filesystem::exists(socket) == (signal == SIGKILL));
    Daemon next{app};
    next.launch(database, socket);
    next.ready();
    CHECK(metadata(socket.string() + ".lock").st_ino == lock_inode);
    next.stop();
    CHECK_FALSE(std::filesystem::exists(socket));
}

TEST_CASE("Database ownership failure preserves the crashed socket", "[jobud][endpoint][integration]")
{
    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const                   socket   = directory.path() / "daemon.sock";
    auto const                   database = directory.path() / "daemon.sqlite";
    Daemon                       first{app};
    first.launch(database, socket);
    first.ready();
    first.stop(SIGKILL);
    auto const       before = metadata(socket);
    jb::db::Database owner{
        std::make_unique<jb::db::sqlite::Driver>(jb::db::sqlite::Options{.database_file = database})};
    REQUIRE(owner.open());
    Daemon rejected{app};
    rejected.launch(database, socket);
    rejected.failed("db.sqlite.already_in_use");
    CHECK(metadata(socket).st_ino == before.st_ino);
    REQUIRE(owner.close());
    Daemon next{app};
    next.launch(database, socket);
    next.ready();
    next.stop();
}

TEST_CASE("Daemon endpoint collisions preserve non-socket entries before recovery", "[jobud][endpoint][integration]")
{
    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const                   socket = directory.path() / "daemon.sock";
    SECTION("regular file")
    {
        std::ofstream{socket} << "preserve";
    }
    SECTION("symlink")
    {
        std::filesystem::create_symlink("missing", socket);
    }
    auto const before = metadata(socket);
    Daemon     rejected{app};
    rejected.launch(directory.path() / "daemon.sqlite", socket);
    rejected.failed("jobud.path.unsafe");
    CHECK(metadata(socket).st_ino == before.st_ino);
    CHECK(metadata(socket).st_mode == before.st_mode);
}

TEST_CASE("Daemon startup explains missing ancestors and wrong directory modes", "[jobud][paths][integration]")
{
    auto const*                  format = GENERATE("json", "text");
    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const                   config = directory.path() / "daemon.ini";
    std::ofstream{config} << "logging.format = " << format << '\n';
    REQUIRE(::chmod(config.c_str(), 0600) == 0);
    auto                  database = directory.path() / "state/database.sqlite";
    auto                  socket   = directory.path() / "runtime/daemon.sock";
    std::filesystem::path failing;
    std::string           resource;
    std::string           reason;
    SECTION("missing state ancestor")
    {
        failing  = directory.path() / "missing var";
        database = failing / "lib/database.sqlite";
        resource = "state_directory";
        reason   = "missing_parent";
    }
    SECTION("wrong state mode")
    {
        failing = database.parent_path();
        REQUIRE(std::filesystem::create_directory(failing));
        REQUIRE(::chmod(failing.c_str(), 0755) == 0);
        resource = "state_directory";
        reason   = "leaf_owner_or_mode";
    }
    SECTION("wrong runtime mode")
    {
        failing = socket.parent_path();
        REQUIRE(std::filesystem::create_directory(failing));
        REQUIRE(::chmod(failing.c_str(), 0755) == 0);
        resource = "runtime_directory";
        reason   = "leaf_owner_or_mode";
    }
    Daemon daemon{app};
    daemon.launch(database, socket, config);
    daemon.failed(reason == "missing_parent" ? "jobud.path.inspect_failed" : "jobud.path.unsafe");
    auto const fields = event_fields(daemon.log, format, "jobud.failed");
    CHECK(fields.at("reason").as_string() == reason);
    CHECK(fields.at("path").as_string() == failing.string());
    CHECK(fields.at("resource").as_string() == resource);
    CHECK_FALSE(fields.at("action").as_string().empty());
    CHECK_FALSE(std::filesystem::exists(database));
    CHECK_FALSE(std::filesystem::exists(socket));
    if (reason == "missing_parent") {
        CHECK(daemon.log.find("is missing") != std::string::npos);
        CHECK(daemon.log.find("Provision") != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(failing));
    }
    else {
        CHECK(fields.at("actual_mode").as_string() == "0755");
        CHECK(fields.at("required_mode").as_string() == "0700");
        if (resource == "runtime_directory") {
            CHECK(fields.at("alternative_mode").as_string() == "0750");
            CHECK(daemon.log.find("required permissions are 0700 or 0750.") != std::string::npos);
        }
        else {
            CHECK_FALSE(fields.contains("alternative_mode"));
            CHECK(daemon.log.find("required permissions are 0700.") != std::string::npos);
        }
        CHECK((metadata(failing).st_mode & 07777) == 0755);
    }
}

TEST_CASE("Configuration path failures are actionable before logger installation",
          "[jobud][paths][config][integration]")
{
    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto                         config = directory.path() / "missing parent/daemon.ini";
    SECTION("explicit missing configuration parent")
    {}
    SECTION("wrong configuration permissions do not disclose contents")
    {
        config = directory.path() / "daemon.ini";
        std::ofstream{config} << "http.proxy = http://stage936-private-credential@proxy.test\n";
        REQUIRE(::chmod(config.c_str(), 0620) == 0);
    }
    SECTION("alias target containing controls and malformed UTF-8")
    {
        auto const hostile = directory.path() / std::string{"a 'quoted'\n\x1b\xff"};
        REQUIRE(std::filesystem::create_directory(hostile));
        REQUIRE(::chmod(hostile.c_str(), 0777) == 0);
        std::filesystem::create_directory_symlink(hostile, directory.path() / "alias");
        config = directory.path() / "alias/daemon.ini";
    }
    Daemon daemon{app};
    daemon.launch(directory.path() / "database.sqlite", directory.path() / "daemon.sock", config);
    daemon.failed("jobud.config.read_failed");
    CHECK(daemon.log.find("Action:") != std::string::npos);
    CHECK((daemon.log.find("Configured resource:") != std::string::npos ||
           daemon.log.find(config.string()) != std::string::npos));
    CHECK(daemon.log.find("jobud.starting") == std::string::npos);
    CHECK(daemon.log.find("stage936-private-credential") == std::string::npos);
    CHECK(daemon.log.find('\x1b') == std::string::npos);
    CHECK(jb::core::is_valid_utf8(daemon.log));
    CHECK(std::count(daemon.log.begin(), daemon.log.end(), '\n') == 1);
    CHECK_FALSE(std::filesystem::exists(directory.path() / "database.sqlite"));
    CHECK_FALSE(std::filesystem::exists(directory.path() / "daemon.sock"));
}

TEST_CASE("Configured socket group admits administrators and rejects outsiders", "[jobud][endpoint][integration][root]")
{
    auto const target         = provisioned("JOBU_TEST_PRIVILEGE_USER");
    auto const admin          = provisioned("JOBU_TEST_SOCKET_ADMIN_USER");
    auto const outsider       = provisioned("JOBU_TEST_SOCKET_OUTSIDER_USER");
    auto const supplementary  = GENERATE(false, true);
    auto const mode           = GENERATE(0600, 0660);
    auto const preprovisioned = GENERATE(false, true);
    CAPTURE(supplementary, mode, preprovisioned);
    auto operations = jb::jobud::detail::make_system_privilege_operations();
    auto account    = operations->account(target);
    REQUIRE(account);
    REQUIRE(account->user != 0);
    auto const* primary = ::getgrgid(account->primary_group);
    REQUIRE(primary);
    auto group_name = std::string{primary->gr_name};
    if (supplementary) {
        group_name = provisioned("JOBU_TEST_PRIVILEGE_GROUP");
    }
    auto group = operations->group(group_name);
    REQUIRE(group);

    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{"/tmp", static_cast<std::filesystem::perms>(0755)};
    auto const                   config = directory.path() / "daemon.ini";
    write_private_config(
        config,
        fmt::format("daemon.run_as_user = {}\nsocket.group = {}\nsocket.mode = {:04o}\n", target, group_name, mode));

    auto const socket = directory.path() / "runtime" / "daemon.sock";
    if (preprovisioned) {
        provision_directory(socket.parent_path(), 0750);
        REQUIRE(::chown(socket.parent_path().c_str(), account->user, *group) == 0);
    }

    Daemon daemon{app};
    daemon.launch(directory.path() / "state" / "daemon.sqlite", socket, config);
    daemon.ready();
    auto const bound = metadata(socket);
    CHECK(bound.st_uid == account->user);
    CHECK(bound.st_gid == *group);
    CHECK((bound.st_mode & 07777) == mode);
    auto const runtime = metadata(socket.parent_path());
    CHECK(runtime.st_gid == *group);
    CHECK((runtime.st_mode & 07777) == (preprovisioned || mode == 0660 ? 0750 : 0700));
    auto const lock = metadata(socket.string() + ".lock");
    CHECK(lock.st_uid == account->user);
    CHECK((lock.st_mode & 07777) == 0600);

    CHECK(run_probe(app, {socket.string(), target}) == 0);
    CHECK(run_probe(app, {socket.string(), admin}) == (mode == 0660 ? 0 : 1));
    CHECK(run_probe(app, {socket.string(), outsider}) == 1);

    if (mode == 0660) {
        auto const admin_identity = operations->account(admin);
        REQUIRE(admin_identity);
        auto const scratch = directory.path() / "admin";
        provision_directory(scratch, 0700);
        REQUIRE(::chown(scratch.c_str(), admin_identity->user, admin_identity->primary_group) == 0);
        CHECK(run_probe(app, {socket.string(), admin, (scratch / "replacement").string()}) == 0);
        CHECK(metadata(socket).st_ino == bound.st_ino);
        CHECK(metadata(socket.string() + ".lock").st_ino == lock.st_ino);
        CHECK_FALSE(std::filesystem::exists(socket.parent_path() / "extra"));
    }

    daemon.stop();
}

TEST_CASE("Group socket startup refuses incompatible groups", "[jobud][endpoint][integration][root]")
{
    auto const target     = provisioned("JOBU_TEST_PRIVILEGE_USER");
    auto       operations = jb::jobud::detail::make_system_privilege_operations();
    auto const account    = operations->account(target);
    REQUIRE(account);
    auto const outside = operations->account(provisioned("JOBU_TEST_SOCKET_OUTSIDER_USER"));
    REQUIRE(outside);
    REQUIRE(outside->primary_group != account->primary_group);

    Application                  app{0, nullptr};
    jb::test::TemporaryDirectory directory{"/tmp", static_cast<std::filesystem::perms>(0755)};
    auto const                   runtime = directory.path() / "runtime";
    provision_directory(runtime, 0750);
    auto const  unauthorized    = GENERATE(false, true);
    auto const  requested_gid   = unauthorized ? outside->primary_group : account->primary_group;
    auto const* requested_group = ::getgrgid(requested_gid);
    REQUIRE(requested_group);
    auto const config = directory.path() / "daemon.ini";
    write_private_config(config,
                         fmt::format("daemon.run_as_user = {}\nsocket.mode = 0660\nsocket.group = {}\n",
                                     target,
                                     requested_group->gr_name));

    // Matching the unauthorized GID isolates membership refusal from directory ownership.
    REQUIRE(::chown(runtime.c_str(), account->user, outside->primary_group) == 0);

    auto const fields = rejected_group_start(app, directory.path());
    CHECK(fields.at("required_gid").as_uint() == requested_gid);
    if (unauthorized) {
        CHECK(fields.at("reason").as_string() == "runtime_group_not_authorized");
        CHECK(fields.at("action").as_string().find("group membership") != std::string::npos);
    }
    else {
        CHECK(fields.at("reason").as_string() == "leaf_owner_or_mode");
        CHECK(fields.at("actual_gid").as_uint() == outside->primary_group);
        CHECK(fields.at("action").as_string().find("ownership") != std::string::npos);
    }
}
