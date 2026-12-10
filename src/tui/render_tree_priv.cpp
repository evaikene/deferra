#include "render_tree_priv.hpp"

#include <jb/core/application.hpp>
#include <jb/core/object_priv.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/painter.hpp>
#include <jb/tui/widget.hpp>

#include <cstddef>
#include <memory>
#include <vector>

namespace jb::tui::priv {

struct PaintRecipient {
    PaintRecipient(Widget& widget, std::size_t parent_index, Point origin, Rect clip)
        : widget(&widget)
        , lifetime(widget.d_ptr<jb::core::priv::ObjectPrivate>()->lifetime)
        , parent_index(parent_index)
        , geometry(widget.geometry())
        , origin(origin)
        , clip(clip)
    {}

    Widget*                                         widget;
    std::shared_ptr<jb::core::priv::ObjectLifetime> lifetime;
    std::size_t                                     parent_index;
    Rect                                            geometry;
    Point                                           origin;
    Rect                                            clip;
};

namespace {

void collect_visible(Widget&                      widget,
                     Painter&                     painter,
                     std::size_t                  parent_index,
                     std::vector<PaintRecipient>& recipients)
{
    if (!widget.visible()) {
        return;
    }

    PainterStateGuard guard{painter};
    auto const        screen = widget.screen_rect();
    Point const       origin{.x = screen.x, .y = screen.y};
    painter.set_translation(origin);
    painter.intersect_clip_rect(widget.rect());
    auto const clip = painter.clip_rect();
    if (clip.empty()) {
        return;
    }

    // Collect in paint order before any callback can invalidate the children vector.
    auto const index = recipients.size();
    recipients.emplace_back(widget, parent_index, origin, clip);
    for (auto* object : widget.children()) {
        auto* child = dynamic_cast<Widget*>(object);
        if (child && child->parent_widget() == &widget) {
            collect_visible(*child, painter, index, recipients);
        }
    }
}

auto matches_snapshot(std::vector<PaintRecipient> const& recipients, std::size_t index) -> bool
{
    // A previous callback may have destroyed a pending sibling or changed any
    // ancestor that contributed to its clip. Check lifetime before touching the widget.
    for (;;) {
        auto const& entry = recipients[index];
        if (!entry.lifetime->alive.load() || !entry.widget->visible() || entry.widget->geometry() != entry.geometry) {
            return false;
        }
        if (index == 0) {
            return entry.widget->parent_widget() == nullptr;
        }

        index = entry.parent_index;
        if (entry.widget->parent_widget() != recipients[index].widget) {
            return false;
        }
    }
}

} // namespace

void paint_tree(Widget& root, Painter& painter, Rect viewport)
{
    if (root.parent_widget() || !root.is_visible_to_root()) {
        return;
    }

    PainterStateGuard guard{painter};
    painter.set_translation({});
    painter.intersect_clip_rect(viewport);

    std::vector<PaintRecipient> recipients;
    collect_visible(root, painter, 0, recipients);

    for (std::size_t index = 0; index < recipients.size(); ++index) {
        if (!matches_snapshot(recipients, index)) {
            continue;
        }

        // Each callback starts from the frame clip and a fresh widget-local state.
        auto const&       entry = recipients[index];
        PainterStateGuard callback_state{painter};
        painter.set_translation(entry.origin);
        painter.intersect_clip_rect(entry.clip);
        painter.set_style({});

        PaintEvent event{painter, entry.clip};
        jb::core::Application::send_event(entry.widget, event);
    }
}

} // namespace jb::tui::priv
