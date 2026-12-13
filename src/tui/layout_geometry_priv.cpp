#include "layout_geometry_priv.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/size_policy.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <queue>
#include <span>
#include <vector>

namespace jb::tui::priv {
namespace {

constexpr auto max_extent = std::numeric_limits<int>::max();

struct Interval {
    int origin;
    int extent;
};

auto clip_axis(int origin, int extent, int bound_origin, int bound_extent) -> Interval
{
    auto const bound_end = std::int64_t{bound_origin} + bound_extent;
    auto const start     = std::clamp<std::int64_t>(origin, bound_origin, bound_end);
    auto const end       = std::min(std::int64_t{origin} + extent, bound_end);
    return {.origin = static_cast<int>(start), .extent = static_cast<int>(std::max<std::int64_t>(0, end - start))};
}

} // namespace

auto normalize_margins(Margins margins) -> Margins
{
    if (margins.left < 0 || margins.top < 0 || margins.right < 0 || margins.bottom < 0) {
        jb::core::log_fatal("Layout: contents margins must be nonnegative");
        margins.left   = std::max(0, margins.left);
        margins.top    = std::max(0, margins.top);
        margins.right  = std::max(0, margins.right);
        margins.bottom = std::max(0, margins.bottom);
    }
    return margins;
}

auto add_margins(Size intrinsic, Margins margins) -> Size
{
    auto const width  = std::int64_t{intrinsic.width} + margins.left + margins.right;
    auto const height = std::int64_t{intrinsic.height} + margins.top + margins.bottom;
    return {.width  = static_cast<int>(std::min<std::int64_t>(width, max_extent)),
            .height = static_cast<int>(std::min<std::int64_t>(height, max_extent))};
}

auto contents_rect(Size outer, Margins margins) -> Rect
{
    // An oversized leading margin leaves the empty content origin on the outer edge.
    auto const width  = std::int64_t{outer.width} - margins.left - margins.right;
    auto const height = std::int64_t{outer.height} - margins.top - margins.bottom;
    return {.x      = std::min(margins.left, outer.width),
            .y      = std::min(margins.top, outer.height),
            .width  = static_cast<int>(std::max<std::int64_t>(0, width)),
            .height = static_cast<int>(std::max<std::int64_t>(0, height))};
}

auto clip_layout_rect(Rect requested, Rect bounds) -> Rect
{
    if (requested.width < 0 || requested.height < 0) {
        jb::core::log_fatal("Layout: dimensions must be nonnegative");
        requested.width  = std::max(0, requested.width);
        requested.height = std::max(0, requested.height);
    }

    auto const horizontal = clip_axis(requested.x, requested.width, bounds.x, bounds.width);
    auto const vertical   = clip_axis(requested.y, requested.height, bounds.y, bounds.height);
    return {.x = horizontal.origin, .y = vertical.origin, .width = horizontal.extent, .height = vertical.extent};
}

auto normalize_size_policy(SizePolicy policy) -> SizePolicy
{
    switch (policy) {
        case SizePolicy::Fixed:
        case SizePolicy::Minimum:
        case SizePolicy::Preferred:
        case SizePolicy::Expanding:
            return policy;
    }

    jb::core::log_fatal("Layout: unknown size policy");
    return SizePolicy::Preferred;
}

auto axis_requirements(int minimum, int preferred, SizePolicy policy) -> AxisRequirements
{
    if (minimum < 0 || preferred < 0) {
        jb::core::log_fatal("Layout: size hints must be nonnegative");
        minimum = std::max(0, minimum);
    }

    // Promote each child's preferred hint before aggregating, even for zero-width text.
    preferred = std::max(minimum, preferred);
    policy    = normalize_size_policy(policy);
    if (policy == SizePolicy::Fixed || policy == SizePolicy::Minimum) {
        minimum = preferred;
    }
    return {.minimum   = minimum,
            .preferred = preferred,
            .maximum   = policy == SizePolicy::Fixed ? preferred : max_extent,
            .policy    = policy};
}

auto cross_axis_extent(AxisRequirements requirements, int available) -> int
{
    return std::min(requirements.maximum, available);
}

auto AxisItem::for_widget(AxisRequirements requirements, int stretch) -> AxisItem
{
    if (stretch < 0) {
        jb::core::log_fatal("Layout: widget stretch must be nonnegative");
        stretch = 0;
    }

    // Only the allocation snapshot ignores Fixed stretch. The layout retains the original weight.
    return {.widget = requirements, .stretch = requirements.policy == SizePolicy::Fixed ? 0 : stretch};
}

auto AxisItem::fixed_spacing(int cells) -> AxisItem
{
    if (cells < 0) {
        jb::core::log_fatal("Layout: fixed spacing must be nonnegative");
        cells = 0;
    }
    return {.spacing = cells};
}

auto AxisItem::stretch_spacer(int weight) -> AxisItem
{
    if (weight <= 0) {
        jb::core::log_fatal("Layout: spacer stretch must be positive");
        weight = 1;
    }
    return {.stretch = weight};
}

namespace {

struct Candidate {
    int          weight;
    std::int64_t denominator;
    std::size_t  ordinal;

