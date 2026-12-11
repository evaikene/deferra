#include "unicode_priv.hpp"

#include <array>
#include <cstddef>
#include <cwchar>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace jb::tui::detail {
namespace {

auto is_scalar(char32_t value) -> bool
{
    return value <= 0x10ffff && (value < 0xd800 || value > 0xdfff);
}

auto is_format_control(char32_t value) -> bool
{
    // Unicode 17.0, General_Category=Cf (UnicodeData.txt), in scalar order.
    // Some libc width tables assign a column to controls such as U+FFF9.
    static constexpr auto ranges = std::to_array<std::pair<char32_t, char32_t>>({
        {0x00ad,  0x00ad },
        {0x0600,  0x0605 },
        {0x061c,  0x061c },
        {0x06dd,  0x06dd },
        {0x070f,  0x070f },
        {0x0890,  0x0891 },
        {0x08e2,  0x08e2 },
        {0x180e,  0x180e },
        {0x200b,  0x200f },
        {0x202a,  0x202e },
        {0x2060,  0x2064 },
        {0x2066,  0x206f },
        {0xfeff,  0xfeff },
        {0xfff9,  0xfffb },
        {0x110bd, 0x110bd},
        {0x110cd, 0x110cd},
        {0x13430, 0x1343f},
        {0x1bca0, 0x1bca3},
        {0x1d173, 0x1d17a},
        {0xe0001, 0xe0001},
        {0xe0020, 0xe007f},
    });

    for (auto const& [first, last] : ranges) {
        if (value < first) {
            return false;
        }
        if (value <= last) {
            return true;
        }
    }
    return false;
}

auto is_display_safe(char32_t value) -> bool
{
    return is_scalar(value) && !is_skippable_display_control(value);
}

} // namespace

auto is_skippable_display_control(char32_t value) -> bool
{
    // Reject controls even when the host assigns a positive width.
    return value < 0x20 || (value >= 0x7f && value <= 0x9f) || value == 0x2028 || value == 0x2029 ||
           is_format_control(value);
}

auto is_combining_diacritic(char32_t value) -> bool
{
    return value >= 0x0300 && value <= 0x036f;
}

auto decode_one(std::string_view text) -> std::optional<Utf8Scalar>
{
    if (text.empty()) {
        return std::nullopt;
    }
    auto const first = static_cast<unsigned char>(text.front());
    if (first < 0x80) {
        return Utf8Scalar{.value = first, .bytes = 1};
    }
    if (first < 0xc2 || first > 0xf4) {
        return std::nullopt;
    }

    // The minimum scalar for each length rules out overlong encodings.
    std::size_t length  = 2;
    char32_t    minimum = 0x80;
    char32_t    value   = first & 0x1fU;
    if (first >= 0xf0) {
        length  = 4;
        minimum = 0x10000;
        value   = first & 0x07U;
    }
    else if (first >= 0xe0) {
        length  = 3;
        minimum = 0x800;
        value   = first & 0x0fU;
    }

    if (text.size() < length) {
        return std::nullopt;
    }
    for (std::size_t i = 1; i < length; ++i) {
        auto const byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0xc0U) != 0x80U) {
            return std::nullopt;
        }
        value = (value << 6U) | (byte & 0x3fU);
    }
    if (value < minimum || !is_scalar(value)) {
        return std::nullopt;
    }
    return Utf8Scalar{.value = value, .bytes = length};
}

void append_utf8(char32_t scalar, std::string& out)
{
    if (!is_display_safe(scalar)) {
        scalar = 0xfffd;
    }
    if (scalar < 0x80) {
        out.push_back(static_cast<char>(scalar));
        return;
    }

    // Each continuation contributes the next six bits, most significant group first.
    auto const continuation = [&out](char32_t bits) { out.push_back(static_cast<char>(0x80U | (bits & 0x3fU))); };
    if (scalar < 0x800) {
        out.push_back(static_cast<char>(0xc0U | (scalar >> 6U)));
    }
    else if (scalar < 0x10000) {
        out.push_back(static_cast<char>(0xe0U | (scalar >> 12U)));
        continuation(scalar >> 6U);
    }
    else {
        out.push_back(static_cast<char>(0xf0U | (scalar >> 18U)));
        continuation(scalar >> 12U);
        continuation(scalar >> 6U);
    }
    continuation(scalar);
}

auto codepoint_width(char32_t scalar) -> int
{
    if (!is_display_safe(scalar)) {
        return -1;
    }

    // Keep common cell primitives and the ellipsis usable even in the initial C locale.
    if (scalar <= 0xff || scalar == U'…' || (scalar >= 0x2500 && scalar <= 0x257f) || scalar == 0xfffd) {
        return 1;
    }
    if ((scalar >= 0x3400 && scalar <= 0x4dbf) || (scalar >= 0x4e00 && scalar <= 0x9fff)) {
        return 2;
    }
    if (is_combining_diacritic(scalar)) {
        return 0;
    }

    // Keep reserved U+2065, selectors, emoji modifiers and the tag block out of display bases.
    if (scalar == 0x2065 || (scalar >= 0xfe00 && scalar <= 0xfe0f) || (scalar >= 0x1f3fb && scalar <= 0x1f3ff) ||
        (scalar >= 0xe0000 && scalar <= 0xe01ef)) {
        return -1;
    }
    auto const width = ::wcwidth(static_cast<wchar_t>(scalar));
    return width >= 0 && width <= 2 ? width : -1;
}

auto validate_display_cluster(std::string_view text) -> int
{
    auto const base = decode_one(text);
    if (!base) {
        return -1;
    }
    auto const width = codepoint_width(base->value);
    if (width <= 0) {
        return -1;
    }

    // A second base or arbitrary zero-width format character is not a supported suffix.
    text.remove_prefix(base->bytes);
    while (!text.empty()) {
        auto const mark = decode_one(text);
        if (!mark || !is_combining_diacritic(mark->value)) {
            return -1;
        }
        text.remove_prefix(mark->bytes);
    }
    return width;
}

} // namespace jb::tui::detail
