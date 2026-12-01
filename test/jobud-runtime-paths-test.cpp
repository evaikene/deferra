#include "configuration_file_priv.hpp"
#include "privileges_priv.hpp"
#include "runtime_paths_priv.hpp"
#include "startup_priv.hpp"
#include "support/temporary_directory.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using namespace jb::jobud::detail;
using jb::test::TemporaryDirectory;

auto current_identity(PrivilegeOperations& operations) -> FinalIdentity
{
    StartupOptions options;
    options.allow_root_daemon = ::geteuid() == 0;
    auto identity             = resolve_final_identity(options, operations);
    REQUIRE(identity);
    return *identity;
}

auto options_for(std::filesystem::path const& directory) -> StartupOptions
{
    return {.socket_path = directory / "daemon.sock", .database_path = directory / "state.sqlite"};
}

auto metadata(std::filesystem::path const& path) -> struct stat {
    struct stat value{};
    REQUIRE(::lstat(path.c_str(), &value) == 0);
    return value;

}

auto descriptor_count() -> std::size_t

{
    std::size_t count{0};
    for ([[maybe_unused]] auto const& entry : std::filesystem::directory_iterator{"/proc/self/fd"}) {
        ++count;
    }
    return count;
}

} // namespace

TEST_CASE("configuration trust checks the invoking owner and protected parents", "[jobud][paths][config]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const         config = directory.path() / "daemon.ini";
    std::ofstream{config} << "cli.concurrency = 3\n";
    REQUIRE(read_configuration_file(config, false));

    auto const mode = GENERATE(0620, 0602, 0666);
    REQUIRE(::chmod(config.c_str(), static_cast<mode_t>(mode)) == 0);
    auto refused = read_configuration_file(config, false);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().code == "jobud.config.read_failed");
    CHECK(refused.error().category == jb::core::ErrorCategory::PermissionDenied);
    REQUIRE(refused.error().path_failure);
    REQUIRE(refused.error().path_failure->diagnostic);
    CHECK(refused.error().path_failure->diagnostic->failing_path == config);
    CHECK(refused.error().path_failure->diagnostic->actual_mode == static_cast<unsigned>(mode));
}

TEST_CASE("unsafe parents cannot be hidden by optional absence or alias traversal", "[jobud][paths][config]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const         parent = directory.path() / "writable";
    REQUIRE(std::filesystem::create_directory(parent));
    REQUIRE(::chmod(parent.c_str(), 0777) == 0);
    auto missing = read_configuration_file(parent / "missing.ini", true);
    REQUIRE_FALSE(missing);
    std::filesystem::create_directory_symlink(parent, directory.path() / "alias");
    CHECK_FALSE(read_configuration_file(directory.path() / "alias/missing.ini", true));
    CHECK_FALSE(read_configuration_file(parent / "../missing.ini", true));
}

TEST_CASE("protected parent traversal preserves aliases before dot-dot", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const         target = directory.path() / "target";
    std::filesystem::create_directories(target / "child");
    REQUIRE(::chmod(target.c_str(), 0700) == 0);
    std::filesystem::create_directory_symlink(target / "child", directory.path() / "alias");
    auto parent =
        open_trusted_parent(directory.path() / "alias/../state.sqlite", ::geteuid(), false, PathRole::StateDirectory);
    REQUIRE(parent);
    REQUIRE(*parent);
    CHECK(parent->value().path == target);
    CHECK((::fcntl(parent->value().directory.get(), F_GETFD) & FD_CLOEXEC) != 0);

    // The state directory is the physical target, not the lexical sibling of the alias.
    auto operations = make_system_privilege_operations();
    auto identity   = current_identity(*operations);
    auto prepared   = prepare_runtime_paths(options_for(directory.path() / "alias/.."), identity, *operations);
    REQUIRE(prepared);
    CHECK(prepared->database_path() == target / "state.sqlite");
    REQUIRE(verify_runtime_paths(*prepared, identity.user));
    REQUIRE(::chmod(target.c_str(), 0755) == 0);
    auto refused = verify_runtime_paths(*prepared, identity.user);
    REQUIRE_FALSE(refused);
    REQUIRE(refused.error().diagnostic);
    CHECK(refused.error().diagnostic->failing_path == target);
    CHECK(refused.error().diagnostic->configured_path == directory.path() / "alias/../state.sqlite");
}

