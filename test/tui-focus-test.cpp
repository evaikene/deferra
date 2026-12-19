#include "support/operational_log_capture.hpp"

#include <jb/core/connection.hpp>
#include <jb/core/event_loop_types.hpp>
#include <jb/core/logging.hpp>
#include <jb/core/object.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/input.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using jb::tui::Application;
using jb::tui::FocusPolicy;
using jb::tui::FocusReason;
using jb::tui::Widget;

namespace {

class FocusProbe : public Widget {
public:
    using Widget::Widget;

    jb::core::Signal<FocusReason> entered;
    jb::core::Signal<FocusReason> left;
    jb::core::Signal<>            hidden;
    jb::core::Signal<>            shown;
    jb::core::Signal<bool>        enabled_notified;

protected:
    void focus_in_event(jb::tui::FocusInEvent& event) override
    {
        CHECK(has_focus());
        emit(entered, event.reason());
    }

    void focus_out_event(jb::tui::FocusOutEvent& event) override
    {
        CHECK_FALSE(has_focus());
        event.accept(); // Notification acceptance cannot veto a change.
        emit(left, event.reason());
    }

    void hide_event(jb::tui::HideEvent& /*event*/) override { emit(hidden); }

    void show_event(jb::tui::ShowEvent& /*event*/) override { emit(shown); }

    void enabled_change_event(jb::tui::EnabledChangeEvent& event) override { emit(enabled_notified, event.enabled()); }
};

auto add_target(Widget& parent) -> FocusProbe*
{
    auto* widget = new FocusProbe{&parent};
    widget->set_focus_policy(FocusPolicy::StrongFocus);
    REQUIRE(widget->show());
    return widget;
}

struct Tree {
    Application              app{0, nullptr};
    Widget                   root;
    FocusProbe*              a = add_target(root);
    FocusProbe*              b = add_target(root);
    FocusProbe*              c = add_target(root);
    std::vector<std::string> events;

    // Disconnect before root destruction can emit another focus_changed.
    jb::core::Object observer;

    Tree()
    {
        REQUIRE(root.show());
        app.focus_changed.connect(&observer, [this] { events.emplace_back("changed"); });
        record(*a, "A");
        record(*b, "B");
        record(*c, "C");
    }

    void record(FocusProbe& widget, std::string const& name)
    {
        widget.entered.connect(&observer, [this, name](FocusReason) { events.push_back("in " + name); });
        widget.left.connect(&observer, [this, name](FocusReason) { events.push_back("out " + name); });
    }
};

} // namespace

TEST_CASE("Logical focus precedes synchronous signals and balanced notifications", "[tui][focus]")
{
    Tree tree;
    CHECK(tree.app.focus_widget() == nullptr);
    REQUIRE(tree.a->set_focus());
    CHECK(tree.events == std::vector<std::string>{"changed", "in A"});
    tree.events.clear();

    Widget* expected = tree.b;
    tree.app.focus_changed.connect(&tree.observer, [&] { CHECK(tree.app.focus_widget() == expected); });
    tree.a->left.connect(tree.b, [&](FocusReason reason) {
        CHECK(reason == FocusReason::Programmatic);
        CHECK(tree.b->has_focus());
    });
    tree.b->entered.connect(tree.b, [](FocusReason reason) { CHECK(reason == FocusReason::Programmatic); });
    REQUIRE(tree.app.set_focus_widget(tree.b));
    CHECK(tree.events == std::vector<std::string>{"changed", "out A", "in B"});

    tree.events.clear();
    tree.a->clear_focus();
    CHECK(tree.b->set_focus());
    CHECK(tree.events.empty());

    expected = nullptr;
    REQUIRE(tree.app.set_focus_widget(nullptr));
    tree.app.clear_focus();
    CHECK(tree.events == std::vector<std::string>{"changed", "out B"});
}

