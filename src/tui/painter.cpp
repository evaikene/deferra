#include "painter.hpp"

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

} // anonymous namespace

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
    // Keep the translated edges wide until intersection. A local exclusive edge may
    // exceed int even when translation brings that edge back inside the buffer.
    auto const x      = std::int64_t{local_rect.x} + _state.translation.x;
    auto const y      = std::int64_t{local_rect.y} + _state.translation.y;
    auto&      clip   = _state.screen_clip;
    auto const left   = std::max<std::int64_t>(clip.x, x);
    auto const top    = std::max<std::int64_t>(clip.y, y);
    auto const right  = std::min<std::int64_t>(clip.right(), x + local_rect.width);
    auto const bottom = std::min<std::int64_t>(clip.bottom(), y + local_rect.height);

    if (left >= right || top >= bottom) {
        clip = {};
        return;
    }
    // The overlap is within the original buffer, so all four values now fit in int.
    clip = {.x      = static_cast<int>(left),
            .y      = static_cast<int>(top),
            .width  = static_cast<int>(right - left),
            .height = static_cast<int>(bottom - top)};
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