TEST_CASE("runtime preparation creates only explicit leaves and never repairs existing trees", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto               identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "leaf");
    auto               prepared   = prepare_runtime_paths(options, identity, *operations);
    REQUIRE(prepared);
    CHECK(metadata(directory.path() / "leaf").st_uid == identity.user);
    CHECK((metadata(directory.path() / "leaf").st_mode & 07777) == 0700);
    CHECK(prepared->runtime_mode == 0700);
    CHECK_FALSE(prepared->group_access);
    CHECK_FALSE(std::filesystem::exists(options.database_path));
    REQUIRE(verify_runtime_paths(*prepared, identity.user));

    auto missing = prepare_runtime_paths(options_for(directory.path() / "missing/leaf"), identity, *operations);
    REQUIRE_FALSE(missing);
    CHECK_FALSE(std::filesystem::exists(directory.path() / "missing"));
    REQUIRE(missing.error().diagnostic);
    CHECK(missing.error().diagnostic->failing_path == directory.path() / "missing");
    CHECK(missing.error().diagnostic->configured_path == directory.path() / "missing/leaf/state.sqlite");
    CHECK(missing.error().diagnostic->system_errno == ENOENT);
    CHECK_FALSE(missing.error().diagnostic->actual_mode);

    REQUIRE(::chmod((directory.path() / "leaf").c_str(), 0755) == 0);
    auto insecure = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(insecure);
    CHECK((metadata(directory.path() / "leaf").st_mode & 07777) == 0755);
    REQUIRE(insecure.error().diagnostic);
    CHECK(insecure.error().diagnostic->failing_path == directory.path() / "leaf");
    CHECK(insecure.error().diagnostic->actual_mode == 0755);
    CHECK(insecure.error().diagnostic->required_mode == 0700);
    CHECK(insecure.error().diagnostic->actual_uid == identity.user);

    // Formatting uses the refusal snapshot even if the path changes before delivery.
    REQUIRE(::chmod((directory.path() / "leaf").c_str(), 0700) == 0);
    CHECK(format_path_failure("paths", insecure.error()).message.find("permissions 0755") != std::string::npos);
}

TEST_CASE("private sockets reuse either runtime mode behind a private ancestor", "[jobud][paths]")
{
    auto const         mode = GENERATE(0700, 0750);
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto const         identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "state");
    auto const         runtime    = directory.path() / "runtime";
    options.socket_path           = runtime / "daemon.sock";
    REQUIRE(std::filesystem::create_directory(runtime));
    REQUIRE(::chmod(runtime.c_str(), static_cast<mode_t>(mode)) == 0);
    auto const before = metadata(runtime);

    auto prepared = prepare_runtime_paths(options, identity, *operations);
    REQUIRE(prepared);
    CHECK(prepared->runtime_mode == static_cast<mode_t>(mode));
    CHECK(prepared->runtime_group == identity.group);
    CHECK_FALSE(prepared->group_access);
    REQUIRE(verify_runtime_paths(*prepared, identity.user));

    auto const after = metadata(runtime);
    CHECK(after.st_mode == before.st_mode);
    CHECK(after.st_uid == before.st_uid);
    CHECK(after.st_gid == before.st_gid);
}

TEST_CASE("operational leaves reject symlinks and shared temporary paths", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto               identity   = current_identity(*operations);
    std::filesystem::create_directory_symlink(directory.path(), directory.path() / "alias");
    CHECK_FALSE(prepare_runtime_paths(options_for(directory.path() / "alias"), identity, *operations));
    CHECK_FALSE(prepare_runtime_paths(options_for("/tmp"), identity, *operations));
    REQUIRE(prepare_runtime_paths(options_for(directory.path()), identity, *operations));
}

TEST_CASE("account lookup failure does not invent a filesystem diagnosis", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto               identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "uncreated");
    options.socket_group          = "jobud-stage936-no-such-group";
    auto expected                 = operations->group(*options.socket_group);
    REQUIRE_FALSE(expected);
    auto refused = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().error == expected.error());
    CHECK_FALSE(refused.error().diagnostic);
    CHECK_FALSE(std::filesystem::exists(directory.path() / "uncreated"));
}

