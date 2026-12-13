#include "layout_geometry_priv.hpp"
#include "support/operational_log_capture.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/size_policy.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <numeric>
#include <span>
#include <vector>

using jb::tui::Margins;
using jb::tui::Rect;
using jb::tui::Size;
using jb::tui::SizePolicy;
using enum jb::tui::SizePolicy;
using jb::tui::priv::add_margins;
using jb::tui::priv::allocate_main_axis;
using jb::tui::priv::axis_requirements;
using jb::tui::priv::AxisItem;
using jb::tui::priv::AxisRequirements;
using jb::tui::priv::clip_layout_rect;
using jb::tui::priv::contents_rect;
using jb::tui::priv::cross_axis_extent;
using jb::tui::priv::distribute_cells;
using jb::tui::priv::normalize_margins;

namespace {

constexpr auto maximum = std::numeric_limits<int>::max();
constexpr auto minimum = std::numeric_limits<int>::min();

} // namespace

TEST_CASE("Layout margins preserve the local origin and saturate only outer hints", "[tui][layout]")
{
    Size const outer{.width = 10, .height = 7};
    CHECK(contents_rect(outer, {}) == Rect{.x = 0, .y = 0, .width = 10, .height = 7});
    CHECK(add_margins(outer, {}) == outer);

    Margins const margins{.left = 1, .top = 2, .right = 3, .bottom = 4};
    CHECK(contents_rect(outer, margins) == Rect{.x = 1, .y = 2, .width = 6, .height = 1});
    CHECK(add_margins({6, 1}, margins) == outer);
    CHECK(contents_rect({3, 2}, {5, 0, 1, 7}) == Rect{.x = 3, .y = 0, .width = 0, .height = 0});

    Margins const oversized{.left = maximum, .top = 1, .right = maximum, .bottom = 2};
    CHECK(normalize_margins(oversized) == oversized);
    CHECK(contents_rect(outer, oversized) == Rect{.x = 10, .y = 1, .width = 0, .height = 4});
    CHECK(add_margins({maximum, 4}, oversized) == Size{.width = maximum, .height = 7});
    CHECK(contents_rect(outer, {2, maximum, 3, maximum}) == Rect{.x = 2, .y = 7, .width = 5, .height = 0});
    CHECK(add_margins({1, maximum}, {2, maximum, 3, maximum}) == Size{.width = 6, .height = maximum});
}

TEST_CASE("Layout clipping keeps independent axes and computes wide edges", "[tui][layout]")
{
    Rect const bounds{.x = 3, .y = 4, .width = 10, .height = 5};
    CHECK(clip_layout_rect({0, 2, 9, 7}, bounds) == Rect{.x = 3, .y = 4, .width = 6, .height = 5});
    CHECK(clip_layout_rect({0, 2, 9, 7}, {3, 4, 0, 5}) == Rect{.x = 3, .y = 4, .width = 0, .height = 5});
    CHECK(clip_layout_rect({3, 4, 10, 0}, bounds) == Rect{.x = 3, .y = 4, .width = 10, .height = 0});
    CHECK(clip_layout_rect({8, 6, 0, 2}, bounds) == Rect{.x = 8, .y = 6, .width = 0, .height = 2});
    CHECK(clip_layout_rect({minimum, 5, maximum, 2}, bounds) == Rect{.x = 3, .y = 5, .width = 0, .height = 2});
    CHECK(clip_layout_rect({maximum - 1, 4, 10, 1}, bounds) == Rect{.x = 13, .y = 4, .width = 0, .height = 1});
    CHECK(clip_layout_rect({4, 6, maximum, maximum}, bounds) == Rect{.x = 4, .y = 6, .width = 9, .height = 3});
    CHECK(clip_layout_rect({maximum - 2, 1, maximum, 5}, {0, 0, maximum, 4}) ==
          Rect{.x = maximum - 2, .y = 1, .width = 2, .height = 3});
}