TEST_CASE("Eligibility depends on policy and the live main tree, independent of coverage", "[tui][focus]")
{
    Tree           tree;
    jb::tui::Label label{"label"};
    CHECK(tree.root.focus_policy() == FocusPolicy::NoFocus);
    CHECK(label.focus_policy() == FocusPolicy::NoFocus);
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    auto* parent    = tree.b;
    auto* candidate = add_target(*parent);
    auto  reject    = [&] {
        CHECK_FALSE(candidate->set_focus());
        CHECK(tree.a->has_focus());
        CHECK(tree.events.empty());
    };
    candidate->set_focus_policy(FocusPolicy::NoFocus);
    reject();
    candidate->set_focus_policy(FocusPolicy::TabFocus);
    candidate->hide();
    reject();
    REQUIRE(candidate->show());
    parent->hide();
    reject();
    REQUIRE(parent->show());
    candidate->set_enabled(false);
    reject();
    candidate->set_enabled(true);
    parent->set_enabled(false);
    reject();
    parent->set_enabled(true);
    REQUIRE(parent->set_parent(nullptr));
    reject();
    REQUIRE(parent->set_parent(&tree.root));

    tree.root.resize({.width = 4, .height = 2});
    parent->set_focus_policy(FocusPolicy::NoFocus);
    REQUIRE(candidate->set_focus()); // Zero extent.
    candidate->clear_focus();
    candidate->set_geometry({.x = 10, .width = 2, .height = 1});
    candidate->set_focus_policy(FocusPolicy::ClickFocus);
    REQUIRE(candidate->set_focus());
    candidate->set_focus_policy(FocusPolicy::StrongFocus);
    CHECK(candidate->has_focus());

    jb::test::OperationalLogGuard logs;
    logs.capture->set_level(jb::core::LogLevel::Fatal);
    candidate->set_focus_policy(static_cast<FocusPolicy>(255));
    CHECK(logs.capture->records().size() == 1);
    CHECK(candidate->focus_policy() == FocusPolicy::NoFocus);
    CHECK(tree.c->has_focus());
}

TEST_CASE("Nested focus requests commit immediately and serialize notifications", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    auto redirect = [&] {
        CHECK(tree.b->has_focus());
        auto const before = tree.events;
        CHECK(tree.c->set_focus());
        CHECK(tree.c->has_focus());
        CHECK(tree.events == before);
    };

    SECTION("A redirects B to C from FocusOut, so B gets neither event")
    {
        tree.a->left.connect(tree.c, [&](FocusReason) { redirect(); });
        REQUIRE(tree.b->set_focus());
        CHECK(tree.events == std::vector<std::string>{"changed", "out A", "changed", "in C"});
    }
    SECTION("B redirects from FocusIn and earns a matching FocusOut")
    {
        tree.b->entered.connect(tree.c, [&](FocusReason) { redirect(); });
        REQUIRE(tree.b->set_focus());
        CHECK(tree.events == std::vector<std::string>{"changed", "out A", "in B", "changed", "out B", "in C"});
    }
    SECTION("Signal redirection completes before the old target receives FocusOut")
    {
        tree.app.focus_changed.connect(&tree.observer, [&] {
            if (tree.b->has_focus()) {
                redirect();
            }
        });
        REQUIRE(tree.b->set_focus());
        CHECK(tree.events == std::vector<std::string>{"changed", "changed", "out A", "in C"});
    }
    CHECK(tree.app.focus_widget() == tree.c);
}

TEST_CASE("Disabling from FocusIn commits before the deferred FocusOut", "[tui][focus][enabled]")
{
    Tree tree;
    tree.a->enabled_changed.connect(&tree.observer, [&](bool enabled) {
        CHECK(tree.a->is_enabled() == enabled);
        CHECK(tree.b->has_focus());
        tree.events.emplace_back(enabled ? "local enable A" : "local disable A");
    });
    tree.a->enabled_notified.connect(&tree.observer, [&](bool enabled) {
        CHECK(tree.a->is_enabled_to_root() == enabled);
        CHECK(tree.b->has_focus());
        tree.events.emplace_back(enabled ? "effective enable A" : "effective disable A");
    });
    tree.a->entered.connect(&tree.observer, [&](FocusReason reason) {
        CHECK(reason == FocusReason::Programmatic);
        tree.a->set_enabled(false);
        CHECK_FALSE(tree.a->is_enabled());
        CHECK(tree.b->has_focus());
        CHECK(tree.events == std::vector<std::string>{"changed", "in A", "local disable A", "effective disable A"});
    });
    tree.a->left.connect(&tree.observer, [&](FocusReason reason) {
        CHECK(reason == FocusReason::Disabled);
        CHECK_FALSE(tree.a->is_enabled());
        CHECK(tree.b->has_focus());
        // FocusOut runs after the disable committed, so enabling is a new change.
        tree.a->set_enabled(true);
        CHECK(tree.a->is_enabled());
    });
    tree.b->entered.connect(&tree.observer, [](FocusReason reason) { CHECK(reason == FocusReason::Disabled); });

    REQUIRE(tree.a->set_focus());
    CHECK(tree.a->is_enabled());
    CHECK(tree.b->has_focus());
    CHECK(tree.events == std::vector<std::string>{"changed",
                                                  "in A",
                                                  "local disable A",
                                                  "effective disable A",
                                                  "changed",
                                                  "out A",
                                                  "local enable A",
                                                  "effective enable A",
                                                  "in B"});
}

