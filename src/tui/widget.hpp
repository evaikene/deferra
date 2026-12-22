#pragma once

#include <jb/core/object.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/input.hpp>
#include <jb/tui/size_policy.hpp>

#include <vector>

namespace jb::tui {

class EnabledChangeEvent;
class FocusInEvent;
class FocusOutEvent;
class HideEvent;
class KeyEvent;
class Layout;
class MouseEvent;
class MoveEvent;
class PaintEvent;
class ResizeEvent;
class ShowEvent;

namespace priv {
class FocusExclusion;
class FocusOrder;
class MouseRoute;
struct LayoutNode;
struct LayoutPassContext;
struct PaintRecipient;
struct WidgetPrivate;
} // namespace priv

/// A TUI object whose widget parent also owns it in the core object tree.
/// Parent-owned widgets must be heap-allocated. Use Widget::set_parent() for
/// reparenting so the core and typed parent links stay in sync.
/// Construct, use and destroy every widget on the thread of a live TUI
/// Application, including hidden and unregistered widgets. A child inherits
/// its parent's event loop. A root requires the application loop to be current
/// at construction. Keep that affinity for life. The process terminates if
/// construction would bind a different loop or if construction or destruction
/// occurs outside the application's lifetime or on another thread.
/// The application must outlive the entire tree. No event pump is required
/// for measurement or synchronous resize.
///
/// Loss of focus eligibility from hiding, disabling, reparenting or a policy
/// change searches the former tab order forward and then backward, without
/// wrapping. Focus clears if no eligible TabFocus or StrongFocus target remains.
class Widget : public jb::core::Object {
public:

    /// Constructs a root widget or transfers ownership to a parent on the same thread.
    explicit Widget(Widget* parent = nullptr);
    ~Widget() override;

    /// Returns the owning widget parent, or nullptr for a root widget or a parent in teardown.
    [[nodiscard]] auto parent_widget() const -> Widget*;

    /// Returns borrowed pointers to live direct widget children in insertion order.
    [[nodiscard]] auto child_widgets() const -> std::vector<Widget*>;

    /// Transfers ownership to a same-thread parent, or detaches when passed nullptr.
    /// Returns true for a successful transfer or a valid same-parent request.
    /// Core validates ownership and rejects requests for widgets committed to deletion.
    /// Rejections log a fatal error and return false if execution continues,
    /// preserving parentage, visibility and enabled state.
    /// Clear main-widget registration before attaching the main widget to a parent.
    /// A successful transfer removes previous layout membership and resolves
    /// focus before effective visibility and enabled notifications. An eligible
    /// target keeps focus. Otherwise fallback uses the old order and skips the
    /// moved subtree. Local flags stay unchanged.
    /// The new parent never inserts a widget into its layout implicitly.
    /// @throws Any exception from synchronous notifications.
    auto set_parent(Widget* parent) -> bool;

    /// Returns whether @p widget is a strict descendant of this widget.
    [[nodiscard]] auto is_ancestor_of(Widget const* widget) const -> bool;

    /// Returns whether @p widget is a strict ancestor of this widget.
    [[nodiscard]] auto is_descendant_of(Widget const* widget) const -> bool;

    /// Returns whether @p widget is this widget or one of its ancestors.
    [[nodiscard]] auto is_descendant_of_or_same(Widget const* widget) const -> bool;

    /// Returns the rectangle in parent coordinates, or screen coordinates for a root.
    [[nodiscard]] auto geometry() const -> Rect;
    [[nodiscard]] auto pos() const -> Point;
    [[nodiscard]] auto size() const -> Size;
    [[nodiscard]] auto width() const -> int;
    [[nodiscard]] auto height() const -> int;

    /// Returns the installed layout, or nullptr. Merely owning a layout does not activate it.
    [[nodiscard]] auto layout() const -> Layout*;

    /// Installs a heap layout owned by this widget or currently parentless.
    /// Surviving staged widgets must be direct children without another manager.
    /// Installation requests deferred layout. Reinstalling the active layout succeeds.
    /// Null, occupied, foreign and incompatible candidates diagnose and return false
    /// with ownership unchanged. Use take_layout() before replacing a layout.
    [[nodiscard]] auto set_layout(Layout* candidate) -> bool;

