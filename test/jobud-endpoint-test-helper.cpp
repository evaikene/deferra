#include "application.hpp"
#include "local_socket.hpp"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <grp.h>
#include <pwd.h>
#include <string>
#include <system_error>
#include <unistd.h>

namespace {

auto assume_identity(char const* name) -> bool
{
    // Copy NSS fields before initgroups. The parent test keeps its original identity.
    auto const* account = ::getpwnam(name);
    if (account == nullptr || account->pw_uid == 0) {
        return false;
    }
    auto const user  = account->pw_uid;
    auto const group = account->pw_gid;
    return ::initgroups(name, group) == 0 && ::setgid(group) == 0 && ::setuid(user) == 0;
}

auto runtime_writes_denied(std::filesystem::path const& socket, std::filesystem::path const& source) -> bool
{
    // Create the rename source as the admin in its own writable sibling directory.
    // Only the destination directory should prevent replacement.
    if (!(std::ofstream{source} << "replacement")) {
        return false;
    }
    for (auto const& entry : {socket, std::filesystem::path{socket.string() + ".lock"}}) {
        if (::unlink(entry.c_str()) != -1 || errno != EACCES) {
            return false;
        }
        if (::rename(source.c_str(), entry.c_str()) != -1 || errno != EACCES) {
            return false;
        }
    }

    auto const fd = ::open((socket.parent_path() / "extra").c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd == -1) {
        return errno == EACCES;
    }
    ::close(fd);
    return false;
}

auto probe_rpc(std::filesystem::path const& endpoint) -> int
{
    jb::core::Application app{0, nullptr};
    jb::net::LocalSocket  socket;
    std::string           response;
    socket.connected.connect(&app, [&] {
        // A system.info round trip establishes actual management access through the filesystem group.
        static_cast<void>(
            socket.write("Content-Length: 47\r\n\r\n{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"system.info\"}"));
    });
    socket.ready_read.connect(&app, [&] { response.append(socket.read_all()); });
    socket.connect_to_server(endpoint);
    auto const deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (response.find("capabilities") == std::string::npos && std::chrono::steady_clock::now() < deadline &&
           socket.is_open()) {
        if (app.process_events(jb::core::EventFlag::All, 20) == jb::core::ProcessEventsResult::Failed) {
            return 2;
        }
    }
    if (response.find("capabilities") != std::string::npos) {
        return 0;
    }
    // A timeout or malformed response must not count as a filesystem denial.
    return socket.error_string().find(std::generic_category().message(EACCES)) != std::string::npos ? 1 : 2;
}

} // namespace

auto main(int argc, char* argv[]) -> int
{
    // SOCKET [ACCOUNT [REPLACEMENT]]; omit ACCOUNT to probe as the invoking user.
    if (argc < 2 || argc > 4 || (argc >= 3 && !assume_identity(argv[2]))) {
        return 2;
    }
    if (argc == 4) {
        return runtime_writes_denied(argv[1], argv[3]) ? 0 : 2;
    }
    return probe_rpc(argv[1]);
}