TEST_CASE("Hiding from FocusIn commits before the deferred FocusOut", "[tui][focus][visibility]")
{
    Tree tree;
    tree.a->visible_changed.connect(&tree.observer, [&](bool visible) {
        CHECK(tree.a->visible() == visible);
        CHECK(tree.b->has_focus());
        tree.events.emplace_back(visible ? "local show A" : "local hide A");
    });
    tree.a->hidden.connect(&tree.observer, [&] {
        CHECK_FALSE(tree.a->is_visible_to_root());
        CHECK(tree.b->has_focus());
        tree.events.emplace_back("effective hide A");
    });
    tree.a->shown.connect(&tree.observer, [&] {
        CHECK(tree.a->is_visible_to_root());
        CHECK(tree.b->has_focus());
        tree.events.emplace_back("effective show A");
    });
    tree.a->entered.connect(&tree.observer, [&](FocusReason reason) {
        CHECK(reason == FocusReason::Programmatic);
        tree.a->hide();
        CHECK_FALSE(tree.a->visible());
        CHECK(tree.b->has_focus());
        CHECK(tree.events == std::vector<std::string>{"changed", "in A", "local hide A", "effective hide A"});
    });
    tree.a->left.connect(&tree.observer, [&](FocusReason reason) {
        CHECK(reason == FocusReason::Hidden);
        CHECK_FALSE(tree.a->visible());
        CHECK(tree.b->has_focus());
        // The hide already completed inside FocusIn.
        REQUIRE(tree.a->show());
        CHECK(tree.a->visible());
    });
    tree.b->entered.connect(&tree.observer, [](FocusReason reason) { CHECK(reason == FocusReason::Hidden); });

    REQUIRE(tree.a->set_focus());
    CHECK(tree.a->visible());
    CHECK(tree.b->has_focus());
    CHECK(tree.events == std::vector<std::string>{"changed",
                                                  "in A",
                                                  "local hide A",
                                                  "effective hide A",
                                                  "changed",
                                                  "out A",
                                                  "local show A",
                                                  "effective show A",
                                                  "in B"});
}

TEST_CASE("Pending focus targets may disappear during synchronous notifications", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    SECTION("A destroys the pending B from FocusOut")
    {
        tree.a->left.connect(tree.a, [&](FocusReason) { delete tree.b; });
        REQUIRE(tree.b->set_focus());
        CHECK(tree.app.focus_widget() == nullptr);
        CHECK(tree.events == std::vector<std::string>{"changed", "out A", "changed"});
    }
    SECTION("The signal destroys the old notified target and leaves B intact")
    {
        tree.app.focus_changed.connect(&tree.observer, [&] { delete tree.a; });
        REQUIRE(tree.b->set_focus());
        CHECK(tree.b->has_focus());
        CHECK(tree.events == std::vector<std::string>{"changed", "in B"});
    }
    SECTION("A replaces the root before B can receive FocusIn")
    {
        Widget other;
        tree.a->left.connect(&other, [&](FocusReason) { CHECK(tree.app.set_main_widget(&other)); });
        REQUIRE(tree.b->set_focus());
        CHECK(tree.app.focus_widget() == nullptr);
        CHECK(tree.events == std::vector<std::string>{"changed", "out A", "changed"});
    }
}

TEST_CASE("A focus observer can delete a pending FocusOut recipient during loss of eligibility", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    // The application signal runs before A has entered its event handler.
    tree.app.focus_changed.connect(&tree.observer, [&] { delete std::exchange(tree.a, nullptr); });
    auto* fallback = tree.b;
    SECTION("Hide")
    {
        tree.a->hide();
    }
    SECTION("Disable")
    {
        tree.a->set_enabled(false);
    }
    SECTION("Policy loss")
    {
        tree.a->set_focus_policy(FocusPolicy::NoFocus);
    }
    SECTION("Reparent")
    {
        tree.b->hide();
        fallback = tree.c;
        REQUIRE(tree.a->set_parent(tree.b));
    }
    CHECK(tree.app.focus_widget() == fallback);
    CHECK(tree.events == std::vector<std::string>{"changed", fallback == tree.b ? "in B" : "in C"});
}