    /// Transfers the active layout to the caller, or returns nullptr if absent.
    /// Items remain borrowed and retain their parent, visibility and geometry.
    /// Keep a detached executing layout alive until its callback returns.
    [[nodiscard]] auto take_layout() -> Layout*;

    /// Invalidates intrinsic hints immediately and coalesces negotiation before paint.
    /// Hidden or unregistered trees retain work until shown and registered.
    void update_geometry();

    /// Returns the preferred outer size. Overrides must include the widget's margins once.
    /// The base adds margins to the active layout hint (zero if absent), saturating at INT_MAX.
    /// Overrides must be observational and independent of assigned dimensions.
    /// @throws Any exception from layout measurement.
    [[nodiscard]] virtual auto size_hint() const -> Size;

    /// Suggests a minimum outer size with the same margin rules as size_hint().
    /// Neither hint constrains manual resizing.
    /// @throws Any exception from layout measurement.
    [[nodiscard]] virtual auto minimum_size_hint() const -> Size;

    /// Sets both sizing preferences without constraining manual geometry.
    /// Each invalid policy logs a fatal error and falls back to Preferred if execution
    /// continues. A change to the effective pair requests layout and repaint.
    void set_size_policy(SizePolicy horizontal, SizePolicy vertical);

    /// Returns the horizontal sizing preference, initially Preferred for a base Widget.
    [[nodiscard]] auto horizontal_size_policy() const -> SizePolicy;

    /// Returns the vertical sizing preference, initially Preferred for a base Widget.
    [[nodiscard]] auto vertical_size_policy() const -> SizePolicy;

    /// Returns the local rectangle with origin (0, 0).
    [[nodiscard]] auto rect() const -> Rect;

    /// Returns the configured margins, initially zero, even when they exceed the widget size.
    [[nodiscard]] auto contents_margins() const -> Margins;

    /// Negative margins log one fatal error per call and clamp to zero if execution continues.
    /// Effective changes request layout and repaint and leave manual child coordinates and clipping intact.
    void set_contents_margins(Margins margins);

    /// Sets the four margins in cells with the same rules as set_contents_margins(Margins).
    void set_contents_margins(int left, int top, int right, int bottom);

    /// Returns rect() inset by the margins in widget-local coordinates. Each axis
    /// can independently shrink to zero, with its origin bounded by the outer edge.
    [[nodiscard]] auto contents_rect() const -> Rect;

    /// Returns the rectangle in screen coordinates with the widget's own dimensions.
    /// The sum of ancestor offsets and the widget position saturates at the limits of int.
    [[nodiscard]] auto screen_rect() const -> Rect;

    /// Stores the new geometry and emits geometry_changed, then sends Move and Resize
    /// notifications in that order for the components that changed. An unchanged
    /// rectangle emits nothing. Negative dimensions log a fatal error and clamp to zero.
    ///
    /// After resize notifications, the current layout arranges locally shown children
    /// and resized descendants synchronously, before damage is queued. This includes
    /// hidden or unregistered hosts and zero extents. A move alone skips arrangement.
    /// A parent layout may later reassign manual geometry.
    /// Direct callbacks can initiate another update. Each notification carries the
    /// geometry change that produced it. Keep the widget alive through synchronous
    /// delivery, along with its owners and application. A nested pump can run
    /// deferred deletion before callbacks return. Conflicting active arrangements
    /// stop and retain work for a later pass.
    /// @throws Any exception from notifications or layout callbacks.
    auto set_geometry(Rect geometry) -> void;

    /// Changes the position while preserving the dimensions.
    /// @throws Any exception from synchronous notifications.
    auto move(Point pos) -> void;

    /// Changes the dimensions while preserving the position. As in set_geometry(),
    /// notifications precede synchronous arrangement and painting stays deferred.
    /// @throws Any exception from notifications or layout callbacks.
    auto resize(Size size) -> void;

    /// Returns the widget's own visibility flag, initially false.
    [[nodiscard]] auto visible() const -> bool;

    /// Returns the same local visibility as visible().
    [[nodiscard]] auto is_visible() const -> bool;

    /// Returns true when this widget and each widget ancestor are locally visible.
    /// Saved parent visibility applies through recursive teardown and is cleared
    /// when an explicit detach or reparent succeeds.
    [[nodiscard]] auto is_visible_to_root() const -> bool;

