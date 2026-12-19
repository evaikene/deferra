#include "widget.hpp"

#include "application.hpp"
#include "focus_priv.hpp"
#include "geometry_priv.hpp"
#include "layout.hpp"
#include "layout_geometry_priv.hpp"
#include "layout_tree_priv.hpp"
#include "widget_priv.hpp"

#include <jb/core/application.hpp>
#include <jb/core/event.hpp>
#include <jb/core/logging.hpp>
#include <jb/core/object.hpp>
#include <jb/core/object_priv.hpp>
#include <jb/core/scope_exit.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/input.hpp>
#include <jb/tui/size_policy.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>

namespace jb::tui {
namespace {

auto clamp_screen_coordinate(std::int64_t position) -> int
{
    constexpr std::int64_t minimum = std::numeric_limits<int>::min();
    constexpr std::int64_t maximum = std::numeric_limits<int>::max();
    return static_cast<int>(std::clamp(position, minimum, maximum));
}

} // namespace

namespace priv {

struct StateRecipient {
    Widget*                                       widget;
    std::weak_ptr<jb::core::priv::ObjectLifetime> lifetime;
    StateRecipient const*                         snapshot_begin = nullptr;

    auto live_widget() const -> Widget*
    {
        if (!widget) {
            return nullptr;
        }
        auto const token = lifetime.lock();
        return token && token->alive.load() ? widget : nullptr;
    }
};

} // namespace priv

// Both properties propagate through locally true branches. Each transition
// owns a separate snapshot so nested callbacks can supersede individual entries.
class Widget::StateNotifications {
public:
    enum class Property : std::uint8_t {
        Visibility,
        Enabled
    };

    StateNotifications(Widget& widget, Property property, bool previous)
        : _property(property)
        , _value(effective_value(widget))
    {
        if (_value == previous || !widget.d_ptr<priv::WidgetPrivate>()->lifetime->alive.load()) {
            return;
        }

        collect(widget);

        // Publish pointers only after the vector has reached its final size.
        for (auto& recipient : _recipients) {
            recipient.snapshot_begin = _recipients.data();
            auto& pending            = pending_slot(*recipient.widget);
            if (pending) {
                pending->widget = nullptr;
            }
            pending = &recipient;
        }
    }

    ~StateNotifications()
    {
        // An exception may leave live recipients awaiting delivery.
        for (auto const& recipient : _recipients) {
            if (auto* widget = recipient.live_widget()) {
                pending_slot(*widget) = nullptr;
            }
        }
    }

    StateNotifications(StateNotifications const&)                    = delete;
    auto operator=(StateNotifications const&) -> StateNotifications& = delete;

    [[nodiscard]] auto changed() const -> bool { return !_recipients.empty(); }

    void send()
    {
        for (auto& recipient : _recipients) {
            while (auto* widget = recipient.live_widget()) {
                // A callback can reparent pending recipients. Recheck ancestry
                // before each delivery and keep the original order otherwise.
                auto* next = _value ? pending_ancestor(*widget) : first_pending_descendant(*widget);
                dispatch(next ? *next : recipient);
            }
        }
    }

private:
    auto effective_value(Widget const& widget) const -> bool
    {
        return _property == Property::Visibility ? widget.is_visible_to_root() : widget.is_enabled_to_root();
    }

    auto pending_slot(Widget& widget) const -> priv::StateRecipient*&
    {
        auto* data = widget.d_ptr<priv::WidgetPrivate>();
        return _property == Property::Visibility ? data->pending_visibility_recipient : data->pending_enabled_recipient;
    }

    auto pending_recipient(Widget& widget) const -> priv::StateRecipient*
    {
        // A retired ancestor may still own live children during their callbacks.
        if (!widget.d_ptr<priv::WidgetPrivate>()->lifetime->alive.load()) {
            return nullptr;
        }
        auto* recipient = pending_slot(widget);
        if (recipient && recipient->snapshot_begin == _recipients.data()) {
            return recipient;
        }
        return nullptr;
    }

