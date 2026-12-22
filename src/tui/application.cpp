#include "application.hpp"

#include "application_priv.hpp"
#include "events.hpp"
#include "focus_priv.hpp"
#include "geometry_priv.hpp"
#include "input_dispatch_priv.hpp"
#include "layout_tree_priv.hpp"
#include "render_tree_priv.hpp"
#include "tui_object_priv.hpp"
#include "widget.hpp"
#include "widget_priv.hpp"

#include <jb/core/application.hpp>
#include <jb/core/event.hpp>
#include <jb/core/event_loop.hpp>
#include <jb/core/logging.hpp>
#include <jb/core/scope_exit.hpp>
#include <jb/core/thread_context.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/input.hpp>
#include <jb/tui/painter.hpp>

#include <atomic>
#include <exception>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

namespace jb::tui {
namespace {

// Registration borrows the main widget independently of lifetime tracking.
constinit std::atomic<Widget*> registered_main_widget{nullptr};

auto present_frame(priv::ApplicationPrivate& data, Widget* root, Rect viewport) -> bool
{
    data.back_buffer.clear({.width = viewport.width, .height = viewport.height}, {});
    if (root && root->visible()) {
        Painter painter{data.back_buffer};
        priv::paint_tree(*root, painter, data.back_buffer.rect());
    }
    return data.renderer.present(data.back_buffer);
}

auto key_route_is_current(std::vector<priv::WidgetRef> const& route, Widget* registered_root) -> bool
{
    if (route.back().get() != registered_root || !registered_root || registered_root->parent()) {
        return false;
    }

    // Consecutive entries record the original parent edges. Start at the
    // root so each expected parent has already passed its lifetime check.
    auto* parent = registered_root;
    for (auto entry = std::next(route.rbegin()); entry != route.rend(); ++entry) {
        auto* widget = entry->get();
        if (!widget || widget->parent_widget() != parent) {
            return false;
        }
        parent = widget;
    }
    return true;
}

} // namespace

Application::Application(int argc, char const* argv[])
    : jb::core::Application(*new priv::ApplicationPrivate, argc, argv)
{}

Application::~Application()
{
    if (jb::core::Application::instance() == this) {
        // Core will destroy the event loop. Even a hidden tree or an inactive
        // layout still has affinity to it and cannot survive that boundary.
        auto const count = d_ptr<priv::ApplicationPrivate>()->live_objects;
        if (count != 0) {
            jb::core::log_fatal("TUI Application destroyed with {} live Widget or Layout objects", count);
            std::terminate();
        }
        registered_main_widget.store(nullptr, std::memory_order_relaxed);
    }
}

auto priv::TuiObjectPrivate::bind_application(Widget const* object_parent) -> TuiObjectPrivate&
{
    _application = Application::instance();
    check_application_thread();

    // Match Object's choice before linking the child. Even when a temporary
    // loop is current, a child widget inherits its parent's application loop.
    auto* loop = object_parent ? object_parent->event_loop() : jb::core::EventLoop::current();
    if (loop != _application->event_loop()) {
        jb::core::log_fatal("Widget and Layout construction requires the TUI Application event loop");
        std::terminate();
    }
    ++_application->d_ptr<ApplicationPrivate>()->live_objects;
    return *this;
}

void priv::TuiObjectPrivate::check_application_thread() const
{
    if (!_application || _application != Application::instance() ||
        _application->thread_ctx() != jb::core::ThreadCtx::current()) {
        jb::core::log_fatal("Widget and Layout require a live TUI Application on the current thread");
        std::terminate();
    }
}

priv::TuiObjectPrivate::~TuiObjectPrivate()
{
    // Unbound subclass data can be discarded before Object ever owns it.
    // Bound data survives destroyed observers and recursive child deletion.
    if (_application) {
        --_application->d_ptr<ApplicationPrivate>()->live_objects;
    }
}

auto Application::instance() -> Application*
{
    return dynamic_cast<Application*>(jb::core::Application::instance());
}

auto Application::main_widget() const -> Widget*
{
    return registered_main_widget.load(std::memory_order_relaxed);
}

auto Application::set_main_widget(Widget* widget) -> bool
{
    if (widget && widget->parent()) {
        jb::core::log_fatal("Application::set_main_widget: main widget must be parentless");
        return false;
    }

    auto* previous = main_widget();
    if (previous == widget) {
        return true;
    }

    auto* data = d_ptr<priv::ApplicationPrivate>();
    if (focus_widget()) {
        // A focus callback can replace the registration, delete the incoming
        // root or transfer it to a parent. Never resume a stale exchange.
        auto const      revision = data->registration_revision;
        priv::WidgetRef incoming;
        if (widget) {
            incoming = {.pointer = widget, .lifetime = widget->d_ptr<priv::WidgetPrivate>()->lifetime};
        }
        change_focus(nullptr, FocusReason::MainWidgetChanged);
        if (revision != data->registration_revision || (widget && (!incoming.get() || widget->parent()))) {
            return false;
        }
    }

    registered_main_widget.store(widget, std::memory_order_relaxed);
    ++data->registration_revision;
    if (widget && widget->visible()) {
        widget->invalidate_subtree();
    }
    if (!widget) {
        data->last_viewport = previous->size();
    }
    request_layout();
    revalidate_focus(FocusReason::MainWidgetChanged);
    return true;
}

auto Application::dispatch_key_event(KeyEvent& event) -> bool
{
    if (event.type() != EventTypes::KeyPress && event.type() != EventTypes::KeyRelease) {
        // KeyEvent's constructor has already diagnosed the inert value.
        if (event.type() != jb::core::Event::None) {
            jb::core::log_fatal("Application::dispatch_key_event: invalid event type {}", event.type());
        }
        return event.accepted();
    }
    if (event.accepted()) {
        return true;
    }

    auto const* data    = d_ptr<priv::ApplicationPrivate const>();
    auto*       focused = focus_widget();
    if (focused && !can_focus(*focused)) {
        // Core-level parent changes can bypass focus evacuation. Allow empty
        // focus traversal after the repair, unless its observers made a choice.
        auto const  focus_revision        = data->focus_revision;
        auto const  registration_revision = data->registration_revision;
        auto* const root                  = main_widget();
        clear_focus();
        if (data->focus_revision != focus_revision + 1 || data->registration_revision != registration_revision ||
            main_widget() != root || event.accepted()) {
            return event.accepted();
        }
        focused = nullptr;
    }

    if (focused) {
        auto const                   focus_revision        = data->focus_revision;
        auto const                   registration_revision = data->registration_revision;
        std::vector<priv::WidgetRef> route;
        for (auto* widget = focused; widget; widget = widget->parent_widget()) {
            route.push_back({.pointer = widget, .lifetime = widget->d_ptr<priv::WidgetPrivate>()->lifetime});
        }

        auto const route_is_current = [&] {
            return data->focus_revision == focus_revision && data->registration_revision == registration_revision &&
                   key_route_is_current(route, main_widget()) && can_focus(*route.front().get());
        };
        for (auto const& receiver : route) {
            if (!route_is_current()) {
                return event.accepted();
            }
            // Core's result means the receiver recognized the event type.
            jb::core::Application::send_event(receiver.get(), event);
            if (event.accepted()) {
                return true;
            }
        }
        // Even the final receiver can invalidate the route before Tab fallback.
        if (!route_is_current()) {
            return event.accepted();
        }
    }

    if (event.type() == EventTypes::KeyPress && event.key() == Key::Tab) {
        auto const modifiers = event.modifiers();
        auto const forward   = modifiers.none();
        if ((forward || modifiers.bits() == KeyModifiers{KeyModifier::Shift}.bits()) &&
            priv::advance_tab_focus(*this, forward)) {
            event.accept();
        }
    }
    return event.accepted();
}

auto Application::dispatch_mouse_event(MouseEvent& event) -> bool
{
    auto const type = event.type();
    if (type != EventTypes::MousePress && type != EventTypes::MouseRelease && type != EventTypes::MouseMove) {
        // MouseEvent's constructor has already diagnosed the inert value.
        if (type != jb::core::Event::None) {
            jb::core::log_fatal("Application::dispatch_mouse_event: invalid event type {}", type);
        }
        return event.accepted();
    }
    if (event.accepted()) {
        return true;
    }

    auto const*            data                  = d_ptr<priv::ApplicationPrivate const>();
    auto const             registration_revision = data->registration_revision;
    auto const             screen_pos            = event.screen_pos();
    priv::MouseRoute const route{main_widget(), viewport(), screen_pos};
    if (route.recipients().empty()) {
        return false;
    }

    if (type == EventTypes::MousePress && event.button() == MouseButton::Left) {
        for (auto const& receiver : route.recipients()) {
            auto*      widget = receiver.widget.get();
            auto const policy = widget->focus_policy();
            if ((policy == FocusPolicy::ClickFocus || policy == FocusPolicy::StrongFocus) && can_focus(*widget)) {
                change_focus(widget, FocusReason::Mouse);
                break;
            }
        }
    }

    // Focus callbacks and earlier mouse handlers can invalidate this path.
    // Focus redirection alone leaves the original hit eligible for delivery.
    for (auto const& receiver : route.recipients()) {
        if (event.accepted() || data->registration_revision != registration_revision ||
            !route.is_current(main_widget(), viewport(), screen_pos)) {
            break;
        }

        // A nested dispatch may use the same event. Restore the caller's
        // local position when control returns to its handler.
        auto const          previous_pos = event.local_pos();
        jb::core::ScopeExit restore_pos{[&] { event.set_local_pos(previous_pos); }};
        event.set_local_pos(receiver.local_pos);
        jb::core::Application::send_event(receiver.widget.get(), event);
    }
    return event.accepted();
}

auto Application::register_shown_top_level(Widget* widget) const -> bool
{
    if (auto const* current = main_widget(); current && current != widget) {
        jb::core::log_fatal("Application::register_shown_top_level: another main widget is already registered");
        return false;
    }

    // show() makes registration observable immediately and requests the frame after its notifications.
    registered_main_widget.store(widget, std::memory_order_relaxed);
    return true;
}

auto Application::is_registered_main_widget(Widget const* widget) noexcept -> bool
{
    return registered_main_widget.load(std::memory_order_relaxed) == widget;
}

auto Application::unregister_destroyed_widget(Widget* widget) noexcept -> bool
{
    // Destroying an earlier main widget must preserve its replacement.
    if (registered_main_widget.compare_exchange_strong(widget, nullptr, std::memory_order_relaxed)) {
        auto* app = instance();
        ++app->d_ptr<priv::ApplicationPrivate>()->registration_revision;
        app->d_ptr<priv::ApplicationPrivate>()->last_viewport = widget->size();
        app->request_full_repaint();
        return true;
    }
    return false;
}

auto Application::viewport() const -> Rect
{
    if (auto* root = main_widget()) {
        return root->rect();
    }
    auto const size = d_ptr<priv::ApplicationPrivate const>()->last_viewport;
    return {.width = size.width, .height = size.height};
}

void Application::request_repaint(Rect damage)
{
    // A synchronous mutation callback may have replaced or resized the root since the snapshot.
    damage = priv::translated_overlap(damage, {}, viewport());
    if (!damage.empty()) {
        auto* data          = d_ptr<priv::ApplicationPrivate>();
        data->pending_dirty = priv::united_damage(data->pending_dirty.value_or(Rect{}), damage);
        schedule_render();
    }
}

void Application::request_full_repaint()
{
    auto* data          = d_ptr<priv::ApplicationPrivate>();
    data->pending_dirty = viewport();
    schedule_render();
}

void Application::request_layout()
{
    d_ptr<priv::ApplicationPrivate>()->pending_layout = true;
    request_full_repaint();
}

priv::FrameExclusion::FrameExclusion(bool acquire)
{
    if (!acquire) {
        return;
    }
    auto* app = Application::instance();
    if (!app || app->thread_ctx() != jb::core::ThreadCtx::current()) {
        return;
    }

    auto* data = app->d_ptr<ApplicationPrivate>();
    if (data->phase == FramePhase::Idle) {
        data->phase = FramePhase::Layout;
        _owner      = app;
    }
    else {
        _nested = true;
    }
}

priv::FrameExclusion::~FrameExclusion()
{
    if (_owner && Application::instance() == _owner) {
        _owner->d_ptr<ApplicationPrivate>()->phase = FramePhase::Idle;
        _owner->schedule_render();
    }
}

void Application::schedule_render()
{
    auto* data = d_ptr<priv::ApplicationPrivate>();
    if (data->phase != priv::FramePhase::Idle || (!data->pending_layout && !data->pending_dirty) ||
        !data->queued_render.expired()) {
        return;
    }

    auto request          = std::make_shared<priv::RenderRequest>(this);
    auto render_if_active = [request] {
        // Core teardown can still notify observers after this TUI application has gone away.
        if (instance() == request->target) {
            request->target->render_frame();
        }
    };
    auto* loop = event_loop();
    if (!loop || !loop->post(render_if_active)) {
        jb::core::log_error("TUI repaint scheduling failed");
        return;
    }
    data->queued_render = request;
}

void Application::render_frame()
{
    auto* data = d_ptr<priv::ApplicationPrivate>();
    data->queued_render.reset();
    if (data->phase != priv::FramePhase::Idle) {
        // A direct call pumped the queued task. Its phase owner will repost.
        return;
    }

    bool const requested = std::exchange(data->pending_layout, false);
    data->pending_dirty.reset();
    bool write_failed = false;
    data->phase       = priv::FramePhase::Layout;
    jb::core::ScopeExit finish{[&] {
        data->phase = priv::FramePhase::Idle;
        if (!write_failed) {
            schedule_render();
        }
    }};

    auto* root = main_widget();
    if (root && root->visible() && (requested || root->d_ptr<priv::WidgetPrivate>()->geometry_dirty)) {
        auto const          lifetime = root->d_ptr<priv::WidgetPrivate>()->lifetime;
        jb::core::ScopeExit interrupted{[&] {
            if (lifetime->alive.load()) {
                root->retain_layout();
            }
        }};
        auto const          result = priv::run_layout_pass(*root, data->pending_layout);
        if (result == priv::LayoutResult::Failed) {
            return;
        }
        if (result == priv::LayoutResult::Invalidated || !lifetime->alive.load() || main_widget() != root ||
            data->pending_layout) {
            request_layout();
            return;
        }
        interrupted.release();
    }

    // A coherent full paint absorbs ordinary damage raised during layout.
    // Anything requested after this point belongs to a later task.
    data->pending_dirty.reset();
    data->phase  = priv::FramePhase::Paint;
    write_failed = !present_frame(*data, main_widget(), viewport());
    if (write_failed) {
        jb::core::log_error("TUI frame presentation failed");
    }
}

} // namespace jb::tui
