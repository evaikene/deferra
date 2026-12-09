#include <jb/tui/screen_buffer.hpp>

#include "screen_buffer_priv.hpp"
#include "support/operational_log_capture.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

using jb::core::LogLevel;
using jb::test::OperationalLogGuard;
using jb::tui::Cell;
using jb::tui::CellStyle;
using jb::tui::CellText;
using jb::tui::Color;
using jb::tui::ColorKind;
using jb::tui::Point;
using jb::tui::Rect;
using jb::tui::ScreenBuffer;
using jb::tui::Size;
using jb::tui::TextAttribute;
using jb::tui::TextAttributes;

namespace {

// Bitwise expressions promote the 16-bit attribute mask to int before Core wraps the result.
constexpr TextAttributes bold_dim{TextAttribute::Bold, TextAttribute::Dim};
constexpr TextAttributes dim_italic{TextAttribute::Dim, TextAttribute::Italic};
static_assert((bold_dim | dim_italic).bits() == 0x0007);
static_assert((bold_dim & dim_italic).bits() == 0x0002);
static_assert((bold_dim ^ dim_italic).bits() == 0x0005);
static_assert((~bold_dim).bits() == 0xfffc);

auto glyph(char32_t ch) -> Cell
{
    return {.text = {.codepoint = ch}};
}

void check_blank(Cell const& cell)
{
    CHECK(cell.text.kind == CellText::Kind::CodePoint);
    CHECK(cell.text.codepoint == U' ');
    CHECK(cell.text.cluster_id == 0);
    CHECK(cell.width == 1);
    CHECK(cell.style == CellStyle{});
}

void check_fatal(OperationalLogGuard const& logs)
{
    auto const records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().level == LogLevel::Fatal);
}

} // namespace

TEST_CASE("TUI cells default to plain spaces and compare resolved styles", "[tui][cell]")
{
    check_blank(Cell{});
    CellStyle style;
    CHECK(style.foreground.kind == ColorKind::Default);
    CHECK(style.background.kind == ColorKind::Default);
    CHECK(style.attributes.bits() == 0);

    style.foreground = Color{.kind = ColorKind::Indexed, .index = 42};
    style.background = Color{.kind = ColorKind::Rgb, .r = 1, .g = 2, .b = 3};
    style.attributes = TextAttributes{TextAttribute::Bold,
                                      TextAttribute::Dim,
                                      TextAttribute::Italic,
                                      TextAttribute::Underline,
                                      TextAttribute::Blink,
                                      TextAttribute::Inverse,
                                      TextAttribute::Hidden,
                                      TextAttribute::StrikeOut};
    CHECK(style.attributes.bits() == 0xff);

    auto other             = style;
    other.foreground.index = 43;
    CHECK(other != style);

    other              = style;
    other.background.b = 4;
    CHECK(other != style);

    other = style;
    other.attributes.clear(TextAttribute::Underline);
    CHECK(other != style);
    other.attributes.set(TextAttribute::Underline);
    CHECK(other == style);
}

TEST_CASE("ScreenBuffer keeps rows distinct and reuses a borrowed fill across resizes", "[tui][screen-buffer]")
{
    ScreenBuffer buffer;
    CHECK(buffer.size() == Size{});
    CHECK(buffer.rect().empty());

    buffer.clear({.width = 3, .height = 2}, glyph(U'.'));
    CHECK(buffer.rect() == Rect{.width = 3, .height = 2});

    auto marker = glyph(U'~');
    marker.style.attributes.set(TextAttribute::Bold);
    buffer.set_cell({.x = 2, .y = 0}, glyph(U'A'), {});
    buffer.set_cell({.x = 0, .y = 1}, glyph(U'B'), {});
    buffer.set_cell({.x = 2, .y = 0}, marker, {});
    CHECK(buffer.cell_at({.x = 2, .y = 0}).text.codepoint == U'~');
    CHECK(buffer.cell_at({.x = 0, .y = 1}).text.codepoint == U'B');
    CHECK(buffer.cell_at({.x = 2, .y = 1}).text.codepoint == U'.');
    CHECK(&buffer.cell_at({.x = 2, .y = 0}) + 1 == &buffer.cell_at({.x = 0, .y = 1}));

    buffer.clear({.width = 8, .height = 4}, buffer.cell_at({.x = 2, .y = 0}));
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 8; ++x) {
            auto const& cell = buffer.cell_at({.x = x, .y = y});
            CHECK(cell.text.codepoint == U'~');
            CHECK(cell.style == marker.style);
        }
    }

    auto const* storage = &buffer.cell_at({.x = 0, .y = 0});
    buffer.clear({.width = 8, .height = 4}, {});
    CHECK(&buffer.cell_at({.x = 0, .y = 0}) == storage);
    check_blank(buffer.cell_at({.x = 7, .y = 3}));
    buffer.clear({.width = 1, .height = 1}, glyph(U'!'));
    CHECK(buffer.cell_at({.x = 0, .y = 0}).text.codepoint == U'!');
}

