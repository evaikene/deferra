#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace jb::tui::detail {

struct Utf8Scalar {
    char32_t    value;
    std::size_t bytes;
};

/// C0, DEL, C1, line/paragraph separators and Unicode format controls.
[[nodiscard]] auto is_skippable_display_control(char32_t value) -> bool;

/// The only marks accepted after a display-cluster base.
[[nodiscard]] auto is_combining_diacritic(char32_t value) -> bool;

/// Decodes only the first scalar. Empty, incomplete and malformed prefixes fail.
[[nodiscard]] auto decode_one(std::string_view text) -> std::optional<Utf8Scalar>;

/// Appends a display scalar, replacing invalid values and controls with U+FFFD.
void append_utf8(char32_t scalar, std::string& out);

/// Returns 1 or 2 columns, 0 for zero-width text, or -1 for invalid input.
/// Beyond the fixed ranges, wcwidth requires a UTF-8 LC_CTYPE selected by the caller.
[[nodiscard]] auto codepoint_width(char32_t scalar) -> int;

/// Accepts one printable base followed by optional combining diacritics (U+0300–U+036F).
/// Returns the base width or -1. This is deliberately a subset of grapheme segmentation.
[[nodiscard]] auto validate_display_cluster(std::string_view text) -> int;

} // namespace jb::tui::detail