TEST_CASE("An eligibility change rechecks the target selected by its focus callback", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_parent(tree.b));
    REQUIRE(tree.a->set_focus());
    SECTION("A callback cannot refocus an ancestor pending disable")
    {
        tree.a->left.connect(tree.b, [&](FocusReason reason) {
            CHECK(reason == FocusReason::Disabled);
            CHECK(tree.b->is_enabled());
            CHECK_FALSE(tree.b->set_focus());
            CHECK_FALSE(tree.a->set_focus());
        });
        tree.b->set_enabled(false);
        CHECK(tree.c->has_focus());
    }
    SECTION("A callback cannot refocus a descendant pending hide")
    {
        tree.a->left.connect(tree.b, [&](FocusReason reason) {
            CHECK(reason == FocusReason::Hidden);
            CHECK(tree.b->visible());
            CHECK_FALSE(tree.a->set_focus());
        });
        tree.b->hide();
        CHECK(tree.c->has_focus());
    }
    SECTION("A target outside the subtree retains focus")
    {
        auto* outside = add_target(tree.root);
        tree.a->left.connect(outside, [&](FocusReason) { CHECK(outside->set_focus()); });
        tree.b->hide();
        CHECK(outside->has_focus());
    }
}

TEST_CASE("Involuntary loss skips an interleaved subtree and searches backward without wrapping",
          "[tui][focus][traversal]")
{
    Tree  tree;
    auto* inside       = add_target(*tree.b);
    auto* later_inside = add_target(*tree.b);
    tree.a->set_tab_index(0);
    tree.b->set_tab_index(1);
    inside->set_tab_index(2);
    tree.c->set_tab_index(3);
    later_inside->set_tab_index(4);
    REQUIRE(tree.b->set_focus());

    SECTION("Search advances to a foreign candidate between ranked descendants")
    {
        tree.b->set_enabled(false);
        CHECK(tree.c->has_focus());
        tree.b->set_enabled(true);
        CHECK(tree.c->has_focus());
    }
    SECTION("Search from the end prefers the nearest preceding candidate")
    {
        auto* last = add_target(tree.root);
        REQUIRE(last->set_focus());
        last->set_enabled(false);
        CHECK(later_inside->has_focus());
    }
}

TEST_CASE("Policy loss evacuates only the focused widget before committing NoFocus", "[tui][focus][traversal]")
{
    Tree  tree;
    auto* descendant = add_target(*tree.b);
    tree.root.set_focus_policy(FocusPolicy::StrongFocus);
    REQUIRE(tree.b->set_focus());
    tree.b->left.connect(&tree.observer, [&](FocusReason reason) {
        CHECK(reason == FocusReason::PolicyChanged);
        CHECK(tree.b->focus_policy() == FocusPolicy::StrongFocus);
        CHECK_FALSE(tree.b->set_focus());
    });

    tree.b->set_focus_policy(FocusPolicy::NoFocus);
    CHECK(tree.b->focus_policy() == FocusPolicy::NoFocus);
    CHECK(descendant->has_focus());
    tree.root.set_focus_policy(FocusPolicy::NoFocus);
    CHECK(descendant->has_focus());
}

TEST_CASE("A nested request can cancel an uncommitted focus-invalidating change", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_focus());
    int local_changes = 0;
    tree.a->enabled_changed.connect(&tree.observer, [&](bool) { ++local_changes; });
    tree.a->visible_changed.connect(&tree.observer, [&](bool) { ++local_changes; });

    SECTION("Enabling cancels a pending disable even when the local flag is true")
    {
        tree.a->left.connect(&tree.observer, [&](FocusReason) { tree.a->set_enabled(true); });
        tree.a->set_enabled(false);
        CHECK(tree.a->is_enabled());
    }
    SECTION("Showing cancels a pending hide even when the local flag is true")
    {
        tree.a->left.connect(&tree.observer, [&](FocusReason) { CHECK(tree.a->show()); });
        tree.a->hide();
        CHECK(tree.a->visible());
    }
    SECTION("A repeated old policy cancels a pending NoFocus policy")
    {
        tree.a->left.connect(&tree.observer, [&](FocusReason) { tree.a->set_focus_policy(FocusPolicy::StrongFocus); });
        tree.a->set_focus_policy(FocusPolicy::NoFocus);
        CHECK(tree.a->focus_policy() == FocusPolicy::StrongFocus);
    }
    CHECK(local_changes == 0);
    CHECK(tree.b->has_focus());
    CHECK(tree.a->set_focus());
}

