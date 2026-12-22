#pragma once

#include <jb/core/application.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/input.hpp>

namespace jb::tui {

struct Rect;
class KeyEvent;
class MouseEvent;
class Widget;

namespace priv {
class FocusExclusion;
class FocusOrder;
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
    /// Clears departing focus before replacement. Returns false if a callback
    /// supersedes the registration or invalidates the proposed root.
    /// @throws Any exception from synchronous focus notifications.
    auto set_main_widget(Widget* widget) -> bool;

    /// Returns the borrowed logical target on the application thread, initially
    /// nullptr. During notifications this already reflects the latest request.
    [[nodiscard]] auto focus_widget() const -> Widget*;

    /// Requests focus on the application thread. A live target must be shown
    /// and enabled through the registered main tree and allow focus. Clipping
    /// and size do not matter. Returns false without changing focus if ineligible.
    /// Passing nullptr clears focus. Repeating the current target succeeds silently.
    ///
    /// A successful request commits before focus_changed, FocusOut and FocusIn.
    /// Nested requests commit immediately. The outer call finishes notifications
    /// for the latest target, skipping superseded intermediate targets.
    /// Keep the application, executing receivers and their owners alive until
    /// callbacks return, including across nested event pumps.
    /// @throws Any exception from synchronous notifications. Committed focus
    /// and repaint requests survive an interrupted notification.
    [[nodiscard]] auto set_focus_widget(Widget* target) -> bool;

    /// Clears keyboard focus on the application thread, if any.
    /// @throws Any exception from synchronous notifications.
    void clear_focus();

    /// Delivers a key press or release synchronously on the application thread.
    /// An ignored event bubbles from the focused widget through its ancestors
    /// until accepted or the original route becomes invalid. An ignored Tab
    /// press with no modifiers or only Shift can move focus after delivery,
    /// or begin traversal when there is no focus. Returns event.accepted().
    ///
    /// Invalid types are programming errors. Event::None from failed KeyEvent
    /// construction is inert.
    /// Keep the event, application, executing receivers and their owners alive
    /// through callbacks, including across nested event pumps.
    /// @throws Any exception from synchronous key or focus callbacks. Committed
    /// state and queued repaint requests survive an interrupted dispatch.
    [[nodiscard]] auto dispatch_key_event(KeyEvent& event) -> bool;

    /// Hit-tests the committed widget geometry and delivers a mouse press,
    /// release or move synchronously on the application thread. A disabled
    /// topmost hit blocks delivery. Releases and moves use their own hit test.
    /// A left press can give logical focus to the nearest eligible ClickFocus
    /// or StrongFocus widget on the hit path before delivery.
    ///
    /// An ignored event bubbles from the hit through its ancestors until
    /// accepted or the original route becomes invalid. The screen position is
    /// fixed. The local position is valid for the current routed callback.
    /// Returns event.accepted(). A focus change alone leaves acceptance unchanged.
    ///
    /// Invalid types are programming errors. Event::None from failed MouseEvent
    /// construction is inert.
    /// Keep the event, application, executing receivers and their owners alive
    /// through callbacks, including across nested event pumps.
    /// @throws Any exception from synchronous mouse or focus callbacks. Committed
    /// state and queued repaint requests survive an interrupted dispatch.
    [[nodiscard]] auto dispatch_mouse_event(MouseEvent& event) -> bool;

    /// Query focus_widget() for current state, including in queued slots.
    /// Destruction clears focus before notifying surviving observers. The
    /// widget being destroyed no longer receives slots. Observers invoked
    /// during teardown must not throw.
    jb::core::Signal<> focus_changed;

private:

    friend class Widget;
    friend class priv::FocusExclusion;
    friend class priv::FocusOrder;
    friend class priv::FrameExclusion;
    friend struct priv::TuiObjectPrivate;

    [[nodiscard]] auto can_focus(Widget const& widget) const -> bool;
    void               change_focus(Widget* target, FocusReason reason);
    void               deliver_focus_notifications();
    void               revalidate_focus(FocusReason reason);

    // Clear focus without callbacks. True means the destructor must run the
    // notification driver after retiring the widget as a receiver.
    [[nodiscard]] auto forget_dying_subtree(Widget const& subtree) -> bool;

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
