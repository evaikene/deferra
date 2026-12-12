#include <jb/tui/painter.hpp>

#include "support/operational_log_capture.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/screen_buffer.hpp>
#include <jb/tui/text.hpp>

#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <limits>
#include <string_view>
#include <type_traits>
#include <utility>

using jb::test::OperationalLogGuard;
using jb::tui::AlignBottom;
using jb::tui::AlignHCenter;
using jb::tui::AlignLeft;
using jb::tui::Alignment;
using jb::tui::AlignRight;
using jb::tui::AlignTop;
using jb::tui::AlignVCenter;
using jb::tui::BoxChars;
using jb::tui::BoxStyle;
using jb::tui::Cell;
using jb::tui::CellStyle;
using jb::tui::CellText;
using jb::tui::ColorKind;
using jb::tui::Painter;
using jb::tui::PainterStateGuard;
using jb::tui::Point;
using jb::tui::Rect;
using jb::tui::ScreenBuffer;
using jb::tui::TextElideMode;
using enum jb::tui::TextElideMode;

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

// Exact rows also catch writes to the box interior or beyond the clip.
void check_row(ScreenBuffer const& buffer, int y, std::u32string_view expected)
{
    REQUIRE(std::cmp_equal(buffer.size().width, expected.size()));
    int x = 0;
    for (auto glyph : expected) {
        CAPTURE(x, y);
        auto const& cell = buffer.cell_at({.x = x, .y = y});
        CHECK(cell.width == 1);
        CHECK(cell.text.kind == CellText::Kind::CodePoint);
        CHECK(cell.text.codepoint == glyph);
        ++x;
    }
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

TEST_CASE("Painter draws only the sanitized first line in the current style", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 8, .height = 3}, marker);
    Painter painter{buffer};
    painter.set_style(ink);
    OperationalLogGuard logs;

    painter.draw_text(Point{.x = 1}, "\x1b[31mä\x1b[0m\b\u202e\xffZ\x1b]title\nhidden\a!\r\nmore");
    painter.draw_text(Point{.y = 1}, "\u0301e\x1b[0m\u0301\nmore");
    painter.draw_text(Point{.y = 2}, "\x1bPpayload\x1b\\A\rmore");
    painter.draw_text(Point{}, "\x1b]unterminated");
    painter.draw_text(Point{}, {});

    check_row(buffer, 0, U".ä�Z!...");
    check_row(buffer, 1, U"�e�.....");
    check_row(buffer, 2, U"A.......");
    for (int x = 0; x < buffer.size().width; ++x) {
        CHECK(buffer.cell_at({.x = x}).style == (x >= 1 && x <= 4 ? ink : CellStyle{}));
    }
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter stores combining clusters and preserves both columns of wide glyphs", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 5, .height = 1}, marker);
    Painter painter{buffer};
    painter.set_style(ink);
    painter.draw_text(Point{}, "e\u0301\u036f界海\u0301");

    auto const& narrow = buffer.cell_at({});
    REQUIRE(narrow.text.kind == CellText::Kind::ClusterRef);
    CHECK(narrow.width == 1);
    CHECK(buffer.cluster(narrow.text.cluster_id) == "e\u0301\u036f");

    auto const& scalar = buffer.cell_at({.x = 1});
    CHECK(scalar.text.kind == CellText::Kind::CodePoint);
    CHECK(scalar.text.codepoint == U'界');
    CHECK(scalar.width == 2);

    auto const& cluster = buffer.cell_at({.x = 3});
    REQUIRE(cluster.text.kind == CellText::Kind::ClusterRef);
    CHECK(cluster.width == 2);
    CHECK(buffer.cluster(cluster.text.cluster_id) == "海\u0301");
    for (int x : {2, 4}) {
        auto const& continuation = buffer.cell_at({.x = x});
        CHECK(continuation.text.kind == CellText::Kind::Empty);
        CHECK(continuation.width == 0);
    }
    for (int x = 0; x < buffer.size().width; ++x) {
        CHECK(buffer.cell_at({.x = x}).style == ink);
    }

    // Overwriting the continuation still repairs its partner outside the clip.
    painter.intersect_clip_rect({.x = 4, .width = 1, .height = 1});
    painter.draw_text(Point{.x = 4}, "X");
    CHECK(cluster.width == 1);
    CHECK(cluster.text.codepoint == U' ');
    CHECK(cluster.style == CellStyle{});
    CHECK(buffer.cell_at({.x = 4}).text.codepoint == U'X');
}