TEST_CASE("ScreenBuffer moves transfer the grid and leave reusable sources", "[tui][screen-buffer]")
{
    static_assert(!std::is_copy_constructible_v<ScreenBuffer>);
    static_assert(!std::is_copy_assignable_v<ScreenBuffer>);
    static_assert(std::is_nothrow_move_constructible_v<ScreenBuffer>);
    static_assert(std::is_nothrow_move_assignable_v<ScreenBuffer>);

    ScreenBuffer source;
    source.clear({.width = 3, .height = 2}, glyph(U'M'));
    ScreenBuffer moved{std::move(source)};
    CHECK(source.size() == Size{});
    source.clear({.width = 1, .height = 1}, {});
    check_blank(source.cell_at({.x = 0, .y = 0}));

    ScreenBuffer target;
    target.clear({.width = 1, .height = 2}, {});
    target = std::move(moved);
    CHECK(moved.size() == Size{});
    moved.clear({.width = 1, .height = 1}, glyph(U'!'));
    CHECK(moved.cell_at({.x = 0, .y = 0}).text.codepoint == U'!');
    CHECK(target.size() == Size{.width = 3, .height = 2});
    CHECK(target.cell_at({.x = 2, .y = 1}).text.codepoint == U'M');
}

TEST_CASE("ScreenBuffer preserves zero extents and safely rejects impossible grids", "[tui][screen-buffer]")
{
    for (auto size : {
             Size{},
             Size{.width = 0, .height = 3},
             Size{.width = 2, .height = 0},
             Size{.width = -1, .height = 3},
             Size{.width = 2, .height = -1},
             Size{.width = -1, .height = -1}
    }) {
        CAPTURE(size.width, size.height);
        OperationalLogGuard logs;
        ScreenBuffer        buffer;
        buffer.clear({.width = 2, .height = 2}, glyph(U'X'));
        buffer.clear(size, {});
        CHECK(buffer.rect().empty());
        CHECK(buffer.size() ==
              Size{.width = size.width < 0 ? 0 : size.width, .height = size.height < 0 ? 0 : size.height});
        if (size.width < 0 || size.height < 0) {
            check_fatal(logs);
        }
        else {
            CHECK(logs.capture->records().empty());
        }
    }

    OperationalLogGuard logs;
    ScreenBuffer        buffer;
    buffer.clear({.width = 1, .height = 1}, glyph(U'X'));
    constexpr auto maximum = std::numeric_limits<int>::max();
    buffer.clear({.width = maximum, .height = maximum}, {});
    check_fatal(logs);
    CHECK(buffer.size() == Size{});
    buffer.clear({.width = 1, .height = 1}, {});
    check_blank(buffer.cell_at({.x = 0, .y = 0}));
}

TEST_CASE("ScreenBuffer invalid reads return a stable blank and writes leave rows intact", "[tui][screen-buffer]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 3, .height = 2}, glyph(U'X'));
    Cell const*    fallback = nullptr;
    constexpr auto maximum  = std::numeric_limits<int>::max();
    for (auto pos : {
             Point{.x = -1,      .y = 1 },
             Point{.x = 0,       .y = -1},
             Point{.x = 3,       .y = 0 },
             Point{.x = 0,       .y = 2 },
             Point{.x = maximum, .y = 1 }
    }) {
        CAPTURE(pos.x, pos.y);

        {
            OperationalLogGuard logs;
            auto const&         cell = buffer.cell_at(pos);
            check_fatal(logs);
            check_blank(cell);
            if (fallback) {
                CHECK(fallback == &cell);
            }
            fallback = &cell;
        }

        OperationalLogGuard logs;
        buffer.set_cell(pos, glyph(U'!'), {});
        check_fatal(logs);
        CHECK(buffer.cell_at({.x = 2, .y = 0}).text.codepoint == U'X');
        CHECK(buffer.cell_at({.x = 0, .y = 1}).text.codepoint == U'X');
    }

    OperationalLogGuard logs;
    buffer.clear({}, {});
    CHECK(&buffer.cell_at({.x = 0, .y = 0}) == fallback);
    check_fatal(logs);
}

