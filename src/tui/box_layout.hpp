#pragma once

#include <jb/tui/geometry.hpp>
#include <jb/tui/layout.hpp>

#include <cstdint>
#include <optional>

namespace jb::tui {
namespace priv {
struct BoxLayoutPrivate;
}

/// Direction of placement from the top left of the layout target.
enum class Orientation : std::uint8_t {
    Horizontal,
    Vertical
};

/// Arranges borrowed widgets and explicit spacers in insertion order, without implicit gaps.
/// Locally hidden widgets retain their geometry and contribute no size. Spacers always participate.
/// Surplus goes to explicit stretch first, then Expanding items, then other growable items.
/// Without a recipient it remains at the trailing edge. Shortages shrink widgets to their
/// nominal minima, then compress spacing, then compress even Fixed and Minimum widgets.
/// On the cross axis, Fixed items keep their preferred size if it fits. Others fill the target.
///
/// Follow Layout's Application lifetime and thread rules. A parent takes ownership only.
/// Activate with Widget::set_layout(). Effective changes invalidate hints immediately
/// and request deferred arrangement on a visible registered tree. Appending beyond
/// INT_MAX entries diagnoses and leaves the box unchanged.
class BoxLayout : public Layout {
public:
    /// An invalid orientation diagnoses and falls back to Horizontal.
    explicit BoxLayout(Orientation orientation, Widget* parent = nullptr);
    ~BoxLayout() override;

    [[nodiscard]] auto orientation() const -> Orientation;

    /// Changes the main axis without reordering entries. Invalid values fall back to Horizontal.
    void set_orientation(Orientation orientation);

    /// Borrows a widget without showing or reparenting it. While active, only unmanaged
    /// direct children are accepted. Staged entries are checked on installation.
    /// Returns false on rejected membership or capacity. Negative stretch diagnoses and
    /// becomes zero. A Fixed main-axis policy ignores the stored weight.
    [[nodiscard]] auto add_widget(Widget* widget, int stretch = 0) -> bool;

    /// Adds fixed main-axis spacing. Negative lengths diagnose and become zero.
    void add_spacing(int cells);

    /// Adds a flexible spacer with zero intrinsic size. Nonpositive weights diagnose and become one.
    void add_stretch(int stretch = 1);

    /// Removes only the registration, preserving widget ownership, visibility and geometry.
    /// Returns false if the widget is absent.
    [[nodiscard]] auto remove_widget(Widget* widget) -> bool;

    /// Removes the zero-based entry, including a spacer. Returns false outside [0, count()).
    [[nodiscard]] auto remove_at(int index) -> bool;

    /// Removes all entries without deleting or changing the widgets.
    void clear();

    /// Counts live widgets (including hidden ones) and all spacers, even zero-length spacing.
    [[nodiscard]] auto count() const -> int;

protected:
    /// Transfers a heap block derived from priv::BoxLayoutPrivate in box_layout_priv.hpp.
    /// Construct on the live TUI Application's thread with its loop current.
    explicit BoxLayout(priv::BoxLayoutPrivate& data, Widget* parent = nullptr);

    void               arrange(Rect rect) override;
    [[nodiscard]] auto compute_size_hints() const -> LayoutSizeHints override;

private:
    struct Measurement;

    void               prune_items() const;
    [[nodiscard]] auto can_append() const -> bool;
    [[nodiscard]] auto measure_items() const -> std::optional<Measurement>;
};

/// A box initially arranged from left to right.
class HBoxLayout : public BoxLayout {
public:
    explicit HBoxLayout(Widget* parent = nullptr)
        : BoxLayout(Orientation::Horizontal, parent)
    {}
};

/// A box initially arranged from top to bottom.
class VBoxLayout : public BoxLayout {
public:
    explicit VBoxLayout(Widget* parent = nullptr)
        : BoxLayout(Orientation::Vertical, parent)
    {}
};

} // namespace jb::tui
