#include "support/operational_log_capture.hpp"
#include "support/tui_layout.hpp"

#include <jb/core/event.hpp>
#include <jb/core/event_loop.hpp>
#include <jb/core/event_loop_types.hpp>
#include <jb/core/logging.hpp>
#include <jb/core/object.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/box_layout.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/input.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <limits>
#include <stdexcept>
#include <vector>

using jb::core::EventFlag;
using jb::core::Object;
using jb::core::ProcessEventsResult;
using jb::tui::Application;
using jb::tui::EventTypes;
using jb::tui::FocusPolicy;
using jb::tui::FocusReason;
using jb::tui::KeyModifier;
using jb::tui::KeyModifiers;
using jb::tui::MouseButton;
using jb::tui::MouseButtons;
using jb::tui::MouseEvent;
using jb::tui::Orientation;
using jb::tui::Point;
using jb::tui::Rect;
using jb::tui::Widget;

namespace {

class MouseProbe : public Widget {
public:
    using Widget::Widget;

    jb::core::Signal<MouseEvent*> pressed;
    jb::core::Signal<MouseEvent*> released;
    jb::core::Signal<MouseEvent*> moved;
    jb::core::Signal<FocusReason> entered;
    jb::core::Signal<FocusReason> left;
    jb::core::Signal<>            painted;

protected:
    void mouse_press_event(MouseEvent& event) override { emit(pressed, &event); }

    void mouse_release_event(MouseEvent& event) override { emit(released, &event); }

    void mouse_move_event(MouseEvent& event) override { emit(moved, &event); }

    void focus_in_event(jb::tui::FocusInEvent& event) override { emit(entered, event.reason()); }

    void focus_out_event(jb::tui::FocusOutEvent& event) override { emit(left, event.reason()); }

    void paint_event(jb::tui::PaintEvent& /*event*/) override { emit(painted); }
};

auto add_widget(Widget& parent, Rect bounds, FocusPolicy policy = FocusPolicy::NoFocus) -> MouseProbe*
{
    auto* widget = new MouseProbe{&parent};
    widget->set_geometry(bounds);
    widget->set_focus_policy(policy);
    REQUIRE(widget->show());
    return widget;
}

struct Tree {
    Application app{0, nullptr};
    MouseProbe  root;

    Tree()
    {
        root.resize({.width = 16, .height = 8});
        REQUIRE(root.show());
    }

    auto press(Point screen_pos, MouseButton button = MouseButton::Left) -> bool
    {
        MouseEvent event{EventTypes::MousePress, screen_pos, button};
        return app.dispatch_mouse_event(event);
    }

    void pump_tasks() { REQUIRE(app.process_events(EventFlag::Tasks) != ProcessEventsResult::Failed); }
};

} // namespace

TEST_CASE("Mouse hit testing uses Core paint order even over blank cells and against layout order", "[tui][mouse]")
{
    Tree       tree;
    Rect const overlap{.x = 2, .y = 1, .width = 6, .height = 4};
    auto*      bottom = add_widget(tree.root, overlap);
    auto*      top    = add_widget(tree.root, overlap);
    auto*      layout = new jb::tui::HBoxLayout;
    REQUIRE(layout->add_widget(top));
    REQUIRE(layout->add_widget(bottom));
    REQUIRE(tree.root.set_layout(layout));

    // Override the committed positions while the box's arrangement is queued.
    bottom->set_geometry(overlap);
    top->set_geometry(overlap);
    std::vector<Widget*> recipients;
    Object               observer;
    for (auto* widget : {bottom, top}) {
        widget->pressed.connect(&observer, [&, widget](MouseEvent* event) {
            recipients.push_back(widget);
            event->accept();
        });
    }
    CHECK(tree.press({.x = 3, .y = 2}));
    CHECK(recipients == std::vector<Widget*>{top});

    top->hide();
    recipients.clear();
    CHECK(tree.press({.x = 3, .y = 2}));
    CHECK(recipients == std::vector<Widget*>{bottom});
}

