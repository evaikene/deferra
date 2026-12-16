#include "renderer_priv.hpp"
#include "support/operational_log_capture.hpp"

#include <jb/core/application.hpp>
#include <jb/core/logging.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/painter.hpp>
#include <jb/tui/screen_buffer.hpp>
#include <jb/tui/size_policy.hpp>
#include <jb/tui/text.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string>
#include <string_view>

using namespace std::string_view_literals;
using jb::tui::AlignBottom;
using jb::tui::AlignLeft;
using jb::tui::Alignment;
using jb::tui::AlignRight;
using jb::tui::AlignTop;
using jb::tui::AlignVCenter;
using jb::tui::CellStyle;
using jb::tui::CellText;
using jb::tui::Label;
using jb::tui::Painter;
using jb::tui::PaintEvent;
using jb::tui::ScreenBuffer;
using jb::tui::Size;
using jb::tui::SizePolicy;
using jb::tui::TextElideMode;
using jb::tui::Widget;

TEST_CASE("Label defaults to an empty left-aligned line with right elision", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    Label label;
    CHECK(label.text().empty());
    CHECK(label.alignment().bits() == (AlignLeft | AlignVCenter).bits());
    CHECK(label.text_elide_mode() == TextElideMode::ElideRight);
    CHECK(label.horizontal_size_policy() == SizePolicy::Preferred);
    CHECK(label.vertical_size_policy() == SizePolicy::Fixed);
    CHECK(label.size_hint() == Size{.height = 1});
    CHECK(label.minimum_size_hint() == Size{.height = 1});
}

TEST_CASE("Label owns the original bytes and accepts a view into its own storage", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    std::string source{"a\0b\xff\nnext"sv};
    Label       label{source};
    source.front() = 'x';
    CHECK(label.text() == "a\0b\xff\nnext"sv);

    source = "prefix: a longer string with a suffix";
    label.set_text(source);
    source.front() = 'x';
    REQUIRE(label.text() == "prefix: a longer string with a suffix");

    auto const borrowed = label.text();
    label.set_text("prefix: a longer string with a suffix");
    CHECK(label.text().data() == borrowed.data());

    label.set_text(label.text().substr(8, 15));
    CHECK(label.text() == "a longer string");
}

TEST_CASE("A widget parent destroys its label child", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    int    destroyed = 0;
    Widget observer;
    {
        Widget parent;
        auto*  label = new Label{"parent-owned text with heap storage", &parent};
        label->destroyed.connect(&observer, [&destroyed] { ++destroyed; });
        CHECK(label->parent_widget() == &parent);
        REQUIRE(parent.child_widgets().size() == 1);
        CHECK(parent.child_widgets().front() == label);
    }
    CHECK(destroyed == 1);
}

TEST_CASE("Label stores effective alignment and falls back on invalid properties", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    jb::test::OperationalLogGuard logs;
    Label                         label;
    label.set_alignment(AlignRight);
    CHECK(label.alignment().bits() == (AlignRight | AlignTop).bits());
    label.set_text_elide_mode(TextElideMode::ElideMiddle);
    CHECK(label.text_elide_mode() == TextElideMode::ElideMiddle);
    REQUIRE(logs.capture->records().empty());

    label.set_alignment(AlignRight | AlignLeft | AlignBottom | Alignment{0x8000U});
    CHECK(label.alignment().bits() == (AlignLeft | AlignBottom).bits());
    label.set_text_elide_mode(static_cast<TextElideMode>(255));
    CHECK(label.text_elide_mode() == TextElideMode::ElideRight);

    auto const records = logs.capture->records();
    REQUIRE(records.size() == 3);
    for (auto const& record : records) {
        CHECK(record.level == jb::core::LogLevel::Fatal);
    }
}

TEST_CASE("Virtual size hints measure the full first line independently of geometry", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    Widget base;
    base.resize({.width = 4, .height = 2});
    CHECK(base.size_hint() == Size{});
    CHECK(base.minimum_size_hint() == Size{});

    Label label{"\x1b[31ma\t界e\u0301\nignored"};
    label.resize(base.size());
    Widget const& widget = label;
    CHECK(widget.size_hint() == Size{.width = 11, .height = 1});
    CHECK(widget.minimum_size_hint() == Size{.width = 1, .height = 1});

    label.set_text("\x1b[2J");
    CHECK(widget.size_hint() == Size{.height = 1});
    CHECK(widget.minimum_size_hint() == Size{.width = 1, .height = 1});
    label.set_text("\rnext");
    CHECK(widget.size_hint() == Size{.height = 1});
    CHECK(widget.minimum_size_hint() == Size{.width = 1, .height = 1});
    CHECK(widget.size() == base.size());
}