TEST_CASE("Painter can finish scanning a partial cluster borrowed from its target", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 2, .height = 1}, marker);
    auto const id = buffer.store_cluster("e\u0301\u0302");
    Painter    painter{buffer};

    // The second mark is truncated. Storing the first cluster can relocate the input.
    painter.draw_text(Point{}, buffer.cluster(id).substr(0, 4));

    auto const& first = buffer.cell_at({});
    REQUIRE(first.text.kind == CellText::Kind::ClusterRef);
    CHECK(buffer.cluster(first.text.cluster_id) == "e\u0301");
    auto const& second = buffer.cell_at({.x = 1});
    CHECK(second.text.kind == CellText::Kind::CodePoint);
    CHECK(second.text.codepoint == U'�');
}

TEST_CASE("Painter expands whole tabs from the local origin independently of translation", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 10, .height = 3}, marker);
    Painter painter{buffer};
    painter.set_style(ink);
    OperationalLogGuard logs;

    painter.set_translation({.x = -3});
    painter.draw_text(Point{.x = 5}, "\tB");
    check_row(buffer, 0, U"..   B....");
    for (int x = 2; x < 2 + jb::tui::TextMetrics::width("\tB", 5); ++x) {
        CHECK(buffer.cell_at({.x = x}).style == ink);
    }

    // At a negative origin the tab spans eight cells, but its left edge is hidden.
    painter.set_translation({});
    painter.draw_text(Point{.x = -2, .y = 1}, "\tX");
    check_row(buffer, 1, U"......X...");

    painter.intersect_clip_rect({.width = 7, .height = 3});
    painter.draw_text(Point{.x = 4, .y = 2}, "A\tB");
    check_row(buffer, 2, U"....A.....");
    CHECK(buffer.store_cluster("a") == 1);
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter clips whole text units under nested clips without consuming hidden IDs or state", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 9, .height = 3}, marker);
    Painter             painter{buffer};
    OperationalLogGuard logs;
    painter.save();
    painter.translate({.x = 1, .y = 1});
    painter.set_style(ink);
    painter.intersect_clip_rect({.width = 6, .height = 2});
    painter.intersect_clip_rect({.x = 1, .width = 7, .height = 1});

    // Only screen columns [2, 7) are visible. Both wide clusters straddle an edge.
    painter.draw_text(Point{}, "界\u0301ABC海\u0301Z");
    painter.draw_text(Point{.x = 1, .y = 1}, "e\u0301");
    check_row(buffer, 0, U".........");
    check_row(buffer, 1, U"...ABC...");
    check_row(buffer, 2, U".........");
    CHECK(buffer.store_cluster("a") == 1);
    CHECK(painter.style() == ink);
    CHECK(painter.translation() == Point{.x = 1, .y = 1});
    CHECK(painter.clip_rect() == Rect{.x = 1, .width = 5, .height = 1});

    painter.restore();
    CHECK(painter.style() == CellStyle{});
    CHECK(painter.translation() == Point{});
    CHECK(painter.clip_rect() == buffer.rect());
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter checks current buffer bounds before storing text clusters", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 8, .height = 2}, {});
    Painter painter{buffer};
    buffer.clear({.width = 3, .height = 1}, marker);
    OperationalLogGuard logs;

    painter.draw_text(Point{.y = 1}, "e\u0301");
    painter.draw_text(Point{.x = 1}, "A界\u0301");
    painter.draw_text(Point{.x = 3}, "e\u0301");
    painter.intersect_clip_rect({});
    painter.draw_text(Point{}, "e\u0301");
    check_row(buffer, 0, U".A.");
    CHECK(buffer.store_cluster("a") == 1);
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter advances beyond saturated scanner columns without narrowing local positions", "[tui][painter]")
{
    constexpr auto low  = std::numeric_limits<int>::min();
    constexpr auto high = std::numeric_limits<int>::max();
    ScreenBuffer   buffer;
    buffer.clear({.width = 11, .height = 2}, marker);
    Painter             painter{buffer};
    OperationalLogGuard logs;

    painter.set_translation({.x = -high, .y = -high});
    painter.draw_text(Point{.x = high, .y = high}, "AB\tC");
    painter.draw_text(Point{.x = low, .y = high}, "X");
    painter.draw_text(Point{.x = high, .y = low}, "Y");
    check_row(buffer, 0, U"AB       C.");

    painter.set_translation({.x = high, .y = high});
    painter.draw_text(Point{.x = low, .y = 1 - high}, "XYZ");
    painter.draw_text(Point{.x = high, .y = 1 - high}, "X");
    painter.draw_text(Point{.x = low, .y = high}, "XY");
    check_row(buffer, 1, U"YZ.........");
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter aligns one line on both axes and rounds odd spare space down", "[tui][painter]")
{
    constexpr Rect rect{.x = 1, .y = 1, .width = 7, .height = 4};

    constexpr std::pair<Alignment, std::u32string_view> horizontal[] = {
        {AlignLeft,    U".AB......"},
        {AlignHCenter, U"...AB...."},
        {AlignRight,   U"......AB."}
    };
    constexpr std::pair<Alignment, int> vertical[] = {
        {AlignTop,     1},
        {AlignVCenter, 2},
        {AlignBottom,  4}
    };

    ScreenBuffer buffer;
    for (auto [horizontal_flag, row] : horizontal) {
        for (auto [vertical_flag, expected_y] : vertical) {
            CAPTURE(horizontal_flag.bits(), vertical_flag.bits());
            buffer.clear({.width = 9, .height = 6}, marker);
            Painter painter{buffer};
            painter.draw_text(rect, "\x1b[31mAB\x1b[0m\nmore", horizontal_flag | vertical_flag);

            for (int y = 0; y < buffer.size().height; ++y) {
                check_row(buffer, y, y == expected_y ? row : U".........");
            }
        }
    }
}

TEST_CASE("Painter defaults to the top left and elides within the full rectangle width", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 7, .height = 5}, marker);
    Painter        painter{buffer};
    constexpr Rect rect{.x = 1, .width = 5, .height = 5};

    painter.draw_text(rect, "abcdefg");
    painter.draw_text(rect, "XY", AlignBottom);
    painter.draw_text(Rect{.x = 1, .y = 1, .width = 5, .height = 1}, "abcdefg", {}, ElideLeft);
    painter.draw_text(Rect{.x = 1, .y = 2, .width = 5, .height = 1}, "abcdefg", {}, ElideMiddle);
    painter.draw_text(Rect{.x = 1, .y = 3, .width = 5, .height = 1}, "abcdefg", {}, ElideRight);

    check_row(buffer, 0, U".abcde.");
    check_row(buffer, 1, U".…defg.");
    check_row(buffer, 2, U".ab…fg.");
    check_row(buffer, 3, U".abcd….");
    check_row(buffer, 4, U".XY....");
}