TEST_CASE("Mouse hit testing clips against ancestor outer rectangles and the viewport", "[tui][mouse]")
{
    Tree tree;
    tree.root.move({.x = 2, .y = 1});
    auto* container = add_widget(tree.root, {.x = 2, .y = 1, .width = 6, .height = 4});
    container->set_contents_margins({.left = 3, .top = 2});
    auto* child = add_widget(*container, {.x = -2, .y = -1, .width = 8, .height = 5});
    auto* zero  = add_widget(tree.root, {.x = 1, .y = 0, .width = 0, .height = 6});
    auto* edge  = add_widget(tree.root, {.x = 12, .y = 1, .width = 4, .height = 2});

    Widget* recipient = nullptr;
    Object  observer;
    for (auto* widget : {child, container, zero, edge, &tree.root}) {
        widget->pressed.connect(&observer, [&, widget](MouseEvent* event) {
            recipient = widget;
            event->accept();
        });
    }

    REQUIRE(tree.press({.x = 4, .y = 2})); // In the visible part of the child, inside the parent's margins.
    CHECK(recipient == child);
    REQUIRE(tree.press({.x = 3, .y = 2})); // Child would cover this cell without ancestor clipping.
    CHECK(recipient == &tree.root);
    REQUIRE(tree.press({.x = 15, .y = 2}));
    CHECK(recipient == edge);
    recipient = nullptr;
    CHECK_FALSE(tree.press({.x = 16, .y = 2})); // Root and edge widget extend beyond the viewport.
    CHECK_FALSE(tree.press({.x = 1, .y = 2}));  // Inside viewport but left of the root.
    CHECK_FALSE(tree.press({.x = -1, .y = 2}));
    CHECK(recipient == nullptr);
}

TEST_CASE("A disabled topmost hit blocks delivery and click focus", "[tui][mouse]")
{
    Tree       tree;
    Rect const bounds{.width = 6, .height = 4};
    auto*      bottom = add_widget(tree.root, bounds, FocusPolicy::StrongFocus);
    auto*      box    = add_widget(tree.root, bounds);
    auto*      top    = add_widget(*box, bounds, FocusPolicy::ClickFocus);
    REQUIRE(bottom->set_focus());
    Object observer;
    for (auto* widget : {top, box, bottom, &tree.root}) {
        widget->pressed.connect(&observer, [](MouseEvent*) { FAIL("Dispatched through a disabled hit"); });
    }

    SECTION("The hit itself is disabled")
    {
        top->set_enabled(false);
    }
    SECTION("The hit inherits disablement")
    {
        box->set_enabled(false);
    }

    CHECK_FALSE(tree.press({.x = 2, .y = 2}));
    CHECK(bottom->has_focus());
}

TEST_CASE("Left mouse press applies the click focus policy before an ignored handler", "[tui][mouse]")
{
    auto const policy =
        GENERATE(FocusPolicy::NoFocus, FocusPolicy::TabFocus, FocusPolicy::ClickFocus, FocusPolicy::StrongFocus);
    auto const takes_focus = policy == FocusPolicy::ClickFocus || policy == FocusPolicy::StrongFocus;

    Tree  tree;
    auto* target = add_widget(tree.root, {.width = 6, .height = 4}, policy);
    auto* old    = add_widget(tree.root, {.x = 8, .width = 4, .height = 4}, FocusPolicy::StrongFocus);
    REQUIRE(old->set_focus());

    int                      presses = 0;
    Object                   observer;
    std::vector<FocusReason> entered;
    target->entered.connect(&observer, [&](FocusReason reason) { entered.push_back(reason); });
    target->pressed.connect(&observer, [&](MouseEvent*) {
        CHECK(target->has_focus() == takes_focus);
        CHECK(entered.size() == (takes_focus ? 1 : 0));
        ++presses;
    });

    CHECK_FALSE(tree.press({.x = 2, .y = 2}));
    CHECK(presses == 1);
    CHECK(tree.app.focus_widget() == (takes_focus ? target : old));
    if (takes_focus) {
        CHECK(entered == std::vector{FocusReason::Mouse});
    }
}

TEST_CASE("An ignored press uses the nearest eligible ancestor for click focus", "[tui][mouse]")
{
    Tree tree;
    tree.root.set_focus_policy(FocusPolicy::StrongFocus);
    auto*  parent = add_widget(tree.root, {.width = 8, .height = 4}, FocusPolicy::ClickFocus);
    auto*  hit    = add_widget(*parent, {.width = 4, .height = 4}, FocusPolicy::TabFocus);
    Object observer;
    hit->pressed.connect(&observer, [&](MouseEvent*) { CHECK(parent->has_focus()); });
    CHECK_FALSE(tree.press({.x = 2, .y = 2}));
    CHECK(parent->has_focus());
}

