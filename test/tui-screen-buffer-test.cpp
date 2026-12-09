#include <jb/tui/screen_buffer.hpp>

#include "support/operational_log_capture.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <initializer_list>
#include <limits>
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
                                glyph(U'é'),
                                glyph(0x301),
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
