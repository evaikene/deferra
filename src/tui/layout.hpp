#pragma once

#include <jb/core/object.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/size_policy.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace jb::tui {

class Widget;

/// Intrinsic requirements in cells, excluding the host's own margins.
struct LayoutSizeHints {
    Size preferred{};
    Size minimum{};
};

namespace priv {
struct LayoutPrivate;
struct LayoutWidgetRegistration;
struct LayoutNode;
struct LayoutPassContext;
enum class LayoutResult : std::uint8_t;
} // namespace priv

/// Arranges borrowed direct children of one Widget. Construct, use and destroy
/// every layout on the thread of a live TUI Application, even while inactive
/// or detached. Construct with the application's event loop current and keep
/// that affinity for life. Construction on another loop, or construction or
/// destruction outside this lifetime or thread, terminates the process.
/// Measurement and arrangement require no event pump.
/// Install explicitly with Widget::set_layout(). Registration never changes
/// a child's ownership, visibility or geometry. Keep executing receivers,
/// their owners and the application alive until synchronous calls return.
/// A nested event pump can process delete_later() before that point.
class Layout : public jb::core::Object {
public:
    /// A parent takes ownership of a heap layout without activating it.
    explicit Layout(Widget* parent = nullptr);
    ~Layout() override;

    /// Returns the owning Widget, including for an inactive layout.
    [[nodiscard]] auto parent_widget() const -> Widget*;

    /// Returns the active host or nullptr while detached or inactive.
    [[nodiscard]] auto widget() const -> Widget*;

    /// Synchronously arranges this installed layout within the host's contents.
    /// Each axis clips independently. Negative extents diagnose and clamp to zero.
    /// A clean repeated target does nothing. Resized child layouts run on a later pass.
    /// Inactive or recursive calls are programming errors.
    /// @throws Any exception from arrangement or synchronous widget callbacks.
    void set_geometry(Rect rect);

    /// Returns the preferred size. The pair is cached only while active.
    /// A recursive or interrupted computation yields no cached result.
    /// @throws Any exception from measurement callbacks.
    [[nodiscard]] auto size_hint() const -> Size;

    /// Returns the minimum from the same computation as size_hint().
    /// @throws Any exception from measurement callbacks.
    [[nodiscard]] auto minimum_size_hint() const -> Size;

    /// Call after changing custom requirements. Clears cached hints immediately
    /// and requests deferred layout and repaint for a visible registered host.
    void invalidate();

protected:
    /// Transfers one heap block derived from priv::LayoutPrivate in layout_priv.hpp.
    /// The same Application lifetime and thread requirements apply to subclasses.
    explicit Layout(priv::LayoutPrivate& data, Widget* parent = nullptr);

    /// Handles own metadata only. Pass them only to the layout that created them.
    using WidgetRegistration = std::shared_ptr<priv::LayoutWidgetRegistration>;

    struct WidgetMetrics {
        Size       preferred{};
        Size       minimum{};
        SizePolicy horizontal_policy = SizePolicy::Preferred;
        SizePolicy vertical_policy   = SizePolicy::Preferred;
    };
    enum class WidgetMeasureStatus : std::uint8_t {
        Measured,
        Excluded,
        Aborted
    };

    struct WidgetMeasurement {
        WidgetMeasureStatus status = WidgetMeasureStatus::Aborted;
        WidgetMetrics       metrics{};
    };

    /// Stages a unique same-thread widget. Active layouts require an unmanaged
    /// direct child. Returns an empty handle on diagnosed rejection.
    [[nodiscard]] auto register_widget(Widget* item) -> WidgetRegistration;

    /// Removes membership and invalidates requirements. Repeated removal is harmless.
    void unregister_widget(WidgetRegistration const& entry);

    /// Returns a snapshot of live registrations in insertion order, including hidden items.
    [[nodiscard]] auto registered_widgets() const -> std::vector<WidgetRegistration>;

    /// Borrows a live item for immediate inspection only. Never retain it across callbacks.
    [[nodiscard]] auto registered_widget(WidgetRegistration const& entry) const -> Widget*;

    /// Reads public virtual hints and policies. Skip excluded items, stop on Aborted.
    /// Only Measured carries usable metrics.
    /// @throws Any exception from measurement callbacks.
    [[nodiscard]] auto measure_widget(WidgetRegistration const& entry) const -> WidgetMeasurement;

    /// During arrange(), assign a locally shown item within the target. Stop on false,
    /// including when synchronous callbacks have invalidated the remaining plan.
    /// @throws Any exception from geometry notifications or descendant arrangement.
    [[nodiscard]] auto apply_widget_geometry(WidgetRegistration const& entry, Rect rect) -> bool;

    /// Plan from a snapshot before assigning through apply_widget_geometry().
    virtual void arrange(Rect rect) = 0;

    /// Measure both hints without pumping events or changing the tree or requirements.
    [[nodiscard]] virtual auto compute_size_hints() const -> LayoutSizeHints = 0;

private:
    friend class Widget;
    friend struct priv::LayoutNode;
    using jb::core::Object::set_parent;

    auto owns(WidgetRegistration const& entry) const -> bool;
    auto valid_item(Widget& item) const -> bool;
    void detach();
    void invalidate_bounds();
    void invalidate_hints();
    void fail_measurement(priv::LayoutResult cause) const;
    auto ensure_hints() const -> LayoutSizeHints;
    auto apply(priv::LayoutPassContext context) -> priv::LayoutResult;
};

} // namespace jb::tui
