#include "path_diagnostic_priv.hpp"

#include "text_validation.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <utility>

namespace {

using namespace jb::jobud::detail;

auto refused(std::string reason, PathRole role = PathRole::StateDirectory) -> PathFailure
{
    return {
        .error      = {.code = "jobud.path.unsafe", .message = "private-backend-canary", .detail = std::move(reason)},
        .diagnostic = PathDiagnostic{.role            = role,
                       .configured_path = "/prefix/var/lib/jobu.sqlite",
                       .failing_path    = "/prefix/var/lib",
                       .required_uid    = 1001}
    };
}

auto has_field(FormattedPathFailure const& formatted, std::string_view name) -> bool
{
    return std::ranges::any_of(formatted.fields, [name](auto const& field) { return field.name == name; });
}

auto field(FormattedPathFailure const& formatted, std::string_view name) -> PathDiagnosticField const&
{
    auto const found = std::ranges::find_if(formatted.fields, [name](auto const& value) { return value.name == name; });
    REQUIRE(found != formatted.fields.end());
    return *found;
}

} // namespace

TEST_CASE("Missing parents identify the original resource without inventing metadata", "[jobud][paths][diagnostic]")
{
    auto failure                     = refused("missing_parent");
    failure.diagnostic->failing_path = "/prefix/var";
    failure.diagnostic->system_errno = ENOENT;
    auto const formatted             = format_path_failure("paths", failure);
    CHECK(formatted.message.find("Directory '/prefix/var' is missing") != std::string::npos);
    CHECK(formatted.message.find("/prefix/var/lib/jobu.sqlite") != std::string::npos);
    CHECK(formatted.action.find("Provision") != std::string::npos);
    CHECK(std::get<std::string>(field(formatted, "resource").value) == "state_directory");
    CHECK(std::get<std::int64_t>(field(formatted, "errno").value) == ENOENT);
    CHECK_FALSE(has_field(formatted, "actual_mode"));
    CHECK_FALSE(has_field(formatted, "actual_uid"));
    CHECK_FALSE(has_field(formatted, "actual_gid"));
    CHECK_FALSE(has_field(formatted, "required_mode"));
    CHECK_FALSE(has_field(formatted, "alternative_mode"));
}

TEST_CASE("Directory advice distinguishes modes from incorrect identities", "[jobud][paths][diagnostic]")
{
    auto  failure    = refused("leaf_owner_or_mode", GENERATE(PathRole::StateDirectory, PathRole::RuntimeDirectory));
    auto& diagnostic = *failure.diagnostic;
    diagnostic.required_mode = 0700;
    diagnostic.required_gid  = 1002;
    set_path_metadata(diagnostic, S_IFDIR | 0755U, 1001, 1002);
    auto formatted = format_path_failure("paths", failure);
    CHECK(formatted.message.find("permissions 0755; required permissions are 0700") != std::string::npos);
    CHECK(formatted.action.find("exact, inspected directory") != std::string::npos);
    CHECK(std::get<std::string>(field(formatted, "actual_mode").value) == "0755");
    CHECK(std::get<std::string>(field(formatted, "required_mode").value) == "0700");
    CHECK_FALSE(has_field(formatted, "alternative_mode"));

    // Simultaneously wrong ownership and mode must not suggest chmod as a complete repair.
    diagnostic.actual_uid = 2001;
    diagnostic.actual_gid = 2002;
    formatted             = format_path_failure("paths", failure);
    CHECK(formatted.message.find("UID 2001 and GID 2002") != std::string::npos);
    CHECK(formatted.message.find("UID 1001 and GID 1002") != std::string::npos);
    CHECK(formatted.action.find("changing permissions alone is insufficient") != std::string::npos);

    diagnostic.actual_uid = diagnostic.required_uid;
    formatted             = format_path_failure("paths", failure);
    CHECK(formatted.message.find("GID 2002") != std::string::npos);
    CHECK(formatted.message.find("GID 1002") != std::string::npos);
}

