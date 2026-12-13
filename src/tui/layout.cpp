#include "layout.hpp"

#include "layout_geometry_priv.hpp"
#include "layout_priv.hpp"
#include "layout_tree_priv.hpp"
#include "widget.hpp"
#include "widget_priv.hpp"

#include <jb/core/logging.hpp>
#include <jb/core/object_priv.hpp>
#include <jb/core/scope_exit.hpp>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace jb::tui {
using priv::LayoutOrigin;
using priv::LayoutPrivate;
using priv::LayoutResult;
using priv::WidgetPrivate;

struct priv::LayoutWidgetRegistration {
    Widget*                                       item;
    std::weak_ptr<jb::core::priv::ObjectLifetime> lifetime;
    std::weak_ptr<jb::core::priv::ObjectLifetime> creator;
    bool                                          registered = true;

    auto live() const -> bool
    {
        auto token = lifetime.lock();
        return registered && token && token->alive.load();
    }
};

namespace {

auto normalized(LayoutSizeHints hints) -> LayoutSizeHints
{
    auto const horizontal = priv::axis_requirements(hints.minimum.width, hints.preferred.width, SizePolicy::Preferred);
    auto const vertical = priv::axis_requirements(hints.minimum.height, hints.preferred.height, SizePolicy::Preferred);
    return {
        .preferred = {.width = horizontal.preferred, .height = vertical.preferred},
        .minimum   = {.width = horizontal.minimum,   .height = vertical.minimum  }
    };
}

} // namespace

Layout::Layout(Widget* parent)
    : Layout(*new LayoutPrivate, parent)
{}

Layout::Layout(LayoutPrivate& data, Widget* parent)
    : Object(data.bind_application(nullptr), nullptr)
{
    // Use Core's checked transfer without publishing a partially constructed layout.
    if (parent) {
        Object::set_parent(parent);
    }
}

Layout::~Layout()
{
    auto* data = d_ptr<LayoutPrivate>();
    data->check_application_thread();
    data->tearing_down = true;
    auto* host         = widget();
    detach();
    for (auto const& entry : data->registrations) {
        entry->registered = false;
    }
    if (host && !host->d_ptr<WidgetPrivate>()->tearing_down) {
        host->update_geometry();
    }
}

auto Layout::parent_widget() const -> Widget*
{
    return dynamic_cast<Widget*>(parent());
}

auto Layout::widget() const -> Widget*
{
    auto const* data  = d_ptr<LayoutPrivate>();
    auto        token = data->host_lifetime.lock();
    return token && token->alive.load() ? data->host : nullptr;
}

auto Widget::layout() const -> Layout*
{
    return d_ptr<WidgetPrivate>()->layout;
}

auto Widget::set_layout(Layout* candidate) -> bool
{
    auto* host = d_ptr<WidgetPrivate>();
    if (!candidate || candidate->thread_ctx() != thread_ctx() || host->tearing_down || host->deletion_committed) {
        jb::core::log_fatal("Widget::set_layout: expected a live same-thread layout and host");
        return false;
    }

    auto* data = candidate->d_ptr<LayoutPrivate>();
    if (data->tearing_down || data->deletion_committed) {
        jb::core::log_fatal("Widget::set_layout: layout is being destroyed");
        return false;
    }
    if (host->layout == candidate) {
        return true;
    }
    if (host->layout || data->host || (candidate->parent() && candidate->parent() != this)) {
        jb::core::log_fatal("Widget::set_layout: occupied host or foreign layout");
        return false;
    }

    // Validate every surviving reference before transferring ownership or claiming items.
    auto const items = candidate->registered_widgets();
    for (auto const& entry : items) {
        auto*       child = entry->item;
        auto const* state = child->d_ptr<WidgetPrivate>();
        if (child->thread_ctx() != thread_ctx() || child->parent_widget() != this || state->manager ||
            state->tearing_down || state->deletion_committed) {
            jb::core::log_fatal("Widget::set_layout: items must be unmanaged live direct children");
            return false;
        }
    }
    if (!candidate->Object::set_parent(this)) {
        return false;
    }

    host->layout        = candidate;
    data->host          = this;
    data->host_lifetime = host->lifetime;
    ++data->attachment;
    for (auto const& entry : items) {
        auto* child       = entry->item->d_ptr<WidgetPrivate>();
        child->manager    = candidate;
        child->membership = entry;
    }
    update_geometry();
    return true;
}

