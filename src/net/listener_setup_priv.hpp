#pragma once

#include "local_server.hpp"

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace jb::net::detail {

/// Diagnostic result of one synchronous listen attempt. Failure exposes only a fixed operation
/// label. On success the numeric fields describe the verified bound inode before native listen.
struct ListenerSetup {
    std::string_view operation;
    unsigned         mode{};
    std::uint64_t    uid{};
    std::uint64_t    gid{};

    [[nodiscard]] auto listen(LocalServer& server, std::filesystem::path const& path, LocalServerOptions options)
        -> bool
    {
        return server.listen_with_report(path, options, *this);
    }
};

} // namespace jb::net::detail
