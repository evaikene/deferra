#pragma once

#include <jb/tui/geometry.hpp>

namespace jb::tui {

class Painter;
class Widget;

namespace priv {

/// Paints a parentless widget's tree synchronously into the caller's painter within a screen-space viewport.
/// A pass snapshots visible regions and sibling order. Branches changed during delivery can
/// participate with their new geometry or parentage on the next pass.
void paint_tree(Widget& root, Painter& painter, Rect viewport);

} // namespace priv
} // namespace jb::tui