auto Widget::take_layout() -> Layout*
{
    auto* active = layout();
    if (!active || !active->Object::set_parent(nullptr)) {
        return nullptr;
    }
    active->detach();
    update_geometry();
    return active;
}

void Layout::detach()
{
    auto* data = d_ptr<LayoutPrivate>();
    if (auto* host = widget(); host && host->layout() == this) {
        host->d_ptr<WidgetPrivate>()->layout = nullptr;
    }

    // Teardown uses the same typed unlinking as take, leaving Core ownership intact.
    data->host = nullptr;
    data->host_lifetime.reset();
    ++data->attachment;
    invalidate_hints();
    for (auto const& entry : data->registrations) {
        if (entry->live()) {
            auto* child = entry->item->d_ptr<WidgetPrivate>();
            if (child->membership.lock() == entry) {
                child->manager = nullptr;
                child->membership.reset();
            }
        }
    }
}

auto Layout::register_widget(Widget* item) -> WidgetRegistration
{
    auto* data = d_ptr<LayoutPrivate>();
    if (!item || item->thread_ctx() != thread_ctx() || data->tearing_down || data->deletion_committed) {
        jb::core::log_fatal("Layout::register_widget: expected a live same-thread item and layout");
        return {};
    }

    auto* child     = item->d_ptr<WidgetPrivate>();
    auto  duplicate = [item](auto const& entry) { return entry->live() && entry->item == item; };
    if (child->tearing_down || child->deletion_committed || std::ranges::any_of(data->registrations, duplicate) ||
        (data->host && (item->parent_widget() != data->host || child->manager))) {
        jb::core::log_fatal("Layout::register_widget: invalid or duplicate item");
        return {};
    }

    auto entry = std::make_shared<priv::LayoutWidgetRegistration>(item, child->lifetime, data->lifetime);
    data->registrations.push_back(entry);
    if (data->host) {
        child->manager    = this;
        child->membership = entry;
    }
    invalidate();
    return entry;
}

auto Layout::owns(WidgetRegistration const& entry) const -> bool
{
    // The creator token distinguishes a stale handle even after address reuse.
    auto const* data = d_ptr<LayoutPrivate>();
    if (!entry || entry->creator.lock() != data->lifetime) {
        if (data->measuring) {
            fail_measurement(LayoutResult::Failed);
        }
        else if (data->context) {
            data->context->stop(LayoutResult::Failed);
        }
        jb::core::log_fatal("Layout: invalid or foreign registration");
        return false;
    }
    return true;
}

void Layout::unregister_widget(WidgetRegistration const& entry)
{
    if (!owns(entry) || !entry->registered) {
        return;
    }
    if (entry->live()) {
        auto* child = entry->item->d_ptr<WidgetPrivate>();
        if (child->membership.lock() == entry) {
            child->manager = nullptr;
            child->membership.reset();
        }
    }
    entry->registered = false;
    std::erase(d_ptr<LayoutPrivate>()->registrations, entry);
    invalidate();
}

void Widget::remove_membership()
{
    auto* data = d_ptr<WidgetPrivate>();
    if (data->manager) {
        data->manager->unregister_widget(data->membership.lock());
    }
}

auto Layout::registered_widgets() const -> std::vector<WidgetRegistration>
{
    auto& entries = d_ptr<LayoutPrivate>()->registrations;
    std::erase_if(entries, [](auto const& entry) { return !entry->live(); });
    return entries;
}

auto Layout::valid_item(Widget& item) const -> bool
{
    auto const* child = item.d_ptr<WidgetPrivate>();
    return item.thread_ctx() == thread_ctx() && !child->tearing_down && !child->deletion_committed;
}

auto Layout::registered_widget(WidgetRegistration const& entry) const -> Widget*
{
    if (!owns(entry) || !entry->live() || !valid_item(*entry->item)) {
        return nullptr;
    }
    if (auto* host = widget()) {
        auto const* child = entry->item->d_ptr<WidgetPrivate>();
        if (entry->item->parent_widget() != host || child->manager != this || child->membership.lock() != entry) {
            return nullptr;
        }
    }
    return entry->item;
}