TEST_CASE("ScreenBuffer rejects unsupported text and widths before modifying any column", "[tui][screen-buffer]")
{
    Cell const empty{.text = {.kind = CellText::Kind::Empty}};
    Cell const cluster{
        .text = {.kind = CellText::Kind::ClusterRef, .cluster_id = 1}
    };
    for (auto const& invalid : {Cell{.width = 0},
                                Cell{.width = 2},
                                Cell{.width = 3},
                                empty,
                                cluster,
                                glyph(U'\0'),
                                glyph(U'\t'),
                                glyph(U'\n'),
                                glyph(0x1b),
                                glyph(0x7f),
                                glyph(0x9b),
                                glyph(0x301),
                                glyph(0x0600),
                                glyph(0xfff9),
                                glyph(0x13430),
                                glyph(U'界'),
                                glyph(0xd800),
                                glyph(0x110000)}) {
        CAPTURE(invalid.width, invalid.text.kind, static_cast<std::uint32_t>(invalid.text.codepoint));
        ScreenBuffer buffer;
        buffer.clear({.width = 2, .height = 1}, glyph(U'X'));

        {
            OperationalLogGuard logs;
            buffer.set_cell({.x = 0, .y = 0}, invalid, {});
            check_fatal(logs);
            CHECK(buffer.cell_at({.x = 0, .y = 0}).text.codepoint == U'X');
            CHECK(buffer.cell_at({.x = 1, .y = 0}).text.codepoint == U'X');
        }

        {
            OperationalLogGuard logs;
            buffer.clear({.width = 2, .height = 1}, invalid);
            check_fatal(logs);
            check_blank(buffer.cell_at({.x = 0, .y = 0}));
            check_blank(buffer.cell_at({.x = 1, .y = 0}));
        }

        {
            OperationalLogGuard logs;
            buffer.set_cell({.x = 0, .y = 0}, glyph(U'!'), invalid);
            check_fatal(logs);
            CHECK(buffer.cell_at({.x = 0, .y = 0}).text.codepoint == U'!');
            check_blank(buffer.cell_at({.x = 1, .y = 0}));
        }
    }
}

namespace {

auto cluster_cell(std::uint32_t id, std::uint8_t width = 1) -> Cell
{
    return {
        .text  = {.kind = CellText::Kind::ClusterRef, .cluster_id = id},
        .width = width
    };
}

auto wide_glyph() -> Cell
{
    auto cell  = glyph(U'界');
    cell.width = 2;
    cell.style.attributes.set(TextAttribute::Bold);
    return cell;
}

void check_pair(ScreenBuffer const& buffer, int x, Cell const& expected)
{
    auto const& leader = buffer.cell_at({.x = x});
    CHECK(leader.width == 2);
    CHECK(leader.text.kind == expected.text.kind);
    CHECK(leader.text.codepoint == expected.text.codepoint);
    CHECK(leader.text.cluster_id == expected.text.cluster_id);
    CHECK(leader.style == expected.style);

    auto const& partner = buffer.cell_at({.x = x + 1});
    CHECK(partner.width == 0);
    CHECK(partner.text.kind == CellText::Kind::Empty);
    CHECK(partner.style == leader.style);
}

void check_missing(ScreenBuffer const& buffer, std::uint32_t id)
{
    OperationalLogGuard logs;
    CHECK(buffer.cluster(id).empty());
    check_fatal(logs);
}

} // namespace