TEST_CASE("Repeating a pending disable emits the local change once", "[tui][focus][enabled]")
{
    Tree tree;
    REQUIRE(tree.a->set_focus());
    int local_changes = 0;
    tree.a->enabled_changed.connect(&tree.observer, [&](bool enabled) {
        CHECK_FALSE(enabled);
        CHECK_FALSE(tree.a->is_enabled());
        CHECK(tree.b->has_focus());
        ++local_changes;
    });
    tree.a->left.connect(&tree.observer, [&](FocusReason) {
        tree.a->set_enabled(false);
        CHECK(tree.a->is_enabled()); // The outer disable still owns the commit.
    });
    tree.a->set_enabled(false);
    CHECK(local_changes == 1);
}

TEST_CASE("An interruption before disable commit releases the subtree exclusion", "[tui][focus][enabled]")
{
    Tree tree;
    REQUIRE(tree.a->set_parent(tree.b));
    REQUIRE(tree.a->set_focus());
    auto connection = tree.a->left.connect(&tree.observer, [&](FocusReason) {
        CHECK_FALSE(tree.b->set_focus());
        throw std::runtime_error{"interrupted disable"};
    });
    tree.b->enabled_changed.connect(&tree.observer, [](bool) { FAIL("The disable never committed"); });

    CHECK_THROWS_AS(tree.b->set_enabled(false), std::runtime_error);
    connection.disconnect();
    CHECK(tree.b->is_enabled());
    CHECK(tree.c->has_focus());
    CHECK(tree.a->set_focus());
}

TEST_CASE("Queued focus observers query current state after the original target dies", "[tui][focus]")
{
    Tree tree;
    int  calls = 0;
    tree.app.focus_changed.connect(
        &tree.observer,
        [&] {
            ++calls;
            CHECK(tree.app.focus_widget() == tree.b);
        },
        jb::core::ConnectionType::Queued);
    REQUIRE(tree.a->set_focus());
    REQUIRE(tree.b->set_focus());
    delete tree.a;
    CHECK(calls == 0);
    REQUIRE(tree.app.process_events(jb::core::EventFlag::Events) != jb::core::ProcessEventsResult::Failed);
    CHECK(calls == 2);
}

TEST_CASE("Lost eligibility clears focus without restoring it on recovery", "[tui][focus]")
{
    Tree tree;
    tree.b->set_focus_policy(FocusPolicy::NoFocus);
    tree.c->set_focus_policy(FocusPolicy::NoFocus);
    REQUIRE(tree.a->set_parent(tree.b));
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    FocusReason expected{};
    tree.a->left.connect(&tree.observer, [&](FocusReason reason) {
        CHECK(reason == expected);
        if (reason == FocusReason::Hidden) {
            CHECK(tree.b->visible());
        }
        if (reason == FocusReason::Disabled) {
            CHECK(tree.b->is_enabled());
        }
    });
    SECTION("Hide")
    {
        expected = FocusReason::Hidden;
        tree.b->hide();
        REQUIRE(tree.b->show());
    }
    SECTION("Disable")
    {
        expected = FocusReason::Disabled;
        tree.b->set_enabled(false);
        tree.b->set_enabled(true);
    }
    SECTION("Policy loss")
    {
        expected = FocusReason::PolicyChanged;
        tree.a->set_focus_policy(FocusPolicy::NoFocus);
        tree.a->set_focus_policy(FocusPolicy::TabFocus);
    }
    SECTION("Detaching a shown subtree")
    {
        expected = FocusReason::Reparented;
        REQUIRE(tree.b->set_parent(nullptr));
        CHECK(tree.a->is_visible_to_root());
        CHECK_FALSE(tree.a->set_focus());
        REQUIRE(tree.b->set_parent(&tree.root));
    }
    SECTION("Unregistration")
    {
        expected = FocusReason::MainWidgetChanged;
        REQUIRE(tree.app.set_main_widget(nullptr));
        CHECK_FALSE(tree.a->set_focus());
        REQUIRE(tree.root.show());
    }
    SECTION("Replacement")
    {
        expected = FocusReason::MainWidgetChanged;
        Widget other;
        REQUIRE(tree.app.set_main_widget(&other));
        REQUIRE(other.show());
        CHECK_FALSE(tree.a->set_focus());
    }
    CHECK(tree.app.focus_widget() == nullptr);
    CHECK(tree.events == std::vector<std::string>{"changed", "out A"});
}

