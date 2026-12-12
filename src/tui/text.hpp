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

} // namespace jb::tui