TEST_CASE("Painter diagnoses invalid rectangle options and preserves valid axes", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 3, .height = 2}, marker);
    Painter             painter{buffer};
    OperationalLogGuard logs;

    SECTION("horizontal conflict")
    {
        painter.draw_text(buffer.rect(), "X", AlignRight | AlignHCenter | AlignBottom);
        check_row(buffer, 1, U"X..");
    }
    SECTION("vertical conflict")
    {
        painter.draw_text(buffer.rect(), "X", AlignRight | AlignTop | AlignBottom);
        check_row(buffer, 0, U"..X");
    }
    SECTION("unknown bits")
    {
        painter.draw_text(buffer.rect(), "X", Alignment{0x8000U} | AlignRight | AlignBottom);
        check_row(buffer, 1, U"..X");
    }
    SECTION("unknown mode")
    {
        painter.draw_text(buffer.rect(), "abcd", {}, static_cast<TextElideMode>(99));
        check_row(buffer, 0, U"ab…");
    }
    check_fatal(logs);
}

TEST_CASE("Painter skips rectangle validation outside the current clip or resized buffer", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 6, .height = 2}, marker);
    Painter painter{buffer};
    painter.intersect_clip_rect({.x = 1, .width = 5, .height = 2});
    buffer.clear({.width = 3, .height = 1}, marker);
    OperationalLogGuard logs;

    auto const draw_invalid = [&](Rect rect) {
        painter.draw_text(rect, "e\u0301", AlignLeft | AlignRight, static_cast<TextElideMode>(99));
    };
    draw_invalid({.x = 1, .width = 0, .height = 1});
    draw_invalid({.x = 1, .width = 1, .height = -1});
    draw_invalid({.width = 1, .height = 1});
    draw_invalid({.x = 3, .width = 1, .height = 1});
    draw_invalid({.x = 1, .y = 1, .width = 1, .height = 1});

    check_row(buffer, 0, U"...");
    CHECK(buffer.store_cluster("a") == 1);
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter expands tabs at the local rectangle origin before aligning", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 13, .height = 3}, marker);
    Painter painter{buffer};
    painter.translate({.x = 1});
    OperationalLogGuard logs;

    // At local column five the tab occupies three cells, even after moving the line.
    painter.draw_text(Rect{.x = 5, .width = 6, .height = 1}, "\tB", AlignRight);
    check_row(buffer, 0, U"........   B.");

    // Negative origins use column zero for tabs but retain their signed position.
    painter.draw_text(Rect{.x = -2, .y = 1, .width = 11, .height = 1}, "\tB", AlignRight);
    check_row(buffer, 1, U".        B...");

    painter.draw_text(Rect{.x = 5, .y = 2, .width = 2, .height = 1}, "\tB");
    check_row(buffer, 2, U".............");

    // A fitting tab has already become spaces by the time the screen clip applies.
    painter.intersect_clip_rect({.x = 6, .width = 4, .height = 3});
    painter.draw_text(Rect{.x = 5, .y = 2, .width = 4, .height = 1}, "\tB");
    check_row(buffer, 2, U".......  B...");
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter keeps rectangle alignment and elision independent of nested clips", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 10, .height = 5}, marker);
    Painter painter{buffer};
    painter.save();
    painter.translate({.x = 1, .y = 1});
    painter.set_style(ink);
    painter.intersect_clip_rect({.width = 7, .height = 4});
    painter.intersect_clip_rect({.x = 2, .y = 1, .width = 7, .height = 2});

    // Only columns [3, 8) and rows [2, 4) are visible on screen.
    constexpr Rect rect{.width = 9, .height = 5};
    painter.draw_text(rect, "abcdef", AlignRight | AlignVCenter);
    painter.draw_text(rect, "e\u0301", AlignHCenter | AlignBottom);
    painter.draw_text(Rect{.y = 1, .width = 9, .height = 1}, "0123456789", {}, ElideRight);

    check_row(buffer, 1, U"..........");
    check_row(buffer, 2, U"...23456..");
    check_row(buffer, 3, U"....abcd..");
    check_row(buffer, 4, U"..........");
    CHECK(buffer.store_cluster("a") == 1);
    CHECK(buffer.cell_at({.x = 4, .y = 3}).style == ink);
    CHECK(painter.style() == ink);
    CHECK(painter.translation() == Point{.x = 1, .y = 1});
    CHECK(painter.clip_rect() == Rect{.x = 2, .y = 1, .width = 5, .height = 2});

    painter.restore();
    CHECK(painter.style() == CellStyle{});
    CHECK(painter.translation() == Point{});
    CHECK(painter.clip_rect() == buffer.rect());
}

