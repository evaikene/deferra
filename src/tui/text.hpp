#pragma once

#include <jb/core/enum_bitmask.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace jb::tui {

/// Prepares untrusted text for display in the TUI.
class TextSanitizer {
public:
    /// Returns an owned UTF-8 string with terminal sequences and other control
    /// and format characters removed. Preserves tabs and LF, converting CRLF
    /// and lone CR to a single LF each.
    ///
    /// Replaces malformed UTF-8 bytes and unsupported glyphs with U+FFFD.
    /// Combining marks U+0300–U+036F are preserved only when attached to a
    /// printable base in the original input. Display support for some glyphs
    /// depends on LC_CTYPE.
    [[nodiscard]] static auto sanitize_for_display(std::string_view text) -> std::string;
};

/// Selects which part of an overflowing display line to omit.
enum class TextElideMode : std::uint8_t {
    ElideNone,   ///< Keep the longest fitting prefix without a marker.
    ElideLeft,   ///< Put the marker before the retained suffix.
    ElideMiddle, ///< Split the remaining columns equally, giving the suffix any odd column.
    ElideRight   ///< Put the marker after the retained prefix.
};

/// Horizontal and vertical placement of a line of text.
enum class AlignmentFlag : std::uint16_t { // NOLINT(performance-enum-size) Keep the public mask 16 bits wide.
    AlignLeft    = 1U << 0,
    AlignRight   = 1U << 1,
    AlignHCenter = 1U << 2,
    AlignTop     = 1U << 3,
    AlignBottom  = 1U << 4,
    AlignVCenter = 1U << 5,
};

/// Combine at most one choice per axis, e.g. AlignRight | AlignVCenter.
/// Missing axes default to left and top. Unknown bits and conflicting choices
/// log fatal errors. If logging returns, unknown bits are discarded and only
/// the conflicting axes revert to their defaults.
using Alignment = jb::core::enum_bitmask<AlignmentFlag>;

inline constexpr Alignment AlignLeft{AlignmentFlag::AlignLeft};
inline constexpr Alignment AlignRight{AlignmentFlag::AlignRight};
inline constexpr Alignment AlignHCenter{AlignmentFlag::AlignHCenter};
inline constexpr Alignment AlignTop{AlignmentFlag::AlignTop};
inline constexpr Alignment AlignBottom{AlignmentFlag::AlignBottom};
inline constexpr Alignment AlignVCenter{AlignmentFlag::AlignVCenter};

/// Measures and shortens text in terminal columns. Outside the fixed width ranges, glyph
/// support and width depend on LC_CTYPE.
class TextMetrics {
public:
    /// Equivalent to width(text, 0).
    [[nodiscard]] static auto width(std::string_view text) -> int;

    /// Returns the column advance of the first display line of UTF-8 text.
    /// Measurement stops at the first CR or LF outside skipped terminal sequences.
    /// Tabs advance to the next multiple of eight measured from column zero.
    /// The result excludes start_column and saturates at INT_MAX.
    ///
    /// Terminal sequences and forbidden controls are skipped. Malformed bytes,
    /// unsupported glyphs and unattached combining marks each occupy one column.
    /// A negative start_column logs a fatal error and uses zero if logging returns.
    [[nodiscard]] static auto width(std::string_view text, int start_column) -> int;

    /// Returns 1 or 2 for a printable scalar and 0 for a supported zero-width
    /// scalar, including combining diacritics. Invalid scalars, forbidden controls
    /// and unsupported values log a fatal error and return 1 if logging returns.
    [[nodiscard]] static auto codepoint_width(char32_t codepoint) -> int;

    /// Equivalent to elided_text(text, 0, max_width, mode, marker).
    [[nodiscard]] static auto elided_text(std::string_view text,
                                          int              max_width,
                                          TextElideMode    mode   = TextElideMode::ElideRight,
                                          std::string_view marker = "…") -> std::string;

    /// Returns the sanitized first display line as owned UTF-8 within max_width columns.
    /// Text and marker each follow width()'s first-line rules, expanding tabs independently
    /// from start_column. Each expanded tab, wide glyph and base with its combining marks
    /// stays intact, even in a moved suffix. Unused middle columns stay on their original side.
    ///
    /// Fitting text and ElideNone omit the marker. Otherwise a zero-width marker becomes
    /// U+2026. If the marker alone is too wide, only its longest fitting prefix is returned.
    ///
    /// Nonpositive max_width returns an empty string without logging. Otherwise a negative
    /// start_column or invalid mode logs a fatal error and falls back to zero or ElideRight,
    /// respectively, if logging returns.
    [[nodiscard]] static auto elided_text(std::string_view text,
                                          int              start_column,
                                          int              max_width,
                                          TextElideMode    mode   = TextElideMode::ElideRight,
                                          std::string_view marker = "…") -> std::string;
};

} // namespace jb::tui
