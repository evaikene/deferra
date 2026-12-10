#include "geometry.hpp"

#include "geometry_priv.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace jb::tui {
namespace {

auto exclusive_bound(int origin, int extent) -> int
{
    constexpr auto maximum = std::numeric_limits<int>::max();
    constexpr auto minimum = std::numeric_limits<int>::min();

    // Check the available range before adding so the sum cannot overflow.
    if (extent > 0 && origin > maximum - extent) {
        return maximum;
    }
    if (extent < 0 && origin < minimum - extent) {
        return minimum;
    }

    return origin + extent;
}

} // anonymous namespace

auto Rect::right() const -> int
{
    return exclusive_bound(x, width);
}

auto Rect::bottom() const -> int
{
    return exclusive_bound(y, height);
}

namespace priv {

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

// Both inputs are clipped screen regions, so their union fits in the viewport coordinate range.
auto united_damage(Rect first, Rect second) -> Rect
{
    if (first.empty()) {
        return second;
    }
    if (second.empty()) {
        return first;
    }

    auto const left = std::min(first.x, second.x);
    auto const top  = std::min(first.y, second.y);
    return {.x      = left,
            .y      = top,
            .width  = std::max(first.right(), second.right()) - left,
            .height = std::max(first.bottom(), second.bottom()) - top};
}

} // namespace priv

} // namespace jb::tui