TEST_CASE("Label hints include each margin once regardless of available content space", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    Label label;
    label.set_contents_margins(2, 1, 3, 5);
    CHECK(label.size_hint() == Size{.width = 5, .height = 7});
    CHECK(label.minimum_size_hint() == label.size_hint());

    label.set_text("界x");
    CHECK(label.size_hint() == Size{.width = 8, .height = 7});
    CHECK(label.minimum_size_hint() == Size{.width = 6, .height = 7});
    label.set_text("\nignored");
    CHECK(label.size_hint() == Size{.width = 5, .height = 7});
    CHECK(label.minimum_size_hint() == Size{.width = 6, .height = 7});

    constexpr auto maximum = std::numeric_limits<int>::max();
    label.set_text("x");
    label.set_contents_margins(maximum, maximum, 0, 0);
    CHECK(label.size_hint() == Size{.width = maximum, .height = maximum});
    CHECK(label.minimum_size_hint() == label.size_hint());
}

TEST_CASE("Label paints styled whole clusters and elides on the middle row", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    Label label{"\x1b[31me\u0301界xy"};
    label.resize({.width = 4, .height = 3});
    ScreenBuffer buffer;
    buffer.clear(label.size(), {});
    Painter         painter{buffer};
    CellStyle const style{.attributes = jb::tui::TextAttribute::Bold};
    painter.set_style(style);

    PaintEvent event{painter, label.rect()};
    REQUIRE(jb::core::Application::send_event(&label, event));
    auto const& first = buffer.cell_at({.x = 0, .y = 1});
    REQUIRE(first.text.kind == CellText::Kind::ClusterRef);
    CHECK(buffer.cluster(first.text.cluster_id) == "e\u0301");
    CHECK(first.style == style);

    auto const& wide = buffer.cell_at({.x = 1, .y = 1});
    CHECK(wide.text.codepoint == U'界');
    CHECK(wide.width == 2);
    CHECK(wide.style == style);
    CHECK(buffer.cell_at({.x = 2, .y = 1}).width == 0);
    CHECK(buffer.cell_at({.x = 3, .y = 1}).text.codepoint == U'…');
    CHECK(buffer.cell_at({.x = 3, .y = 1}).style == style);
    CHECK(buffer.cell_at({.y = 0}).text.codepoint == U' ');
    CHECK(buffer.cell_at({.y = 2}).text.codepoint == U' ');
}

TEST_CASE("A disabled label adds Dim only to its own drawing", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};
    Label                label{"ab"};
    label.resize(label.size_hint());
    ScreenBuffer buffer;
    buffer.clear(label.size(), {});
    Painter         painter{buffer};
    CellStyle const style{
        .foreground = {.kind = jb::tui::ColorKind::Indexed, .index = 3},
        .attributes = jb::tui::TextAttribute::Bold
    };
    painter.set_style(style);
    auto dimmed = style;
    dimmed.attributes.set(jb::tui::TextAttribute::Dim);

    PaintEvent event{painter, label.rect()};
    label.set_enabled(false);
    REQUIRE(jb::core::Application::send_event(&label, event));
    CHECK(buffer.cell_at({}).style == dimmed);
    CHECK(painter.style() == style);

    label.set_enabled(true);
    REQUIRE(jb::core::Application::send_event(&label, event));
    CHECK(buffer.cell_at({}).style == style);
    CHECK(painter.style() == style);
}