TEST_CASE("Layout normalizes invalid inputs after reporting programmer errors", "[tui][layout]")
{
    jb::test::OperationalLogGuard logs;

    SECTION("Negative margins produce one diagnostic and keep positive components")
    {
        CHECK(normalize_margins({minimum, 2, -3, 4}) == Margins{.left = 0, .top = 2, .right = 0, .bottom = 4});
    }
    SECTION("Negative extents leave the other axis intact")
    {
        CHECK(clip_layout_rect({1, 2, minimum, 3}, {0, 0, 8, 8}) == Rect{.x = 1, .y = 2, .width = 0, .height = 3});
    }
    SECTION("Negative minimum")
    {
        CHECK(axis_requirements(-1, 4, Preferred) == axis_requirements(0, 4, Preferred));
    }
    SECTION("Negative preferred hint")
    {
        CHECK(axis_requirements(3, -1, Preferred) == axis_requirements(3, 3, Preferred));
    }
    SECTION("Unknown policy")
    {
        CHECK(axis_requirements(2, 4, static_cast<SizePolicy>(255)) == axis_requirements(2, 4, Preferred));
    }
    SECTION("Negative widget stretch")
    {
        CHECK(AxisItem::for_widget(axis_requirements(0, 1, Preferred), -2).stretch == 0);
    }
    SECTION("Negative fixed spacing")
    {
        CHECK(AxisItem::fixed_spacing(-1).spacing == 0);
    }
    SECTION("Nonpositive stretch spacer")
    {
        CHECK(AxisItem::stretch_spacer(0).stretch == 1);
    }

    auto const records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().level == jb::core::LogLevel::Fatal);
}

TEST_CASE("Layout policies normalize each axis before measurement", "[tui][layout]")
{
    jb::test::OperationalLogGuard logs;
    CHECK(axis_requirements(2, 5, Fixed) ==
          AxisRequirements{.minimum = 5, .preferred = 5, .maximum = 5, .policy = Fixed});
    CHECK(axis_requirements(2, 5, Minimum) ==
          AxisRequirements{.minimum = 5, .preferred = 5, .maximum = maximum, .policy = Minimum});
    CHECK(axis_requirements(2, 5, Preferred) ==
          AxisRequirements{.minimum = 2, .preferred = 5, .maximum = maximum, .policy = Preferred});
    CHECK(axis_requirements(2, 5, Expanding) ==
          AxisRequirements{.minimum = 2, .preferred = 5, .maximum = maximum, .policy = Expanding});

    auto const first  = axis_requirements(1, 10, Preferred);
    auto const second = axis_requirements(1, 0, Preferred);
    CHECK(first.preferred + second.preferred == 11);
    for (auto policy : {Fixed, Minimum, Preferred, Expanding}) {
        auto const requirements = axis_requirements(2, 5, policy);
        CHECK(cross_axis_extent(requirements, 0) == 0);
        CHECK(cross_axis_extent(requirements, 1) == 1);
        CHECK(cross_axis_extent(requirements, 8) == (policy == Fixed ? 5 : 8));
    }
    CHECK(logs.capture->records().empty());
}

namespace {

auto widget(int minimum_hint, int preferred_hint, SizePolicy policy = Preferred, int stretch = 0) -> AxisItem
{
    return AxisItem::for_widget(axis_requirements(minimum_hint, preferred_hint, policy), stretch);
}

} // namespace

TEST_CASE("Main axis preserves spacing until widget minima need the cells", "[tui][layout]")
{
    std::array const items{widget(2, 8), AxisItem::fixed_spacing(1), widget(2, 4)};
    CHECK(allocate_main_axis(15, items) == std::vector{9, 1, 5});
    CHECK(allocate_main_axis(13, items) == std::vector{8, 1, 4});
    CHECK(allocate_main_axis(9, items) == std::vector{5, 1, 3});
    CHECK(allocate_main_axis(5, items) == std::vector{2, 1, 2});
    CHECK(allocate_main_axis(4, items) == std::vector{2, 0, 2});
    CHECK(allocate_main_axis(3, items) == std::vector{2, 0, 1});
    CHECK(allocate_main_axis(1, items) == std::vector{1, 0, 0});
    CHECK(allocate_main_axis(0, items) == std::vector{0, 0, 0});
}

