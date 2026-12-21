#include "support/operational_log_capture.hpp"

#include <jb/core/event.hpp>
#include <jb/core/event_loop.hpp>
#include <jb/core/event_loop_types.hpp>
#include <jb/core/logging.hpp>
#include <jb/core/object.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/input.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using jb::core::Object;
using jb::tui::Application;
using jb::tui::EventTypes;
using jb::tui::FocusPolicy;
using jb::tui::FocusReason;
using jb::tui::Key;
using jb::tui::KeyEvent;
using jb::tui::KeyModifier;
using jb::tui::KeyModifiers;
using jb::tui::Widget;

namespace {

class KeyProbe : public Widget {
public:
    using Widget::Widget;

    jb::core::Signal<KeyEvent*>   pressed;
    jb::core::Signal<KeyEvent*>   released;
    jb::core::Signal<FocusReason> entered;
    jb::core::Signal<bool>        enabled_notified;
    jb::core::Signal<>            painted;

protected:
    void key_press_event(KeyEvent& event) override { emit(pressed, &event); }

    void key_release_event(KeyEvent& event) override { emit(released, &event); }

    void focus_in_event(jb::tui::FocusInEvent& event) override { emit(entered, event.reason()); }

    void enabled_change_event(jb::tui::EnabledChangeEvent& event) override { emit(enabled_notified, event.enabled()); }

    void paint_event(jb::tui::PaintEvent& /*event*/) override { emit(painted); }
};

auto add_widget(Widget& parent, FocusPolicy policy = FocusPolicy::TabFocus) -> KeyProbe*
{
    auto* widget = new KeyProbe{&parent};
    widget->set_focus_policy(policy);
    REQUIRE(widget->show());
    return widget;
}

struct Tree {
    Application app{0, nullptr};
    KeyProbe    root;
    KeyProbe*   branch = add_widget(root, FocusPolicy::NoFocus);
    KeyProbe*   first  = add_widget(*branch);
    KeyProbe*   last   = add_widget(root, FocusPolicy::StrongFocus);

    Tree() { REQUIRE(root.show()); }
};

void check_tab(Application& app, Widget const& expected, KeyModifiers modifiers = {})
{
    KeyEvent event{EventTypes::KeyPress, Key::Tab, modifiers, "\t"};
    REQUIRE(app.dispatch_key_event(event));
    CHECK(event.accepted());
    CHECK(app.focus_widget() == &expected);
}

} // namespace

TEST_CASE("Keyboard dispatch bubbles the original owned event through the focus ancestry", "[tui][keyboard]")
{
    Tree tree;
    REQUIRE(tree.first->set_focus());

    auto press = [] {
        std::string const source = "e\u0301界";
        return KeyEvent{
            EventTypes::KeyPress,
            Key::Character,
            {KeyModifier::Shift, KeyModifier::Alt},
            source,
            true
        };
    }();

    std::vector<Widget*> recipients;
    Object               observer;
    for (auto* receiver : {tree.first, tree.branch, &tree.root, tree.last}) {
        receiver->pressed.connect(&observer, [&, receiver](KeyEvent* event) {
            REQUIRE(event == &press);
            CHECK(event->text() == "e\u0301界");
            CHECK(event->key() == Key::Character);
            CHECK(event->modifiers().bits() == KeyModifiers{KeyModifier::Shift, KeyModifier::Alt}.bits());
            CHECK(event->auto_repeat());
            CHECK_FALSE(event->accepted());
            recipients.push_back(receiver);
        });
    }

    CHECK(Application::send_event(tree.first, press)); // Core recognizes an ignored key.
    CHECK_FALSE(press.accepted());
    CHECK(recipients == std::vector<Widget*>{tree.first});

    recipients.clear();
    CHECK_FALSE(tree.app.dispatch_key_event(press));
    CHECK(recipients == std::vector<Widget*>{tree.first, tree.branch, &tree.root});
    CHECK_FALSE(press.accepted());
}

