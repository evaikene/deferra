#include "text.hpp"

#include "text_scanner_priv.hpp"
#include "unicode_priv.hpp"

#include <jb/core/logging.hpp>

#include <limits>
#include <string>
#include <string_view>

namespace jb::tui {
namespace {

constexpr auto add_cluster_width(int advance, int width) -> int
{
    constexpr auto maximum = std::numeric_limits<int>::max();
    return width > maximum - advance ? maximum : advance + width;
}

// Exercise saturation without constructing a line hundreds of megabytes long.
static_assert(add_cluster_width(std::numeric_limits<int>::max() - 1, 2) == std::numeric_limits<int>::max());

} // namespace

auto TextSanitizer::sanitize_for_display(std::string_view text) -> std::string
{
    std::string result;
    result.reserve(text.size());

    detail::TextScanner scanner{text, {.mode = detail::TextScanMode::DisplaySanitization}};
    while (auto cluster = scanner.next()) {
        // The next scan can invalidate the borrowed text.
        result.append(cluster->text);
    }
    return result;
}

auto TextMetrics::width(std::string_view text) -> int
{
    return width(text, 0);
}

auto TextMetrics::width(std::string_view text, int start_column) -> int
{
    detail::TextScanner scanner{
        text,
        {.mode = detail::TextScanMode::SingleLine, .start_column = start_column}
    };

    // The absolute column can saturate long before the advance does.
    int advance = 0;
    while (auto cluster = scanner.next()) {
        advance = add_cluster_width(advance, cluster->width);
    }
    return advance;
}

auto TextMetrics::codepoint_width(char32_t codepoint) -> int
{
    auto const width = detail::codepoint_width(codepoint);
    if (width < 0) {
        jb::core::log_fatal("TextMetrics: codepoint has no display width");
        return 1;
    }
    return width;
}

} // namespace jb::tui