TEST_CASE("A clipped paint event preserves the label's alignment and elision width", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    Label label{"abc"};
    label.resize({.width = 7, .height = 3});
    label.set_alignment(AlignRight | AlignBottom);
    ScreenBuffer buffer;
    buffer.clear(label.size(), {.text = {.codepoint = U'.'}});
    Painter painter{buffer};
    painter.intersect_clip_rect({.x = 2, .y = 2, .width = 4, .height = 1});

    PaintEvent event{painter, painter.clip_rect()};
    REQUIRE(jb::core::Application::send_event(&label, event));
    CHECK(buffer.cell_at({.x = 3, .y = 2}).text.codepoint == U'.');
    CHECK(buffer.cell_at({.x = 4, .y = 2}).text.codepoint == U'a');
    CHECK(buffer.cell_at({.x = 5, .y = 2}).text.codepoint == U'b');
    CHECK(buffer.cell_at({.x = 6, .y = 2}).text.codepoint == U'.');

    // The full line is "…345678". Only its four interior columns are visible.
    label.set_text("12345678");
    label.set_text_elide_mode(TextElideMode::ElideLeft);
    REQUIRE(jb::core::Application::send_event(&label, event));
    CHECK(buffer.cell_at({.x = 1, .y = 2}).text.codepoint == U'.');
    CHECK(buffer.cell_at({.x = 2, .y = 2}).text.codepoint == U'4');
    CHECK(buffer.cell_at({.x = 5, .y = 2}).text.codepoint == U'7');
    CHECK(buffer.cell_at({.x = 6, .y = 2}).text.codepoint == U'.');
}

TEST_CASE("Clipping preserves alignment and elision inside the full label contents", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    Label label{"abc"};
    label.resize({.width = 10, .height = 5});
    label.set_contents_margins(2, 1, 2, 1);
    label.set_alignment(AlignRight | AlignBottom);
    ScreenBuffer buffer;
    buffer.clear(label.size(), {.text = {.codepoint = U'.'}});
    Painter painter{buffer};
    painter.intersect_clip_rect({.x = 3, .y = 2, .width = 4, .height = 3});

    // The line ends at x=7 on the last content row, outside the visible columns.
    PaintEvent event{painter, painter.clip_rect()};
    REQUIRE(jb::core::Application::send_event(&label, event));
    CHECK(buffer.cell_at({.x = 4, .y = 3}).text.codepoint == U'.');
    CHECK(buffer.cell_at({.x = 5, .y = 3}).text.codepoint == U'a');
    CHECK(buffer.cell_at({.x = 6, .y = 3}).text.codepoint == U'b');
    CHECK(buffer.cell_at({.x = 7, .y = 3}).text.codepoint == U'.');
    CHECK(buffer.cell_at({.x = 6, .y = 4}).text.codepoint == U'.');

    // The six content columns hold "12345…". The clip reveals only "2345".
    label.set_text("12345678");
    REQUIRE(jb::core::Application::send_event(&label, event));
    CHECK(buffer.cell_at({.x = 3, .y = 3}).text.codepoint == U'2');
    CHECK(buffer.cell_at({.x = 6, .y = 3}).text.codepoint == U'5');
}

TEST_CASE("Only sanitized first-line content reaches label cells and renderer output", "[tui][label]")
{
    jb::tui::Application app{0, nullptr};

    struct Output final : jb::tui::detail::TerminalOutput {
        auto write(std::string_view bytes) -> bool override
        {
            frame.append(bytes);
            return true;
        }

        std::string frame;
    } output;

    Label label{"A\x1b[2J\x1b]0;title\a\x1bPdata\x1b\\\b\u202eB\xff\nignored"};
    label.resize({.width = 8, .height = 1});
    ScreenBuffer buffer;
    buffer.clear(label.size(), {});
    Painter    painter{buffer};
    PaintEvent event{painter, label.rect()};
    REQUIRE(jb::core::Application::send_event(&label, event));
    CHECK(buffer.cell_at({.x = 0}).text.codepoint == U'A');
    CHECK(buffer.cell_at({.x = 1}).text.codepoint == U'B');
    CHECK(buffer.cell_at({.x = 2}).text.codepoint == U'�');
    CHECK(buffer.cell_at({.x = 3}).text.codepoint == U' ');

    jb::tui::detail::AnsiRenderer renderer{output};
    REQUIRE(renderer.present(buffer));
    // The renderer emits its own clear on the first frame, but no input controls.
    CHECK(output.frame == "\x1b[0m\x1b[2J\x1b[1;1HAB�\x1b[0m");

    label.set_text("AB\xff\x1b]unterminated");
    buffer.clear(label.size(), {});
    REQUIRE(jb::core::Application::send_event(&label, event));
    output.frame.clear();
    REQUIRE(renderer.present(buffer));
    CHECK(output.frame.empty());
}
