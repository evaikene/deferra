#include "painter.hpp"

#include "unicode_priv.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/screen_buffer.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>

namespace jb::tui {
namespace {

auto saturate(std::int64_t coordinate) -> int
{
    return static_cast<int>(
        std::clamp<std::int64_t>(coordinate, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

// Keep translated edges wide until the overlap lies inside the screen clip.
auto clipped_rect(Rect const& clip, std::int64_t x, std::int64_t y, int width, int height) -> Rect
{
    auto const left   = std::max<std::int64_t>(clip.x, x);
    auto const top    = std::max<std::int64_t>(clip.y, y);
    auto const right  = std::min<std::int64_t>(clip.right(), x + width);
    auto const bottom = std::min<std::int64_t>(clip.bottom(), y + height);
    if (left >= right || top >= bottom) {
        return {};
    }
    return {.x      = static_cast<int>(left),
            .y      = static_cast<int>(top),
            .width  = static_cast<int>(right - left),
            .height = static_cast<int>(bottom - top)};
}

auto translated_overlap(Rect const& local, Point translation, Rect const& clip) -> Rect
{
    return clipped_rect(clip,
                        std::int64_t{local.x} + translation.x,
                        std::int64_t{local.y} + translation.y,
                        local.width,
                        local.height);
}

auto printable_glyph(char32_t glyph, char32_t fallback) -> char32_t
{
    if (detail::codepoint_width(glyph) != 1) {
        jb::core::log_fatal("Painter: expected a printable single-column glyph");
        return fallback;
    }
    return glyph;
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
    _state.screen_clip = translated_overlap(local_rect, _state.translation, _state.screen_clip);
}

void Painter::draw_cell(Point pos, Cell const& cell)
{
    auto const  x    = std::int64_t{pos.x} + _state.translation.x;
    auto const  y    = std::int64_t{pos.y} + _state.translation.y;
    auto const& clip = _state.screen_clip;
    auto const  size = _buffer.size();

    // Check both columns before the buffer can repair an existing pair.
    auto const last_column = cell.width == 2 ? x + 1 : x;
    if (x < clip.x || last_column >= std::min(clip.right(), size.width) || y < clip.y ||
        y >= std::min(clip.bottom(), size.height)) {
        return;
    }
    _buffer.set_cell({.x = static_cast<int>(x), .y = static_cast<int>(y)}, cell, {});
}

auto Painter::visible_rect(Rect const& local_rect) const -> Rect
{
    // The borrowed buffer may have been resized since the clip was saved.
    auto const size = _buffer.size();
    auto const clip = clipped_rect(_state.screen_clip, 0, 0, size.width, size.height);
    return translated_overlap(local_rect, _state.translation, clip);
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
                  clipped_rect(visible, x, y, width, height),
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
