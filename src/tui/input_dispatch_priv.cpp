#include "input_dispatch_priv.hpp"

#include "geometry_priv.hpp"
#include "widget_priv.hpp"

#include <jb/tui/geometry.hpp>
#include <jb/tui/widget.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <ranges>

namespace jb::tui::priv {
namespace {

auto local_coordinate(int screen, int origin) -> int
{
    return static_cast<int>(std::clamp<std::int64_t>(std::int64_t{screen} - origin,
                                                     std::numeric_limits<int>::min(),
                                                     std::numeric_limits<int>::max()));
}

} // namespace

auto MouseRoute::hit_widget(Widget& widget, Rect clip, Point screen_pos, std::int64_t parent_x, std::int64_t parent_y)
    -> Widget*
{
    auto const* data = widget.d_ptr<WidgetPrivate const>();
    if (!data->lifetime->alive.load() || data->tearing_down || data->deletion_committed ||
        data->parent_visibility_during_teardown || !widget.visible()) {
        return nullptr;
    }

    // Clip to each outer rectangle, as painting does. Carry the wide origin
    // along the branch so opposite offsets cancel before any narrowing.
    auto const geometry = widget.geometry();
    auto const x        = parent_x + geometry.x;
    auto const y        = parent_y + geometry.y;
    clip                = clipped_rect(clip, x, y, geometry.width, geometry.height);
    if (clip.empty() || screen_pos.x < clip.x || screen_pos.x >= clip.right() || screen_pos.y < clip.y ||
        screen_pos.y >= clip.bottom()) {
        return nullptr;
    }

    for (auto* child : widget.children() | std::views::reverse) {
        if (auto* candidate = widget.live_widget_child(child)) {
            if (auto* hit = hit_widget(*candidate, clip, screen_pos, x, y)) {
                return hit;
            }
        }
    }
    return &widget;
}

auto MouseRoute::topmost_hit(Widget* root, Rect viewport, Point screen_pos) -> Widget*
{
    return root && !root->parent() ? hit_widget(*root, viewport, screen_pos, 0, 0) : nullptr;
}

MouseRoute::MouseRoute(Widget* root, Rect viewport, Point screen_pos)
{
    auto* hit = topmost_hit(root, viewport, screen_pos);
    // Disabled widgets still cover the point. Check eligibility after
    // hit-testing so disabled surfaces cannot send clicks through to siblings.
    if (!hit || !hit->is_enabled_to_root()) {
        return;
    }

    for (auto* widget = hit; widget; widget = widget->parent_widget()) {
        auto const bounds = widget->screen_rect();
        _recipients.push_back({
            .widget    = {.pointer = widget, .lifetime = widget->d_ptr<WidgetPrivate const>()->lifetime},
            .geometry  = widget->geometry(),
            .local_pos = {.x = local_coordinate(screen_pos.x, bounds.x), .y = local_coordinate(screen_pos.y, bounds.y)},
        });
    }
}

auto MouseRoute::is_current(Widget* root, Rect viewport, Point screen_pos) const -> bool
{
    if (_recipients.empty() || !root || _recipients.back().widget.get() != root || root->parent()) {
        return false;
    }

    // Starting at the root ensures each expected parent is still alive
    // before comparing its address with the child's current parent link.
    Widget* parent = nullptr;
    for (auto const& entry : _recipients | std::views::reverse) {
        auto* widget = entry.widget.get();
        if (!widget || widget->parent_widget() != parent || widget->geometry() != entry.geometry) {
            return false;
        }
        parent = widget;
    }

    // Re-hit-test to detect changes in clipping, visibility, or a new
    // widget covering the point. The original hit is never substituted.
    return parent->is_enabled_to_root() && topmost_hit(root, viewport, screen_pos) == parent;
}

} // namespace jb::tui::priv