TEST_CASE("Painter clips whole wide clusters at both edges of an offscreen rectangle", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 5, .height = 1}, marker);
    Painter painter{buffer};
    painter.set_style(ink);
    painter.draw_text(Rect{.x = -1, .y = -1, .width = 7, .height = 2}, "界\u0301e\u0301海\u0301界\u0301", AlignBottom);

    CHECK(buffer.cell_at({}).text.codepoint == U'.');
    CHECK(buffer.cell_at({.x = 4}).text.codepoint == U'.');

    auto const& narrow       = buffer.cell_at({.x = 1});
    auto const& leader       = buffer.cell_at({.x = 2});
    auto const& continuation = buffer.cell_at({.x = 3});

    REQUIRE(narrow.text.kind == CellText::Kind::ClusterRef);
    REQUIRE(leader.text.kind == CellText::Kind::ClusterRef);
    CHECK(narrow.width == 1);
    CHECK(buffer.cluster(narrow.text.cluster_id) == "e\u0301");

    CHECK(leader.width == 2);
    CHECK(buffer.cluster(leader.text.cluster_id) == "海\u0301");
    CHECK(continuation.text.kind == CellText::Kind::Empty);
    CHECK(continuation.width == 0);
    CHECK(leader.style == ink);
    CHECK(continuation.style == ink);
    CHECK(buffer.store_cluster("a") == 3);

    painter.draw_text(Rect{.x = 3, .width = 1, .height = 1}, "X");
    CHECK(leader.text.codepoint == U' ');
    CHECK(leader.style == CellStyle{});
    CHECK(continuation.text.codepoint == U'X');
}

