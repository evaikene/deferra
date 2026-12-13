#include "box_layout.hpp"

#include "box_layout_priv.hpp"
#include "layout_geometry_priv.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/layout.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace jb::tui {
using priv::AxisItem;
using priv::BoxItem;
using priv::BoxItemKind;
using priv::BoxLayoutPrivate;

namespace {

constexpr auto max_extent = std::numeric_limits<int>::max();

auto normalized(Orientation orientation) -> Orientation
{
    if (orientation == Orientation::Vertical || orientation == Orientation::Horizontal) {
        return orientation;
    }
    jb::core::log_fatal("BoxLayout: unknown orientation");
    return Orientation::Horizontal;
}

} // namespace

BoxLayout::BoxLayout(Orientation orientation, Widget* parent)
    : BoxLayout(*new BoxLayoutPrivate{orientation}, parent)
{}

BoxLayout::BoxLayout(BoxLayoutPrivate& data, Widget* parent)
    : Layout(data, parent)
{
    data.orientation = normalized(data.orientation);
}

BoxLayout::~BoxLayout() = default;

auto BoxLayout::orientation() const -> Orientation
{
    return d_ptr<BoxLayoutPrivate>()->orientation;
}

void BoxLayout::set_orientation(Orientation orientation)
{
    auto const effective = normalized(orientation);
    auto*      data      = d_ptr<BoxLayoutPrivate>();
    if (data->orientation != effective) {
        data->orientation = effective;
        invalidate();
    }
}

void BoxLayout::prune_items() const
{
    auto*      data    = d_ptr<BoxLayoutPrivate>();
    auto const expired = [this](WidgetRegistration const& entry) { return !registered_widget(entry); };
    auto const removed = std::erase_if(data->items, [&](BoxItem const& item) {
        return item.registration && expired(item.registration);
    });

    // Active widgets unregister on teardown. A dormant box must also release
    // the registry's references, without invalidating for already absent items.
    if (removed > 0 && !widget()) {
        std::erase_if(data->registrations, expired);
    }
}

auto BoxLayout::count() const -> int
{
    prune_items();
    return static_cast<int>(d_ptr<BoxLayoutPrivate>()->items.size());
}

auto BoxLayout::can_append() const -> bool
{
    // Only prune for capacity when stale entries could cause a false rejection.
    if (d_ptr<BoxLayoutPrivate>()->items.size() >= max_extent && count() == max_extent) {
        jb::core::log_fatal("BoxLayout: too many entries");
        return false;
    }
    return true;
}

auto BoxLayout::add_widget(Widget* widget, int stretch) -> bool
{
    if (!can_append()) {
        return false;
    }
    if (stretch < 0) {
        jb::core::log_fatal("BoxLayout: widget stretch must be nonnegative");
        stretch = 0;
    }

    auto entry = register_widget(widget);
    if (!entry) {
        return false;
    }
    d_ptr<BoxLayoutPrivate>()->items.push_back(
        {.kind = BoxItemKind::Widget, .registration = std::move(entry), .value = stretch});
    return true;
}

void BoxLayout::add_spacing(int cells)
{
    if (can_append()) {
        auto const spacing = AxisItem::fixed_spacing(cells);
        d_ptr<BoxLayoutPrivate>()->items.push_back({.kind = BoxItemKind::Spacing, .value = spacing.spacing});
        invalidate();
    }
}

void BoxLayout::add_stretch(int stretch)
{
    if (can_append()) {
        auto const spacer = AxisItem::stretch_spacer(stretch);
        d_ptr<BoxLayoutPrivate>()->items.push_back({.kind = BoxItemKind::Stretch, .value = spacer.stretch});
        invalidate();
    }
}

auto BoxLayout::remove_widget(Widget* widget) -> bool
{
    prune_items();
    auto&      items = d_ptr<BoxLayoutPrivate>()->items;
    auto const found = std::ranges::find_if(items, [&](BoxItem const& item) {
        return item.registration && registered_widget(item.registration) == widget;
    });
    if (found == items.end()) {
        return false;
    }

    auto entry = found->registration;
    items.erase(found);
    unregister_widget(entry);
    return true;
}

auto BoxLayout::remove_at(int index) -> bool
{
    if (index < 0 || index >= count()) {
        return false;
    }

    auto& items = d_ptr<BoxLayoutPrivate>()->items;
    auto  entry = items[index].registration;
    items.erase(items.begin() + index);
    if (entry) {
        unregister_widget(entry);
    }
    else {
        invalidate();
    }
    return true;
}

