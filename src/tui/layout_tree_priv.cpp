#include "layout_tree_priv.hpp"

#include "layout.hpp"
#include "layout_priv.hpp"
#include "widget.hpp"
#include "widget_priv.hpp"

#include <jb/core/object_priv.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace jb::tui::priv {

auto LayoutPassContext::current() const -> bool
{
    return result == LayoutResult::Complete && (outer == nullptr || outer->current()) &&
           (pending_layout == nullptr || !*pending_layout);
}

void LayoutPassContext::stop(LayoutResult cause)
{
    // A programmer error must never turn into a self-posting retry.
    if (result != LayoutResult::Failed) {
        result = cause;
    }
}

struct LayoutNode {
    Widget*                                         widget;
    std::shared_ptr<jb::core::priv::ObjectLifetime> lifetime;
    std::size_t                                     parent;
    Layout*                                         layout;
    std::shared_ptr<jb::core::priv::ObjectLifetime> layout_lifetime;
    std::uint64_t                                   attachment = 0;

    static void collect(Widget& current, std::size_t parent, std::vector<LayoutNode>& nodes)
    {
        if (!current.visible()) {
            return;
        }

        // Snapshot structure only. Parent arrangement intentionally changes
        // descendant bounds, including those of previously empty containers.
        auto const  index  = nodes.size();
        auto*       layout = current.layout();
        auto const* data   = layout ? layout->d_ptr<LayoutPrivate>() : nullptr;
        nodes.push_back({.widget          = &current,
                         .lifetime        = current.d_ptr<WidgetPrivate>()->lifetime,
                         .parent          = parent,
                         .layout          = layout,
                         .layout_lifetime = data ? data->lifetime : nullptr,
                         .attachment      = data ? data->attachment : 0});
        for (auto* child : current.child_widgets()) {
            collect(*child, index, nodes);
        }
    }

    auto matches(std::vector<LayoutNode> const& nodes) const -> bool
    {
        auto* expected_parent = this == &nodes.front() ? nullptr : nodes[parent].widget;
        if (!lifetime->alive.load() || !widget->visible() || widget->parent_widget() != expected_parent ||
            widget->layout() != layout) {
            return false;
        }
        return layout == nullptr ||
               (layout_lifetime->alive.load() && layout->d_ptr<LayoutPrivate>()->attachment == attachment);
    }

    auto visit(bool const& pending_layout) const -> LayoutResult
    {
        widget->d_ptr<WidgetPrivate>()->geometry_dirty = false;
        if (!layout) {
            return LayoutResult::Complete;
        }
        return layout->apply(
            {.origin = LayoutOrigin::Frame, .target = widget->contents_rect(), .pending_layout = &pending_layout});
    }

    static auto finish(std::vector<LayoutNode> const& nodes) -> LayoutResult
    {
        if (nodes.empty() || !nodes.front().lifetime->alive.load()) {
            return LayoutResult::Invalidated;
        }
        if (!nodes.front().widget->d_ptr<WidgetPrivate>()->geometry_dirty) {
            return LayoutResult::Complete;
        }

        // A caught resize failure marks every ancestor. A later visit can
        // repair the layout while leaving those ancestor markers in place.
        // Check the snapshot without invoking any more layout callbacks.
        for (auto const& node : nodes) {
            if (!node.matches(nodes)) {
                return LayoutResult::Invalidated;
            }
            if (node.layout && node.layout->d_ptr<LayoutPrivate>()->dirty) {
                // An already visited branch still needs work. Only a fresh
                // request may retry it, so preserve the previous frame.
                return LayoutResult::Failed;
            }
        }

        for (auto const& node : nodes) {
            node.widget->d_ptr<WidgetPrivate>()->geometry_dirty = false;
        }
        return LayoutResult::Complete;
    }
};

auto run_layout_pass(Widget& root, bool const& pending_layout) -> LayoutResult
{
    std::vector<LayoutNode> nodes;
    LayoutNode::collect(root, 0, nodes);
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        for (auto cursor = index;; cursor = nodes[cursor].parent) {
            if (!nodes[cursor].matches(nodes)) {
                return LayoutResult::Invalidated;
            }
            if (cursor == 0) {
                break;
            }
        }

        auto const result = nodes[index].visit(pending_layout);
        if (result != LayoutResult::Complete) {
            return result;
        }
        if (pending_layout) {
            return LayoutResult::Invalidated;
        }
    }
    return LayoutNode::finish(nodes);
}

} // namespace jb::tui::priv
