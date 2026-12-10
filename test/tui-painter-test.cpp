#include <jb/tui/painter.hpp>

#include "support/operational_log_capture.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/screen_buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <limits>
#include <type_traits>
#include <utility>

using jb::test::OperationalLogGuard;
using jb::tui::Cell;
using jb::tui::CellStyle;
using jb::tui::CellText;
using jb::tui::ColorKind;
using jb::tui::Painter;
using jb::tui::PainterStateGuard;
using jb::tui::Point;
using jb::tui::Rect;
using jb::tui::ScreenBuffer;

namespace {

constexpr CellStyle ink{
    .foreground = {.kind = ColorKind::Indexed, .index = 5}
};
constexpr Cell marker{.text = {.codepoint = U'.'}};
constexpr Cell wide{.text = {.codepoint = U'界'}, .style = ink, .width = 2};

void check_fatal(OperationalLogGuard const& logs)
{
    auto const records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().level == jb::core::LogLevel::Fatal);
}

} // namespace

TEST_CASE("Painter restores complete nested states in stack order", "[tui][painter]")
{
    static_assert(!std::is_copy_constructible_v<Painter>);
    static_assert(!std::is_copy_assignable_v<Painter>);

    ScreenBuffer buffer;
    buffer.clear({.width = 8, .height = 6}, {});
    Painter painter{buffer};
    CHECK(painter.style() == CellStyle{});
    CHECK(painter.translation() == Point{});
    CHECK(painter.clip_rect() == buffer.rect());

    painter.save();
    painter.set_style(ink);
    painter.translate({.x = 2, .y = 1});
    Rect const local{.x = -1, .y = 1, .width = 3, .height = 2};
    painter.intersect_clip_rect(local);
    {
        PainterStateGuard guard{painter};
        painter.set_style({});
        painter.translate({.x = -4, .y = 2});
        CHECK(painter.translation() == Point{.x = -2, .y = 3});
        CHECK(painter.clip_rect() == Rect{.x = 3, .y = -1, .width = 3, .height = 2});
        painter.intersect_clip_rect({});
        CHECK(painter.clip_rect().empty());
    }
    CHECK(painter.style() == ink);
    CHECK(painter.translation() == Point{.x = 2, .y = 1});
    CHECK(painter.clip_rect() == local);

    painter.restore();
    CHECK(painter.style() == CellStyle{});
    CHECK(painter.translation() == Point{});
    CHECK(painter.clip_rect() == buffer.rect());

    painter.set_style(ink);
    painter.set_translation({.x = 1});
    painter.intersect_clip_rect(local);
    OperationalLogGuard logs;
    painter.restore();
    check_fatal(logs);
    CHECK(painter.style() == ink);
    CHECK(painter.translation() == Point{.x = 1});
    CHECK(painter.clip_rect() == local);
}