TEST_CASE("denied directory open retains errno and the inspected component", "[jobud][paths]")
{
    if (::geteuid() == 0) {
        SKIP("requires an ordinary user whose directory access is constrained by mode bits");
    }
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const         blocked = directory.path() / "blocked";
    REQUIRE(std::filesystem::create_directory(blocked));
    REQUIRE(::chmod(blocked.c_str(), 0000) == 0);
    auto refused = open_trusted_parent(blocked / "daemon.ini", ::geteuid(), false, PathRole::Configuration);
    // Restore traversal before assertions so cleanup remains reliable even if a check fails.
    REQUIRE(::chmod(blocked.c_str(), 0700) == 0);
    REQUIRE_FALSE(refused);
    REQUIRE(refused.error().diagnostic);
    CHECK(refused.error().diagnostic->failing_path == blocked);
    CHECK(refused.error().diagnostic->actual_mode == 0000);
    CHECK(refused.error().diagnostic->system_errno == EACCES);
}

TEST_CASE("foreign-owned existing state leaf reports the intended daemon identity", "[jobud][paths]")
{
    auto       operations = make_system_privilege_operations();
    auto       identity   = current_identity(*operations);
    auto const before     = metadata("/");
    if (before.st_uid == identity.user) {
        SKIP("requires an invoking identity different from the root directory owner");
    }
    // The existing root is a trusted ancestor, but cannot be this user's private state leaf.
    // Refusal must precede resource creation and must never repair the directory.
    auto refused = prepare_runtime_paths(options_for("/"), identity, *operations);
    REQUIRE_FALSE(refused);
    REQUIRE(refused.error().diagnostic);
    CHECK(refused.error().error.detail == "leaf_owner_or_mode");
    CHECK(refused.error().diagnostic->failing_path == "/");
    CHECK(refused.error().diagnostic->actual_uid == before.st_uid);
    CHECK(refused.error().diagnostic->required_uid == identity.user);
    CHECK(metadata("/").st_uid == before.st_uid);
    CHECK(metadata("/").st_mode == before.st_mode);
}

TEST_CASE("group runtime leaves require the authorized group and a separate private state leaf", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
                                 std::filesystem::perms::group_exec | std::filesystem::perms::others_read |
                                 std::filesystem::perms::others_exec};
    auto               operations = make_system_privilege_operations();
    auto               identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "state");
    options.socket_path           = directory.path() / "runtime/daemon.sock";
    options.socket_mode           = 0660;
    auto prepared                 = prepare_runtime_paths(options, identity, *operations);
    REQUIRE(prepared);
    auto const runtime = metadata(directory.path() / "runtime");
    CHECK((runtime.st_mode & 07777) == 0750);
    CHECK(runtime.st_gid == identity.group);
    CHECK(prepared->runtime_mode == 0750);
    CHECK(prepared->group_access);
    REQUIRE(verify_runtime_paths(*prepared, identity.user));

    auto reused = prepare_runtime_paths(options, identity, *operations);
    REQUIRE(reused);
    REQUIRE(verify_runtime_paths(*reused, identity.user));
    auto const after = metadata(directory.path() / "runtime");
    CHECK(after.st_mode == runtime.st_mode);
    CHECK(after.st_uid == runtime.st_uid);
    CHECK(after.st_gid == runtime.st_gid);

    options.socket_path = options.database_path.parent_path() / "daemon.sock";
    auto wrong_mode     = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(wrong_mode);
    CHECK(wrong_mode.error().error.detail == "leaf_owner_or_mode");
    REQUIRE(wrong_mode.error().diagnostic);
    CHECK(wrong_mode.error().diagnostic->actual_mode == 0700);
    CHECK(wrong_mode.error().diagnostic->required_mode == 0750);
    CHECK_FALSE(wrong_mode.error().diagnostic->alternative_mode);

    options.socket_path = directory.path() / "runtime/daemon.sock";
    REQUIRE(::chmod(directory.path().c_str(), 0700) == 0);
    auto rechecked = verify_runtime_paths(*prepared, identity.user);
    REQUIRE_FALSE(rechecked);
    CHECK(rechecked.error().error.detail == "runtime_parent_not_traversable");
    auto inaccessible = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(inaccessible);
    CHECK(inaccessible.error().error.detail == "runtime_parent_not_traversable");
    REQUIRE(inaccessible.error().diagnostic);
    CHECK(inaccessible.error().diagnostic->failing_path == directory.path());
    CHECK(inaccessible.error().diagnostic->required_gid == identity.group);
    CHECK(inaccessible.error().diagnostic->actual_mode == 0700);
}