TEST_CASE("Ignored mouse events bubble with per-receiver coordinates until accepted", "[tui][mouse]")
{
    Tree tree;
    tree.root.move({.x = 1, .y = 1});
    auto* parent = add_widget(tree.root, {.x = 3, .width = 8, .height = 4});
    auto* child  = add_widget(*parent, {.x = 2, .y = 1, .width = 4, .height = 3});

    Point const screen{.x = 7, .y = 2};
    MouseEvent  event{
        EventTypes::MousePress,
        screen,
        MouseButton::Right,
        MouseButtons{MouseButton::Right, MouseButton::Left},
        KeyModifiers{KeyModifier::Alt}
    };
    std::vector<Point> received;
    Widget*            acceptor = nullptr;
    Object             observer;
    for (auto* widget : {child, parent, &tree.root}) {
        widget->pressed.connect(&observer, [&, widget](MouseEvent* input) {
            REQUIRE(input == &event);
            CHECK(input->screen_pos() == screen);
            CHECK(input->button() == MouseButton::Right);
            CHECK(input->buttons().bits() == MouseButtons{MouseButton::Right, MouseButton::Left}.bits());
            CHECK(input->modifiers().bits() == KeyModifiers{KeyModifier::Alt}.bits());
            CHECK_FALSE(input->accepted());
            received.push_back(input->local_pos());
            if (widget == acceptor) {
                input->accept();
            }
        });
    }

    SECTION("Ignored input reaches the root")
    {
        CHECK_FALSE(tree.app.dispatch_mouse_event(event));
        CHECK(received == std::vector<Point>{
                              {1, 0},
                              {3, 1},
                              {6, 1}
        });
    }
    SECTION("The child accepts before any parent receives the event")
    {
        acceptor = child;
        CHECK(tree.app.dispatch_mouse_event(event));
        CHECK(received == std::vector<Point>{
                              {1, 0}
        });

        received.clear();
        CHECK(tree.app.dispatch_mouse_event(event)); // An already accepted event is inert.
        CHECK(received.empty());
    }
    SECTION("A nested dispatch restores the outer callback's coordinates")
    {
        acceptor = parent;
        child->pressed.connect(&observer, [&](MouseEvent* input) {
            child->move({.x = 5, .y = 1});
            CHECK(tree.app.dispatch_mouse_event(*input));
            CHECK(input->local_pos() == Point{1, 0});
        });

        CHECK(tree.app.dispatch_mouse_event(event));
        CHECK(received == std::vector<Point>{
                              {1, 0},
                              {3, 1}
        });
    }
    SECTION("Direct Core dispatch only recognizes the child handler and leaves coordinates alone")
    {
        CHECK(Application::send_event(child, event));
        CHECK_FALSE(event.accepted());
        CHECK(received == std::vector<Point>{{}});
    }
}

TEST_CASE("Mouse release and move hit-test independently even with held buttons", "[tui][mouse]")
{
    Tree   tree;
    auto*  first  = add_widget(tree.root, {.width = 5, .height = 4}, FocusPolicy::ClickFocus);
    auto*  second = add_widget(tree.root, {.x = 6, .width = 5, .height = 4}, FocusPolicy::StrongFocus);
    Object observer;
    first->released.connect(&observer, [](MouseEvent*) { FAIL("Release was captured by first widget"); });
    first->moved.connect(&observer, [](MouseEvent*) { FAIL("Move was captured by first widget"); });
    int visits = 0;
    second->released.connect(&observer, [&](MouseEvent* event) {
        CHECK(event->local_pos() == Point{1, 1});
        ++visits;
        event->accept();
    });
    second->moved.connect(&observer, [&](MouseEvent* event) {
        CHECK(event->local_pos() == Point{1, 2});
        ++visits;
        event->accept();
    });

    CHECK_FALSE(tree.press({.x = 1, .y = 1}));
    REQUIRE(first->has_focus());
    MouseEvent move{
        EventTypes::MouseMove,
        {.x = 7, .y = 2},
        MouseButton::None,
        MouseButtons{MouseButton::Left}
    };
    CHECK(tree.app.dispatch_mouse_event(move));
    MouseEvent release{
        EventTypes::MouseRelease,
        {.x = 7, .y = 1},
        MouseButton::Left,
        MouseButtons{MouseButton::Right}
    };
    CHECK(tree.app.dispatch_mouse_event(release));
    CHECK(visits == 2);
    CHECK_FALSE(tree.press({.x = 7, .y = 1}, MouseButton::Right));
    CHECK_FALSE(tree.press({.x = 14, .y = 6}));
    CHECK(first->has_focus());
}