TEST_CASE("Moving a PainterStateGuard transfers exactly one pending restore", "[tui][painter]")
{
    static_assert(!std::is_copy_constructible_v<PainterStateGuard>);
    static_assert(!std::is_copy_assignable_v<PainterStateGuard>);
    static_assert(std::is_nothrow_move_constructible_v<PainterStateGuard>);
    static_assert(std::is_nothrow_move_assignable_v<PainterStateGuard>);

    ScreenBuffer        buffer;
    Painter             first{buffer};
    Painter             second{buffer};
    OperationalLogGuard logs;
    {
        PainterStateGuard destination{second};
        second.translate({.x = 7});
        {
            PainterStateGuard source{first};
            first.translate({.x = 3});
            PainterStateGuard moved{std::move(source)};
            destination = std::move(moved);
            CHECK(second.translation() == Point{});
        }
        // Both moved-from guards have died while the transferred save is still active.
        CHECK(first.translation() == Point{.x = 3});
    }
    CHECK(first.translation() == Point{});
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter keeps intersections fixed on screen and empty clips stay empty", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 5, .height = 3}, marker);
    Painter painter{buffer};
    painter.set_translation({.x = -1, .y = -2});
    painter.intersect_clip_rect({.x = 0, .y = 3, .width = 4, .height = 8});
    painter.set_translation({.x = 1, .y = 1});
    REQUIRE(painter.clip_rect() == Rect{.x = -1, .y = 0, .width = 3, .height = 2});

    OperationalLogGuard logs;
    for (int y = -2; y <= 3; ++y) {
        for (int x = -2; x <= 5; ++x) {
            painter.draw_cell({.x = x, .y = y}, {});
        }
    }
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 5; ++x) {
            CHECK(buffer.cell_at({.x = x, .y = y}).text.codepoint == (y >= 1 && x < 3 ? U' ' : U'.'));
        }
    }

    for (auto rect : {
             Rect{},
             Rect{.width = -1, .height = 3},
             Rect{.width = 3, .height = -1},
             Rect{.x = 2, .width = 1, .height = 1}
    }) {
        PainterStateGuard guard{painter};
        painter.intersect_clip_rect(rect);
        painter.set_translation({});
        painter.intersect_clip_rect(buffer.rect());
        CHECK(painter.clip_rect().empty());
        painter.draw_cell({.y = 1}, marker);
        CHECK(buffer.cell_at({.y = 1}).text.codepoint == U' ');
    }
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter uses wide arithmetic before clipping or saturating coordinates", "[tui][painter]")
{
    constexpr auto low  = std::numeric_limits<int>::min();
    constexpr auto high = std::numeric_limits<int>::max();
    ScreenBuffer   buffer;
    buffer.clear({.width = 4, .height = 4}, marker);
    Painter             painter{buffer};
    OperationalLogGuard logs;

    painter.set_translation({.x = low, .y = high});
    painter.translate({.x = -1, .y = 1});
    CHECK(painter.translation() == Point{.x = low, .y = high});
    CHECK(painter.clip_rect() == Rect{.x = high, .y = -high, .width = 4, .height = 4});
    painter.draw_cell({.x = low, .y = high}, {});
    CHECK(buffer.cell_at({}).text.codepoint == U'.');

    // Both exclusive local edges exceed INT_MAX, but the overlap is on screen.
    painter.set_translation({.x = -high + 1, .y = -high + 1});
    painter.intersect_clip_rect({.x = high, .y = high, .width = 2, .height = 2});
    painter.draw_cell({.x = high, .y = high}, {});
    CHECK(buffer.cell_at({.x = 1, .y = 1}).text.codepoint == U' ');
    painter.set_translation({});
    CHECK(painter.clip_rect() == Rect{.x = 1, .y = 1, .width = 2, .height = 2});
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter draws resolved target-buffer cells and rejects invalid visible writes", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 3, .height = 1}, marker);
    Painter    painter{buffer};
    auto const id = buffer.store_cluster("界");
    Cell const cluster{
        .text  = {.kind = CellText::Kind::ClusterRef, .cluster_id = id},
        .style = ink,
        .width = 2
    };
    painter.draw_cell({}, cluster);
    auto const& leader = buffer.cell_at({});
    CHECK(leader.text.kind == CellText::Kind::ClusterRef);
    CHECK(buffer.cluster(leader.text.cluster_id) == "界");
    CHECK(leader.style == ink);
    CHECK(leader.width == 2);
    auto const& continuation = buffer.cell_at({.x = 1});
    CHECK(continuation.width == 0);
    CHECK(continuation.style == ink);

    painter.set_style(ink);
    painter.draw_cell({.x = 2}, marker);
    CHECK(buffer.cell_at({.x = 2}).style == CellStyle{});

    for (auto invalid : {
             continuation,
             Cell{.text = {.kind = CellText::Kind::ClusterRef, .cluster_id = id + 1}},
             Cell{.text = cluster.text, .width = 1},
             Cell{.text = {.codepoint = U'A'}, .width = 2}
    }) {
        OperationalLogGuard logs;
        painter.draw_cell({}, invalid);
        check_fatal(logs);
        CHECK(leader.text.cluster_id == id);
        CHECK(leader.width == 2);
        CHECK(continuation.width == 0);
    }
}

TEST_CASE("Painter clips new wide cells atomically and repairs old partners across the clip", "[tui][painter]")
{
    // Put the old pair in columns 1 and 2, then expose only one half.
    for (int visible_column : {1, 2}) {
        CAPTURE(visible_column);
        ScreenBuffer buffer;
        buffer.clear({.width = 4, .height = 1}, marker);
        Painter painter{buffer};
        painter.draw_cell({.x = 1}, wide);
        painter.intersect_clip_rect({.x = visible_column, .width = 1, .height = 1});
        OperationalLogGuard logs;

        Cell const replacement{.text = {.codepoint = U'海'}, .width = 2};
        painter.draw_cell({.x = 1}, replacement);
        CHECK(buffer.cell_at({.x = 1}).text.codepoint == U'界');
        CHECK(buffer.cell_at({.x = 2}).width == 0);

        painter.draw_cell({.x = visible_column}, marker);
        auto const& partner = buffer.cell_at({.x = visible_column == 1 ? 2 : 1});
        CHECK(buffer.cell_at({.x = visible_column}).text.codepoint == U'.');
        CHECK(partner.width == 1);
        CHECK(partner.text.codepoint == U' ');
        CHECK(partner.style == CellStyle{});
        CHECK(logs.capture->records().empty());
    }
}

TEST_CASE("Painter checks the current row bounds before handing a write to the buffer", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 3, .height = 2}, {});
    Painter painter{buffer};
    buffer.clear({.width = 2, .height = 1}, marker);

    OperationalLogGuard logs;
    painter.draw_cell({.x = 1}, wide);
    painter.draw_cell({.x = 2}, {});
    painter.draw_cell({.y = 1}, {});
    CHECK(buffer.cell_at({.x = 1}).text.codepoint == U'.');
    CHECK(logs.capture->records().empty());
}
