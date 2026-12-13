#pragma once

#include <jb/core/application.hpp>

namespace jb::tui {

struct Rect;
class Widget;

namespace priv {
class FrameExclusion;
struct TuiObjectPrivate;
} // namespace priv

/// The TUI application and its main-widget registration.
/// Construct this first and fully destroy all Widgets and Layouts before
/// destroying it, including hidden trees and detached layouts. Use them on
/// the application thread and retain their application loop affinity.
/// Child widgets inherit their parent's loop. Root widgets and all layouts
/// require this application's loop to be current at construction.
/// A missing application, incompatible loop affinity, wrong-thread construction
/// or destruction, and shutdown with live widgets or layouts are fatal even
/// if logging returns.
class Application : public jb::core::Application {
public:

    /// Initializes the core application and its event loop.
    explicit Application(int argc, char const* argv[]);
    ~Application() override;

    /// Returns the core application when it is a TUI application, or nullptr otherwise.
    [[nodiscard]] static auto instance() -> Application*;

    /// Returns the borrowed main widget, or nullptr when the slot is empty.
    /// The registration clears when the widget is destroyed.
    [[nodiscard]] auto main_widget() const -> Widget*;

    /// Registers a parentless widget, or clears the registration for nullptr.
    /// New registration requests layout before the next deferred paint.
    /// The caller retains ownership and control of visibility. A parented widget
    /// logs a fatal error and returns false with the existing registration intact.
    auto set_main_widget(Widget* widget) -> bool;

private:

    friend class Widget;
    friend class priv::FrameExclusion;
    friend struct priv::TuiObjectPrivate;

    void request_layout();

    [[nodiscard]] auto viewport() const -> Rect;
    void               request_repaint(Rect damage);
    void               request_full_repaint();
    void               schedule_render();
    void               render_frame();

    auto        register_shown_top_level(Widget* widget) const -> bool;
    static auto is_registered_main_widget(Widget const* widget) noexcept -> bool;
    static auto unregister_destroyed_widget(Widget* widget) noexcept -> bool;
};

} // namespace jb::tui