TEST_CASE("Main axis selects exactly one surplus tier", "[tui][layout]")
{
    auto const stretched = widget(0, 2, Preferred, 1);
    CHECK(allocate_main_axis(12, std::array{stretched, widget(0, 2, Preferred, 3)}) == std::vector{4, 8});
    CHECK(allocate_main_axis(12, std::array{stretched, widget(0, 2, Fixed, 3)}) == std::vector{10, 2});

    auto const expanding = widget(0, 4, Expanding);
    CHECK(allocate_main_axis(13, std::array{widget(0, 4), expanding}) == std::vector{4, 9});
    CHECK(allocate_main_axis(13, std::array{widget(0, 4, Preferred, 1), expanding}) == std::vector{9, 4});
    CHECK(allocate_main_axis(13, std::array{widget(0, 4, Fixed, 1), expanding}) == std::vector{4, 9});
    CHECK(allocate_main_axis(10, std::array{stretched, AxisItem::stretch_spacer(3)}) == std::vector{4, 6});

    auto const one = widget(0, 1);
    CHECK(allocate_main_axis(5, std::array{one, one, one}) == std::vector{2, 2, 1});
    auto const fixed = widget(0, 3, Fixed);
    CHECK(allocate_main_axis(10, std::array{fixed, AxisItem::stretch_spacer(1)}) == std::vector{3, 7});
    CHECK(allocate_main_axis(8, std::array{widget(0, 2, Fixed), fixed}) == std::vector{2, 3});
}

TEST_CASE("Shortages ignore stretch and compress even rigid minima as a last resort", "[tui][layout]")
{
    std::array const items{widget(0, 4, Fixed),
                           widget(0, 4, Minimum),
                           widget(0, 4, Preferred, 9),
                           widget(0, 4, Expanding)};
    CHECK(allocate_main_axis(12, items) == std::vector{4, 4, 2, 2});
    CHECK(allocate_main_axis(4, items) == std::vector{2, 2, 0, 0});
    CHECK(allocate_main_axis(8, std::array{widget(0, 2, Minimum), widget(0, 2)}) == std::vector{4, 4});
}

TEST_CASE("Empty and spacer-only axes retain unused cells unless stretch absorbs them", "[tui][layout]")
{
    CHECK(allocate_main_axis(10, {}).empty());
    std::array const gaps{AxisItem::fixed_spacing(2), AxisItem::fixed_spacing(0), AxisItem::fixed_spacing(6)};
    CHECK(allocate_main_axis(10, gaps) == std::vector{2, 0, 6});
    CHECK(allocate_main_axis(4, gaps) == std::vector{1, 0, 3});
    std::array const stretch{AxisItem::stretch_spacer(1), AxisItem::stretch_spacer(2)};
    CHECK(allocate_main_axis(6, stretch) == std::vector{2, 4});
    CHECK(allocate_main_axis(3, std::array{widget(0, 0), widget(0, 0)}) == std::vector{2, 1});
}

namespace {

// Independent small-budget reference: scan every next quotient for each individual cell.
// Strict comparison keeps the earliest winner on ties. The test bounds keep products small.
auto sequential_shares(int budget, std::span<int const> weights) -> std::vector<int>
{
    std::vector<int> shares(weights.size());
    for (int cell = 0; cell < budget; ++cell) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < weights.size(); ++i) {
            if (weights[i] * (shares[best] + 1) > weights[best] * (shares[i] + 1)) {
                best = i;
            }
        }
        if (weights[best] == 0) {
            break;
        }
        ++shares[best];
    }
    return shares;
}

} // namespace