TEST_CASE("ScreenBuffer copies clusters and transfers their pool with the grid", "[tui][screen-buffer]")
{
    ScreenBuffer source;
    source.clear({.width = 2, .height = 1}, glyph(U'é'));
    CHECK(source.cell_at({}).text.codepoint == U'é');

    std::string input{"e\u0301"};
    auto const  id = source.store_cluster(input);
    input.clear();
    REQUIRE(id == 1);
    CHECK(source.cluster(id) == "e\u0301");
    auto const duplicate = source.store_cluster(source.cluster(id));
    CHECK(duplicate == 2);
    CHECK(source.cluster(duplicate) == source.cluster(id));
    source.set_cell({}, cluster_cell(duplicate), {});

    auto const   view = source.cluster(duplicate);
    ScreenBuffer moved{std::move(source)};
    check_missing(source, id);
    CHECK(moved.cluster(duplicate) == view);
    ScreenBuffer target;
    target = std::move(moved);
    check_missing(moved, duplicate);
    CHECK(target.cluster(duplicate) == "e\u0301");

    source.clear({.width = 1, .height = 1}, {});
    auto const other = source.store_cluster("Z");
    source.set_cell({}, cluster_cell(other), {});
    std::swap(source, target);
    CHECK(source.cluster(source.cell_at({}).text.cluster_id) == "e\u0301");
    CHECK(source.cluster(duplicate).data() == view.data());
    CHECK(target.cluster(target.cell_at({}).text.cluster_id) == "Z");
    check_missing(target, duplicate);
    check_missing(target, 0);

    // Even a current, narrow cluster cannot survive use as a whole-grid fill.
    {
        OperationalLogGuard logs;
        source.clear(source.size(), source.cell_at({}));
        check_fatal(logs);
        check_blank(source.cell_at({}));
    }
    check_missing(source, id);
    check_missing(source, duplicate);
    CHECK(source.store_cluster("a") == 1);
    source.clear({}, {});
    check_missing(source, 1);
}

TEST_CASE("ScreenBuffer substitutes safe text for malformed or unsupported clusters", "[tui][screen-buffer]")
{
    using namespace std::string_view_literals;
    ScreenBuffer buffer;
    buffer.clear({.width = 1, .height = 1}, {});
    for (auto text : {""sv,       "\x80"sv,    "\xc0\xaf"sv, "\xe0\x80\x80"sv, "\xed\xa0\x80"sv, "\xf4\x90\x80\x80"sv,
                      "a\xc2"sv,  "\x1b[2J"sv, "\xc2\x9b"sv, "a\0"sv,          "\n"sv,           "\t"sv,
                      "\u0301"sv, "\u0600"sv,  "\ufff9"sv,   "\ufffa"sv,       "\ufffb"sv,       "\U00013430"sv,
                      "ab"sv,     "界a"sv,     "a\u200db"sv, "a\ufe0f"sv}) {
        OperationalLogGuard logs;
        auto const          id = buffer.store_cluster(text);
        CHECK(buffer.cluster(id) == "�");
        buffer.set_cell({}, cluster_cell(id), {});
        CHECK(buffer.cell_at({}).text.cluster_id == id);
        check_fatal(logs);
    }
}

TEST_CASE("ScreenBuffer checks local IDs and widths before disturbing an existing pair", "[tui][screen-buffer]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 2, .height = 1}, {});
    auto const narrow = buffer.store_cluster("é");
    auto const wide   = buffer.store_cluster("界\u0301");
    auto const leader = cluster_cell(wide, 2);
    buffer.set_cell({}, leader, {});
    check_pair(buffer, 0, leader);

    for (auto const& cell : {cluster_cell(0),
                             cluster_cell(wide + 1),
                             cluster_cell(narrow, 2),
                             cluster_cell(wide),
                             glyph(U'界'),
                             buffer.cell_at({.x = 1})}) {
        OperationalLogGuard logs;
        buffer.set_cell({.x = 1}, cell, {});
        check_fatal(logs);
        check_pair(buffer, 0, leader);
    }
}