TEST_CASE("only a group socket requires a matching runtime directory GID", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all | std::filesystem::perms::others_exec};
    auto               operations = make_system_privilege_operations();
    auto const         identity   = current_identity(*operations);
    auto const         other_group =
        std::ranges::find_if(identity.supplementary_groups, [&](gid_t group) { return group != identity.group; });
    if (identity.user != 0 && other_group == identity.supplementary_groups.end()) {
        SKIP("requires root or a supplementary group different from the primary group");
    }
    auto const fallback_gid = static_cast<gid_t>(identity.group == 0 ? 1 : 0);
    auto const runtime_gid  = other_group != identity.supplementary_groups.end() ? *other_group : fallback_gid;
    auto       options     = options_for(directory.path() / "state");
    auto const runtime     = directory.path() / "runtime";
    options.socket_path    = runtime / "daemon.sock";
    REQUIRE(std::filesystem::create_directory(runtime));
    REQUIRE(::chown(runtime.c_str(), identity.user, runtime_gid) == 0);
    REQUIRE(::chmod(runtime.c_str(), 0750) == 0);

    auto prepared = prepare_runtime_paths(options, identity, *operations);
    REQUIRE(prepared);
    CHECK(prepared->runtime_group == identity.group);
    REQUIRE(verify_runtime_paths(*prepared, identity.user));

    options.socket_mode = 0660;
    auto refused        = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().error.detail == "leaf_owner_or_mode");
    REQUIRE(refused.error().diagnostic);
    CHECK(refused.error().diagnostic->actual_gid == runtime_gid);
    CHECK(refused.error().diagnostic->required_gid == identity.group);
    auto const after = metadata(runtime);
    CHECK(after.st_uid == identity.user);
    CHECK(after.st_gid == runtime_gid);
    CHECK((after.st_mode & 07777) == 0750);
}

TEST_CASE("either socket mode rejects a group outside the final identity", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto               options    = options_for(directory.path() / "uncreated");
    options.socket_mode           = GENERATE(0600U, 0660U);
    options.socket_group          = "root";
    auto const socket_group       = operations->group(*options.socket_group);
    REQUIRE(socket_group);

    // Simulate final credentials without the configured group, even when the test runs as root.
    auto identity  = current_identity(*operations);
    identity.group = static_cast<gid_t>(*socket_group == 0 ? 1 : 0);
    identity.supplementary_groups.clear();

    auto refused = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().error.detail == "runtime_group_not_authorized");
    REQUIRE(refused.error().diagnostic);
    CHECK(refused.error().diagnostic->required_gid == *socket_group);
    CHECK_FALSE(std::filesystem::exists(options.socket_path.parent_path()));
}

TEST_CASE("runtime directories must be owned by the daemon", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto const         identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "state");
    auto               runtime    = std::filesystem::path{"/"};
    if (identity.user == 0) {
        runtime = directory.path() / "foreign";
        REQUIRE(std::filesystem::create_directory(runtime));
        REQUIRE(::chown(runtime.c_str(), 1, identity.group) == 0);
        REQUIRE(::chmod(runtime.c_str(), 0700) == 0);
    }
    options.socket_path = runtime / "daemon.sock";
    auto const before   = metadata(runtime);
    REQUIRE(before.st_uid != identity.user);

    auto refused = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().error.code == "jobud.path.unsafe");
    REQUIRE(refused.error().diagnostic);
    CHECK(refused.error().diagnostic->actual_uid == before.st_uid);
    CHECK(refused.error().diagnostic->required_uid == identity.user);
    auto const after = metadata(runtime);
    CHECK(after.st_uid == before.st_uid);
    CHECK(after.st_gid == before.st_gid);
    CHECK(after.st_mode == before.st_mode);
}