TEST_CASE("Focus follows only committed and eligible parent transfers", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_parent(tree.b));
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    jb::test::OperationalLogGuard logs;
    logs.capture->set_level(jb::core::LogLevel::Fatal);
    CHECK_FALSE(tree.b->set_parent(tree.a));
    CHECK_FALSE(tree.app.set_main_widget(tree.a));
    REQUIRE(tree.a->set_parent(tree.c));
    CHECK(tree.a->has_focus());
    CHECK(tree.events.empty());

    tree.b->hide();
    tree.c->set_focus_policy(FocusPolicy::NoFocus);
    tree.a->left.connect(&tree.observer, [&](FocusReason reason) {
        CHECK(reason == FocusReason::Reparented);
        CHECK(tree.a->parent_widget() == tree.b);
    });
    tree.a->left.connect(tree.b, [&](FocusReason) { CHECK_FALSE(tree.a->is_visible_to_root()); });
    REQUIRE(tree.a->set_parent(tree.b));
    CHECK(tree.app.focus_widget() == nullptr);
    CHECK(tree.events == std::vector<std::string>{"changed", "out A"});
}

TEST_CASE("An ineligible transfer uses the old focus order before notifying effective state", "[tui][focus][traversal]")
{
    Tree  tree;
    auto* hidden_parent = new Widget{&tree.root};
    hidden_parent->set_enabled(false);
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    tree.a->hidden.connect(&tree.observer, [&] {
        CHECK(tree.b->has_focus());
        tree.events.emplace_back("hide A");
    });
    tree.a->enabled_notified.connect(&tree.observer, [&](bool enabled) {
        CHECK(tree.b->has_focus());
        CHECK(tree.a->is_enabled_to_root() == enabled);
        tree.events.emplace_back(enabled ? "enable A" : "disable A");
    });

    SECTION("Fallback uses the old anchor")
    {
        tree.a->left.connect(&tree.observer, [&](FocusReason reason) {
            CHECK(reason == FocusReason::Reparented);
            CHECK(tree.a->parent_widget() == hidden_parent);
            CHECK(tree.b->has_focus());
        });

        // A formerly preceded B. Under its new parent it would follow C.
        REQUIRE(tree.a->set_parent(hidden_parent));
        CHECK(tree.events == std::vector<std::string>{"changed", "out A", "in B", "hide A", "disable A"});
    }
    SECTION("FocusOut can move the widget back and request focus explicitly")
    {
        tree.a->left.connect(&tree.observer, [&](FocusReason reason) {
            CHECK(reason == FocusReason::Reparented);
            CHECK(tree.a->parent_widget() == hidden_parent);
            CHECK(tree.b->has_focus());
            REQUIRE(tree.a->set_parent(&tree.root));
            CHECK(tree.a->set_focus());
        });

        REQUIRE(tree.a->set_parent(hidden_parent));
        CHECK(tree.a->parent_widget() == &tree.root);
        CHECK(tree.a->has_focus());
        CHECK(tree.events == std::vector<std::string>{"changed", "out A", "enable A", "changed", "in A"});
    }
}

TEST_CASE("Root replacement and destruction do not select a fallback in either tree", "[tui][focus][traversal]")
{
    Application app{0, nullptr};
    auto        root    = std::make_unique<Widget>();
    auto*       focused = add_target(*root);
    auto*       sibling = add_target(*root);
    Widget      incoming;
    auto*       replacement = add_target(incoming);
    REQUIRE(root->show());
    REQUIRE(focused->set_focus());

    jb::core::Object observer;
    int              exits = 0;
    focused->left.connect(&observer, [&](FocusReason reason) {
        CHECK(reason == FocusReason::MainWidgetChanged);
        ++exits;
    });
    sibling->entered.connect(&observer, [](FocusReason) { FAIL("The departing root cannot supply fallback"); });
    replacement->entered.connect(&observer, [](FocusReason) { FAIL("The incoming root never acquires focus"); });

    SECTION("Root replacement")
    {
        REQUIRE(app.set_main_widget(&incoming));
        REQUIRE(incoming.show());
        CHECK(exits == 1);
    }
    SECTION("Root unregistration")
    {
        REQUIRE(app.set_main_widget(nullptr));
        CHECK(exits == 1);
    }
    SECTION("Root destruction")
    {
        root.reset();
        CHECK(app.main_widget() == nullptr);
        CHECK(exits == 0);
    }
    CHECK(app.focus_widget() == nullptr);
}

