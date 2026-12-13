#include "render_tree_priv.hpp"

#include <jb/core/application.hpp>
#include <jb/core/event.hpp>
#include <jb/core/object.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/painter.hpp>
#include <jb/tui/screen_buffer.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string>

using jb::tui::CellStyle;
using jb::tui::EventTypes;
using jb::tui::Painter;
using jb::tui::PaintEvent;
using jb::tui::Point;
using jb::tui::Rect;
using jb::tui::ScreenBuffer;
using jb::tui::Widget;
using jb::tui::priv::paint_tree;

namespace {

class PaintWidget : public Widget {
public:
    using Widget::Widget;
    jb::core::Signal<PaintEvent*> painted;

protected:
    auto paint_event(PaintEvent& event) -> void override { emit(painted, &event); }
};

auto add_child(Widget& parent, Rect geometry) -> PaintWidget*
{
    auto* child = new PaintWidget{&parent};
    child->set_geometry(geometry);
    REQUIRE(child->show());
    return child;
}

auto row(ScreenBuffer const& buffer, int y) -> std::u32string
{
    std::u32string result;
    for (int x = 0; x < buffer.size().width; ++x) {
        result += buffer.cell_at({.x = x, .y = y}).text.codepoint;
    }
    return result;
}

} // namespace

TEST_CASE("Widget dispatches only a genuine paint event and borrows its painter", "[tui][paint]")
{
    jb::tui::Application app{0, nullptr};

    STATIC_CHECK(EventTypes::Paint == EventTypes::TuiBase + 5);
    ScreenBuffer buffer;
    Painter      painter{buffer};
    Rect const   expected{.x = 2, .y = 3, .width = 4, .height = 5};
    Rect         region = expected;
    PaintEvent   event{painter, region};
    region = {};

    PaintWidget widget;
    int         calls = 0;
    widget.painted.connect(&widget, [&](PaintEvent* delivered) {
        ++calls;
        CHECK(delivered == &event);
        CHECK(&delivered->painter() == &painter);
        CHECK(delivered->rect() == expected);
    });

    jb::core::Event forged{EventTypes::Paint};
    CHECK_FALSE(jb::core::Application::send_event(&widget, forged));
    CHECK(calls == 0);
    CHECK_FALSE(event.accepted());
    CHECK(jb::core::Application::send_event(&widget, event));
    CHECK(calls == 1);

    Widget base;
    CHECK(jb::core::Application::send_event(&base, event));
}

TEST_CASE("Visible widgets paint in tree order with independent local painter state", "[tui][paint]")
{
    jb::tui::Application app{0, nullptr};
    PaintWidget          root;
    root.set_geometry({.x = -1, .y = 1, .width = 9, .height = 3});
    REQUIRE(root.show());

    auto* first      = add_child(root, {.x = -1, .y = -1, .width = 8, .height = 3});
    auto* grandchild = add_child(*first, {.x = 5, .y = 2, .width = 5, .height = 2});
    new jb::core::Object{&root};
    auto* last = add_child(root, {.x = 6, .width = 8, .height = 2});

    ScreenBuffer buffer;
    buffer.clear({.width = 10, .height = 4}, {});
    Painter         painter{buffer};
    CellStyle const ink{
        .foreground = {.kind = jb::tui::ColorKind::Indexed, .index = 5}
    };
    painter.set_style(ink);
    painter.set_translation({.x = 3});
    Rect const caller_clip{.x = -1, .width = 8, .height = 4};
    painter.intersect_clip_rect(caller_clip);

    std::string order;
    auto        observe = [&](PaintWidget& widget, char label, Point origin, Rect clip) {
        widget.painted.connect(&widget, [&, label, origin, clip](PaintEvent* event) {
            order        += label;
            auto& target  = event->painter();
            CHECK(&target == &painter);
            CHECK(target.style() == CellStyle{});
            CHECK(target.translation() == origin);
            CHECK(target.clip_rect() == clip);
            CHECK(event->rect() == clip);
            target.fill_rect(widget.rect(), label);

            target.set_style(ink);
            target.translate({.x = -100});
            target.intersect_clip_rect({});
            event->ignore();
        });
    };
    observe(root, 'r', {.x = -1, .y = 1}, {.x = 3, .width = 6, .height = 2});
    observe(*first, 'a', {.x = -2}, {.x = 4, .y = 1, .width = 4, .height = 2});
    observe(*grandchild, 'g', {.x = 3, .y = 2}, {.width = 3, .height = 1});
    observe(*last, 'b', {.x = 5, .y = 1}, {.width = 3, .height = 2});

    paint_tree(root, painter, {.x = 1, .width = 8, .height = 3});
    CHECK(order == "ragb");
    CHECK(row(buffer, 0) == U"          ");
    CHECK(row(buffer, 1) == U"  aaabbb  ");
    CHECK(row(buffer, 2) == U"  aggbbb  ");
    CHECK(row(buffer, 3) == U"          ");
    CHECK(painter.style() == ink);
    CHECK(painter.translation() == Point{.x = 3});
    CHECK(painter.clip_rect() == caller_clip);
}