    /// Sets local visibility to true, with the registration rules of set_visible().
    auto show() -> bool;

    /// Sets local visibility to false.
    /// @throws Any exception from synchronous notifications.
    auto hide() -> void;

    /// Sets local visibility and returns true on success. Showing a root requires
    /// the active TUI application and registers it as the main widget, even when
    /// the root is already locally visible. A different registered main widget
    /// logs a fatal error and returns false before mutation.
    ///
    /// The local signal is emitted before effective visibility notifications. For
    /// each transition, Show visits pending ancestors before descendants and Hide
    /// visits pending descendants before ancestors, using ancestry at delivery.
    /// A synchronous visible_changed slot or event handler can start a separate
    /// transition whose notifications interleave with the enclosing transition.
    /// A nested transition supersedes any pending effective event for that widget.
    /// Use is_visible_to_root() to check the current effective visibility.
    /// If this subtree has focus, hiding moves or clears logical focus before
    /// committing the local flag. A FocusOut delivered before the commit sees
    /// this widget's old flag and can cancel the pending hide by calling show()
    /// on this widget. If focus notifications are already in progress, hiding
    /// commits and notifies synchronously. A later FocusOut sees the current
    /// flag, and show() then starts a new transition without restoring focus.
    /// @throws Any exception from synchronous notifications.
    auto set_visible(bool visible) -> bool;

    /// Returns this widget's local enabled flag, initially true.
    [[nodiscard]] auto is_enabled() const -> bool;

    /// Returns true when this widget and every widget ancestor are enabled,
    /// regardless of visibility or registration. A dying parent's last effective
    /// state applies until a successful detach or reparent.
    [[nodiscard]] auto is_enabled_to_root() const -> bool;

    /// Changes the local flag. An unchanged value does nothing. Disabled widgets
    /// still paint and participate in layout. Effective changes request a deferred
    /// repaint without invalidating size hints.
    ///
    /// If this subtree has focus, disabling moves or clears logical focus before
    /// committing the local flag. A FocusOut delivered before the commit sees
    /// this widget's old flag and can cancel the pending disable by calling
    /// set_enabled(true) on this widget. If focus notifications are already in
    /// progress, disabling commits and notifies synchronously. A later FocusOut
    /// sees the current flag, and enabling then starts a new transition without
    /// restoring focus.
    /// After committing the flag, emits enabled_changed, then synchronously sends
    /// EnabledChangeEvent to each effectively changed widget, including hidden ones.
    /// Disable visits descendants first and enable visits ancestors first, using
    /// current ancestry. Nested transitions can supersede pending notifications.
    /// Keep executing widgets, their owners and the application alive during callbacks.
    /// @throws Any exception from synchronous notifications. The committed state
    /// and repaint request survive an interrupted notification.
    void set_enabled(bool enabled);

    /// Returns this widget's own focus policy, initially NoFocus.
    [[nodiscard]] auto focus_policy() const -> FocusPolicy;

    /// NoFocus moves logical focus away from this widget before committing the
    /// policy. Focusable children remain eligible. A focus callback delivered
    /// before the commit can supersede the pending change. If focus notifications
    /// are already in progress, the policy commits before a delayed FocusOut.
    /// Invalid policies log a fatal error and normalize to NoFocus if logging returns.
    /// @throws Any exception from synchronous focus notifications.
    void set_focus_policy(FocusPolicy policy);

    /// Returns this widget's index for Tab traversal. The default is -1.
    [[nodiscard]] auto tab_index() const -> int;

    /// Ranks this widget in traversal of its registered main tree. Nonnegative
    /// indices come first in ascending order, with ownership preorder breaking
    /// ties. Use -1 for natural ownership preorder after all ranked entries.
    /// Values below -1 log a fatal error and normalize to -1 if logging returns.
    /// A change applies on the next traversal and leaves focus and layout intact.
    void set_tab_index(int index);

    /// Returns whether Application::set_focus_widget() accepted this request.
    /// Keep executing callbacks' receivers, owners and application alive.
    /// @throws Any exception from synchronous focus notifications.
    [[nodiscard]] auto set_focus() -> bool;