TEST_CASE("runtime permission advice reflects the requested socket access", "[jobud][paths][diagnostic]")
{
    auto  failure              = refused("leaf_owner_or_mode", PathRole::RuntimeDirectory);
    auto& diagnostic           = *failure.diagnostic;
    diagnostic.configured_path = "/run/jobu/daemon.sock";
    diagnostic.failing_path    = "/run/jobu";

    SECTION("owner-only access accepts two modes")
    {
        diagnostic.required_mode    = 0700;
        diagnostic.alternative_mode = 0750;
        set_path_metadata(diagnostic, S_IFDIR | 0755U, 1001, 1002);
        auto const formatted = format_path_failure("paths", failure);
        CHECK(formatted.message.find("permissions 0755; required permissions are 0700 or 0750.") != std::string::npos);
        CHECK(formatted.action.find("Set permissions 0700 or 0750") != std::string::npos);
        CHECK(formatted.action.find("RuntimeDirectoryMode=") == std::string::npos);
        CHECK(std::get<std::string>(field(formatted, "required_mode").value) == "0700");
        CHECK(std::get<std::string>(field(formatted, "alternative_mode").value) == "0750");
    }
    SECTION("group access requires one mode and has conditional systemd advice")
    {
        diagnostic.required_mode = 0750;
        diagnostic.required_gid  = 1002;
        set_path_metadata(diagnostic, S_IFDIR | 0700U, 1001, 1002);
        auto const formatted = format_path_failure("paths", failure);
        CHECK(formatted.message.find("permissions 0700; required permissions are 0750.") != std::string::npos);
        CHECK(formatted.action.find("If systemd manages this directory, set RuntimeDirectoryMode=0750") !=
              std::string::npos);
        CHECK(std::get<std::string>(field(formatted, "required_mode").value) == "0750");
        CHECK_FALSE(has_field(formatted, "alternative_mode"));
    }
}

TEST_CASE("runtime mode changes report the mode observed before applying credentials", "[jobud][paths][diagnostic]")
{
    auto failure                      = refused("runtime_mode_changed", PathRole::RuntimeDirectory);
    failure.diagnostic->required_mode = 0700;
    set_path_metadata(*failure.diagnostic, S_IFDIR | 0750U, 1001, 1002);
    auto const formatted = format_path_failure("paths", failure);
    CHECK(formatted.message.find("permissions changed from 0700 to 0750 during startup") != std::string::npos);
    CHECK(std::get<std::string>(field(formatted, "reason").value) == "runtime_mode_changed");
}

TEST_CASE("Writable configuration with an accepted owner gets permission advice", "[jobud][paths][diagnostic]")
{
    auto const owner                    = GENERATE(std::uint64_t{0}, std::uint64_t{1001});
    auto       failure                  = refused("config_owner_type_or_mode", PathRole::Configuration);
    failure.error.code                  = "jobud.config.read_failed";
    failure.diagnostic->configured_path = "/prefix/etc/jobud.ini";
    failure.diagnostic->failing_path    = failure.diagnostic->configured_path;

    // Captured metadata reproduces a non-root invocation reading root-owned configuration
    // without requiring this test process to create or change a root-owned file.
    set_path_metadata(*failure.diagnostic, S_IFREG | 0664U, owner, 0);
    auto const formatted = format_path_failure("configuration", failure);
    auto const text      = path_failure_text(failure);
    CHECK(formatted.message.find("/prefix/etc/jobud.ini") != std::string::npos);
    CHECK(formatted.message.find("permissions 0664") != std::string::npos);
    CHECK(formatted.action.find("group/other writes") != std::string::npos);
    CHECK(formatted.action.find("changing permissions alone is insufficient") == std::string::npos);
    CHECK(text.find("permissions 0664") != std::string::npos);
    CHECK(text.find("changing permissions alone is insufficient") == std::string::npos);
    CHECK(std::get<std::uint64_t>(field(formatted, "actual_uid").value) == owner);
    CHECK(std::get<std::uint64_t>(field(formatted, "required_uid").value) == 1001);
    CHECK(std::get<std::string>(field(formatted, "actual_mode").value) == "0664");
}

TEST_CASE("Ownership advice still rejects foreign configuration and root-owned daemon resources",
          "[jobud][paths][diagnostic]")
{
    auto failure = refused("config_owner_type_or_mode", PathRole::Configuration);
    SECTION("foreign configuration owner")
    {
        set_path_metadata(*failure.diagnostic, S_IFREG | 0664U, 2001, 0);
    }
    SECTION("root-owned state directory")
    {
        failure.diagnostic->role          = PathRole::StateDirectory;
        failure.diagnostic->required_mode = 0700;
        failure.error.detail              = "leaf_owner_or_mode";
        set_path_metadata(*failure.diagnostic, S_IFDIR | 0755U, 0, 0);
    }
    SECTION("root-owned database artifact")
    {
        failure.diagnostic->role = PathRole::DatabaseArtifact;
        failure.error.detail     = "artifact_owner_type_or_mode";
        set_path_metadata(*failure.diagnostic, S_IFREG | 0664U, 0, 0);
    }
    auto const formatted = format_path_failure("paths", failure);
    CHECK(formatted.message.find("required identity is UID 1001") != std::string::npos);
    CHECK(formatted.action.find("changing permissions alone is insufficient") != std::string::npos);
}