TEST_CASE("ScreenBuffer repairs either half of a wide glyph with the supplied fill", "[tui][screen-buffer]")
{
    for (int x : {0, 1}) {
        CAPTURE(x);
        ScreenBuffer buffer;
        buffer.clear({.width = 2, .height = 2}, glyph(U'.'));
        buffer.set_cell({}, wide_glyph(), {});
        check_pair(buffer, 0, wide_glyph());

        auto fill = cluster_cell(buffer.store_cluster("e\u0301"));
        fill.style.attributes.set(TextAttribute::Inverse);
        buffer.set_cell({.x = x}, glyph(U'é'), fill);
        CHECK(buffer.cell_at({.x = x}).text.codepoint == U'é');
        CHECK(buffer.cell_at({.x = x}).width == 1);
        auto const& partner = buffer.cell_at({.x = 1 - x});
        CHECK(partner.text.kind == CellText::Kind::ClusterRef);
        CHECK(partner.text.cluster_id == fill.text.cluster_id);
        CHECK(partner.style == fill.style);
        CHECK(partner.width == 1);
        CHECK(buffer.cell_at({.y = 1}).text.codepoint == U'.');

        buffer.set_cell({}, wide_glyph(), {});
        OperationalLogGuard logs;
        buffer.set_cell({.x = x}, glyph(U'!'), wide_glyph());
        check_fatal(logs);
        check_blank(buffer.cell_at({.x = 1 - x}));
    }
}

TEST_CASE("ScreenBuffer repairs both overlapping pairs and preserves borrowed inputs", "[tui][screen-buffer]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 4, .height = 1}, {});
    buffer.set_cell({}, wide_glyph(), {});
    auto const next = cluster_cell(buffer.store_cluster("界"), 2);
    buffer.set_cell({.x = 2}, next, {});

    // The source leader is itself erased by the second destination's repair.
    buffer.set_cell({.x = 1}, buffer.cell_at({.x = 2}), glyph(U'-'));
    CHECK(buffer.cell_at({}).text.codepoint == U'-');
    check_pair(buffer, 1, next);
    CHECK(buffer.cell_at({.x = 3}).text.codepoint == U'-');

    buffer.set_cell({.x = 1}, wide_glyph(), {});
    check_pair(buffer, 1, wide_glyph());
    buffer.set_cell({}, next, buffer.cell_at({}));
    check_pair(buffer, 0, next);
    CHECK(buffer.cell_at({.x = 2}).text.codepoint == U'-');

    buffer.set_cell({.x = 1}, buffer.cell_at({}), {});
    check_blank(buffer.cell_at({}));
    check_pair(buffer, 1, next);
}

TEST_CASE("ScreenBuffer ignores a valid wide write at the last column without repair", "[tui][screen-buffer]")
{
    ScreenBuffer buffer;
    buffer.clear({.width = 2, .height = 2}, glyph(U'.'));
    buffer.set_cell({}, wide_glyph(), {});
    OperationalLogGuard logs;
    buffer.set_cell({.x = 1}, cluster_cell(buffer.store_cluster("界"), 2), glyph(U'!'));
    check_pair(buffer, 0, wide_glyph());
    CHECK(buffer.cell_at({.y = 1}).text.codepoint == U'.');
    buffer.set_cell({.x = 1, .y = 1}, wide_glyph(), {});
    CHECK(buffer.cell_at({.x = 1, .y = 1}).text.codepoint == U'.');
    CHECK(logs.capture->records().empty());
}

TEST_CASE("ScreenBuffer visual equality resolves text in each owning buffer", "[tui][screen-buffer]")
{
    using jb::tui::detail::equal_cells;
    ScreenBuffer a;
    ScreenBuffer b;
    auto const   left      = cluster_cell(a.store_cluster("e\u0301"));
    auto const   different = cluster_cell(b.store_cluster("e"));
    auto         right     = cluster_cell(b.store_cluster("e\u0301"));
    CHECK_FALSE(equal_cells(a, left, b, different));
    CHECK(equal_cells(a, left, b, right));
    CHECK(equal_cells(a, glyph(U'e'), b, different));
    CHECK(equal_cells(b, different, a, glyph(U'e')));
    CHECK_FALSE(equal_cells(a, glyph(U'e'), b, right));

    right.width = 2;
    CHECK_FALSE(equal_cells(a, left, b, right));
    right.width = 1;
    right.style.attributes.set(TextAttribute::Dim);
    CHECK_FALSE(equal_cells(a, left, b, right));

    a.clear({.width = 2, .height = 1}, {});
    b.clear(a.size(), {});
    a.set_cell({}, wide_glyph(), {});
    auto wide  = cluster_cell(b.store_cluster("界"), 2);
    wide.style = wide_glyph().style;
    b.set_cell({}, wide, {});
    CHECK(equal_cells(a, a.cell_at({}), b, b.cell_at({})));
    CHECK(equal_cells(a, a.cell_at({.x = 1}), b, b.cell_at({.x = 1})));
}
