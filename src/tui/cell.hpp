#pragma once

#include <jb/core/enum_bitmask.hpp>

#include <cstdint>

namespace jb::tui {

/// Selects the terminal default, a palette entry, or explicit RGB channels.
enum class ColorKind : std::uint8_t {
    Default,
    Indexed,
    Rgb
};

/// A resolved color. Keep unused fields zero, as equality compares every field.
struct Color {
    ColorKind    kind  = ColorKind::Default;
    std::uint8_t index = 0;
    std::uint8_t r     = 0;
    std::uint8_t g     = 0;
    std::uint8_t b     = 0;

    auto operator==(Color const&) const -> bool = default;
};

/// Independent text attributes that may be combined on one cell.
enum class TextAttribute : std::uint16_t { // NOLINT(performance-enum-size) Keep the public mask 16 bits wide.
    Bold      = 1U << 0,
    Dim       = 1U << 1,
    Italic    = 1U << 2,
    Underline = 1U << 3,
    Blink     = 1U << 4,
    Inverse   = 1U << 5,
    Hidden    = 1U << 6,
    StrikeOut = 1U << 7,
};
using TextAttributes = jb::core::enum_bitmask<TextAttribute>;

/// Concrete colors and attributes of a terminal cell.
struct CellStyle {
    Color          foreground{};
    Color          background{};
    TextAttributes attributes;

    auto operator==(CellStyle const& other) const -> bool
    {
        return foreground == other.foreground && background == other.background &&
               attributes.bits() == other.attributes.bits();
    }
};

/// Inline codepoint or buffer-local cluster. Empty denotes an internal wide-cell continuation.
struct CellText {
    enum class Kind : std::uint8_t {
        Empty,
        CodePoint,
        ClusterRef
    };

    Kind          kind       = Kind::CodePoint;
    char32_t      codepoint  = U' ';
    std::uint32_t cluster_id = 0; ///< One-based index in the target buffer for ClusterRef.
};

/// A default cell is a single space with terminal-default colors and no attributes.
struct Cell {
    CellText     text{};
    CellStyle    style{};
    std::uint8_t width = 1; ///< 1 for ordinary cells, 2 for wide leaders, 0 for internal continuations.
};

} // namespace jb::tui