TEST_CASE("Ancestor and administrative traversal advice preserves protected access", "[jobud][paths][diagnostic]")
{
    auto failure = refused("parent_writable", PathRole::RuntimeDirectory);
    set_path_metadata(*failure.diagnostic, S_IFDIR | 0775U, 1001, 2002);
    auto formatted = format_path_failure("paths", failure);
    CHECK(formatted.message.find("Ancestor '/prefix/var/lib' has permissions 0775") != std::string::npos);
    CHECK(formatted.message.find("control the protected") != std::string::npos);

    failure.error.detail             = "runtime_parent_not_traversable";
    failure.diagnostic->required_gid = 1002;
    formatted                        = format_path_failure("paths", failure);
    CHECK(formatted.message.find("administrative group traversal (GID 1002)") != std::string::npos);
    CHECK(formatted.message.find("actual GID 2002") != std::string::npos);
    CHECK(formatted.action.find("do not grant group write access") != std::string::npos);
}

TEST_CASE("Collision and artifact advice describes the inspected entry", "[jobud][paths][diagnostic]")
{
    auto failure = refused("artifact_owner_type_or_mode", PathRole::DatabaseArtifact);
    set_path_metadata(*failure.diagnostic, S_IFREG | 0644U, 1001, 1002);
    auto formatted = format_path_failure("database_paths", failure);
    CHECK(formatted.message.find("permissions 0644") != std::string::npos);
    CHECK(formatted.message.find("at most owner read/write access (0600)") != std::string::npos);
    CHECK_FALSE(has_field(formatted, "required_mode"));

    set_path_metadata(*failure.diagnostic, GENERATE(S_IFLNK, S_IFIFO, S_IFDIR) | 0700U, 1001, 1002);
    formatted = format_path_failure("database_paths", failure);
    CHECK(formatted.message.find("JobU preserved the entry") != std::string::npos);
    CHECK(formatted.action.find("required regular file type") != std::string::npos);
    CHECK(formatted.action.find("unlink") == std::string::npos);
    CHECK(formatted.action.find("delete") == std::string::npos);
}

TEST_CASE("Captured errno and zero-valued inspected metadata survive formatting", "[jobud][paths][diagnostic]")
{
    auto failure                     = refused("directory_open");
    failure.diagnostic->system_errno = EACCES;
    set_path_metadata(*failure.diagnostic, S_IFDIR, 0, 0);
    errno                = EBUSY;
    auto const formatted = format_path_failure("paths", failure);
    CHECK(std::get<std::int64_t>(field(formatted, "errno").value) == EACCES);
    CHECK(std::get<std::string>(field(formatted, "actual_mode").value) == "0000");
    CHECK(std::get<std::uint64_t>(field(formatted, "actual_uid").value) == 0);
    CHECK(std::get<std::uint64_t>(field(formatted, "actual_gid").value) == 0);
    CHECK(formatted.message.find("errno " + std::to_string(EACCES)) != std::string::npos);
    CHECK(formatted.action.find("search access") != std::string::npos);

    // A descriptor inspection failure keeps its historic reason, but must not claim open failed.
    failure.error.detail          = "root_open";
    failure.diagnostic->operation = PathOperation::Inspect;
    CHECK(format_path_failure("paths", failure).message.find("Unable to inspect") != std::string::npos);
}

TEST_CASE("Pre-logger diagnostics escape hostile paths and reject arbitrary backend text", "[jobud][paths][diagnostic]")
{
    auto failure                     = refused("missing_parent", PathRole::Configuration);
    failure.diagnostic->failing_path = std::string{"/path with 'quotes'/\n\r\x1b\x7f\xff\xc2\x85\xe2\x80\xa8"};
    auto text                        = path_failure_text(failure);
    CHECK(jb::core::is_valid_utf8(text));
    CHECK(text.find("path with 'quotes'") != std::string::npos);
    CHECK(text.find('\n') == std::string::npos);
    CHECK(text.find('\r') == std::string::npos);
    CHECK(text.find('\x1b') == std::string::npos);
    CHECK(text.find("\\x0a") != std::string::npos);
    CHECK(text.find("\\xff") != std::string::npos);
    CHECK(text.find("private-backend-canary") == std::string::npos);

    failure.error.detail = "private-backend-canary";
    text                 = path_failure_text(failure);
    CHECK(text.find("private-backend-canary") == std::string::npos);
    failure.diagnostic.reset();
    auto const formatted = format_path_failure("identity", failure);
    CHECK(formatted.fields.size() == 2);
    CHECK(formatted.message == "Daemon startup failed.");
}