TEST_CASE("Painter translates aligned positions beyond the local integer range", "[tui][painter]")
{
    constexpr auto high = std::numeric_limits<int>::max();
    constexpr auto low  = std::numeric_limits<int>::min();
    ScreenBuffer   buffer;
    buffer.clear({.width = 3, .height = 2}, marker);
    Painter             painter{buffer};
    OperationalLogGuard logs;

    painter.set_translation({.x = -high, .y = -high});
    painter.draw_text(Rect{.x = high, .y = high, .width = 2, .height = 2}, "X", AlignRight | AlignBottom);
    painter.set_translation({.x = high, .y = high});
    painter.draw_text(Rect{.x = low, .y = low, .width = 4, .height = 3}, "ABC", AlignRight | AlignVCenter);
    check_row(buffer, 0, U"ABC");
    check_row(buffer, 1, U".X.");
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter clips scalar and borrowed cluster fills and preserves their styles", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 5, .height = 3}, marker);
    Painter painter{buffer};
    painter.set_style(ink);
    painter.translate({.x = 1, .y = 1});
    painter.intersect_clip_rect({.width = 3, .height = 2});
    Rect const oversized{.x = -2, .y = -2, .width = 9, .height = 9};
    painter.fill_rect(oversized);
    check_row(buffer, 0, U".....");
    check_row(buffer, 1, U".   .");
    check_row(buffer, 2, U".   .");
    CHECK(buffer.cell_at({.x = 1, .y = 1}).style == ink);

    auto const id = buffer.store_cluster("e\u0301");
    Cell const cluster{
        .text = {.kind = CellText::Kind::ClusterRef, .cluster_id = id}
    };
    Point const source{.x = 2, .y = 1};
    buffer.set_cell(source, cluster, {});
    painter.fill_rect(oversized, buffer.cell_at(source));
    for (int y : {1, 2}) {
        for (int x : {1, 2, 3}) {
            auto const& cell = buffer.cell_at({.x = x, .y = y});
            CHECK(cell.text.kind == CellText::Kind::ClusterRef);
            CHECK(cell.text.cluster_id == id);
            CHECK(cell.style == CellStyle{});
            CHECK(cell.width == 1);
        }
        CHECK(buffer.cell_at({.x = 0, .y = y}).text.codepoint == U'.');
        CHECK(buffer.cell_at({.x = 4, .y = y}).text.codepoint == U'.');
    }
}