TEST_CASE("An accepting key handler prevents further delivery and Tab traversal", "[tui][keyboard]")
{
    Tree tree;
    REQUIRE(tree.first->set_focus());
    KeyEvent             tab{EventTypes::KeyPress, Key::Tab};
    std::vector<Widget*> recipients;
    KeyProbe*            acceptor = nullptr;
    Object               observer;
    for (auto* receiver : {tree.first, tree.branch, &tree.root, tree.last}) {
        receiver->pressed.connect(&observer, [&, receiver](KeyEvent* event) {
            REQUIRE(event == &tab);
            recipients.push_back(receiver);
            if (receiver == acceptor) {
                event->accept();
            }
        });
    }

    SECTION("The child accepts")
    {
        acceptor = tree.first;
    }
    SECTION("The root intercepts")
    {
        acceptor = &tree.root;
    }

    REQUIRE(tree.app.dispatch_key_event(tab));
    CHECK(tab.accepted());
    CHECK(tree.first->has_focus());
    if (acceptor == tree.first) {
        CHECK(recipients == std::vector<Widget*>{tree.first});
    }
    else {
        CHECK(recipients == std::vector<Widget*>{tree.first, tree.branch, &tree.root});
    }
}

TEST_CASE("Tab and Shift+Tab select at either end and wrap through eligible candidates", "[tui][keyboard]")
{
    Tree                     tree;
    std::vector<FocusReason> reasons;
    Object                   observer;
    for (auto* candidate : {tree.first, tree.last}) {
        candidate->entered.connect(&observer, [&](FocusReason reason) { reasons.push_back(reason); });
    }

    check_tab(tree.app, *tree.first);
    check_tab(tree.app, *tree.last);
    check_tab(tree.app, *tree.first);

    KeyModifiers const shift{KeyModifier::Shift};
    check_tab(tree.app, *tree.last, shift);
    check_tab(tree.app, *tree.first, shift);
    tree.app.clear_focus();
    check_tab(tree.app, *tree.last, shift);
    CHECK(reasons == std::vector{FocusReason::Tab,
                                 FocusReason::Tab,
                                 FocusReason::Tab,
                                 FocusReason::Backtab,
                                 FocusReason::Backtab,
                                 FocusReason::Backtab});
}

TEST_CASE("Tab accepts a sole candidate and leaves an empty candidate set ignored", "[tui][keyboard]")
{
    Tree tree;
    tree.last->set_focus_policy(FocusPolicy::ClickFocus);
    int    enters = 0;
    Object observer;
    tree.first->entered.connect(&observer, [&](FocusReason) { ++enters; });

    check_tab(tree.app, *tree.first);
    check_tab(tree.app, *tree.first);
    check_tab(tree.app, *tree.first, KeyModifier::Shift);
    CHECK(enters == 1);

    // From a ClickFocus anchor, Tab wraps to the only traversable widget.
    REQUIRE(tree.last->set_focus());
    check_tab(tree.app, *tree.first);
    CHECK(enters == 2);

    tree.first->set_focus_policy(FocusPolicy::ClickFocus);
    for (auto modifiers : {KeyModifiers{}, KeyModifiers{KeyModifier::Shift}}) {
        KeyEvent event{EventTypes::KeyPress, Key::Tab, modifiers};
        CHECK_FALSE(tree.app.dispatch_key_event(event));
        CHECK_FALSE(event.accepted());
        CHECK(tree.first->has_focus());
    }
}

TEST_CASE("Other modifiers, key release and tab text do not trigger traversal", "[tui][keyboard]")
{
    Tree tree;
    REQUIRE(tree.first->set_focus());

    constexpr std::array excluded{
        KeyModifiers{KeyModifier::Ctrl},
        KeyModifiers{KeyModifier::Alt},
        KeyModifiers{KeyModifier::Meta},
        KeyModifiers{KeyModifier::Ctrl, KeyModifier::Shift},
        KeyModifiers{KeyModifier::Alt, KeyModifier::Shift},
        KeyModifiers{KeyModifier::Meta, KeyModifier::Shift},
        KeyModifiers{KeyModifier::Ctrl, KeyModifier::Alt},
        KeyModifiers{KeyModifier::Shift, KeyModifier::Ctrl, KeyModifier::Alt, KeyModifier::Meta}
    };
    for (auto modifiers : excluded) {
        CAPTURE(modifiers.bits());
        KeyEvent tab{EventTypes::KeyPress, Key::Tab, modifiers};
        CHECK_FALSE(tree.app.dispatch_key_event(tab));
        CHECK(tree.first->has_focus());
    }

    KeyEvent             release{EventTypes::KeyRelease, Key::Tab};
    std::vector<Widget*> releases;
    Object               observer;
    for (auto* receiver : {tree.first, tree.branch, &tree.root}) {
        receiver->released.connect(&observer, [&, receiver](KeyEvent* event) {
            CHECK(event == &release);
            releases.push_back(receiver);
        });
    }
    CHECK_FALSE(tree.app.dispatch_key_event(release));
    CHECK(releases == std::vector<Widget*>{tree.first, tree.branch, &tree.root});
    CHECK(tree.first->has_focus());

    KeyEvent character{EventTypes::KeyPress, Key::Character, {}, "\t"};
    CHECK_FALSE(tree.app.dispatch_key_event(character));
    CHECK(tree.first->has_focus());
}