TEST_CASE("A focus callback can supersede a pending main widget exchange", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_focus());
    auto incoming = std::make_unique<Widget>();
    SECTION("Incoming root dies")
    {
        tree.a->left.connect(&tree.observer, [&](FocusReason) { incoming.reset(); });
        CHECK_FALSE(tree.app.set_main_widget(incoming.get()));
        CHECK(tree.app.main_widget() == &tree.root);
    }
    SECTION("A nested replacement wins")
    {
        Widget other;
        tree.a->left.connect(&other, [&](FocusReason) { CHECK(tree.app.set_main_widget(&other)); });
        CHECK_FALSE(tree.app.set_main_widget(incoming.get()));
        CHECK(tree.app.main_widget() == &other);
    }
    CHECK(tree.app.focus_widget() == nullptr);
}

TEST_CASE("Teardown clears descendant focus before Core claims children and prevents refocus", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_parent(tree.b));
    REQUIRE(tree.a->set_focus());
    tree.events.clear();
    delete tree.c;
    CHECK(tree.a->has_focus());
    CHECK(tree.events.empty());

    bool cleared = false;
    tree.app.focus_changed.connect(&tree.observer, [&] {
        CHECK(tree.app.focus_widget() == nullptr);
        CHECK_FALSE(tree.app.set_focus_widget(tree.a));
        cleared = true;
    });
    tree.a->destroyed.connect(&tree.observer, [&] { CHECK(cleared); });

    SECTION("Focused child")
    {
        delete tree.a;
    }
    SECTION("Ancestor")
    {
        tree.b->destroyed.connect(&tree.observer, [&] {
            CHECK(cleared);
            CHECK_FALSE(tree.a->set_focus());
        });
        delete tree.b;
    }
    CHECK(cleared);
    CHECK(tree.events == std::vector<std::string>{"changed"});
}

TEST_CASE("Focus loss skips receiver connections on the widget being destroyed", "[tui][focus]")
{
    Tree        tree;
    FocusProbe* receiver = nullptr;
    SECTION("Focused widget")
    {
        receiver = tree.a;
    }
    SECTION("Ancestor of the focused widget")
    {
        REQUIRE(tree.a->set_parent(tree.b));
        receiver = tree.b;
    }

    // Count calls outside the receiver so a regression never touches destroyed derived state.
    int automatic = 0;
    int direct    = 0;
    tree.app.focus_changed.connect(receiver, [&] { ++automatic; });
    tree.app.focus_changed.connect(receiver, [&] { ++direct; }, jb::core::ConnectionType::Direct);
    REQUIRE(tree.a->set_focus());
    REQUIRE(automatic == 1);
    REQUIRE(direct == 1);
    tree.events.clear();

    tree.app.focus_changed.connect(&tree.observer, [&] {
        if (!tree.app.focus_widget()) {
            CHECK(tree.c->set_focus());
        }
    });
    delete receiver;

    CHECK(automatic == 1);
    CHECK(direct == 1);
    CHECK(tree.c->has_focus());
    CHECK(tree.events == std::vector<std::string>{"changed", "changed", "in C"});
}

TEST_CASE("Parent state changes during focus loss skip the retired child", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    tree.app.focus_changed.connect(&tree.observer, [&] {
        CHECK(tree.root.child_widgets() == std::vector<Widget*>{tree.b, tree.c});

        // The third change revisits the pending slot from the parent-first snapshot.
        tree.root.set_enabled(false);
        tree.root.set_enabled(true);
        CHECK(tree.b->is_enabled_to_root());
        tree.root.set_enabled(false);

        tree.root.hide();
        CHECK(tree.root.show());
        CHECK(tree.c->is_visible_to_root());
        tree.root.hide();
    });
    delete tree.a;

    CHECK_FALSE(tree.b->is_enabled_to_root());
    CHECK_FALSE(tree.c->is_visible_to_root());
    CHECK(tree.events == std::vector<std::string>{"changed"});
}

TEST_CASE("A focus observer cannot reconnect a retired receiver before redirecting focus", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    // Keep a borrowed Widget pointer so this also tests registration independently
    // of whether the parent still lists the child during the callback.
    Widget* retiring = tree.a;
    int     calls    = 0;
    tree.app.focus_changed.connect(&tree.observer, [&] {
        if (tree.app.focus_widget()) {
            return;
        }

        auto connection = tree.app.focus_changed.connect(retiring, [&] { ++calls; }, jb::core::ConnectionType::Direct);
        CHECK_FALSE(connection.is_valid());
        CHECK(tree.b->set_focus());
    });
    delete retiring;

    CHECK(calls == 0);
    CHECK(tree.b->has_focus());
    CHECK(tree.events == std::vector<std::string>{"changed", "changed", "in B"});
}