void BoxLayout::clear()
{
    prune_items();
    auto& items = d_ptr<BoxLayoutPrivate>()->items;
    if (items.empty()) {
        return;
    }

    // Unregistration already invalidates the box. A spacer-only box needs an explicit change.
    bool removed_widget = false;
    for (auto const& item : std::exchange(items, {})) {
        if (item.registration) {
            unregister_widget(item.registration);
            removed_widget = true;
        }
    }
    if (!removed_widget) {
        invalidate();
    }
}

struct BoxLayout::Measurement {
    struct Item {
        AxisItem               main;
        priv::AxisRequirements cross{};
        WidgetRegistration     registration;
        Rect                   target{};
    };

    bool              horizontal;
    std::vector<Item> items;

    auto size(std::int64_t main, int cross) const -> Size
    {
        auto const extent = static_cast<int>(std::min<std::int64_t>(main, max_extent));
        return horizontal ? Size{.width = extent, .height = cross} : Size{.width = cross, .height = extent};
    }

    void plan(Rect rect);
};

auto BoxLayout::measure_items() const -> std::optional<Measurement>
{
    prune_items();

    // Copy both order and orientation before the first virtual hint query.
    auto const  snapshot = d_ptr<BoxLayoutPrivate>()->items;
    Measurement result{.horizontal = orientation() == Orientation::Horizontal, .items = {}};
    result.items.reserve(snapshot.size());
    for (auto const& item : snapshot) {
        if (item.kind == BoxItemKind::Spacing) {
            result.items.push_back({.main = AxisItem::fixed_spacing(item.value)});
            continue;
        }
        if (item.kind == BoxItemKind::Stretch) {
            result.items.push_back({.main = AxisItem::stretch_spacer(item.value)});
            continue;
        }

        auto const measured = measure_widget(item.registration);
        if (measured.status == WidgetMeasureStatus::Aborted) {
            return std::nullopt;
        }
        if (measured.status == WidgetMeasureStatus::Excluded) {
            continue;
        }

        auto const& metrics = measured.metrics;
        auto const  horizontal =
            priv::axis_requirements(metrics.minimum.width, metrics.preferred.width, metrics.horizontal_policy);
        auto const vertical =
            priv::axis_requirements(metrics.minimum.height, metrics.preferred.height, metrics.vertical_policy);
        result.items.push_back({.main  = AxisItem::for_widget(result.horizontal ? horizontal : vertical, item.value),
                                .cross = result.horizontal ? vertical : horizontal,
                                .registration = item.registration});
    }
    return result;
}

auto BoxLayout::compute_size_hints() const -> LayoutSizeHints
{
    auto const measured = measure_items();
    if (!measured) {
        return {};
    }

    // Child hints already include their margins. Keep the main sums exact until publication.
    std::int64_t preferred       = 0;
    std::int64_t minimum         = 0;
    int          preferred_cross = 0;
    int          minimum_cross   = 0;
    for (auto const& item : measured->items) {
        preferred       += item.main.widget.preferred + item.main.spacing;
        minimum         += item.main.widget.minimum + item.main.spacing;
        preferred_cross  = std::max(preferred_cross, item.cross.preferred);
        minimum_cross    = std::max(minimum_cross, item.cross.minimum);
    }
    return {.preferred = measured->size(preferred, preferred_cross), .minimum = measured->size(minimum, minimum_cross)};
}

void BoxLayout::Measurement::plan(Rect rect)
{
    std::vector<AxisItem> axis;
    axis.reserve(items.size());
    for (auto const& item : items) {
        axis.push_back(item.main);
    }
    auto const extents = priv::allocate_main_axis(horizontal ? rect.width : rect.height, axis);

    // Clipping and allocation bound every edge. An empty cross axis still permits main-axis placement.
    std::int64_t cursor = horizontal ? rect.x : rect.y;
    for (std::size_t i = 0; i < items.size(); ++i) {
        auto& item = items[i];
        if (item.registration) {
            auto const cross    = priv::cross_axis_extent(item.cross, horizontal ? rect.height : rect.width);
            auto const position = static_cast<int>(cursor);
            item.target         = horizontal ? Rect{.x = position, .y = rect.y, .width = extents[i], .height = cross}
                                             : Rect{.x = rect.x, .y = position, .width = cross, .height = extents[i]};
        }
        cursor += extents[i];
    }
}

void BoxLayout::arrange(Rect rect)
{
    auto measured = measure_items();
    if (!measured) {
        return;
    }
    measured->plan(rect);

    // Synchronous geometry callbacks can invalidate every remaining assignment.
    for (auto const& item : measured->items) {
        if (item.registration && !apply_widget_geometry(item.registration, item.target)) {
            return;
        }
    }
}

} // namespace jb::tui