    /// Clears focus only if this widget holds it.
    /// @throws Any exception from synchronous focus notifications.
    void clear_focus();

    /// Reports logical focus, including changes made during focus callbacks.
    [[nodiscard]] auto has_focus() const -> bool;

    /// Requests an asynchronous repaint of rect() on the application thread.
    /// Requests coalesce. An update made during painting belongs to a later frame.
    void update();

    /// Requests a repaint of the visible part of a widget-local rectangle.
    /// Only damage inside the registered main tree, its ancestor clips and the viewport
    /// schedules a frame.
    void update(Rect local_rect);

    /// Returns true for a recognized event with the matching payload, independently
    /// of acceptance. Locally hidden or effectively disabled widgets recognize
    /// input but leave it ignored. Input is also suppressed during teardown
    /// of the widget or its ancestors.
    /// Direct delivery targets only this widget and performs no focus or Tab actions.
    /// Keep this widget, its owners and the Application alive through each callback.
    auto event(jb::core::Event& event) -> bool override;

    /// Emitted with the new parent-relative geometry before the move and resize events.
    jb::core::Signal<Rect> geometry_changed;

    /// Emitted when this widget's local visibility flag changes.
    jb::core::Signal<bool> visible_changed;

    /// Emitted only for a local change, even when an ancestor remains disabled.
    jb::core::Signal<bool> enabled_changed;

protected:

    /// Transfers ownership of a single heap-allocated private block to Object.
    /// Derive the block from priv::WidgetPrivate in <jb/tui/widget_priv.hpp>.
    /// The same Application lifetime and thread requirements apply to subclasses.
    /// Bind any owner back-reference only after this constructor returns.
    explicit Widget(priv::WidgetPrivate& data, Widget* parent = nullptr);

    virtual auto move_event(MoveEvent& event) -> void;
    virtual auto resize_event(ResizeEvent& event) -> void;
    virtual auto show_event(ShowEvent& event) -> void;
    virtual auto hide_event(HideEvent& event) -> void;

    /// Paint this widget in its local coordinates. The framework paints children afterward
    /// regardless of acceptance. Keep the widget and its owners alive through delivery.
    /// A nested event pump can process delete_later() before the callback returns.
    virtual auto paint_event(PaintEvent& event) -> void;

    /// Reports an effective enabled change. Acceptance cannot cancel the change.
    virtual auto enabled_change_event(EnabledChangeEvent& event) -> void;

    /// Reports acquisition or loss of keyboard focus. These notifications are non-cancellable.
    /// Keep the executing widget, its owners and the application alive through delivery.
    /// Destruction clears focus without a FocusOut into the dying subtree.
    virtual auto focus_in_event(FocusInEvent& event) -> void;
    virtual auto focus_out_event(FocusOutEvent& event) -> void;

    /// Override to handle input. Call accept() to consume it or ignore() to leave it unhandled.
    /// The default handlers do nothing.
    virtual auto key_press_event(KeyEvent& event) -> void;
    virtual auto key_release_event(KeyEvent& event) -> void;
    virtual auto mouse_press_event(MouseEvent& event) -> void;
    virtual auto mouse_release_event(MouseEvent& event) -> void;
    virtual auto mouse_move_event(MouseEvent& event) -> void;

private:

    friend class Layout;
    friend class Application;
    friend class priv::FocusExclusion;
    friend class priv::FocusOrder;
    friend class priv::MouseRoute;
    friend struct priv::LayoutNode;
    friend struct priv::PaintRecipient;
    class StateNotifications;

    [[nodiscard]] auto live_widget_child(jb::core::Object* owned_child) const -> Widget*;
    [[nodiscard]] auto in_dying_subtree() const -> bool;
    [[nodiscard]] auto accepts_direct_input() const -> bool;
    [[nodiscard]] auto evacuate_focus(FocusReason reason, priv::FocusExclusion*& pending) -> bool;

    void set_geometry_impl(Rect geometry, priv::LayoutPassContext* assignment);
    void invalidate_requirements();
    void invalidate_subtree() const;
    auto retain_layout() -> Widget*;
    void request_layout();
    void remove_membership();

    [[nodiscard]] auto displayed_region(Rect local_rect) const -> Rect;
    void               invalidate_change(Rect previous, bool full_if_main = false);
};

} // namespace jb::tui