TEST_CASE("runtime policy rejects other modes including special bits", "[jobud][paths]")
{
    auto const         mode = static_cast<mode_t>(GENERATE(0710, 0755, 0770, 0777, 01777, 02750));
    TemporaryDirectory directory{std::filesystem::perms::owner_all | std::filesystem::perms::others_exec};
    auto               operations = make_system_privilege_operations();
    auto const         identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "state");
    auto const         runtime    = directory.path() / "runtime";
    options.socket_path           = runtime / "daemon.sock";
    options.socket_mode           = GENERATE(0600U, 0660U);
    auto prepared                 = prepare_runtime_paths(options, identity, *operations);
    REQUIRE(prepared);
    REQUIRE(::chmod(runtime.c_str(), mode) == 0);
    REQUIRE((metadata(runtime).st_mode & 07777) == mode);

    auto const check_mode_failure = [&](PathFailure const& failure) {
        CHECK(failure.error.code == "jobud.path.unsafe");
        CHECK(failure.error.detail == "leaf_owner_or_mode");
        REQUIRE(failure.diagnostic);
        CHECK(failure.diagnostic->failing_path == runtime);
        CHECK(failure.diagnostic->actual_mode == mode);

        auto const formatted = format_path_failure("paths", failure);
        if (options.socket_mode == 0660) {
            CHECK(formatted.message.find("required permissions are 0750.") != std::string::npos);
            CHECK(formatted.action.find("If systemd manages this directory, set RuntimeDirectoryMode=0750") !=
                  std::string::npos);
        }
        else {
            CHECK(formatted.message.find("required permissions are 0700 or 0750.") != std::string::npos);
        }
    };

    auto refused = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(refused);
    check_mode_failure(refused.error());

    auto verified = verify_runtime_paths(*prepared, identity.user);
    REQUIRE_FALSE(verified);
    check_mode_failure(verified.error());
    CHECK((metadata(runtime).st_mode & 07777) == mode);
}

TEST_CASE("runtime path traversal still rejects writable ancestors", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all | std::filesystem::perms::others_exec};
    auto               operations = make_system_privilege_operations();
    auto const         identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "state");
    auto const         ancestor   = directory.path() / "runtime-parent";
    options.socket_path           = ancestor / "runtime/daemon.sock";
    options.socket_mode           = GENERATE(0600U, 0660U);
    REQUIRE(std::filesystem::create_directory(ancestor));
    REQUIRE(::chmod(ancestor.c_str(), 0755) == 0);
    auto prepared = prepare_runtime_paths(options, identity, *operations);
    REQUIRE(prepared);

    REQUIRE(::chmod(ancestor.c_str(), 0777) == 0);
    auto refused = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().error.detail == "parent_writable");
    REQUIRE(refused.error().diagnostic);
    CHECK(refused.error().diagnostic->failing_path == ancestor);

    auto verified = verify_runtime_paths(*prepared, identity.user);
    REQUIRE_FALSE(verified);
    CHECK(verified.error().error.detail == "parent_writable");
    REQUIRE(verified.error().diagnostic);
    CHECK(verified.error().diagnostic->failing_path == ancestor);
}

TEST_CASE("a runtime-compatible state directory mode is still refused", "[jobud][paths]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto const         identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "state");
    options.socket_path           = directory.path() / "runtime/daemon.sock";
    auto const state              = options.database_path.parent_path();
    REQUIRE(std::filesystem::create_directory(state));
    REQUIRE(::chmod(state.c_str(), 0750) == 0);

    auto refused = prepare_runtime_paths(options, identity, *operations);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().error.detail == "leaf_owner_or_mode");
    REQUIRE(refused.error().diagnostic);
    CHECK(refused.error().diagnostic->role == PathRole::StateDirectory);
    CHECK(refused.error().diagnostic->actual_mode == 0750);
    CHECK(refused.error().diagnostic->required_mode == 0700);
    CHECK_FALSE(refused.error().diagnostic->alternative_mode);
    CHECK((metadata(state).st_mode & 07777) == 0750);
}

