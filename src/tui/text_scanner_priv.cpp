#include "text_scanner_priv.hpp"

#include "unicode_priv.hpp"

#include <jb/core/logging.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

namespace jb::tui::detail {
namespace {

auto control_string_length(std::string_view input, std::size_t cursor, bool allow_bel) -> std::size_t
{
    while (cursor < input.size()) {
        auto const tail = input.substr(cursor);
        if (tail.starts_with("\x1b\\") || tail.starts_with("\xc2\x9c")) {
            return cursor + 2;
        }
        if (tail.front() == '\x9c' || (allow_bel && tail.front() == '\a')) {
            return cursor + 1;
        }

        // A continuation byte inside a valid UTF-8 scalar is never a raw ST.
        auto const scalar  = decode_one(tail);
        cursor            += scalar ? scalar->bytes : 1;
    }
    return cursor;
}

auto escape_length(std::string_view input) -> std::size_t
{
    bool const  escaped = input.front() == '\x1b';
    std::size_t cursor  = 0;
    char        command{};
    if (escaped) {
        if (input.size() == 1) {
            return 1;
        }
        command = input[1];
        cursor  = 2;
    }
    else {
        // A C1 function is the 8-bit counterpart of ESC followed by 0x40..0x5f.
        // Leave ordinary UTF-8 and unrecognized raw bytes for the scalar decoder.
        cursor = input.starts_with('\xc2') ? 1 : 0;
        if (cursor == input.size()) {
            return 0;
        }
        auto const byte = static_cast<unsigned char>(input[cursor]);
        if (byte < 0x80 || byte > 0x9f) {
            return 0;
        }
        command = static_cast<char>(byte - 0x40);
        ++cursor;
    }

    switch (command) {
        case '[':
            while (cursor < input.size()) {
                auto const byte = input[cursor++];
                if (byte >= 0x40 && byte <= 0x7e) {
                    break;
                }
            }
            return cursor;
        case ']':
        case 'P':
        case 'X':
        case '^':
        case '_':
            return control_string_length(input, cursor, command == ']');
        case '\\':
            return cursor;
        default:
            if (!escaped) {
                return 0;
            }
    }

    // Ordinary ESC functions have optional intermediates and one ASCII final.
    // Leave a malformed follower for the main scanner to interpret in its own right.
    cursor = 1;
    while (cursor < input.size() && input[cursor] >= 0x20 && input[cursor] <= 0x2f) {
        ++cursor;
    }
    if (cursor < input.size() && input[cursor] >= 0x30 && input[cursor] <= 0x7e) {
        ++cursor;
    }
    return cursor;
}

auto glyph_cluster(std::string_view tail, std::optional<Utf8Scalar> scalar) -> DisplayCluster
{
    auto const width = scalar ? codepoint_width(scalar->value) : -1;
    if (width <= 0) {
        return {.kind             = DisplayClusterKind::Replacement,
                .text             = "�",
                .width            = 1,
                .single_codepoint = true,
                .codepoint        = U'�',
                .generated        = true};
    }

    // Look ahead only across adjacent marks. Skipped bytes break cluster adjacency.
    auto length = scalar->bytes;
    while (length < tail.size()) {
        auto const mark = decode_one(tail.substr(length));
        if (!mark || !is_combining_diacritic(mark->value)) {
            break;
        }
        length += mark->bytes;
    }
    bool const single = length == scalar->bytes;
    return {.kind             = DisplayClusterKind::Text,
            .text             = tail.substr(0, length),
            .width            = width,
            .single_codepoint = single,
            .codepoint        = single ? scalar->value : U'\0'};
}

} // namespace

TextScanner::TextScanner(std::string_view input, TextScannerOptions options)
    : _input{input}
    , _mode{options.mode}
    , _tab_width{options.tab_width}
    , _column{options.start_column}
{
    if (_mode != TextScanMode::SingleLine && _mode != TextScanMode::DisplaySanitization) {
        jb::core::log_fatal("TextScanner: unknown scan mode");
        _mode = TextScanMode::SingleLine;
    }
    if (_column < 0) {
        jb::core::log_fatal("TextScanner: start column must be nonnegative");
        _column = 0;
    }
    if (_tab_width <= 0) {
        jb::core::log_fatal("TextScanner: tab width must be positive");
        _tab_width = 8;
    }
    _tab_offset = _column % _tab_width;
}

auto TextScanner::next() -> std::optional<DisplayCluster>
{
    while (_cursor < _input.size()) {
        auto const begin   = _cursor;
        auto const tail    = _input.substr(begin);
        auto const skipped = escape_length(tail);
        if (skipped != 0) {
            _cursor += skipped;
            continue;
        }

        auto const scalar  = decode_one(tail);
        _cursor           += scalar ? scalar->bytes : 1;
        DisplayCluster cluster;
        auto const     column_before = _column;
        if (tail.front() == '\n' || tail.front() == '\r') {
            if (_mode == TextScanMode::SingleLine) {
                _cursor = _input.size();
                return std::nullopt;
            }
            if (tail.starts_with("\r\n")) {
                ++_cursor;
            }
            bool const normalized = tail.front() == '\r';
            cluster               = {.kind      = DisplayClusterKind::LineBreak,
                                     .text      = normalized ? "\n" : tail.substr(0, 1),
                                     .generated = normalized};
            _column               = 0;
            _tab_offset           = 0;
        }
        else if (tail.front() == '\t') {
            cluster = {.kind = DisplayClusterKind::Tab, .text = tail.substr(0, 1), .width = _tab_width - _tab_offset};
            if (_mode == TextScanMode::SingleLine) {
                expand_tab(cluster);
            }
        }
        else if (scalar && is_skippable_display_control(scalar->value)) {
            continue;
        }
        else {
            cluster = glyph_cluster(tail, scalar);
            if (cluster.kind == DisplayClusterKind::Text) {
                _cursor = begin + cluster.text.size();
            }
        }

        cluster.source_begin = begin;
        cluster.source_end   = _cursor;
        cluster.column       = column_before;
        advance_column(cluster.width);
        return cluster;
    }
    return std::nullopt;
}

void TextScanner::expand_tab(DisplayCluster& cluster)
{
    // Reuse a prefix of the longest expansion so repeated large tabs cost no extra filling.
    auto const spaces = static_cast<std::size_t>(cluster.width);
    if (_spaces.size() < spaces) {
        _spaces.resize(spaces, ' ');
    }
    cluster.text      = std::string_view{_spaces}.substr(0, spaces);
    cluster.generated = true;
}

void TextScanner::advance_column(int width)
{
    // Tab stops depend on the true column even once the reported column reaches its limit.
    _tab_offset  = static_cast<int>((static_cast<std::int64_t>(_tab_offset) + width) % _tab_width);
    _column     += std::min(width, std::numeric_limits<int>::max() - _column);
}

} // namespace jb::tui::detail