TEST_CASE("No focus leaves ordinary keys ignored without delivery to the root", "[tui][keyboard]")
{
    Tree   tree;
    Object observer;
    tree.root.pressed.connect(&observer, [](KeyEvent*) { FAIL("Dispatched a key to an unfocused tree"); });
    for (auto key : {Key::Character, Key::Escape}) {
        KeyEvent event{EventTypes::KeyPress, key};
        CHECK_FALSE(tree.app.dispatch_key_event(event));
        CHECK_FALSE(event.accepted());
        CHECK(tree.app.focus_widget() == nullptr);
    }
    check_tab(tree.app, *tree.first);
}

TEST_CASE("An invalid KeyEvent stays inert even when it carries Tab", "[tui][keyboard]")
{
    Tree tree;
    REQUIRE(tree.first->set_focus());
    Object observer;
    tree.first->pressed.connect(&observer, [](KeyEvent*) { FAIL("Dispatched an inert key"); });
    tree.root.pressed.connect(&observer, [](KeyEvent*) { FAIL("Bubbled an inert key"); });

    jb::test::OperationalLogGuard logs;
    logs.capture->set_abort_on_fatal_error(false);
    KeyEvent invalid{EventTypes::MousePress, Key::Tab};
    REQUIRE(invalid.type() == jb::core::Event::None);
    CHECK_FALSE(tree.app.dispatch_key_event(invalid));
    CHECK_FALSE(invalid.accepted());
    CHECK(tree.first->has_focus());

    auto const records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().level == jb::core::LogLevel::Fatal);
}

TEST_CASE("A focus change cancels pending delivery and Tab fallback", "[tui][keyboard][mutation]")
{
    Tree tree;
    REQUIRE(tree.first->set_focus());
    KeyEvent tab{EventTypes::KeyPress, Key::Tab};
    Widget*  expected = tree.last;
    Object   observer;
    tree.branch->pressed.connect(&observer, [](KeyEvent*) { FAIL("Bubbled along the old route"); });
    tree.root.pressed.connect(&observer, [](KeyEvent*) { FAIL("Bubbled to the root"); });
    tree.last->pressed.connect(&observer, [](KeyEvent*) { FAIL("Sent the key to its replacement target"); });

    SECTION("Focus moves away")
    {
        tree.first->pressed.connect(&observer, [&](KeyEvent*) { REQUIRE(tree.last->set_focus()); });
    }
    SECTION("Focus moves away and back")
    {
        expected = tree.first;
        tree.first->pressed.connect(&observer, [&](KeyEvent*) {
            REQUIRE(tree.last->set_focus());
            REQUIRE(tree.first->set_focus());
        });
    }

    CHECK_FALSE(tree.app.dispatch_key_event(tab));
    CHECK_FALSE(tab.accepted());
    CHECK(tree.app.focus_widget() == expected);
}

TEST_CASE("Replacing the root from the final handler cancels Tab fallback", "[tui][keyboard][mutation]")
{
    Tree     tree;
    KeyProbe replacement;
    auto*    candidate = add_widget(replacement);
    REQUIRE(tree.first->set_focus());
    Object observer;
    replacement.pressed.connect(&observer, [](KeyEvent*) { FAIL("Dispatched to the replacement root"); });
    candidate->pressed.connect(&observer, [](KeyEvent*) { FAIL("Dispatched to a replacement descendant"); });

    KeyProbe* expected_root = &replacement;
    SECTION("A new root remains registered")
    {
        tree.root.pressed.connect(&observer, [&](KeyEvent*) {
            REQUIRE(tree.app.set_main_widget(&replacement));
            REQUIRE(replacement.show());
        });
    }
    SECTION("The original root is registered again")
    {
        expected_root = &tree.root;
        tree.root.pressed.connect(&observer, [&](KeyEvent*) {
            REQUIRE(tree.app.set_main_widget(&replacement));
            REQUIRE(tree.app.set_main_widget(&tree.root));
        });
    }

    KeyEvent tab{EventTypes::KeyPress, Key::Tab};
    CHECK_FALSE(tree.app.dispatch_key_event(tab));
    CHECK_FALSE(tab.accepted());
    CHECK(tree.app.main_widget() == expected_root);
    CHECK(tree.app.focus_widget() == nullptr);
}

