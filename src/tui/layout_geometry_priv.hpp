#pragma once

#include <jb/tui/geometry.hpp>
#include <jb/tui/size_policy.hpp>

#include <span>
#include <vector>

namespace jb::tui::priv {

[[nodiscard]] auto normalize_margins(Margins margins) -> Margins;
[[nodiscard]] auto normalize_size_policy(SizePolicy policy) -> SizePolicy;

// Sizes and stored margins are nonnegative. Only the returned outer hint saturates.
[[nodiscard]] auto add_margins(Size intrinsic, Margins margins) -> Size;
[[nodiscard]] auto contents_rect(Size outer, Margins margins) -> Rect;

// The bounds are widget-local with representable exclusive edges. Preserve each axis independently.
[[nodiscard]] auto clip_layout_rect(Rect requested, Rect bounds) -> Rect;

struct AxisRequirements {
    int        minimum   = 0;
    int        preferred = 0;
    int        maximum   = 0;
    SizePolicy policy    = SizePolicy::Fixed;

    auto operator==(AxisRequirements const&) const -> bool = default;
};

[[nodiscard]] auto axis_requirements(int minimum, int preferred, SizePolicy policy) -> AxisRequirements;
[[nodiscard]] auto cross_axis_extent(AxisRequirements requirements, int available) -> int;

// Spacers have no widget requirements. A stretch spacer contributes only an explicit weight.
struct AxisItem {
    AxisRequirements widget{};
    int              spacing = 0;
    int              stretch = 0;

    static auto for_widget(AxisRequirements requirements, int stretch = 0) -> AxisItem;
    static auto fixed_spacing(int cells) -> AxisItem;
    static auto stretch_spacer(int weight) -> AxisItem;
};

// Inputs are nonnegative with at most INT_MAX entries. Results follow original item order.
[[nodiscard]] auto distribute_cells(int budget, std::span<int const> weights) -> std::vector<int>;
[[nodiscard]] auto allocate_main_axis(int available, std::span<AxisItem const> items) -> std::vector<int>;

} // namespace jb::tui::priv