TEST_CASE("SQLite artifact inspection refuses insecure modes without repairing them", "[jobud][paths][sqlite]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto               identity   = current_identity(*operations);
    auto               prepared   = prepare_runtime_paths(options_for(directory.path()), identity, *operations);
    REQUIRE(prepared);
    REQUIRE(validate_database_artifacts(*prepared, identity.user));

    auto const* suffix = GENERATE("", ".lock", "-wal", "-shm", "-journal");
    auto const  path   = std::filesystem::path{prepared->database_path().string() + suffix};
    std::ofstream{path} << "fixture";
    REQUIRE(::chmod(path.c_str(), 0600) == 0);
    REQUIRE(validate_database_artifacts(*prepared, identity.user));
    REQUIRE(::chmod(path.c_str(), 0644) == 0);
    auto refused = validate_database_artifacts(*prepared, identity.user);
    REQUIRE_FALSE(refused);
    REQUIRE(refused.error().diagnostic);
    CHECK(refused.error().diagnostic->failing_path == path);
    CHECK(refused.error().diagnostic->role == PathRole::DatabaseArtifact);
    CHECK(refused.error().diagnostic->actual_mode == 0644);
    CHECK_FALSE(refused.error().diagnostic->required_mode);
    CHECK((metadata(path).st_mode & 07777) == 0644);
}

TEST_CASE("SQLite artifact inspection refuses symlinks and nonregular files", "[jobud][paths][sqlite]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto               identity   = current_identity(*operations);
    auto               prepared   = prepare_runtime_paths(options_for(directory.path()), identity, *operations);
    REQUIRE(prepared);
    auto const path = std::filesystem::path{prepared->database_path().string() + GENERATE("", ".lock", "-wal", "-shm")};
    if (GENERATE(false, true)) {
        std::filesystem::create_symlink(directory.path() / "absent", path);
    }
    else {
        REQUIRE(::mkfifo(path.c_str(), 0600) == 0);
    }
    CHECK_FALSE(validate_database_artifacts(*prepared, identity.user));
    CHECK(std::filesystem::symlink_status(path).type() != std::filesystem::file_type::not_found);
}

TEST_CASE("retained directory descriptors detect pathname replacement", "[jobud][paths]")
{
    auto const         replace_runtime = GENERATE(false, true);
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto               identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "state");
    options.socket_path           = directory.path() / "runtime/daemon.sock";
    auto const replaced = replace_runtime ? options.socket_path.parent_path() : options.database_path.parent_path();
    auto       prepared = prepare_runtime_paths(options, identity, *operations);
    REQUIRE(prepared);
    std::filesystem::rename(replaced, directory.path() / "original");
    REQUIRE(std::filesystem::create_directory(replaced));
    REQUIRE(::chmod(replaced.c_str(), 0700) == 0);
    auto verified = verify_runtime_paths(*prepared, identity.user);
    REQUIRE_FALSE(verified);
    CHECK(verified.error().error.detail == "parent_replaced");
    REQUIRE(verified.error().diagnostic);
    CHECK(verified.error().diagnostic->failing_path == replaced);
}

TEST_CASE("runtime verification refuses a change between valid private modes", "[jobud][paths]")
{
    auto const         before = static_cast<mode_t>(GENERATE(0700, 0750));
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto const         identity   = current_identity(*operations);
    auto               options    = options_for(directory.path() / "state");
    auto const         runtime    = directory.path() / "runtime";
    options.socket_path           = runtime / "daemon.sock";
    REQUIRE(std::filesystem::create_directory(runtime));
    REQUIRE(::chmod(runtime.c_str(), before) == 0);
    auto prepared = prepare_runtime_paths(options, identity, *operations);
    REQUIRE(prepared);

    auto const after = static_cast<mode_t>(before == 0700 ? 0750 : 0700);
    REQUIRE(::chmod(runtime.c_str(), after) == 0);
    auto verified = verify_runtime_paths(*prepared, identity.user);
    REQUIRE_FALSE(verified);
    CHECK(verified.error().error.detail == "runtime_mode_changed");
    REQUIRE(verified.error().diagnostic);
    CHECK(verified.error().diagnostic->failing_path == runtime);
    CHECK(verified.error().diagnostic->actual_mode == after);
    CHECK(verified.error().diagnostic->required_mode == before);
    CHECK_FALSE(verified.error().diagnostic->alternative_mode);
    CHECK((metadata(runtime).st_mode & 07777) == after);
}