TEST_CASE("Painter rejects invalid tiles before repairing or filling any cell", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 4, .height = 1}, marker);
    Painter painter{buffer};
    painter.draw_cell({}, wide);
    auto const id = buffer.store_cluster("界");
    for (auto tile : {wide,
                      buffer.cell_at({.x = 1}),
                      Cell{.text = {.codepoint = U'\n'}},
                      Cell{.text = {.kind = CellText::Kind::ClusterRef, .cluster_id = id}},
                      Cell{.text = {.kind = CellText::Kind::ClusterRef, .cluster_id = id + 1}}}) {
        OperationalLogGuard logs;
        painter.fill_rect(buffer.rect(), tile);
        check_fatal(logs);
        CHECK(buffer.cell_at({}).text.codepoint == U'界');
        CHECK(buffer.cell_at({}).width == 2);
        CHECK(buffer.cell_at({.x = 1}).width == 0);
        CHECK(buffer.cell_at({.x = 2}).text.codepoint == U'.');
        CHECK(buffer.cell_at({.x = 3}).text.codepoint == U'.');
    }
}

TEST_CASE("Painter clips lines and uses a primitive-specific fallback for invalid glyphs", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 5, .height = 3}, marker);
    Painter painter{buffer};
    painter.set_style(ink);
    painter.intersect_clip_rect({.x = 1, .width = 3, .height = 3});
    painter.draw_hline({.x = -2}, 10);
    painter.draw_vline({.x = 2, .y = -2}, 10);
    check_row(buffer, 0, U".─│─.");
    check_row(buffer, 1, U"..│..");
    CHECK(buffer.cell_at({.x = 1}).style == ink);
    CHECK(buffer.cell_at({.x = 2, .y = 2}).style == ink);

    {
        OperationalLogGuard logs;
        painter.fill_rect(buffer.rect(), U'界');
        check_fatal(logs);
        check_row(buffer, 1, U".   .");
    }
    {
        OperationalLogGuard logs;
        painter.draw_hline({.y = 1}, 5, U'\n');
        check_fatal(logs);
        check_row(buffer, 1, U".---.");
    }
    {
        OperationalLogGuard logs;
        painter.draw_vline({.x = 1}, 3, U'\u0301');
        check_fatal(logs);
        check_row(buffer, 1, U".|--.");
    }
}

TEST_CASE("Painter draws the corners and edges of each built-in box", "[tui][painter]")
{
    struct Example {
        BoxStyle            style;
        std::u32string_view top;
        std::u32string_view middle;
        std::u32string_view bottom;
    };

    for (auto const& example : {
             Example{.style = BoxStyle::Single,  .top = U"┌─┐", .middle = U"│.│", .bottom = U"└─┘"},
             Example{.style = BoxStyle::Double,  .top = U"╔═╗", .middle = U"║.║", .bottom = U"╚═╝"},
             Example{.style = BoxStyle::Rounded, .top = U"╭─╮", .middle = U"│.│", .bottom = U"╰─╯"},
             Example{.style = BoxStyle::Ascii,   .top = U"+-+", .middle = U"|.|", .bottom = U"+-+"}
    }) {
        ScreenBuffer buffer;
        buffer.clear({.width = 3, .height = 3}, marker);
        Painter painter{buffer};
        painter.set_style(ink);
        painter.draw_box(buffer.rect(), example.style);
        check_row(buffer, 0, example.top);
        check_row(buffer, 1, example.middle);
        check_row(buffer, 2, example.bottom);
        CHECK(buffer.cell_at({}).style == ink);
        CHECK(buffer.cell_at({.x = 1}).style == ink);
        CHECK(buffer.cell_at({.x = 1, .y = 1}).style == marker.style);
    }
}

TEST_CASE("Painter applies ASCII fallbacks only to invalid custom box glyphs", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 3, .height = 3}, marker);
    Painter  painter{buffer};
    BoxChars chars{.top_left     = U'1',
                   .top_right    = U'2',
                   .bottom_left  = U'3',
                   .bottom_right = U'4',
                   .horizontal   = U'~',
                   .vertical     = U'!'};
    // Alternate invalid fields so all six fallbacks and all six valid glyphs are exercised.
    for (bool first : {true, false}) {
        auto mixed = chars;
        if (first) {
            mixed.top_left = mixed.bottom_right = mixed.horizontal = U'界';
        }
        else {
            mixed.top_right = mixed.bottom_left = mixed.vertical = U'\n';
        }
        OperationalLogGuard logs;
        painter.draw_box(buffer.rect(), mixed);
        auto const records = logs.capture->records();
        REQUIRE(records.size() == 3);
        for (auto const& record : records) {
            CHECK(record.level == jb::core::LogLevel::Fatal);
        }
        check_row(buffer, 0, first ? U"+-2" : U"1~+");
        check_row(buffer, 1, first ? U"!.!" : U"|.|");
        check_row(buffer, 2, first ? U"3-+" : U"+~4");
    }
}

