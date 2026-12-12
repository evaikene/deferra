#include "painter.hpp"

#include "geometry_priv.hpp"
#include "text_priv.hpp"
#include "text_scanner_priv.hpp"
#include "unicode_priv.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/screen_buffer.hpp>
#include <jb/tui/text.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace jb::tui {
namespace {

auto saturate(std::int64_t coordinate) -> int
{
    return static_cast<int>(
        std::clamp<std::int64_t>(coordinate, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

auto printable_glyph(char32_t glyph, char32_t fallback) -> char32_t
{
    if (detail::codepoint_width(glyph) != 1) {
        jb::core::log_fatal("Painter: expected a printable single-column glyph");
        return fallback;
    }
    return glyph;
}

// A saved clip can outlive a buffer resize. Intersect once per row before
// narrowing screen coordinates or allocating any cluster IDs.
auto visible_row(ScreenBuffer const& buffer, Rect const& clip, std::int64_t y) -> Rect
{
    auto const size = buffer.size();
    if (y >= size.height) {
        return {};
    }
    return priv::clipped_rect(clip, 0, y, size.width, 1);
}

void write_visible_cell(ScreenBuffer& buffer, std::int64_t x, int y, Cell const& cell)
{
    buffer.set_cell({.x = static_cast<int>(x), .y = y}, cell, {});
}

struct PendingCluster {
    std::int64_t x;
    std::uint8_t width;
    std::string  text;
};

void write_inline_unit(ScreenBuffer&                 buffer,
                       std::int64_t                  x,
                       int                           y,
                       detail::DisplayCluster const& unit,
                       CellStyle const&              style)
{
    if (unit.kind == detail::DisplayClusterKind::Tab) {
        for (int i = 0; i < unit.width; ++i) {
            write_visible_cell(buffer, x + i, y, Cell{.style = style});
        }
        return;
    }

    Cell const cell{.text  = {.codepoint = unit.codepoint},
                    .style = style,
                    .width = static_cast<std::uint8_t>(unit.width)};
    write_visible_cell(buffer, x, y, cell);
}

void tile_rect(ScreenBuffer& buffer, Rect const& visible, Cell const& tile)
{
    auto const right  = visible.right();
    auto const bottom = visible.bottom();
    for (int y = visible.y; y < bottom; ++y) {
        for (int x = visible.x; x < right; ++x) {
            buffer.set_cell({.x = x, .y = y}, tile, {});
        }
    }
}

} // anonymous namespace

auto box_chars(BoxStyle style) -> BoxChars
{
    switch (style) {
        case BoxStyle::Double:
            return {.top_left     = U'╔',
                    .top_right    = U'╗',
                    .bottom_left  = U'╚',
                    .bottom_right = U'╝',
                    .horizontal   = U'═',
                    .vertical     = U'║'};
        case BoxStyle::Rounded:
            return {.top_left = U'╭', .top_right = U'╮', .bottom_left = U'╰', .bottom_right = U'╯'};
        case BoxStyle::Ascii:
            return {.top_left     = U'+',
                    .top_right    = U'+',
                    .bottom_left  = U'+',
                    .bottom_right = U'+',
                    .horizontal   = U'-',
                    .vertical     = U'|'};
        case BoxStyle::Single:
            return {};
    }
    return {};
}

Painter::Painter(ScreenBuffer& buffer)
    : _buffer{buffer}
    , _state{.screen_clip = buffer.rect()}
{}

void Painter::save()
{
    _saved.push_back(_state);
}

void Painter::restore()
{
    if (_saved.empty()) {
        jb::core::log_fatal("Painter::restore: no saved state");
        return;
    }

    _state = _saved.back();
    _saved.pop_back();
}

void Painter::translate(Point delta)
{
    _state.translation = {.x = saturate(std::int64_t{_state.translation.x} + delta.x),
                          .y = saturate(std::int64_t{_state.translation.y} + delta.y)};
}

auto Painter::clip_rect() const -> Rect
{
    auto clip = _state.screen_clip;
    if (!clip.empty()) {
        clip.x = saturate(std::int64_t{clip.x} - _state.translation.x);
        clip.y = saturate(std::int64_t{clip.y} - _state.translation.y);
    }
    return clip;
}

void Painter::intersect_clip_rect(Rect const& local_rect)
{
    _state.screen_clip = priv::translated_overlap(local_rect, _state.translation, _state.screen_clip);
}

void Painter::draw_cell(Point pos, Cell const& cell)
{
    auto const x   = std::int64_t{pos.x} + _state.translation.x;
    auto const row = visible_row(_buffer, _state.screen_clip, std::int64_t{pos.y} + _state.translation.y);

    // Check both columns before the buffer can repair an existing pair.
    auto const width = cell.width == 2 ? 2 : 1;
    if (x >= row.x && x + width <= row.right()) {
        write_visible_cell(_buffer, x, row.y, cell);
    }
}

void Painter::draw_text(Point pos, std::string_view text)
{
    draw_text_line(pos.x, pos.y, text, std::max(0, pos.x));
}

void Painter::draw_text(Rect rect, std::string_view text, Alignment alignment, TextElideMode elide)
{
    if (rect.empty() || visible_rect(rect).empty()) {
        return;
    }

    // Expand tabs at the original local origin so alignment cannot change their width.
    auto const placement = detail::normalize_alignment(alignment);
    auto const line      = TextMetrics::elided_text(text, std::max(0, rect.x), rect.width, elide);
    auto const spare     = rect.width - TextMetrics::width(line);

    // An aligned local position can exceed INT_MAX and still translate onto the screen.
    std::int64_t x = rect.x;
    if (placement.test(AlignRight)) {
        x += spare;
    }
    else if (placement.test(AlignHCenter)) {
        x += spare / 2;
    }

    std::int64_t y = rect.y;
    if (placement.test(AlignBottom)) {
        y += rect.height - 1;
    }
    else if (placement.test(AlignVCenter)) {
        y += (rect.height - 1) / 2;
    }

    draw_text_line(x, y, line, 0);
}

void Painter::draw_text_line(std::int64_t local_x, std::int64_t local_y, std::string_view text, int tab_origin)
{
    auto const row   = visible_row(_buffer, _state.screen_clip, local_y + _state.translation.y);
    auto const right = row.right();
    auto       x     = local_x + _state.translation.x;
    if (row.empty() || x >= right) {
        return;
    }

    detail::TextScanner scanner{
        text,
        {.mode = detail::TextScanMode::SingleLine, .start_column = tab_origin}
    };
    std::vector<PendingCluster> pending;

    // Scanner columns saturate, and even a local pen past INT_MAX can be on screen.
    // Advance by whole units, including those straddling the left edge.
    while (auto unit = scanner.next()) {
        if (x + unit->width > right) {
            break;
        }
        if (x >= row.x) {
            if (unit->kind == detail::DisplayClusterKind::Text && !unit->single_codepoint) {
                // The input can borrow a buffer cluster. Growing the pool mid-scan
                // would invalidate unread bytes, so own just the visible clusters.
                pending.push_back(
                    {.x = x, .width = static_cast<std::uint8_t>(unit->width), .text = std::string{unit->text}});
            }
            else {
                write_inline_unit(_buffer, x, row.y, *unit, _state.style);
            }
        }
        x += unit->width;
        if (x == right) {
            break;
        }
    }

    // Display units occupy disjoint spans, so delayed writes cannot overlap earlier ones.
    for (auto const& cluster : pending) {
        auto const id = _buffer.store_cluster(cluster.text);
        if (id == 0) {
            break;
        }
        Cell const cell{
            .text  = {.kind = CellText::Kind::ClusterRef, .cluster_id = id},
            .style = _state.style,
            .width = cluster.width
        };
        write_visible_cell(_buffer, cluster.x, row.y, cell);
    }
}

auto Painter::visible_rect(Rect const& local_rect) const -> Rect
{
    // The borrowed buffer may have been resized since the clip was saved.
    auto const size = _buffer.size();
    auto const clip = priv::clipped_rect(_state.screen_clip, 0, 0, size.width, size.height);
    return priv::translated_overlap(local_rect, _state.translation, clip);
}

void Painter::fill_rect(Rect const& rect, char32_t ch)
{
    fill_glyph(rect, ch, U' ');
}

void Painter::fill_rect(Rect const& rect, Cell const& cell)
{
    auto const visible = visible_rect(rect);
    if (visible.empty()) {
        return;
    }
    if (cell.width != 1 || !_buffer.is_writable(cell)) {
        jb::core::log_fatal("Painter::fill_rect: expected a printable single-column cell from the target buffer");
        return;
    }

    // The caller can borrow a tile from the grid being painted.
    auto const tile = cell;
    tile_rect(_buffer, visible, tile);
}

void Painter::fill_glyph(Rect const& rect, char32_t ch, char32_t fallback)
{
    auto const visible = visible_rect(rect);
    if (!visible.empty()) {
        tile_rect(_buffer, visible, Cell{.text = {.codepoint = printable_glyph(ch, fallback)}, .style = _state.style});
    }
}

void Painter::draw_hline(Point pos, int width, char32_t ch)
{
    fill_glyph({.x = pos.x, .y = pos.y, .width = width, .height = 1}, ch, U'-');
}

void Painter::draw_vline(Point pos, int height, char32_t ch)
{
    fill_glyph({.x = pos.x, .y = pos.y, .width = 1, .height = height}, ch, U'|');
}

void Painter::draw_box(Rect const& rect, BoxStyle style)
{
    draw_box(rect, box_chars(style));
}

void Painter::draw_box(Rect const& rect, BoxChars const& chars)
{
    auto const visible = visible_rect(rect);
    if (visible.empty()) {
        return;
    }

    // Locate the original perimeter before clipping. A clip wholly inside it sees no border.
    auto const left   = std::int64_t{rect.x} + _state.translation.x;
    auto const top    = std::int64_t{rect.y} + _state.translation.y;
    auto const right  = left + rect.width - 1;
    auto const bottom = top + rect.height - 1;
    if (left < visible.x && top < visible.y && right >= visible.right() && bottom >= visible.bottom()) {
        return;
    }

    BoxChars const glyphs{.top_left     = printable_glyph(chars.top_left, U'+'),
                          .top_right    = printable_glyph(chars.top_right, U'+'),
                          .bottom_left  = printable_glyph(chars.bottom_left, U'+'),
                          .bottom_right = printable_glyph(chars.bottom_right, U'+'),
                          .horizontal   = printable_glyph(chars.horizontal, U'-'),
                          .vertical     = printable_glyph(chars.vertical, U'|')};
    auto const     draw_part = [&](std::int64_t x, std::int64_t y, int width, int height, char32_t glyph) {
        tile_rect(_buffer,
                  priv::clipped_rect(visible, x, y, width, height),
                  Cell{.text = {.codepoint = glyph}, .style = _state.style});
    };

    if (rect.height == 1) {
        draw_part(left, top, rect.width, 1, rect.width == 1 ? U'+' : glyphs.horizontal);
        return;
    }
    if (rect.width == 1) {
        draw_part(left, top, 1, rect.height, glyphs.vertical);
        return;
    }

    draw_part(left, top, 1, 1, glyphs.top_left);
    draw_part(right, top, 1, 1, glyphs.top_right);
    draw_part(left, bottom, 1, 1, glyphs.bottom_left);
    draw_part(right, bottom, 1, 1, glyphs.bottom_right);

    draw_part(left + 1, top, rect.width - 2, 1, glyphs.horizontal);
    draw_part(left + 1, bottom, rect.width - 2, 1, glyphs.horizontal);
    draw_part(left, top + 1, 1, rect.height - 2, glyphs.vertical);
    draw_part(right, top + 1, 1, rect.height - 2, glyphs.vertical);
}

PainterStateGuard::PainterStateGuard(Painter& painter)
    : _painter{&painter}
{
    _painter->save();
}

PainterStateGuard::~PainterStateGuard()
{
    if (_painter) {
        _painter->restore();
    }
}

PainterStateGuard::PainterStateGuard(PainterStateGuard&& other) noexcept
    : _painter{std::exchange(other._painter, nullptr)}
{}

auto PainterStateGuard::operator=(PainterStateGuard&& other) noexcept -> PainterStateGuard&
{
    if (this != &other) {
        if (_painter) {
            _painter->restore();
        }
        _painter = std::exchange(other._painter, nullptr);
    }
    return *this;
}

} // namespace jb::tui