void Layout::invalidate_bounds()
{
    auto* data  = d_ptr<LayoutPrivate>();
    data->dirty = true;
    if (data->context) {
        data->context->stop(LayoutResult::Invalidated);
    }
}

void Layout::invalidate_hints()
{
    auto* data = d_ptr<LayoutPrivate>();
    data->hints.reset();
    ++data->requirements;
    invalidate_bounds();
}

void Layout::invalidate()
{
    if (auto* host = widget()) {
        host->update_geometry();
    }
    else {
        invalidate_hints();
    }
}

void Layout::fail_measurement(LayoutResult cause) const
{
    auto* data = d_ptr<LayoutPrivate>();
    ++data->failures;
    data->last_failure = cause;
    data->dirty        = true;
    if (data->context) {
        data->context->stop(cause);
    }
    if (auto* host = widget()) {
        host->retain_layout();
    }
}

auto Layout::measure_widget(WidgetRegistration const& entry) const -> WidgetMeasurement
{
    if (!owns(entry)) {
        return {};
    }
    if (!entry->live()) {
        return {.status = WidgetMeasureStatus::Excluded};
    }
    auto* item = registered_widget(entry);
    if (!item) {
        jb::core::log_fatal("Layout::measure_widget: invalid membership");
        fail_measurement(LayoutResult::Failed);
        return {};
    }
    if (!item->visible()) {
        return {.status = WidgetMeasureStatus::Excluded};
    }

    // Nested layouts can fail even when a Widget override catches the exception
    // or returns a plausible size. Observe that generation across both queries.
    auto const* data           = d_ptr<LayoutPrivate>();
    auto const  revision       = data->requirements;
    auto const* child          = item->d_ptr<WidgetPrivate>();
    auto const  child_revision = child->requirements;

    auto*       nested   = item->layout();
    auto const* state    = nested ? nested->d_ptr<LayoutPrivate>() : nullptr;
    auto const  failures = state ? state->failures : 0;

    auto                cause = LayoutResult::Failed;
    jb::core::ScopeExit abort{[&] { fail_measurement(cause); }};

    auto unchanged = [&] {
        if (data->requirements != revision || registered_widget(entry) != item ||
            child->requirements != child_revision || item->layout() != nested || !item->visible()) {
            cause = LayoutResult::Invalidated;
            return false;
        }
        if (state && state->failures != failures) {
            cause = state->last_failure;
            return false;
        }
        return true;
    };

    auto const preferred = item->size_hint();
    if (!unchanged()) {
        return {};
    }
    auto const minimum = item->minimum_size_hint();
    if (!unchanged()) {
        return {};
    }

    auto const hints = normalized({.preferred = preferred, .minimum = minimum});
    abort.release();
    return {
        .status  = WidgetMeasureStatus::Measured,
        .metrics = {.preferred         = hints.preferred,
                    .minimum           = hints.minimum,
                    .horizontal_policy = item->horizontal_size_policy(),
                    .vertical_policy   = item->vertical_size_policy()}
    };
}

auto Layout::ensure_hints() const -> LayoutSizeHints
{
    auto* data = d_ptr<LayoutPrivate>();
    if (data->hints) {
        return *data->hints;
    }
    if (data->measuring) {
        fail_measurement(LayoutResult::Failed);
        jb::core::log_fatal("Layout: recursive measurement");
        return {};
    }

    auto const revision = data->requirements;
    auto const failures = data->failures;
    bool       complete = false;
    data->measuring     = true;
    jb::core::ScopeExit finish{[&] {
        data->measuring = false;
        if (!complete && failures == data->failures) {
            fail_measurement(revision == data->requirements ? LayoutResult::Failed : LayoutResult::Invalidated);
        }
    }};

    // Inactive references have no back-links to propagate changes. Check the
    // entire staged set, including items measured before a later callback.
    struct StagedItem {
        WidgetRegistration entry;
        std::uint64_t      revision;
    };

    std::vector<StagedItem> staged;
    if (!data->host) {
        for (auto const& entry : registered_widgets()) {
            staged.push_back({.entry = entry, .revision = entry->item->d_ptr<WidgetPrivate>()->requirements});
        }
    }

    auto const hints = compute_size_hints();
    if (failures != data->failures || revision != data->requirements) {
        return {};
    }
    for (auto const& item : staged) {
        if (!item.entry->live() || item.entry->item->d_ptr<WidgetPrivate>()->requirements != item.revision) {
            fail_measurement(LayoutResult::Invalidated);
            return {};
        }
    }
    auto const result = normalized(hints);
    if (data->host) {
        data->hints = result;
    }
    complete = true;
    return result;
}

