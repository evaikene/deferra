#include "renderer_priv.hpp"

#include "screen_buffer_priv.hpp"
#include "unicode_priv.hpp"

#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/screen_buffer.hpp>

#include <fmt/format.h>

#include <array>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace jb::tui::detail {
namespace {

constexpr std::string_view reset_style = "\x1b[0m";

void append_color(std::string& bytes, Color color, int sgr)
{
    switch (color.kind) {
        case ColorKind::Default:
            break;
        case ColorKind::Indexed:
            fmt::format_to(std::back_inserter(bytes), "\x1b[{};5;{}m", sgr, color.index);
            break;
        case ColorKind::Rgb:
            fmt::format_to(std::back_inserter(bytes), "\x1b[{};2;{};{};{}m", sgr, color.r, color.g, color.b);
            break;
    }
}

void append_style(std::string& bytes, CellStyle const& style)
{
    static constexpr auto attributes = std::to_array<std::pair<TextAttribute, int>>({
        {TextAttribute::Bold,      1},
        {TextAttribute::Dim,       2},
        {TextAttribute::Italic,    3},
        {TextAttribute::Underline, 4},
        {TextAttribute::Blink,     5},
        {TextAttribute::Inverse,   7},
        {TextAttribute::Hidden,    8},
        {TextAttribute::StrikeOut, 9},
    });

    // Reset first so a style transition also drops attributes and colors absent from the new style.
    bytes += reset_style;
    for (auto const& [attribute, sgr] : attributes) {
        if (style.attributes.test(attribute)) {
            fmt::format_to(std::back_inserter(bytes), "\x1b[{}m", sgr);
        }
    }
    append_color(bytes, style.foreground, 38);
    append_color(bytes, style.background, 48);
}

auto encode_frame(ScreenBuffer const& back, ScreenBuffer const* front) -> std::string
{
    std::string bytes;
    if (!front) {
        // Erase with the terminal defaults. Only nonblank or styled cells need painting afterwards.
        bytes += reset_style;
        bytes += "\x1b[2J";
    }

    CellStyle  active_style{};
    auto const size = back.size();
    for (int y = 0; size.width > 0 && y < size.height; ++y) {
        // Each row starts a fresh run, even after a write to the previous row's right margin.
        int next_column = -1;
        for (int x = 0; x < size.width;) {
            Point const pos{.x = x, .y = y};
            auto const& cell  = back.cell_at(pos);
            x                += cell.width; // Walk leaders only. A wide glyph occupies its continuation as well.

            bool const unchanged =
                front ? equal_cells(back, cell, *front, front->cell_at(pos)) : equal_cells(back, cell, back, Cell{});
            if (unchanged) {
                continue;
            }
            if (pos.x != next_column) {
                fmt::format_to(std::back_inserter(bytes), "\x1b[{};{}H", y + 1, pos.x + 1);
            }
            next_column = x;

            if (cell.style != active_style) {
                append_style(bytes, cell.style);
                active_style = cell.style;
            }
            if (cell.text.kind == CellText::Kind::ClusterRef) {
                bytes += back.cluster(cell.text.cluster_id);
            }
            else {
                append_utf8(cell.text.codepoint, bytes);
            }
        }
    }
    if (!bytes.empty()) {
        bytes += reset_style;
    }
    return bytes;
}

} // anonymous namespace

auto AnsiRenderer::present(ScreenBuffer& back) -> bool
{
    bool const can_diff = _front_valid && _front.size() == back.size();
    auto const bytes    = encode_frame(back, can_diff ? &_front : nullptr);
    if (!bytes.empty() && !_output.write(bytes)) {
        // The terminal may already have consumed part of the delta.
        invalidate_front();
        return false;
    }

    // Acknowledge even a byte-identical frame so its buffer-local cluster IDs follow its cells.
    std::swap(_front, back);
    _front_valid = true;
    return true;
}

} // namespace jb::tui::detail
