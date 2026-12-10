#include "renderer_priv.hpp"

#include "support/operational_log_capture.hpp"

#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/screen_buffer.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

using jb::tui::Cell;
using jb::tui::CellStyle;
using jb::tui::CellText;
using jb::tui::ColorKind;
using jb::tui::Point;
using jb::tui::ScreenBuffer;
using jb::tui::Size;
using jb::tui::TextAttribute;
using jb::tui::detail::AnsiRenderer;
using jb::tui::detail::NullTerminalOutput;
using jb::tui::detail::TerminalOutput;

namespace {

class RecordingOutput final : public TerminalOutput {
public:
    auto write(std::string_view bytes) -> bool override
    {
        writes.emplace_back(bytes);
        return accept;
    }

    std::vector<std::string> writes;
    bool                     accept = true;
};

struct RendererFixture {
    RecordingOutput output;
    AnsiRenderer    renderer{output};
    ScreenBuffer    back;
};

auto glyph(char32_t scalar) -> Cell
{
    return {.text = {.codepoint = scalar}};
}

void put_cluster(ScreenBuffer& buffer, Point pos, std::string_view text)
{
    buffer.set_cell(pos,
                    {
                        .text = {.kind = CellText::Kind::ClusterRef, .cluster_id = buffer.store_cluster(text)}
    },
                    {});
}

} // namespace

TEST_CASE_METHOD(RendererFixture, "ANSI frames explicitly position disjoint runs and row starts", "[tui][renderer]")
{
    back.clear({.width = 5, .height = 2}, {});
    back.set_cell({.x = 3, .y = 0}, {.text = {.codepoint = U'界'}, .width = 2}, {});
    back.set_cell({.x = 0, .y = 1}, glyph(U'ä'), {});
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 1);
    CHECK(output.writes.back() == "\x1b[0m\x1b[2J\x1b[1;4H界\x1b[2;1Hä\x1b[0m");
    CHECK(back.size() == Size{});

    back.clear({.width = 5, .height = 2}, {});
    back.set_cell({.x = 3, .y = 0}, {.text = {.codepoint = U'界'}, .width = 2}, {});
    back.set_cell({.x = 0, .y = 1}, glyph(U'ä'), {});
    REQUIRE(renderer.present(back));
    CHECK(output.writes.size() == 1);

    // The returned front already has the wide leader and the unchanged second row.
    back.set_cell({.x = 0, .y = 0}, glyph(U'A'), {});
    back.set_cell({.x = 3, .y = 0}, glyph(U'B'), {});
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 2);
    CHECK(output.writes.back() == "\x1b[1;1HA\x1b[1;4HB \x1b[0m");
}

TEST_CASE_METHOD(RendererFixture, "A wide leader advances the run by two columns", "[tui][renderer]")
{
    back.clear({.width = 3, .height = 1}, {});
    back.set_cell({.x = 0, .y = 0}, {.text = {.codepoint = U'界'}, .width = 2}, {});
    back.set_cell({.x = 2, .y = 0}, glyph(U'!'), {});
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 1);
    CHECK(output.writes.back() == "\x1b[0m\x1b[2J\x1b[1;1H界!\x1b[0m");

    back.clear({.width = 3, .height = 1}, {});
    back.set_cell({.x = 2, .y = 0}, glyph(U'!'), {});
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 2);
    CHECK(output.writes.back() == "\x1b[1;1H  \x1b[0m");
}

TEST_CASE_METHOD(RendererFixture,
                 "Style changes paint blanks and restore default colors and attributes",
                 "[tui][renderer]")
{
    CellStyle const styled{
        .foreground = {.kind = ColorKind::Indexed, .index = 201},
        .background = {.kind = ColorKind::Rgb, .r = 4, .g = 5, .b = 6},
        .attributes = {TextAttribute::Bold,
                       TextAttribute::Dim,
                       TextAttribute::Italic,
                       TextAttribute::Underline,
                       TextAttribute::Blink,
                       TextAttribute::Inverse,
                       TextAttribute::Hidden,
                       TextAttribute::StrikeOut}
    };
    back.clear({.width = 2, .height = 1}, {.style = styled});
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 1);
    CHECK(output.writes.back() ==
          "\x1b[0m\x1b[2J\x1b[1;1H\x1b[0m\x1b[1m\x1b[2m\x1b[3m\x1b[4m\x1b[5m\x1b[7m\x1b[8m\x1b[9m"
          "\x1b[38;5;201m\x1b[48;2;4;5;6m  \x1b[0m");

    CellStyle const recolored{
        .foreground = {.kind = ColorKind::Rgb, .r = 1, .g = 2, .b = 3},
        .background = {.kind = ColorKind::Indexed, .index = 0}
    };
    back.clear({.width = 2, .height = 1}, {});
    back.set_cell({.x = 0, .y = 0}, {.style = recolored}, {});
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 2);
    CHECK(output.writes.back() == "\x1b[1;1H\x1b[0m\x1b[38;2;1;2;3m\x1b[48;5;0m \x1b[0m \x1b[0m");
}