    auto pending_ancestor(Widget const& widget) const -> priv::StateRecipient*
    {
        priv::StateRecipient* first = nullptr;
        for (auto* parent = widget.parent_widget(); parent; parent = parent->parent_widget()) {
            if (auto* recipient = pending_recipient(*parent)) {
                first = recipient;
            }
        }
        return first;
    }

    auto first_pending_descendant(Widget& widget) const -> priv::StateRecipient*
    {
        for (auto* child : widget.children()) {
            if (auto* widget_child = widget.live_widget_child(child)) {
                if (auto* recipient = first_pending_descendant(*widget_child)) {
                    return recipient;
                }
            }
        }
        return pending_recipient(widget);
    }

    void dispatch(priv::StateRecipient& recipient) const
    {
        // Consume before calling user code. A nested transition can install
        // a new pending entry for the same property immediately.
        auto* widget          = std::exchange(recipient.widget, nullptr);
        pending_slot(*widget) = nullptr;
        if (effective_value(*widget) != _value) {
            return;
        }

        if (_property == Property::Enabled) {
            EnabledChangeEvent event{_value};
            jb::core::Application::send_event(widget, event);
        }
        else if (_value) {
            ShowEvent event;
            jb::core::Application::send_event(widget, event);
        }
        else {
            HideEvent event;
            jb::core::Application::send_event(widget, event);
        }
    }

    void collect(Widget& widget)
    {
        auto const& lifetime = widget.d_ptr<priv::WidgetPrivate>()->lifetime;
        if (_value) {
            _recipients.push_back({.widget = &widget, .lifetime = lifetime});
        }

        // A locally false flag masks this transition for the entire branch.
        // Visibility never filters enabled changes, even for hidden subtrees.
        for (auto* child : widget.children()) {
            auto* candidate = widget.live_widget_child(child);
            if (candidate && (_property == Property::Visibility ? candidate->visible() : candidate->is_enabled())) {
                collect(*candidate);
            }
        }

        if (!_value) {
            _recipients.push_back({.widget = &widget, .lifetime = lifetime});
        }
    }

