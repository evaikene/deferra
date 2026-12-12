#pragma once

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

/// Measures text in terminal columns. Outside the fixed width ranges, glyph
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
};

} // namespace jb::tui