auto Layout::size_hint() const -> Size
{
    return ensure_hints().preferred;
}

auto Layout::minimum_size_hint() const -> Size
{
    return ensure_hints().minimum;
}

void Layout::set_geometry(Rect rect)
{
    apply({.origin = LayoutOrigin::Explicit, .target = rect});
}

auto Layout::apply(priv::LayoutPassContext context) -> LayoutResult
{
    auto* data = d_ptr<LayoutPrivate>();
    auto* host = widget();
    if (data->measuring) {
        fail_measurement(LayoutResult::Failed);
        if (context.outer) {
            context.outer->stop(LayoutResult::Failed);
        }
        jb::core::log_fatal("Layout::set_geometry: arrangement during measurement");
        return LayoutResult::Failed;
    }
    if (data->context) {
        if (context.origin == LayoutOrigin::Resize && host) {
            // A callback resized the host of the plan that is assigning it.
            invalidate_bounds();
            if (context.outer) {
                context.outer->stop(LayoutResult::Invalidated);
            }
            host->request_layout();
            return LayoutResult::Invalidated;
        }
        data->context->stop(LayoutResult::Failed);
        jb::core::log_fatal("Layout::set_geometry: recursive arrangement");
        return LayoutResult::Failed;
    }
    if (!host) {
        jb::core::log_fatal("Layout::set_geometry: layout is inactive");
        return LayoutResult::Failed;
    }

    priv::FrameExclusion exclusion{context.origin == LayoutOrigin::Explicit};
    if (exclusion.nested()) {
        host->request_layout();
    }
    auto const contents = host->contents_rect();
    context.target      = priv::clip_layout_rect(context.target, contents);
    if (!data->dirty && data->last_target == context.target) {
        return LayoutResult::Complete;
    }

    // Every change to requirements, attachment or bounds invalidates the
    // borrowed context immediately, even when a callback restores the old value.
    auto const attachment = data->attachment;
    data->context         = &context;
    data->dirty           = false;

    bool                complete = false;
    jb::core::ScopeExit finish{[&] {
        data->context = nullptr;
        if (!complete) {
            data->dirty = true;
            if (auto* current = widget()) {
                current->retain_layout();
            }
            if (context.outer) {
                context.outer->stop(context.result == LayoutResult::Complete ? LayoutResult::Failed : context.result);
            }
        }
    }};

    arrange(context.target);
    if (!context.current() || attachment != data->attachment || widget() != host || host->contents_rect() != contents) {
        context.stop(LayoutResult::Invalidated);
        return context.result;
    }
    data->last_target = context.target;
    complete          = true;
    return LayoutResult::Complete;
}

auto Layout::apply_widget_geometry(WidgetRegistration const& entry, Rect rect) -> bool
{
    auto* data    = d_ptr<LayoutPrivate>();
    auto* context = data->context;
    if ((context && !context->current()) || !owns(entry)) {
        return false;
    }
    if (data->measuring) {
        fail_measurement(LayoutResult::Failed);
        jb::core::log_fatal("Layout::apply_widget_geometry: assignment during measurement");
        return false;
    }

    auto* item = registered_widget(entry);
    if (!context || !item || !item->visible()) {
        if (context) {
            context->stop(LayoutResult::Failed);
        }
        jb::core::log_fatal("Layout::apply_widget_geometry: expected a visible member during arrangement");
        return false;
    }

    auto const          target = priv::clip_layout_rect(rect, context->target);
    jb::core::ScopeExit failed{[&] { context->stop(LayoutResult::Failed); }};
    item->set_geometry_impl(target, context);
    failed.release();
    if (!context->current() || registered_widget(entry) != item || !item->visible()) {
        context->stop(LayoutResult::Invalidated);
        return false;
    }
    return true;
}

} // namespace jb::tui
