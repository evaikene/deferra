#include "text.hpp"

#include "text_priv.hpp"
#include "text_scanner_priv.hpp"
#include "unicode_priv.hpp"

#include <jb/core/logging.hpp>

#include <bit>
#include <deque>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace jb::tui {
namespace {

auto normalize_axis(Alignment choices, Alignment fallback) -> Alignment
{
    if (choices.none()) {
        return fallback;
    }
    if (!std::has_single_bit(choices.bits())) {
        jb::core::log_fatal("Alignment: conflicting choices on the same axis");
        return fallback;
    }
    return choices;
}

constexpr auto add_cluster_width(int advance, int width) -> int
{
    constexpr auto maximum = std::numeric_limits<int>::max();
    return width > maximum - advance ? maximum : advance + width;
}

// Exercise saturation without constructing a line hundreds of megabytes long.
static_assert(add_cluster_width(std::numeric_limits<int>::max() - 1, 2) == std::numeric_limits<int>::max());

struct DisplayPrefix {
    std::string text;
    int         width     = 0;
    bool        truncated = false;
};

auto scan_prefix(detail::TextScanner& scanner, int budget) -> DisplayPrefix
{
    DisplayPrefix prefix;
    while (auto unit = scanner.next()) {
        // A saturated width cannot distinguish an exact INT_MAX fit from overflow.
        if (unit->width > budget - prefix.width) {
            prefix.truncated = true;
            break;
        }

        prefix.text.append(unit->text);
        prefix.width += unit->width;
    }
    return prefix;
}

void append_suffix(std::string& result, detail::TextScanner& scanner, int budget)
{
    struct OwnedUnit {
        std::string text;
        int         width;
    };

    // Keep only the longest fitting suffix seen so far. Copy the scanner's borrowed
    // bytes before advancing so even moved tabs retain their original expansion.
    std::deque<OwnedUnit> suffix;
    int                   remaining = budget;
    while (auto unit = scanner.next()) {
        while (!suffix.empty() && unit->width > remaining) {
            remaining += suffix.front().width;
            suffix.pop_front();
        }
        if (unit->width <= remaining) {
            suffix.push_back({.text = std::string{unit->text}, .width = unit->width});
            remaining -= unit->width;
        }
    }

    for (auto const& unit : suffix) {
        result.append(unit.text);
    }
}

} // namespace

auto detail::normalize_alignment(Alignment alignment) -> Alignment
{
    constexpr auto horizontal = AlignLeft | AlignRight | AlignHCenter;
    constexpr auto vertical   = AlignTop | AlignBottom | AlignVCenter;
    if ((alignment & ~(horizontal | vertical)).any()) {
        jb::core::log_fatal("Alignment: unknown bits");
    }

    auto const x = normalize_axis(alignment & horizontal, AlignLeft);
    auto const y = normalize_axis(alignment & vertical, AlignTop);
    return x | y;
}

auto detail::checked_elide_mode(TextElideMode mode) -> TextElideMode
{
    switch (mode) {
        case TextElideMode::ElideNone:
        case TextElideMode::ElideLeft:
        case TextElideMode::ElideMiddle:
        case TextElideMode::ElideRight:
            return mode;
    }

    jb::core::log_fatal("TextElideMode: unknown elide mode");
    return TextElideMode::ElideRight;
}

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

auto TextMetrics::elided_text(std::string_view text, int max_width, TextElideMode mode, std::string_view marker)
    -> std::string
{
    return elided_text(text, 0, max_width, mode, marker);
}

auto TextMetrics::elided_text(std::string_view text,
                              int              start_column,
                              int              max_width,
                              TextElideMode    mode,
                              std::string_view marker) -> std::string
{
    if (max_width <= 0) {
        return {};
    }
    mode = detail::checked_elide_mode(mode);

    detail::TextScanner content{text, {.start_column = start_column}};
    auto const          origin = content.column();
    auto                line   = scan_prefix(content, max_width);
    if (!line.truncated || mode == TextElideMode::ElideNone) {
        return std::move(line.text);
    }

    // Expand the marker independently at the validated origin before dividing the budget.
    detail::TextScanner marker_scanner{marker, {.start_column = origin}};
    auto                separator = scan_prefix(marker_scanner, max_width);
    if (separator.truncated) {
        return std::move(separator.text);
    }
    if (separator.width == 0) {
        separator = {.text = "…", .width = 1};
    }

    int const available = max_width - separator.width;
    int       left      = available;
    if (mode == TextElideMode::ElideLeft) {
        left = 0;
    }
    else if (mode == TextElideMode::ElideMiddle) {
        left = available / 2;
    }
    int const right = available - left;

    // Scan the original bytes again to preserve unit boundaries lost in the expanded line.
    detail::TextScanner units{text, {.start_column = origin}};
    std::string         result;
    if (left > 0) {
        result = scan_prefix(units, left).text;
    }
    result.append(separator.text);
    if (right > 0) {
        // The first unit rejected by scan_prefix cannot belong to a fitting suffix
        // because the original line exceeded the entire budget.
        append_suffix(result, units, right);
    }
    return result;
}

} // namespace jb::tui
