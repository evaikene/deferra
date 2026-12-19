#include "focus_priv.hpp"
#include "support/operational_log_capture.hpp"

#include <jb/core/logging.hpp>
#include <jb/core/object.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/box_layout.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/input.hpp>
#include <jb/tui/layout.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <memory>

using jb::tui::Application;
using jb::tui::FocusPolicy;
using jb::tui::FocusReason;
using jb::tui::Widget;
using jb::tui::priv::advance_tab_focus;

namespace {

class FocusProbe : public Widget {
public:
    using Widget::Widget;

    jb::core::Signal<FocusReason> entered;
    jb::core::Signal<FocusReason> left;

protected:
    void focus_in_event(jb::tui::FocusInEvent& event) override { emit(entered, event.reason()); }

    void focus_out_event(jb::tui::FocusOutEvent& event) override { emit(left, event.reason()); }
};

auto add_widget(Widget& parent, FocusPolicy policy = FocusPolicy::TabFocus) -> FocusProbe*
{
    auto* widget = new FocusProbe{&parent};
    widget->set_focus_policy(policy);
    REQUIRE(widget->show());
    return widget;
}

void check_step(Application& app, bool forward, Widget const& expected)
{
    REQUIRE(advance_tab_focus(app, forward));
    CHECK(app.focus_widget() == &expected);
}

} // namespace

TEST_CASE("Tab visits ownership preorder even when layout order differs", "[tui][traversal]")
{
    Application app{0, nullptr};
    Widget      root;
    auto*       first      = add_widget(root);
    auto*       grandchild = add_widget(*first);
    auto*       last       = add_widget(root);
    auto*       layout     = new jb::tui::HBoxLayout;
    REQUIRE(root.set_layout(layout));
    REQUIRE(layout->add_widget(last));
    REQUIRE(layout->add_widget(first));

    root.resize({.width = 6, .height = 2});
    root.set_focus_policy(FocusPolicy::StrongFocus);
    REQUIRE(root.show());

    check_step(app, true, root);
    check_step(app, true, *first);
    check_step(app, true, *grandchild); // No layout manages this widget.
    check_step(app, true, *last);
    check_step(app, true, root);   // Forward wrap.
    check_step(app, false, *last); // Backward wrap.

    std::unique_ptr<jb::tui::Layout> taken{root.take_layout()};
    REQUIRE(taken.get() == layout);
    CHECK(last->has_focus());
    check_step(app, false, *grandchild);
    REQUIRE(root.set_layout(taken.get()));
    auto* adopted = taken.release();
    CHECK(root.layout() == adopted);
    CHECK(grandchild->has_focus());
    check_step(app, true, *last);

    app.clear_focus();
    check_step(app, false, *last);
}

TEST_CASE("Tab ranks explicit indices and sees index and ownership changes on the next step", "[tui][traversal]")
{
    Application app{0, nullptr};
    Widget      root;
    auto*       first  = add_widget(root);
    auto*       branch = add_widget(root, FocusPolicy::NoFocus);
    auto*       nested = add_widget(*branch);
    auto*       last   = add_widget(root);
    REQUIRE(root.show());

    CHECK(first->tab_index() == -1);
    auto const largest_index = std::numeric_limits<int>::max();
    first->set_tab_index(largest_index);
    last->set_tab_index(largest_index);
    nested->set_tab_index(0);
    check_step(app, true, *nested);
    check_step(app, true, *first);
    check_step(app, true, *last);

    REQUIRE(first->set_parent(branch));
    REQUIRE(first->set_focus());
    REQUIRE(first->set_parent(&root)); // Now it ties after last in ownership order.
    CHECK(first->has_focus());
    check_step(app, false, *last);

    last->set_tab_index(-1);
    CHECK(last->has_focus());
    check_step(app, false, *first);
    check_step(app, false, *nested);

    jb::test::OperationalLogGuard logs;
    first->set_tab_index(-2);
    CHECK(first->tab_index() == -1);
    REQUIRE(logs.capture->records().size() == 1);
    CHECK(logs.capture->records().front().level == jb::core::LogLevel::Fatal);
    check_step(app, true, *last);
}