TEST_CASE("Focus callbacks can invalidate the original mouse hit without replay", "[tui][mouse][mutation]")
{
    Tree       tree;
    Rect const bounds{.width = 6, .height = 4};
    auto*      backing = add_widget(tree.root, bounds);
    auto*      parent  = add_widget(tree.root, bounds);
    auto*      hit     = add_widget(*parent, bounds, FocusPolicy::ClickFocus);
    auto*      old     = add_widget(tree.root, {.x = 8, .width = 5, .height = 4}, FocusPolicy::StrongFocus);
    REQUIRE(old->set_focus());

    Object observer;
    for (auto* receiver : {backing, parent, hit, &tree.root, old}) {
        receiver->pressed.connect(&observer, [](MouseEvent*) { FAIL("Delivered an invalidated mouse event"); });
    }

    SECTION("The original hit is destroyed and replaced in FocusOut")
    {
        old->left.connect(&observer, [&](FocusReason reason) {
            CHECK(reason == FocusReason::Mouse);
            delete hit;
            auto* replacement = add_widget(*parent, bounds);
            replacement->pressed.connect(&observer, [](MouseEvent*) { FAIL("Replayed to a replacement"); });
        });
    }
    SECTION("FocusOut reparents the still-topmost hit without changing its screen bounds")
    {
        old->left.connect(&observer, [&](FocusReason) {
            auto* next_parent = add_widget(tree.root, bounds);
            next_parent->pressed.connect(&observer, [](MouseEvent*) { FAIL("Bubbled on a replacement route"); });
            REQUIRE(hit->set_parent(next_parent));
        });
    }
    SECTION("FocusIn moves the hit without uncovering the pointer")
    {
        hit->entered.connect(&observer, [&](FocusReason) { hit->move({.x = 1}); });
    }
    SECTION("FocusIn hides the hit")
    {
        hit->entered.connect(&observer, [&](FocusReason) { hit->hide(); });
    }
    SECTION("FocusIn disables an ancestor")
    {
        hit->entered.connect(&observer, [&](FocusReason) { parent->set_enabled(false); });
    }
    SECTION("FocusIn puts another widget above the live, unchanged hit")
    {
        hit->entered.connect(&observer, [&](FocusReason) {
            auto* overlay = add_widget(tree.root, bounds);
            overlay->pressed.connect(&observer, [](MouseEvent*) { FAIL("Replayed to a new overlay"); });
        });
    }

    CHECK_FALSE(tree.press({.x = 2, .y = 2}));
}

TEST_CASE("Focus redirection preserves delivery to a still-current hit", "[tui][mouse][mutation]")
{
    Tree  tree;
    auto* hit = add_widget(tree.root, {.width = 5, .height = 4}, FocusPolicy::ClickFocus);
    auto* old = add_widget(tree.root, {.x = 6, .width = 5, .height = 4}, FocusPolicy::StrongFocus);
    REQUIRE(old->set_focus());

    Object observer;
    old->left.connect(&observer, [&](FocusReason reason) {
        if (reason == FocusReason::Mouse) {
            REQUIRE(old->set_focus());
        }
    });
    hit->pressed.connect(&observer, [&](MouseEvent* event) {
        CHECK(old->has_focus());
        event->accept();
    });

    CHECK(tree.press({.x = 2, .y = 2}));
    CHECK(old->has_focus());
}

TEST_CASE("Mouse handlers can invalidate pending bubbling", "[tui][mouse][mutation]")
{
    Tree   tree;
    auto*  parent = add_widget(tree.root, {.width = 6, .height = 4});
    auto*  hit    = add_widget(*parent, {.width = 6, .height = 4});
    Object observer;
    parent->pressed.connect(&observer, [](MouseEvent*) { FAIL("Bubbled after the original route changed"); });
    tree.root.pressed.connect(&observer, [](MouseEvent*) { FAIL("Replayed to the root"); });

    SECTION("The parent moves while both widgets still cover the point")
    {
        hit->pressed.connect(&observer, [&](MouseEvent*) { parent->move({.x = 1}); });
    }
    SECTION("The handler reinstalls the original root")
    {
        hit->pressed.connect(&observer, [&](MouseEvent*) {
            REQUIRE(tree.app.set_main_widget(nullptr));
            REQUIRE(tree.app.set_main_widget(&tree.root));
        });
    }

    CHECK_FALSE(tree.press({.x = 2, .y = 2}, MouseButton::Right));
}