TEST_CASE("Hidden and fully clipped branches receive no paint events", "[tui][paint]")
{
    jb::tui::Application app{0, nullptr};
    PaintWidget          root;
    root.resize({.width = 2, .height = 1});
    auto* hidden = add_child(root, root.rect());
    hidden->hide();
    auto* below_hidden  = add_child(*hidden, root.rect());
    auto* outside       = add_child(root, {.x = 2, .width = 2, .height = 1});
    auto* below_outside = add_child(*outside, {.x = -2, .width = 2, .height = 1});

    std::string order;
    root.painted.connect(&root, [&](PaintEvent*) { order += 'r'; });
    for (auto* skipped : {hidden, below_hidden, outside, below_outside}) {
        skipped->painted.connect(skipped, [](PaintEvent*) { FAIL("paint delivered to an invisible branch"); });
    }

    ScreenBuffer buffer;
    buffer.clear(root.size(), {});
    Painter painter{buffer};
    paint_tree(root, painter, buffer.rect());
    CHECK(order.empty());
    REQUIRE(root.show());
    paint_tree(root, painter, {});
    CHECK(order.empty());
    paint_tree(root, painter, buffer.rect());
    CHECK(order == "r");
}

TEST_CASE("A paint callback can remove pending siblings from the traversal", "[tui][paint]")
{
    jb::tui::Application app{0, nullptr};
    PaintWidget          root;
    root.resize({.width = 2, .height = 1});
    REQUIRE(root.show());
    auto* first   = add_child(root, root.rect());
    auto* removed = add_child(root, root.rect());
    auto* moved   = add_child(root, root.rect());
    auto* last    = add_child(root, root.rect());

    std::string order;
    first->painted.connect(first, [&](PaintEvent*) {
        order += 'a';
        if (removed) {
            delete removed;
            removed = nullptr;
            REQUIRE(moved->set_parent(first));
        }
    });
    removed->painted.connect(removed, [](PaintEvent*) { FAIL("paint delivered after deletion"); });
    moved->painted.connect(moved, [&](PaintEvent*) { order += 'm'; });
    last->painted.connect(last, [&](PaintEvent*) { order += 'b'; });

    ScreenBuffer buffer;
    buffer.clear(root.size(), {});
    Painter painter{buffer};
    paint_tree(root, painter, buffer.rect());
    CHECK(order == "ab");
    order.clear();
    paint_tree(root, painter, buffer.rect());
    CHECK(order == "amb");
}

TEST_CASE("A changed ancestor's clip takes effect on the next paint pass", "[tui][paint]")
{
    jb::tui::Application app{0, nullptr};
    PaintWidget          root;
    root.resize({.width = 4, .height = 1});
    REQUIRE(root.show());
    auto* parent = add_child(root, root.rect());
    auto* child  = add_child(*parent, root.rect());
    parent->painted.connect(parent, [parent](PaintEvent*) { parent->resize({.width = 2, .height = 1}); });
    child->painted.connect(child, [](PaintEvent* event) {
        CHECK(event->rect() == Rect{.width = 2, .height = 1});
        event->painter().fill_rect(event->rect(), U'c');
    });

    ScreenBuffer buffer;
    buffer.clear(root.size(), {});
    Painter painter{buffer};
    paint_tree(root, painter, buffer.rect());
    CHECK(row(buffer, 0) == U"    ");
    paint_tree(root, painter, buffer.rect());
    CHECK(row(buffer, 0) == U"cc  ");
}

TEST_CASE("Paint clips preserve visible local cells near the coordinate limit", "[tui][paint]")
{
    constexpr int        limit = std::numeric_limits<int>::max();
    jb::tui::Application app{0, nullptr};
    PaintWidget          root;
    root.set_geometry({.x = 2 - limit, .width = limit, .height = 1});
    REQUIRE(root.show());
    auto* child = add_child(root, {.x = limit - 1, .width = limit, .height = 1});
    root.painted.connect(&root, [](PaintEvent* event) {
        CHECK(event->rect() == Rect{.x = limit - 2, .width = 2, .height = 1});
        event->painter().fill_rect(event->rect(), U'r');
        event->accept();
    });
    child->painted.connect(child, [](PaintEvent* event) {
        CHECK(event->rect() == Rect{.width = 1, .height = 1});
        event->painter().fill_rect(event->rect(), U'c');
    });

    ScreenBuffer buffer;
    buffer.clear({.width = 3, .height = 1}, {});
    Painter painter{buffer};
    paint_tree(root, painter, buffer.rect());
    CHECK(row(buffer, 0) == U"rc ");
}