TEST_CASE("filesystem failures release every retained descriptor", "[jobud][paths][lifetime]")
{
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto               operations = make_system_privilege_operations();
    auto               identity   = current_identity(*operations);
    auto const         config     = directory.path() / "oversized.ini";
    std::ofstream{config} << std::string(65'537, 'x');
    auto const fifo = directory.path() / "fifo.ini";
    REQUIRE(::mkfifo(fifo.c_str(), 0600) == 0);
    std::filesystem::create_symlink("cycle", directory.path() / "cycle");
    auto       partial = options_for(directory.path() / "state");
    auto const runtime = directory.path() / "insecure-runtime";
    REQUIRE(std::filesystem::create_directory(runtime));
    REQUIRE(::chmod(runtime.c_str(), 0755) == 0);
    partial.socket_path = runtime / "daemon.sock";
    auto const before   = descriptor_count();
    for (unsigned iteration = 0; iteration < 32; ++iteration) {
        CHECK_FALSE(prepare_runtime_paths(options_for(directory.path() / "missing/leaf"), identity, *operations));
        CHECK_FALSE(read_configuration_file(directory.path() / "missing.ini", false));
        CHECK_FALSE(read_configuration_file(config, false));
        CHECK_FALSE(read_configuration_file(fifo, false));
        CHECK_FALSE(
            open_trusted_parent(directory.path() / "cycle/file", identity.user, false, PathRole::Configuration));
        CHECK_FALSE(prepare_runtime_paths(partial, identity, *operations));
        {
            auto prepared = prepare_runtime_paths(options_for(directory.path()), identity, *operations);
            REQUIRE(prepared);
        }
    }
    CHECK(descriptor_count() == before);
}

TEST_CASE("root configuration and state ownership are distinct", "[jobud][paths][root]")
{
    auto const* target = std::getenv("JOBU_TEST_PRIVILEGE_USER");
    if (::geteuid() != 0 || target == nullptr) {
        SKIP("requires root and an explicitly provisioned disposable target account");
    }
    auto operations = make_system_privilege_operations();
    auto account    = operations->account(target);
    REQUIRE(account);
    REQUIRE(account->user != 0);
    TemporaryDirectory directory{std::filesystem::perms::owner_all};
    auto const         config = directory.path() / "daemon.ini";
    std::ofstream{config} << "cli.concurrency = 3\n";
    REQUIRE(::chown(config.c_str(), account->user, account->primary_group) == 0);
    CHECK_FALSE(read_configuration_file(config, false));
    REQUIRE(::chown(config.c_str(), 0, 0) == 0);
    REQUIRE(::chown(directory.path().c_str(), account->user, account->primary_group) == 0);
    CHECK_FALSE(read_configuration_file(config, false));
    REQUIRE(::chown(directory.path().c_str(), 0, 0) == 0);

    auto options        = options_for(directory.path());
    options.run_as_user = target;
    auto final          = resolve_final_identity(options, *operations);
    REQUIRE(final);
    CHECK_FALSE(prepare_runtime_paths(options, *final, *operations));
    CHECK(metadata(directory.path()).st_uid == 0);

    // Existing foreign-owned artifacts are refused even when root could open or repair them.
    REQUIRE(::chown(directory.path().c_str(), account->user, account->primary_group) == 0);
    auto prepared = prepare_runtime_paths(options, *final, *operations);
    REQUIRE(prepared);
    std::ofstream{options.database_path} << "foreign state";
    REQUIRE(::chmod(options.database_path.c_str(), 0600) == 0);
    CHECK_FALSE(validate_database_artifacts(*prepared, final->user));
    CHECK(metadata(options.database_path).st_uid == 0);
}