TEST_CASE("Same-root reparenting can invalidate the route without changing focus", "[tui][keyboard][mutation]")
{
    Tree  tree;
    auto* destination = add_widget(tree.root, FocusPolicy::NoFocus);
    REQUIRE(tree.first->set_focus());
    Object observer;
    destination->pressed.connect(&observer, [](KeyEvent*) { FAIL("Bubbled to a new parent"); });
    tree.last->pressed.connect(&observer, [](KeyEvent*) { FAIL("Dispatched to a different candidate"); });

    SECTION("Reparenting at the focused receiver")
    {
        tree.branch->pressed.connect(&observer, [](KeyEvent*) { FAIL("Bubbled to the original parent"); });
        tree.root.pressed.connect(&observer, [](KeyEvent*) { FAIL("Bubbled after reparenting"); });
        tree.first->pressed.connect(&observer, [&](KeyEvent*) { REQUIRE(tree.first->set_parent(destination)); });
    }
    SECTION("The final receiver reparents the target and destroys its old parent")
    {
        tree.root.pressed.connect(&observer, [&](KeyEvent*) {
            REQUIRE(tree.first->set_parent(destination));
            delete tree.branch;
        });
    }

    KeyEvent tab{EventTypes::KeyPress, Key::Tab};
    CHECK_FALSE(tree.app.dispatch_key_event(tab));
    CHECK_FALSE(tab.accepted());
    CHECK(tree.first->parent_widget() == destination);
    CHECK(tree.first->has_focus());
}

TEST_CASE("Hiding or disabling during delivery suppresses stale input", "[tui][keyboard][mutation]")
{
    Tree tree;
    REQUIRE(tree.first->set_focus());
    Object observer;
    tree.branch->pressed.connect(&observer, [](KeyEvent*) { FAIL("Bubbled into an ineligible branch"); });
    tree.root.pressed.connect(&observer, [](KeyEvent*) { FAIL("Bubbled after the original focus became ineligible"); });
    tree.last->pressed.connect(&observer, [](KeyEvent*) { FAIL("Sent the same key to the fallback target"); });
    int notifications = 0;
    int presses       = 0;

    SECTION("The focused widget hides")
    {
        tree.first->pressed.connect(&observer, [&](KeyEvent*) { tree.first->hide(); });
    }
    SECTION("The focused widget loses inherited enabled state")
    {
        tree.first->enabled_notified.connect(&observer, [&](bool enabled) {
            CHECK_FALSE(enabled);
            ++notifications;
        });
        tree.first->pressed.connect(&observer, [&](KeyEvent*) {
            ++presses;
            tree.branch->set_enabled(false);
        });
    }

    KeyEvent tab{EventTypes::KeyPress, Key::Tab};
    CHECK_FALSE(tree.app.dispatch_key_event(tab));
    CHECK(tree.last->has_focus());

    if (!tree.branch->is_enabled()) {
        CHECK(presses == 1);
        CHECK(notifications == 1);
        CHECK(Application::send_event(tree.first, tab));
        CHECK(presses == 1);
        CHECK_FALSE(tab.accepted());

        tree.app.clear_focus();
        tree.last->set_focus_policy(FocusPolicy::NoFocus);
        CHECK_FALSE(tree.app.dispatch_key_event(tab));
        CHECK(tree.app.focus_widget() == nullptr);
        CHECK(presses == 1);
    }
}