TEST_CASE("Mouse clipping and local coordinates handle signed extremes and cancelling origins", "[tui][mouse]")
{
    Tree           tree;
    constexpr auto high = std::numeric_limits<int>::max();
    constexpr auto low  = std::numeric_limits<int>::min();

    // Only the far edge of this root overlaps the viewport. No large buffer
    // is allocated because the test leaves the queued frame untouched.
    tree.root.set_geometry({.x = high - 4, .width = high, .height = 2});
    auto*  branch  = add_widget(tree.root, {.x = low + 8, .width = high, .height = 2});
    auto*  hit     = add_widget(*branch, {.x = high - 7, .width = 8, .height = 2});
    auto*  outside = add_widget(tree.root, {.x = 12, .y = low, .width = high, .height = high});
    Object observer;
    int    visits = 0;
    outside->pressed.connect(&observer, [](MouseEvent*) { FAIL("Hit a widget beyond the coordinate range"); });
    hit->pressed.connect(&observer, [&](MouseEvent* event) {
        CHECK(event->local_pos() == Point{1, 1});
        ++visits;
    });
    branch->pressed.connect(&observer, [&](MouseEvent* event) {
        CHECK(event->local_pos() == Point{high - 6, 1});
        ++visits;
    });

    CHECK_FALSE(tree.press({.x = high - 3, .y = 1}));
    CHECK(visits == 2);
    CHECK_FALSE(tree.press({.x = high, .y = 1}));
    CHECK_FALSE(tree.press({.x = low, .y = low}));
    CHECK(visits == 2);
}

TEST_CASE("Mouse dispatch leaves layout and queued work deferred even when callbacks throw", "[tui][mouse]")
{
    Tree  tree;
    auto* hit    = add_widget(tree.root, {.width = 6, .height = 4}, FocusPolicy::ClickFocus);
    auto* layout = new jb::test::CountingBox{Orientation::Horizontal, nullptr};
    REQUIRE(layout->add_widget(hit));
    REQUIRE(tree.root.set_layout(layout));
    tree.pump_tasks();
    REQUIRE(hit->geometry().width > 0);

    auto const arrangements = layout->probe().arrangements;
    int        paints       = 0;
    bool       task_ran     = false;
    Object     observer;
    tree.root.painted.connect(&observer, [&] { ++paints; });
    REQUIRE(tree.app.event_loop()->post([&] { task_ran = true; }));
    hit->update_geometry();

    MouseEvent event{EventTypes::MousePress, {}, MouseButton::Left};
    SECTION("A press reaches committed geometry while layout is pending")
    {
        hit->pressed.connect(&observer, [](MouseEvent* input) { input->accept(); });
        CHECK(tree.app.dispatch_mouse_event(event));
    }
    SECTION("A mouse handler throws after focus commits")
    {
        hit->pressed.connect(&observer, [](MouseEvent*) { throw std::runtime_error{"mouse handler failed"}; });
        CHECK_THROWS_AS(tree.app.dispatch_mouse_event(event), std::runtime_error);
        CHECK_FALSE(event.accepted());
    }
    SECTION("A focus handler throws before mouse delivery")
    {
        hit->entered.connect(&observer, [](FocusReason) { throw std::runtime_error{"focus handler failed"}; });
        hit->pressed.connect(&observer, [](MouseEvent*) { FAIL("Delivered after an interrupted focus callback"); });
        CHECK_THROWS_AS(tree.app.dispatch_mouse_event(event), std::runtime_error);
        CHECK_FALSE(event.accepted());
    }

    CHECK(hit->has_focus());
    CHECK_FALSE(task_ran);
    CHECK(paints == 0);
    CHECK(layout->probe().arrangements == arrangements);
    tree.pump_tasks();
    CHECK(task_ran);
    CHECK(paints == 1);
    CHECK(layout->probe().arrangements == arrangements + 1);
}

TEST_CASE("An invalid MouseEvent stays inert when its constructor diagnostic returns", "[tui][mouse]")
{
    Tree   tree;
    auto*  hit = add_widget(tree.root, {.width = 5, .height = 4}, FocusPolicy::ClickFocus);
    Object observer;
    hit->pressed.connect(&observer, [](MouseEvent*) { FAIL("Dispatched an inert mouse event"); });

    jb::test::OperationalLogGuard logs;
    logs.capture->set_abort_on_fatal_error(false);
    MouseEvent event{
        EventTypes::KeyPress,
        {.x = 1, .y = 1},
        MouseButton::Left
    };
    REQUIRE(event.type() == jb::core::Event::None);
    CHECK_FALSE(tree.app.dispatch_mouse_event(event));
    CHECK(tree.app.focus_widget() == nullptr);

    auto const records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().level == jb::core::LogLevel::Fatal);
}