TEST_CASE("ClickFocus anchors traversal without becoming a Tab candidate", "[tui][traversal]")
{
    Application app{0, nullptr};
    Widget      root;
    auto*       before = add_widget(root);
    auto*       click  = add_widget(root, FocusPolicy::StrongFocus);
    auto*       after  = add_widget(root);
    auto*       last   = add_widget(root);
    REQUIRE(root.show());

    REQUIRE(click->set_focus());
    click->set_focus_policy(FocusPolicy::ClickFocus);
    CHECK(click->has_focus());
    check_step(app, true, *after);
    REQUIRE(click->set_focus());
    check_step(app, false, *before);
    check_step(app, true, *after);

    // Explicit ranking also places the ClickFocus anchor.
    before->set_tab_index(0);
    click->set_tab_index(1);
    last->set_tab_index(2);
    REQUIRE(click->set_focus());
    check_step(app, true, *last);
}

TEST_CASE("Tab eligibility ignores paint coverage and respects inherited state", "[tui][traversal]")
{
    Application app{0, nullptr};
    Widget      root;
    root.resize({.width = 4, .height = 1});
    auto* hidden   = new Widget{&root};
    auto* disabled = add_widget(root, FocusPolicy::NoFocus);
    disabled->set_enabled(false);
    auto* hidden_target   = add_widget(*hidden);
    auto* disabled_target = add_widget(*disabled);
    auto* container       = add_widget(root, FocusPolicy::NoFocus);
    auto* empty           = add_widget(*container);
    auto* partial         = add_widget(root);
    auto* clipped         = add_widget(root, FocusPolicy::StrongFocus);
    partial->set_geometry({.x = 3, .width = 2, .height = 1});
    clipped->set_geometry({.x = 5, .width = 2, .height = 1});
    REQUIRE(root.show());

    REQUIRE(empty->width() == 0);
    REQUIRE(clipped->screen_rect().x >= root.width());
    CHECK_FALSE(hidden_target->is_visible_to_root());
    CHECK_FALSE(disabled_target->is_enabled_to_root());
    check_step(app, true, *empty);
    check_step(app, true, *partial);
    check_step(app, true, *clipped);
    check_step(app, true, *empty);
}

TEST_CASE("Explicit traversal reports an empty order and avoids renotifying a sole candidate", "[tui][traversal]")
{
    Application app{0, nullptr};
    Widget      root;
    REQUIRE(root.show());
    CHECK_FALSE(advance_tab_focus(app, true));
    CHECK_FALSE(advance_tab_focus(app, false));
    CHECK(app.focus_widget() == nullptr);

    auto* sole    = add_widget(root);
    int   entries = 0;
    sole->entered.connect(sole, [&](FocusReason reason) {
        CHECK(reason == FocusReason::Backtab);
        ++entries;
    });
    check_step(app, false, *sole);
    check_step(app, true, *sole);
    check_step(app, false, *sole);
    CHECK(entries == 1);
}

TEST_CASE("Nested traversal skips a subtree pending hide", "[tui][traversal]")
{
    Application app{0, nullptr};
    Widget      root;
    auto*       departing = add_widget(root, FocusPolicy::NoFocus);
    auto*       focused   = add_widget(*departing);
    auto*       sibling   = add_widget(*departing);
    auto*       outside   = add_widget(root);
    REQUIRE(root.show());
    REQUIRE(focused->set_focus());

    focused->left.connect(&root, [&](FocusReason reason) {
        CHECK(reason == FocusReason::Hidden);
        CHECK(sibling->is_visible_to_root());
        CHECK(outside->has_focus());
        check_step(app, true, *outside); // Wrap would visit the pending-hidden subtree.
    });

    departing->hide();
    CHECK(outside->has_focus());
}

TEST_CASE("Tab skips notifications for a target destroyed during the transition", "[tui][traversal]")
{
    Application app{0, nullptr};
    Widget      root;
    auto*       first = add_widget(root);
    auto*       next  = add_widget(root);
    auto*       last  = add_widget(root);
    REQUIRE(root.show());
    REQUIRE(first->set_focus());

    next->entered.connect(&root, [](FocusReason) { FAIL("The destroyed target must not receive FocusIn"); });
    next->left.connect(&root, [](FocusReason) { FAIL("An unnotified target must not receive FocusOut"); });
    bool redirect = false;
    first->left.connect(&root, [&](FocusReason reason) {
        CHECK(reason == FocusReason::Tab);
        delete next;
        if (redirect) {
            CHECK(last->set_focus());
        }
    });

    SECTION("Destruction clears the pending target")
    {
        REQUIRE(advance_tab_focus(app, true));
        CHECK(app.focus_widget() == nullptr);
        check_step(app, false, *last);
    }
    SECTION("A nested explicit choice supersedes the pending traversal")
    {
        redirect = true;
        REQUIRE(advance_tab_focus(app, true));
        CHECK(last->has_focus());
    }
}