TEST_CASE("A nested event pump during focus loss skips the dying widget's queued work", "[tui][focus]")
{
    Tree tree;
    int  queued = 0;
    tree.app.focus_changed.connect(tree.a, [&] { ++queued; }, jb::core::ConnectionType::Queued);
    REQUIRE(tree.a->set_focus());
    tree.events.clear();

    // Both deferred deletes are pending when a surviving observer pumps the event loop.
    // Only the other object should be destroyed inside the nested pump.
    tree.a->destroyed.connect(&tree.observer, [&] { tree.events.emplace_back("destroyed A"); });
    tree.a->delete_later();
    auto* other = new jb::core::Object{&tree.observer};
    other->destroyed.connect(&tree.observer, [&] { tree.events.emplace_back("destroyed other"); });
    other->delete_later();

    tree.app.focus_changed.connect(&tree.observer, [&] {
        CHECK(tree.app.focus_widget() == nullptr);
        CHECK(tree.app.process_events(jb::core::EventFlag::Events) != jb::core::ProcessEventsResult::Failed);
        tree.events.emplace_back("pump returned");
    });
    delete tree.a;

    CHECK(queued == 0);
    CHECK(tree.events == std::vector<std::string>{"changed", "destroyed other", "pump returned", "destroyed A"});
}

TEST_CASE("Undrained focus damage and root destruction do not leak across applications", "[tui][focus]")
{
    for (int i = 0; i < 2; ++i) {
        Application app{0, nullptr};
        CHECK(app.focus_widget() == nullptr);
        int changes = 0;
        app.focus_changed.connect(&app, [&] { ++changes; });
        {
            Widget root;
            auto*  target = add_target(root);
            target->left.connect(&app, [](FocusReason) { FAIL_CHECK("FocusOut during root teardown"); });
            root.resize({.width = 4, .height = 1});
            target->resize(root.size());
            REQUIRE(root.show());
            REQUIRE(app.process_events(jb::core::EventFlag::Tasks) != jb::core::ProcessEventsResult::Failed);
            REQUIRE(target->set_focus());
        }
        CHECK(app.focus_widget() == nullptr);
        CHECK(app.main_widget() == nullptr);
        CHECK(changes == 2);
    }
}

TEST_CASE("A throwing FocusOut preserves the committed target and releases the driver", "[tui][focus]")
{
    Tree tree;
    REQUIRE(tree.a->set_focus());
    tree.events.clear();
    tree.a->left.connect(tree.a, [](FocusReason) { throw std::runtime_error{"interrupted"}; });
    CHECK_THROWS_AS(tree.b->set_focus(), std::runtime_error);
    CHECK(tree.b->has_focus());
    REQUIRE(tree.c->set_focus());
    CHECK(tree.events == std::vector<std::string>{"changed", "out A", "changed", "in C"});
}

TEST_CASE("Oscillating signals and events share one bounded driver without a posted retry", "[tui][focus]")
{
    jb::test::OperationalLogGuard logs;
    logs.capture->set_level(jb::core::LogLevel::Fatal);
    Tree tree;
    bool running = false;
    auto toggle  = [&] {
        REQUIRE_FALSE(running);
        running    = true;
        auto* next = tree.a->has_focus() ? tree.b : tree.a;
        CHECK(next->set_focus());
        running = false;
    };

    SECTION("Signal only")
    {
        tree.app.focus_changed.connect(&tree.observer, toggle);
        REQUIRE(tree.a->set_focus());
    }
    SECTION("Alternating FocusIn and FocusOut")
    {
        tree.a->entered.connect(&tree.observer, [&](FocusReason) { toggle(); });
        tree.b->entered.connect(&tree.observer, [&](FocusReason) { toggle(); });
        REQUIRE(tree.a->set_focus());
    }

    auto* latest = tree.app.focus_widget();
    REQUIRE(latest != nullptr);
    CHECK(tree.events.size() == 128);
    REQUIRE(tree.app.process_events(jb::core::EventFlag::Tasks) != jb::core::ProcessEventsResult::Failed);
    CHECK(tree.events.size() == 128);
    CHECK(tree.app.focus_widget() == latest);
    CHECK(logs.capture->records().size() == 1);
}