TEST_CASE("Seeded distribution agrees with sequential highest averages", "[tui][layout]")
{
    CHECK(distribute_cells(7, {}).empty());
    CHECK(distribute_cells(3, std::array{1, 3, 3}) == std::vector{0, 2, 1});
    CHECK(distribute_cells(4, std::array{1, 3, 3}) == std::vector{0, 2, 2});
    CHECK(distribute_cells(5, std::array{1, 3, 3}) == std::vector{1, 2, 2});
    CHECK(distribute_cells(6, std::array{1, 1, 7}) == std::vector{0, 0, 6});

    // Enumerate all four-entry weight vectors with components 0 through 4.
    for (int code = 0; code < 5 * 5 * 5 * 5; ++code) {
        std::array<int, 4> weights{};
        int                digits = code;
        for (auto& weight : weights) {
            weight  = digits % 5;
            digits /= 5;
        }

        auto const       total = std::accumulate(weights.begin(), weights.end(), 0);
        std::vector<int> previous(weights.size());
        for (int budget = 0; budget <= 20; ++budget) {
            CAPTURE(weights, budget);
            auto const shares = distribute_cells(budget, weights);
            REQUIRE(shares == sequential_shares(budget, weights));
            CHECK(std::accumulate(shares.begin(), shares.end(), 0) == (total == 0 ? 0 : budget));

            for (std::size_t i = 0; i < weights.size(); ++i) {
                CHECK(shares[i] >= previous[i]);
                if (weights[i] == 0 || budget <= total) {
                    CHECK(shares[i] <= weights[i]);
                }
            }
            previous = shares;
        }
    }
}

TEST_CASE("Increasing space never shrinks an item across allocation boundaries", "[tui][layout]")
{
    std::array const items{widget(1, 5),
                           AxisItem::fixed_spacing(3),
                           widget(3, 7, Expanding),
                           AxisItem::stretch_spacer(3),
                           AxisItem::fixed_spacing(1),
                           widget(3, 6, Preferred, 1)};
    std::vector<int> previous(items.size());
    for (int available = 0; available <= 50; ++available) {
        CAPTURE(available);
        auto const extents = allocate_main_axis(available, items);
        REQUIRE(extents.size() == items.size());
        int cursor = 0;
        for (std::size_t i = 0; i < items.size(); ++i) {
            CHECK(extents[i] >= previous[i]);
            cursor += extents[i];
            CHECK(cursor <= available);
        }
        CHECK(cursor == available);
        previous = extents;
    }
}

TEST_CASE("Large budgets and unsaturated totals retain exact cell counts", "[tui][layout]")
{
    std::vector const halves{1073741824, 1073741823};
    CHECK(distribute_cells(maximum, std::array{1, 1}) == halves);
    CHECK(distribute_cells(maximum, std::array{maximum, maximum}) == halves);
    CHECK(distribute_cells(maximum, std::array{0, maximum}) == std::vector{0, maximum});

    // The next quotients differ by one in the cross products. A floating-point tie
    // would incorrectly award the last cell to the earlier entry.
    CHECK(distribute_cells(maximum - 1, std::array{maximum - 2, maximum}) == std::vector{1073741822, 1073741824});

    auto const flexible = widget(0, maximum);
    auto const fixed    = widget(0, maximum, Fixed);
    auto const gap      = AxisItem::fixed_spacing(maximum);
    CHECK(allocate_main_axis(maximum, std::array{flexible, flexible}) == halves);
    CHECK(allocate_main_axis(maximum, std::array{fixed, fixed}) == halves);
    CHECK(allocate_main_axis(maximum, std::array{gap, gap}) == halves);
    CHECK(allocate_main_axis(maximum, std::array{fixed, gap}) == std::vector{maximum, 0});
    CHECK(allocate_main_axis(maximum, std::array{widget(0, 0), widget(0, 0)}) == halves);
}