    Property const                    _property;
    bool const                        _value;
    std::vector<priv::StateRecipient> _recipients;
};

Widget::Widget(Widget* parent)
    : Widget(*new priv::WidgetPrivate, parent)
{}

Widget::Widget(priv::WidgetPrivate& data, Widget* parent)
    : Object(data.bind_application(parent), parent)
{}

Widget::~Widget()
{
    auto* data = d_ptr<priv::WidgetPrivate>();
    data->check_application_thread();
    auto const previous = displayed_region(rect());

    // The full typed ancestry is still available here. Reject refocus before
    // notifying observers, including for children Core has yet to claim.
    data->tearing_down           = true;
    auto*      app               = Application::instance();
    bool const notify_focus_loss = app->forget_dying_subtree(*this);

    // Unlink both roles before Core can notify observers or claim the children.
    remove_membership();
    if (data->layout) {
        data->layout->detach();
    }

    // Layout unlinking needs the live token. Retire it before observers can
    // call back into the already destroyed derived part of this widget.
    if (notify_focus_loss) {
        data->retire_receiver();
        app->deliver_focus_notifications();
    }

    auto const& owned_children = children();
    if (!owned_children.empty()) {
        auto const visible_during_teardown = is_visible_to_root();
        auto const enabled_during_teardown = is_enabled_to_root();

        // Core keeps children linked through its destroyed signal. Preserve
        // their inherited state while stopping typed walks at the dying parent.
        for (auto* child : owned_children) {
            if (auto* widget = dynamic_cast<Widget*>(child)) {
                auto* child_data                              = widget->d_ptr<priv::WidgetPrivate>();
                child_data->parent_visibility_during_teardown = visible_during_teardown;
                child_data->parent_enabled_during_teardown    = enabled_during_teardown;
            }
        }
    }

    // Clear registration before Object emits destroyed from its base destructor.
    if (!Application::unregister_destroyed_widget(this) && !previous.empty()) {
        Application::instance()->request_repaint(previous);
    }
}

auto Widget::parent_widget() const -> Widget*
{
    if (d_ptr<priv::WidgetPrivate const>()->parent_visibility_during_teardown) {
        return nullptr;
    }

    return dynamic_cast<Widget*>(Object::parent());
}

auto Widget::live_widget_child(jb::core::Object* owned_child) const -> Widget*
{
    // Core retains the ownership link while focus-loss observers run.
    auto* child = dynamic_cast<Widget*>(owned_child);
    if (child && child->d_ptr<priv::WidgetPrivate>()->lifetime->alive.load() && child->parent_widget() == this) {
        return child;
    }
    return nullptr;
}

auto Widget::child_widgets() const -> std::vector<Widget*>
{
    std::vector<Widget*> widgets;
    for (auto* child : children()) {
        if (auto* widget = live_widget_child(child)) {
            widgets.push_back(widget);
        }
    }
    return widgets;
}

auto Widget::set_parent(Widget* parent) -> bool
{
    if (Object::parent() == parent) {
        return Object::set_parent(parent);
    }

    if (parent && Application::is_registered_main_widget(this)) {
        jb::core::log_fatal("Widget::set_parent: clear main-widget registration before reparenting");
        return false;
    }

    auto*                  app = Application::instance();
    priv::FocusOrder const old_order{*app, this};
    auto const             was_visible = is_visible_to_root();
    auto const             was_enabled = is_enabled_to_root();

    auto*      old_parent = parent_widget();
    auto const previous   = displayed_region(rect());
    if (!Object::set_parent(parent)) {
        return false;
    }

    auto* data = d_ptr<priv::WidgetPrivate>();
    data->parent_visibility_during_teardown.reset();
    data->parent_enabled_during_teardown.reset();

    // A rejected transfer must leave membership intact. Invalidate both
    // participating chains before observers can ask for their new hints.
    if (data->manager) {
        remove_membership();
    }
    else if (old_parent && visible()) {
        old_parent->update_geometry();
    }
    invalidate_requirements();

    auto const          lifetime = data->lifetime;
    jb::core::ScopeExit repaint{[&] {
        // A focus observer may delete the pending receiver. Its destructor
        // only knows the new parent, so retain the old region as well.
        if (!lifetime->alive.load()) {
            Application::instance()->request_repaint(previous);
            return;
        }
        request_layout();
        invalidate_change(previous);
    }};

    // Snapshot both changes before the first callback can mutate either one.
    StateNotifications visibility{*this, StateNotifications::Property::Visibility, was_visible};
    StateNotifications enabled{*this, StateNotifications::Property::Enabled, was_enabled};
    if (auto* focused = app->focus_widget(); focused && !app->can_focus(*focused)) {
        // The transfer is committed. A rejected transfer above never reaches
        // focus observers, and fallback still uses the former anchor position.
        if (!old_order.evacuate(FocusReason::Reparented, this)) {
            app->revalidate_focus(FocusReason::Reparented);
        }
    }
    visibility.send();
    enabled.send();
    return true;
}

auto Widget::is_ancestor_of(Widget const* widget) const -> bool
{
    return widget != nullptr && widget->is_descendant_of(this);
}

auto Widget::is_descendant_of(Widget const* widget) const -> bool
{
    auto const* parent = parent_widget();
    return parent != nullptr && parent->is_descendant_of_or_same(widget);
}

auto Widget::is_descendant_of_or_same(Widget const* widget) const -> bool
{
    for (auto const* current = this; current; current = current->parent_widget()) {
        if (current == widget) {
            return true;
        }
    }
    return false;
}

auto Widget::geometry() const -> Rect
{
    return d_ptr<priv::WidgetPrivate const>()->geometry;
}

auto Widget::pos() const -> Point
{
    auto const bounds = geometry();
    return {.x = bounds.x, .y = bounds.y};
}

auto Widget::size() const -> Size
{
    auto const bounds = geometry();
    return {.width = bounds.width, .height = bounds.height};
}

auto Widget::width() const -> int
{
    return geometry().width;
}

auto Widget::height() const -> int
{
    return geometry().height;
}

auto Widget::size_hint() const -> Size
{
    auto* active = layout();
    return priv::add_margins(active ? active->size_hint() : Size{}, contents_margins());
}

auto Widget::minimum_size_hint() const -> Size
{
    auto* active = layout();
    return priv::add_margins(active ? active->minimum_size_hint() : Size{}, contents_margins());
}

void Widget::set_size_policy(SizePolicy horizontal, SizePolicy vertical)
{
    horizontal = priv::normalize_size_policy(horizontal);
    vertical   = priv::normalize_size_policy(vertical);

    auto* data = d_ptr<priv::WidgetPrivate>();
    if (data->horizontal_policy == horizontal && data->vertical_policy == vertical) {
        return;
    }

    data->horizontal_policy = horizontal;
    data->vertical_policy   = vertical;
    update_geometry();
}

auto Widget::horizontal_size_policy() const -> SizePolicy
{
    return d_ptr<priv::WidgetPrivate const>()->horizontal_policy;
}

auto Widget::vertical_size_policy() const -> SizePolicy
{
    return d_ptr<priv::WidgetPrivate const>()->vertical_policy;
}

auto Widget::rect() const -> Rect
{
    auto const dimensions = size();
    return {.width = dimensions.width, .height = dimensions.height};
}

auto Widget::contents_margins() const -> Margins
{
    return d_ptr<priv::WidgetPrivate const>()->contents_margins;
}

void Widget::set_contents_margins(Margins margins)
{
    auto const effective = priv::normalize_margins(margins);
    auto*      data      = d_ptr<priv::WidgetPrivate>();
    if (data->contents_margins == effective) {
        return;
    }

    data->contents_margins = effective;
    update_geometry();
}

void Widget::set_contents_margins(int left, int top, int right, int bottom)
{
    set_contents_margins({.left = left, .top = top, .right = right, .bottom = bottom});
}

auto Widget::contents_rect() const -> Rect
{
    return priv::contents_rect(size(), contents_margins());
}

auto Widget::screen_rect() const -> Rect
{
    auto         result = geometry();
    std::int64_t x      = result.x;
    std::int64_t y      = result.y;

    // Opposite offsets can cancel, so clamp only after summing the entire chain.
    for (auto const* ancestor = parent_widget(); ancestor; ancestor = ancestor->parent_widget()) {
        auto const offset  = ancestor->pos();
        x                 += offset.x;
        y                 += offset.y;
    }

    result.x = clamp_screen_coordinate(x);
    result.y = clamp_screen_coordinate(y);
    return result;
}

auto Widget::set_geometry(Rect geometry) -> void
{
    set_geometry_impl(geometry, nullptr);
}

void Widget::set_geometry_impl(Rect geometry, priv::LayoutPassContext* assignment)
{
    if (geometry.width < 0 || geometry.height < 0) {
        jb::core::log_fatal("Widget::set_geometry: width and height must be nonnegative");
        geometry.width  = std::max(geometry.width, 0);
        geometry.height = std::max(geometry.height, 0);
    }

    auto*      data         = d_ptr<priv::WidgetPrivate>();
    auto const old_geometry = data->geometry;
    if (old_geometry == geometry) {
        return;
    }

    // Commit the new bounds before notifying. Keep both snapshots on the stack
    // because a direct slot may change the stored geometry again.
    auto const previous = displayed_region(rect());
    Size const old_size{.width = old_geometry.width, .height = old_geometry.height};
    Size const new_size{.width = geometry.width, .height = geometry.height};
    bool const resized     = old_size != new_size;
    bool const frame_owned = assignment != nullptr && assignment->origin == priv::LayoutOrigin::Frame;
    data->geometry         = geometry;

    // A public call inside an assignment has its own origin. Exclude nested
    // pumps through damage bookkeeping, even if a callback installs the first layout.
    priv::FrameExclusion exclusion{resized && assignment == nullptr};
    if (resized && data->layout) {
        data->layout->invalidate_bounds();
    }
    if (assignment == nullptr && data->manager && visible()) {
        data->manager->invalidate_bounds();
        request_layout();
    }

    bool                completed = false;
    jb::core::ScopeExit repaint{[&] {
        if (resized && !completed && layout()) {
            retain_layout();
        }
        // Routine frame assignments are covered by the coming paint. They
        // must not manufacture a fresh retry if arrangement later throws.
        if (!frame_owned) {
            invalidate_change(previous, resized && visible());
        }
    }};

    emit(geometry_changed, geometry);

    Point const old_pos{.x = old_geometry.x, .y = old_geometry.y};
    Point const new_pos{.x = geometry.x, .y = geometry.y};
    if (old_pos != new_pos) {
        MoveEvent notification{old_pos, new_pos};
        jb::core::Application::send_event(this, notification);
    }

    if (resized) {
        ResizeEvent notification{old_size, new_size};
        jb::core::Application::send_event(this, notification);

        // A notification may replace the layout or resize again. Only the
        // current attachment and current contents are authoritative here.
        if (auto* active = layout()) {
            if (!assignment || (assignment->origin == priv::LayoutOrigin::Resize && assignment->current())) {
                active->apply({.origin = priv::LayoutOrigin::Resize, .target = contents_rect(), .outer = assignment});
            }
            else if (!frame_owned) {
                request_layout();
            }
        }
    }
    completed = true;
}

auto Widget::move(Point pos) -> void
{
    auto bounds = geometry();
    bounds.x    = pos.x;
    bounds.y    = pos.y;
    set_geometry(bounds);
}

auto Widget::resize(Size size) -> void
{
    auto bounds   = geometry();
    bounds.width  = size.width;
    bounds.height = size.height;
    set_geometry(bounds);
}

auto Widget::visible() const -> bool
{
    return d_ptr<priv::WidgetPrivate const>()->visible;
}

auto Widget::is_visible() const -> bool
{
    return visible();
}

auto Widget::is_visible_to_root() const -> bool
{
    for (auto const* widget = this; widget; widget = widget->parent_widget()) {
        auto const* data = widget->d_ptr<priv::WidgetPrivate const>();
        if (!data->visible) {
            return false;
        }

        // Core can clear the parent link before the subclass destructor runs.
        // A successful typed parent change clears the saved visibility.
        if (data->parent_visibility_during_teardown) {
            return *data->parent_visibility_during_teardown;
        }
    }
    return true;
}

auto Widget::show() -> bool
{
    return set_visible(true);
}

auto Widget::hide() -> void
{
    set_visible(false);
}

auto Widget::set_visible(bool visible) -> bool
{
    // Explicit unregistration can leave a root locally visible, so validate
    // registration before handling an unchanged visibility flag.
    bool newly_registered = false;
    if (visible && !Object::parent()) {
        auto* app = Application::instance();
        if (!app) {
            jb::core::log_fatal("Widget::set_visible: showing a root widget requires a TUI application");
            return false;
        }
        newly_registered = app->main_widget() != this;
        if (!app->register_shown_top_level(this)) {
            return false;
        }
    }

    auto* data = d_ptr<priv::WidgetPrivate>();
    if (data->pending_hide) {
        if (!visible) {
            return true;
        }
        data->pending_hide->cancel();
    }
    if (data->visible == visible) {
        if (newly_registered) {
            invalidate_subtree();
            request_layout();
        }
        return true;
    }

    auto const lifetime = data->lifetime;
    if (!visible && !evacuate_focus(FocusReason::Hidden, data->pending_hide)) {
        return true;
    }

    auto const was_visible = is_visible_to_root();
    auto const previous    = displayed_region(rect());
    data->visible          = visible;

    invalidate_requirements();
    if (visible) {
        invalidate_subtree();
    }

    // Hiding removes a previously participating item. Its new hidden boundary
    // would otherwise prevent the parent from reclaiming its allocation.
    if (!visible && parent_widget()) {
        parent_widget()->invalidate_requirements();
    }
    jb::core::ScopeExit repaint{[&] {
        if (!lifetime->alive.load()) {
            // The hidden widget can no longer reach its parent. Recover
            // the pending layout even when the old region was empty.
            Application::instance()->request_layout();
            return;
        }
        if (visible) {
            request_layout();
        }
        else if (auto* parent = parent_widget()) {
            parent->request_layout();
        }
        else if (Application::is_registered_main_widget(this)) {
            Application::instance()->request_layout();
        }
        invalidate_change(previous, newly_registered);
    }};

    StateNotifications notifications{*this, StateNotifications::Property::Visibility, was_visible};
    emit(visible_changed, visible);
    notifications.send();
    return true;
}

auto Widget::is_enabled() const -> bool
{
    return d_ptr<priv::WidgetPrivate const>()->enabled;
}

auto Widget::is_enabled_to_root() const -> bool
{
    for (auto const* widget = this; widget; widget = widget->parent_widget()) {
        auto const* data = widget->d_ptr<priv::WidgetPrivate const>();
        if (!data->enabled) {
            return false;
        }
        if (data->parent_enabled_during_teardown) {
            return *data->parent_enabled_during_teardown;
        }
    }
    return true;
}

void Widget::set_enabled(bool enabled)
{
    auto* data = d_ptr<priv::WidgetPrivate>();
    if (data->pending_disable) {
        if (!enabled) {
            return;
        }
        // The stored flag is still true. Cancel the outer operation even
        // though this request has no local state or damage of its own.
        data->pending_disable->cancel();
    }
    if (data->enabled == enabled) {
        return;
    }

    auto const lifetime = data->lifetime;
    if (!enabled && !evacuate_focus(FocusReason::Disabled, data->pending_disable)) {
        return;
    }

    auto const was_enabled = is_enabled_to_root();
    data->enabled          = enabled;

    // One clipped update covers the subtree, including when a callback throws.
    // A local change masked by an ancestor needs only the local signal.
    StateNotifications  notifications{*this, StateNotifications::Property::Enabled, was_enabled};
    jb::core::ScopeExit repaint{[&] {
        if (lifetime->alive.load() && notifications.changed()) {
            update();
        }
    }};

    emit(enabled_changed, enabled);
    notifications.send();
}

auto Widget::focus_policy() const -> FocusPolicy
{
    return d_ptr<priv::WidgetPrivate const>()->focus_policy;
}

void Widget::set_focus_policy(FocusPolicy policy)
{
    if (policy > FocusPolicy::StrongFocus) {
        jb::core::log_fatal("Widget::set_focus_policy: invalid focus policy");
        policy = FocusPolicy::NoFocus;
    }
    auto* data = d_ptr<priv::WidgetPrivate>();
    if (data->pending_policy_loss) {
        if (policy == FocusPolicy::NoFocus) {
            return;
        }
        data->pending_policy_loss->cancel();
    }
    if (policy == data->focus_policy) {
        return;
    }

    if (policy == FocusPolicy::NoFocus && has_focus()) {
        if (!evacuate_focus(FocusReason::PolicyChanged, data->pending_policy_loss)) {
            return;
        }
    }
    data->focus_policy = policy;
}

auto Widget::tab_index() const -> int
{
    return d_ptr<priv::WidgetPrivate const>()->tab_index;
}

void Widget::set_tab_index(int index)
{
    if (index < -1) {
        jb::core::log_fatal("Widget::set_tab_index: index must be at least -1");
        index = -1;
    }
    d_ptr<priv::WidgetPrivate>()->tab_index = index;
}

auto Widget::evacuate_focus(FocusReason reason, priv::FocusExclusion*& pending) -> bool
{
    auto*                  app      = Application::instance();
    auto const             lifetime = d_ptr<priv::WidgetPrivate>()->lifetime;
    priv::FocusOrder const order{*app, this};

    // Hide and disable exclude descendants even while callbacks still see the
    // old flag. Changing a focus policy only excludes this widget.
    bool const           include_descendants = reason != FocusReason::PolicyChanged;
    priv::FocusExclusion exclusion{*app, *this, include_descendants, pending};
    order.evacuate(reason);
    return lifetime->alive.load() && exclusion.active();
}

auto Widget::set_focus() -> bool
{
    return d_ptr<priv::WidgetPrivate>()->_application->set_focus_widget(this);
}

void Widget::clear_focus()
{
    if (has_focus()) {
        d_ptr<priv::WidgetPrivate>()->_application->clear_focus();
    }
}

auto Widget::has_focus() const -> bool
{
    return d_ptr<priv::WidgetPrivate const>()->_application->focus_widget() == this;
}

auto Widget::in_dying_subtree() const -> bool
{
    for (auto const* widget = this; widget; widget = widget->parent_widget()) {
        auto const* data = widget->d_ptr<priv::WidgetPrivate const>();
        if (data->tearing_down || data->deletion_committed || data->parent_visibility_during_teardown) {
            return true;
        }
    }
    return false;
}

auto Widget::displayed_region(Rect local_rect) const -> Rect
{
    // Clip in each parent's coordinates before translating again. Only the registered
    // root maps into the viewport; unrelated trees never access application render state.
    auto        region = priv::translated_overlap(local_rect, {}, rect());
    auto const* widget = this;
    while (!region.empty() && widget->visible()) {
        auto const* parent = widget->parent_widget();
        if (!parent) {
            if (Application::is_registered_main_widget(widget)) {
                return priv::translated_overlap(region, widget->pos(), widget->rect());
            }
            break;
        }

        region = priv::translated_overlap(region, widget->pos(), parent->rect());
        widget = parent;
    }
    return {};
}

void Widget::invalidate_change(Rect previous, bool full_if_main)
{
    // A notification can replace the root. Recheck registration before invalidating its whole viewport.
    if (full_if_main && Application::is_registered_main_widget(this)) {
        Application::instance()->request_full_repaint();
        return;
    }

    auto const damage = priv::united_damage(previous, displayed_region(rect()));
    if (!damage.empty()) {
        // Notification callbacks may already have torn down the application.
        if (auto* app = Application::instance()) {
            app->request_repaint(damage);
        }
    }
}

void Widget::invalidate_requirements()
{
    for (auto* current = this; current; current = current->parent_widget()) {
        auto* data = current->d_ptr<priv::WidgetPrivate>();
        ++data->requirements;
        data->geometry_dirty = true;
        if (data->layout) {
            data->layout->invalidate_hints();
        }
        // A hidden container still answers for its locally shown descendants.
        if (!data->visible) {
            break;
        }
    }
}

void Widget::invalidate_subtree() const
{
    // Showing or registering an ancestor also activates descendants whose
    // own visibility did not change. Their intrinsic caches remain valid.
    if (auto* active = layout()) {
        active->invalidate_bounds();
    }
    for (auto* child : child_widgets()) {
        if (child->visible()) {
            child->invalidate_subtree();
        }
    }
}

auto Widget::retain_layout() -> Widget*
{
    for (auto* current = this; current; current = current->parent_widget()) {
        current->d_ptr<priv::WidgetPrivate>()->geometry_dirty = true;
        if (!current->visible()) {
            return nullptr;
        }
        if (!current->parent_widget()) {
            return current;
        }
    }
    return nullptr;
}

void Widget::request_layout()
{
    // Intrinsic changes can bring clipped or zero-sized items into view.
    // Only visibility and registration determine whether to post work.
    if (auto* root = retain_layout(); root && Application::is_registered_main_widget(root)) {
        Application::instance()->request_layout();
    }
}

void Widget::update_geometry()
{
    invalidate_requirements();
    request_layout();
}

void Widget::update()
{
    update(rect());
}

void Widget::update(Rect local_rect)
{
    auto const damage = displayed_region(local_rect);
    if (!damage.empty()) {
        Application::instance()->request_repaint(damage);
    }
}

auto Widget::accepts_direct_input() const -> bool
{
    if (!visible()) {
        return false;
    }

    // A dying parent ends the typed chain. Its children can still be queried
    // or detached by destroyed slots, but cannot take input through it.
    for (auto const* widget = this; widget; widget = widget->parent_widget()) {
        auto const* data = widget->d_ptr<priv::WidgetPrivate const>();
        if (!data->enabled || data->tearing_down || data->deletion_committed || data->parent_enabled_during_teardown) {
            return false;
        }
    }
    return true;
}

auto Widget::event(jb::core::Event& event) -> bool
{
    // Validate the payload even when state prevents delivery. Suppressed
    // input is still recognized, while a mismatched event is not.
    auto const dispatch_input = [this, &event]<typename Input>(void (Widget::*handler)(Input&)) {
        auto* input = dynamic_cast<Input*>(&event);
        if (!input) {
            return false;
        }

        if (!accepts_direct_input()) {
            input->ignore();
            return true;
        }

        (this->*handler)(*input);
        return true;
    };

    // A numeric event ID alone does not establish the event's payload type.
    switch (event.type()) {
        case EventTypes::Move:
            if (auto* notification = dynamic_cast<MoveEvent*>(&event)) {
                move_event(*notification);
                return true;
            }
            break;
        case EventTypes::Resize:
            if (auto* notification = dynamic_cast<ResizeEvent*>(&event)) {
                resize_event(*notification);
                return true;
            }
            break;
        case EventTypes::Show:
            if (auto* notification = dynamic_cast<ShowEvent*>(&event)) {
                show_event(*notification);
                return true;
            }
            break;
        case EventTypes::Hide:
            if (auto* notification = dynamic_cast<HideEvent*>(&event)) {
                hide_event(*notification);
                return true;
            }
            break;
        case EventTypes::Paint:
            if (auto* notification = dynamic_cast<PaintEvent*>(&event)) {
                paint_event(*notification);
                return true;
            }
            break;
        case EventTypes::EnabledChange:
            if (auto* notification = dynamic_cast<EnabledChangeEvent*>(&event)) {
                enabled_change_event(*notification);
                return true;
            }
            break;
        case EventTypes::FocusIn:
            if (auto* notification = dynamic_cast<FocusInEvent*>(&event)) {
                focus_in_event(*notification);
                return true;
            }
            break;
        case EventTypes::FocusOut:
            if (auto* notification = dynamic_cast<FocusOutEvent*>(&event)) {
                focus_out_event(*notification);
                return true;
            }
            break;
        case EventTypes::KeyPress:
            return dispatch_input(&Widget::key_press_event);
        case EventTypes::KeyRelease:
            return dispatch_input(&Widget::key_release_event);
        case EventTypes::MousePress:
            return dispatch_input(&Widget::mouse_press_event);
        case EventTypes::MouseRelease:
            return dispatch_input(&Widget::mouse_release_event);
        case EventTypes::MouseMove:
            return dispatch_input(&Widget::mouse_move_event);
        default:
            break;
    }

    return Object::event(event);
}

auto Widget::move_event(MoveEvent& /* event */) -> void
{}

auto Widget::resize_event(ResizeEvent& /* event */) -> void
{}

auto Widget::show_event(ShowEvent& /* event */) -> void
{}

auto Widget::hide_event(HideEvent& /* event */) -> void
{}

auto Widget::paint_event(PaintEvent& /* event */) -> void
{}

auto Widget::enabled_change_event(EnabledChangeEvent& /* event */) -> void
{}

auto Widget::focus_in_event(FocusInEvent& /* event */) -> void
{}

auto Widget::focus_out_event(FocusOutEvent& /* event */) -> void
{}

auto Widget::key_press_event(KeyEvent& /* event */) -> void
{}

auto Widget::key_release_event(KeyEvent& /* event */) -> void
{}

auto Widget::mouse_press_event(MouseEvent& /* event */) -> void
{}

auto Widget::mouse_release_event(MouseEvent& /* event */) -> void
{}

auto Widget::mouse_move_event(MouseEvent& /* event */) -> void
{}

} // namespace jb::tui