TEST_CASE("Nested injection can move focus and cancel the outer key's route", "[tui][keyboard][mutation]")
{
    Tree tree;
    REQUIRE(tree.first->set_focus());
    KeyEvent outer{EventTypes::KeyPress, Key::Tab};
    KeyEvent inner{EventTypes::KeyPress, Key::Tab};
    int      inner_deliveries = 0;
    Object   observer;
    tree.first->pressed.connect(&observer, [&](KeyEvent* event) {
        if (event == &outer) {
            REQUIRE(tree.app.dispatch_key_event(inner));
            CHECK(tree.last->has_focus());
        }
        else {
            CHECK(event == &inner);
        }
    });
    tree.root.pressed.connect(&observer, [&](KeyEvent* event) {
        CHECK(event == &inner);
        ++inner_deliveries;
    });

    CHECK_FALSE(tree.app.dispatch_key_event(outer));
    CHECK_FALSE(outer.accepted());
    CHECK(inner.accepted());
    CHECK(tree.last->has_focus());
    CHECK(inner_deliveries == 1);
}

TEST_CASE("Keyboard dispatch repairs stale focus without overriding repair observers", "[tui][keyboard][mutation]")
{
    Tree   tree;
    Widget detached;
    REQUIRE(tree.first->set_focus());
    // Simulate external Core ownership changes that bypass Widget evacuation.
    REQUIRE(tree.first->Object::set_parent(&detached));
    REQUIRE(tree.first->has_focus());

    Object observer;
    for (auto* widget : {tree.first, tree.last, &tree.root}) {
        widget->pressed.connect(&observer, [](KeyEvent*) { FAIL("Delivered a key while repairing stale focus"); });
    }

    SECTION("Tab starts traversal if focus stays empty")
    {
        check_tab(tree.app, *tree.last);
    }
    SECTION("A focus observer redirects while stale focus is cleared")
    {
        tree.app.focus_changed.connect(&observer, [&] {
            if (!tree.app.focus_widget()) {
                REQUIRE(tree.last->set_focus());
            }
        });
        KeyEvent tab{EventTypes::KeyPress, Key::Tab};
        CHECK_FALSE(tree.app.dispatch_key_event(tab));
        CHECK_FALSE(tab.accepted());
        CHECK(tree.last->has_focus());
    }
}

TEST_CASE("Keyboard dispatch leaves posted work and painting deferred", "[tui][keyboard][mutation]")
{
    Tree tree;
    tree.root.resize({.width = 4, .height = 1});
    tree.branch->resize({.width = 2, .height = 1});
    tree.first->resize({.width = 2, .height = 1});
    tree.last->set_geometry({.x = 2, .width = 2, .height = 1});
    REQUIRE(tree.first->set_focus());
    using jb::core::EventFlag;
    using jb::core::ProcessEventsResult;
    REQUIRE(tree.app.process_events(EventFlag::Tasks) != ProcessEventsResult::Failed);

    int    paints    = 0;
    bool   task_ran  = false;
    bool   event_ran = false;
    Object observer;
    tree.root.painted.connect(&observer, [&] { ++paints; });
    REQUIRE(tree.app.event_loop()->post([&] { task_ran = true; }));
    tree.last->pressed.connect(&observer, [&](KeyEvent*) { event_ran = true; });
    Application::post_event(tree.last, std::make_unique<KeyEvent>(EventTypes::KeyPress, Key::Enter));

    KeyEvent tab{EventTypes::KeyPress, Key::Tab};
    SECTION("Successful Tab fallback schedules a deferred frame")
    {
        REQUIRE(tree.app.dispatch_key_event(tab));
        CHECK(tab.accepted());
    }
    SECTION("Repaint survives an exception after a committed focus change")
    {
        tree.first->pressed.connect(&observer, [&](KeyEvent*) {
            REQUIRE(tree.last->set_focus());
            throw std::runtime_error{"key handler failed"};
        });
        CHECK_THROWS_AS(tree.app.dispatch_key_event(tab), std::runtime_error);
        CHECK_FALSE(tab.accepted());
    }
    CHECK(tree.last->has_focus());
    CHECK_FALSE(task_ran);
    CHECK_FALSE(event_ran);
    CHECK(paints == 0);

    REQUIRE(tree.app.process_events(EventFlag::Tasks) != ProcessEventsResult::Failed);
    CHECK(task_ran);
    CHECK_FALSE(event_ran);
    CHECK(paints == 1);
    REQUIRE(tree.app.process_events(EventFlag::Events) != ProcessEventsResult::Failed);
    CHECK(event_ran);
    CHECK(tree.last->has_focus());
}