TEST_CASE("Painter handles degenerate shapes and fully clipped primitives", "[tui][painter]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 4, .height = 3}, marker);
    Painter painter{buffer};
    painter.draw_box({.width = 1, .height = 1}, BoxStyle::Rounded);
    painter.draw_box({.y = 1, .width = 3, .height = 1}, BoxStyle::Double);
    painter.draw_box({.x = 3, .width = 1, .height = 3}, BoxStyle::Double);

    OperationalLogGuard logs;
    for (int extent : {0, -1}) {
        painter.draw_hline({}, extent, U'界');
        painter.draw_vline({}, extent, U'界');
        painter.draw_box({.width = extent, .height = 3});
        painter.draw_box({.width = 3, .height = extent});
        painter.fill_rect({.width = extent, .height = 3}, wide);
    }
    painter.intersect_clip_rect({});
    painter.draw_box(buffer.rect());
    painter.draw_hline({}, 3);
    painter.draw_vline({}, 3);
    painter.fill_rect(buffer.rect());
    check_row(buffer, 0, U"+..║");
    check_row(buffer, 1, U"═══║");
    check_row(buffer, 2, U"...║");
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter clips original edges against a resized target at extreme coordinates", "[tui][painter]")
{
    constexpr int high = std::numeric_limits<int>::max();
    ScreenBuffer  buffer;
    buffer.clear({.width = 6, .height = 5}, {});
    Painter painter{buffer};
    buffer.clear({.width = 4, .height = 3}, marker);
    OperationalLogGuard logs;
    painter.set_translation({.x = -high, .y = -high});

    // The local right and bottom edges exceed INT_MAX. Only the top and left edges are visible.
    painter.draw_box({.x = high, .y = high, .width = high, .height = high});
    check_row(buffer, 0, U"┌───");
    check_row(buffer, 1, U"│...");
    check_row(buffer, 2, U"│...");

    painter.set_translation({});
    painter.draw_hline({.x = -high + 2, .y = 2}, high, U'=');
    painter.draw_vline({.x = 3, .y = -high + 2}, high, U'!');
    check_row(buffer, 0, U"┌──!");
    check_row(buffer, 1, U"│..!");
    check_row(buffer, 2, U"==..");

    painter.intersect_clip_rect({.x = 1, .y = 1, .width = 2, .height = 2});
    painter.draw_box({.x = -1, .y = -1, .width = high, .height = high});
    check_row(buffer, 1, U"│..!");
    check_row(buffer, 2, U"==..");
    painter.fill_rect({.x = -1, .y = -1, .width = high, .height = high}, U'#');
    check_row(buffer, 1, U"│##!");
    check_row(buffer, 2, U"=##.");
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Painter primitives repair either half of a wide pair crossing the clip", "[tui][painter]")
{
    for (int visible_column : {1, 2}) {
        DYNAMIC_SECTION("visible column " << visible_column)
        {
            ScreenBuffer buffer;
            buffer.clear({.width = 4, .height = 1}, marker);
            Painter painter{buffer};
            painter.draw_cell({.x = 1}, wide);
            painter.intersect_clip_rect({.x = visible_column, .width = 1, .height = 1});
            SECTION("Fill")
            {
                painter.fill_rect(buffer.rect(), U'#');
            }
            SECTION("Line")
            {
                painter.draw_hline({}, 4, U'#');
            }
            SECTION("Box")
            {
                painter.draw_box(buffer.rect(), BoxChars{.horizontal = U'#'});
            }
            check_row(buffer, 0, visible_column == 1 ? U".# ." : U". #.");
            CHECK(buffer.cell_at({.x = 3 - visible_column}).style == CellStyle{});
        }
    }
}
