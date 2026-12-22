#pragma once

#include "application_priv.hpp"

#include <jb/tui/geometry.hpp>

#include <cstdint>
#include <vector>

namespace jb::tui::priv {

class MouseRoute {
public:
    struct Recipient {
        WidgetRef widget;
        Rect      geometry;
        Point     local_pos;
    };

    // Snapshot the hit first, then its parents up to the registered root.
    MouseRoute(Widget* root, Rect viewport, Point screen_pos);

    auto recipients() const -> std::vector<Recipient> const& { return _recipients; }

    auto is_current(Widget* root, Rect viewport, Point screen_pos) const -> bool;

private:
    static auto hit_widget(Widget& widget, Rect clip, Point screen_pos, std::int64_t parent_x, std::int64_t parent_y)
        -> Widget*;
    static auto topmost_hit(Widget* root, Rect viewport, Point screen_pos) -> Widget*;

    std::vector<Recipient> _recipients;
};

} // namespace jb::tui::priv
