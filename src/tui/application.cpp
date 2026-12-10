#include "application.hpp"

#include "application_priv.hpp"
#include "geometry_priv.hpp"
#include "render_tree_priv.hpp"
#include "widget.hpp"

#include <jb/core/application.hpp>
#include <jb/core/event_loop.hpp>
#include <jb/core/logging.hpp>
#include <jb/core/scope_exit.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/painter.hpp>

#include <atomic>
#include <memory>

namespace jb::tui {
namespace {

// This slot belongs to the active core application's lifetime. Widget teardown
// checks it even for unregistered widgets that live on other threads.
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

} // namespace

Application::Application(int argc, char const* argv[])
    : jb::core::Application(*new priv::ApplicationPrivate, argc, argv)
{}

Application::~Application()
{
    if (jb::core::Application::instance() == this) {
        registered_main_widget.store(nullptr, std::memory_order_relaxed);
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

    auto* previous = registered_main_widget.exchange(widget, std::memory_order_relaxed);
    if (previous != widget) {
        if (!widget && previous) {
            d_ptr<priv::ApplicationPrivate>()->last_viewport = previous->size();
        }
        request_full_repaint();
    }
    return true;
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
        auto* app                                             = instance();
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

void Application::schedule_render()
{
    auto* data = d_ptr<priv::ApplicationPrivate>();
    if (data->rendering || !data->pending_dirty || !data->queued_render.expired()) {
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
    data->pending_dirty.reset();

    bool write_failed = false;
    {
        // Updates made during painting belong to a later task, even if a callback unwinds.
        // A failed output write waits for the next external invalidation to retry.
        data->rendering = true;
        jb::core::ScopeExit finish_pass{[&] {
            data->rendering = false;
            if (!write_failed) {
                schedule_render();
            }
        }};
        write_failed = !present_frame(*data, main_widget(), viewport());
    }

    if (write_failed) {
        jb::core::log_error("TUI frame presentation failed");
    }
}

} // namespace jb::tui
