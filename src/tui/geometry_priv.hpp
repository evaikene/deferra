#pragma once

#include <jb/tui/geometry.hpp>

#include <cstdint>

namespace jb::tui::priv {

// The clip is in nonnegative buffer or widget-local coordinates.
auto clipped_rect(Rect const& clip, std::int64_t x, std::int64_t y, int width, int height) -> Rect;
auto translated_overlap(Rect const& local, Point translation, Rect const& clip) -> Rect;
auto united_damage(Rect first, Rect second) -> Rect;

} // namespace jb::tui::priv