    // Compare exact next quotients. The largest product is INT_MAX * (INT_MAX + 1).
    auto operator<(Candidate const& other) const -> bool
    {
        auto const left  = weight * other.denominator;
        auto const right = other.weight * denominator;
        if (left == right) {
            return ordinal > other.ordinal;
        }
        return left < right;
    }
};

} // namespace

auto distribute_cells(int budget, std::span<int const> weights) -> std::vector<int>
{
    std::vector<int> shares(weights.size());
    auto const       total = std::accumulate(weights.begin(), weights.end(), std::int64_t{0});
    if (budget == 0 || total == 0) {
        return shares;
    }

    // Each floor counts the quotients w/k >= total/budget. Rounding down leaves fewer
    // cells than positive weights, so the heap work stays bounded even at INT_MAX.
    int                            remaining = budget;
    std::priority_queue<Candidate> candidates;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if (weights[i] == 0) {
            continue;
        }

        shares[i]  = static_cast<int>(std::int64_t{budget} * weights[i] / total);
        remaining -= shares[i];
        candidates.push({.weight = weights[i], .denominator = std::int64_t{shares[i]} + 1, .ordinal = i});
    }

    // Only the winner's priority changes. Keep heap keys independent of the mutable result.
    while (remaining > 0) {
        auto winner = candidates.top();
        candidates.pop();
        ++shares[winner.ordinal];
        ++winner.denominator;
        candidates.push(winner);
        --remaining;
    }
    return shares;
}

namespace {

enum class SurplusTier : std::uint8_t {
    ExplicitStretch,
    Expanding,
    Growable
};

auto surplus_tier(std::span<AxisItem const> items) -> SurplusTier
{
    auto tier = SurplusTier::Growable;
    for (auto const& item : items) {
        if (item.stretch > 0) {
            return SurplusTier::ExplicitStretch;
        }
        if (item.widget.policy == SizePolicy::Expanding) {
            tier = SurplusTier::Expanding;
        }
    }
    return tier;
}

auto surplus_weight(AxisItem const& item, SurplusTier tier) -> int
{
    if (tier == SurplusTier::ExplicitStretch) {
        return item.stretch;
    }
    if (tier == SurplusTier::Expanding) {
        return item.widget.policy == SizePolicy::Expanding ? 1 : 0;
    }
    // Fixed widgets and fixed spacers leave the excess at the trailing edge.
    return item.widget.policy == SizePolicy::Fixed ? 0 : 1;
}

} // namespace

auto allocate_main_axis(int available, std::span<AxisItem const> items) -> std::vector<int>
{
    // Use exact totals for feasibility. Even INT_MAX entries of INT_MAX cells fit in int64_t.
    std::int64_t minimum   = 0;
    std::int64_t preferred = 0;
    std::int64_t spacing   = 0;
    for (auto const& item : items) {
        minimum   += item.widget.minimum;
        preferred += item.widget.preferred;
        spacing   += item.spacing;
    }

    // Each case reserves what fits, then shares only the remaining budget.
    // During shortages the weights are capacities. Until all are filled, an unfilled
    // entry has next quotient >= 1 and always beats a full entry's quotient < 1.
    std::vector<int> reserved(items.size());
    std::vector<int> weights(items.size());
    int              budget = available;
    if (available >= preferred + spacing) {
        auto const tier  = surplus_tier(items);
        budget          -= static_cast<int>(preferred + spacing);
        for (std::size_t i = 0; i < items.size(); ++i) {
            reserved[i] = items[i].widget.preferred + items[i].spacing;
            weights[i]  = surplus_weight(items[i], tier);
        }
    }
    else if (available >= minimum + spacing) {
        // Preserve spacing and shrink only the flexible part of each widget.
        budget -= static_cast<int>(minimum + spacing);
        for (std::size_t i = 0; i < items.size(); ++i) {
            reserved[i] = items[i].widget.minimum + items[i].spacing;
            weights[i]  = items[i].widget.preferred - items[i].widget.minimum;
        }
    }
    else if (available >= minimum) {
        // Compress spacing before violating any widget minimum.
        budget -= static_cast<int>(minimum);
        for (std::size_t i = 0; i < items.size(); ++i) {
            reserved[i] = items[i].widget.minimum;
            weights[i]  = items[i].spacing;
        }
    }
    else {
        // Emergency compression applies even to Fixed and Minimum widgets.
        for (std::size_t i = 0; i < items.size(); ++i) {
            weights[i] = items[i].widget.minimum;
        }
    }

    auto extents = distribute_cells(budget, weights);
    for (std::size_t i = 0; i < items.size(); ++i) {
        extents[i] += reserved[i];
    }
    return extents;
}

} // namespace jb::tui::priv