TEST_CASE_METHOD(RendererFixture,
                 "Cluster text determines the diff and each accepted pool follows its frame",
                 "[tui][renderer]")
{
    back.clear({.width = 2, .height = 1}, {});
    put_cluster(back, {.x = 0, .y = 0}, "e\u0301");
    back.set_cell({.x = 1, .y = 0}, glyph(U'x'), {});
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 1);
    CHECK(output.writes.back() == "\x1b[0m\x1b[2J\x1b[1;1He\u0301x\x1b[0m");

    back.clear({.width = 2, .height = 1}, {});
    REQUIRE(back.store_cluster("z") == 1);
    put_cluster(back, {.x = 0, .y = 0}, "e\u0301");
    put_cluster(back, {.x = 1, .y = 0}, "x");
    REQUIRE(renderer.present(back));
    CHECK(output.writes.size() == 1);
    CHECK(back.cell_at({.x = 0, .y = 0}).text.cluster_id == 1);
    CHECK(back.cluster(1) == "e\u0301");

    // Reuse the acknowledged frame's ID 2 for different text in the new frame.
    back.clear({.width = 2, .height = 1}, {});
    REQUIRE(back.store_cluster("z") == 1);
    put_cluster(back, {.x = 0, .y = 0}, "a\u0301");
    back.set_cell({.x = 1, .y = 0}, glyph(U'x'), {});
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 2);
    CHECK(output.writes.back() == "\x1b[1;1Ha\u0301\x1b[0m");
    CHECK(back.cell_at({.x = 0, .y = 0}).text.cluster_id == 2);
    CHECK(back.cluster(2) == "e\u0301");
}

TEST_CASE_METHOD(RendererFixture, "Resize and explicit invalidation each clear before redrawing", "[tui][renderer]")
{
    back.clear({.width = 1, .height = 1}, glyph(U'X'));
    REQUIRE(renderer.present(back));
    back.clear({.width = 2, .height = 1}, {});
    back.set_cell({.x = 0, .y = 0}, glyph(U'X'), {});
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 2);
    CHECK(output.writes.back() == "\x1b[0m\x1b[2J\x1b[1;1HX\x1b[0m");

    renderer.invalidate_front();
    back.clear({.width = 2, .height = 1}, {});
    put_cluster(back, {.x = 0, .y = 0}, " ");
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 3);
    CHECK(output.writes.back() == "\x1b[0m\x1b[2J\x1b[0m");
}

TEST_CASE_METHOD(RendererFixture, "A failed delta preserves both frames for an explicit full redraw", "[tui][renderer]")
{
    back.clear({.width = 2, .height = 1}, glyph(U'!'));
    put_cluster(back, {.x = 1, .y = 0}, "a");
    REQUIRE(renderer.present(back));

    back.clear({.width = 2, .height = 1}, glyph(U'!'));
    put_cluster(back, {.x = 1, .y = 0}, "b");
    output.accept = false;
    REQUIRE_FALSE(renderer.present(back));
    REQUIRE(output.writes.size() == 2);
    CHECK(output.writes.back() == "\x1b[1;2Hb\x1b[0m");
    CHECK(back.cluster(back.cell_at({.x = 1, .y = 0}).text.cluster_id) == "b");

    output.accept = true;
    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 3);
    CHECK(output.writes.back() == "\x1b[0m\x1b[2J\x1b[1;1H!b\x1b[0m");
    CHECK(back.cluster(back.cell_at({.x = 1, .y = 0}).text.cluster_id) == "a");
}

TEST_CASE_METHOD(RendererFixture, "Control payloads cannot introduce terminal commands", "[tui][renderer]")
{
    jb::test::OperationalLogGuard logs;
    back.clear({.width = 3, .height = 1}, {});
    back.set_cell({.x = 0, .y = 0}, glyph(U'\x1b'), {});
    put_cluster(back, {.x = 1, .y = 0}, "\x1b]0;title\x07");
    put_cluster(back,
                {.x = 2, .y = 0},
                "\xc2\x9b"
                "2J");

    REQUIRE(renderer.present(back));
    REQUIRE(output.writes.size() == 1);
    CHECK(output.writes.back() == "\x1b[0m\x1b[2J\x1b[1;2H��\x1b[0m");
}

TEST_CASE("The null output accepts headless presentations", "[tui][renderer]")
{
    NullTerminalOutput output;
    AnsiRenderer       renderer{output};
    ScreenBuffer       back;
    back.clear({.width = 1, .height = 1}, glyph(U'X'));
    REQUIRE(renderer.present(back));
    REQUIRE(renderer.present(back));
    CHECK(back.cell_at({.x = 0, .y = 0}).text.codepoint == U'X');
}
