#include "support/operational_log_capture.hpp"

#include <jb/core/logging.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>

#include <vector>

using jb::tui::Application;
using jb::tui::EnabledChangeEvent;
using jb::tui::Widget;

namespace {

class RecordingWidget : public Widget {
public:
    using Widget::Widget;

    jb::core::Signal<bool> notified;
    jb::core::Signal<>     hidden;

protected:
    void enabled_change_event(EnabledChangeEvent& event) override
    {
        CHECK(event.enabled() == is_enabled_to_root());
        event.accept(); // A notification cannot cancel the remaining deliveries.
        emit(notified, event.enabled());
    }

    void hide_event(jb::tui::HideEvent& /* event */) override { emit(hidden); }
};

struct Change {
    Widget const* widget;
    bool          enabled;

    auto operator==(Change const&) const -> bool = default;
};

using Changes = std::vector<Change>;

void observe(RecordingWidget& widget, Changes& events)
{
    widget.notified.connect(&widget, [&widget, &events](bool enabled) {
        events.push_back({.widget = &widget, .enabled = enabled});
    });
}

} // namespace

TEST_CASE("Enabled changes reach hidden, clipped and empty descendants in tree order", "[tui][enabled]")
{
    Changes         events;
    Changes         local;
    Application     app{0, nullptr};
    RecordingWidget root;
    auto*           hidden     = new RecordingWidget{&root};
    auto*           grandchild = new RecordingWidget{hidden};
    auto*           clipped    = new RecordingWidget{&root};
    auto*           empty      = new RecordingWidget{&root};
    auto*           label      = new jb::tui::Label{"abc", hidden};

    root.resize({.width = 4, .height = 1});
    hidden->resize(root.size());
    clipped->set_geometry({.x = 5, .width = 1, .height = 1});
    REQUIRE(grandchild->show());
    REQUIRE(clipped->show());
    REQUIRE(empty->show());
    REQUIRE(root.show());

    CHECK(label->is_enabled());
    CHECK(label->is_enabled_to_root());
    for (auto* widget : {&root, hidden, grandchild, clipped, empty}) {
        CHECK(widget->is_enabled());
        CHECK(widget->is_enabled_to_root());
        observe(*widget, events);
        widget->enabled_changed.connect(widget, [widget, &local, &events](bool enabled) {
            CHECK(widget->is_enabled() == enabled);
            CHECK(events.empty());
            local.push_back({.widget = widget, .enabled = enabled});
        });
    }

    root.set_enabled(true);
    CHECK(local.empty());
    CHECK(events.empty());

    root.set_enabled(false);
    root.set_enabled(false);
    CHECK(local == Changes{
                       {&root, false}
    });
    CHECK(events == Changes{
                        {grandchild, false},
                        {hidden,     false},
                        {clipped,    false},
                        {empty,      false},
                        {&root,      false}
    });
    CHECK(label->is_enabled());
    CHECK_FALSE(label->is_enabled_to_root());
    CHECK_FALSE(hidden->visible());
    CHECK(grandchild->visible());

    events.clear();
    root.set_enabled(true);
    CHECK(local == Changes{
                       {&root, false},
                       {&root, true }
    });
    CHECK(events == Changes{
                        {&root,      true},
                        {hidden,     true},
                        {grandchild, true},
                        {clipped,    true},
                        {empty,      true}
    });
    CHECK(label->is_enabled_to_root());
}

TEST_CASE("Local changes under a disabled parent signal without effective notifications", "[tui][enabled]")
{
    Changes         events;
    Changes         local;
    Application     app{0, nullptr};
    RecordingWidget root;
    auto*           child = new RecordingWidget{&root};
    auto*           leaf  = new RecordingWidget{child};
    root.set_enabled(false);
    observe(*child, events);
    observe(*leaf, events);
    child->enabled_changed.connect(child, [child, &local](bool enabled) {
        CHECK(child->is_enabled() == enabled);
        local.push_back({.widget = child, .enabled = enabled});
    });

    child->set_enabled(false);
    child->set_enabled(false);
    child->set_enabled(true);
    child->set_enabled(false);
    root.set_enabled(true);
    root.set_enabled(false);
    root.set_enabled(true);

    CHECK(local == Changes{
                       {child, false},
                       {child, true },
                       {child, false}
    });
    CHECK(events.empty());
    CHECK_FALSE(child->is_enabled());
    CHECK(leaf->is_enabled());
    CHECK_FALSE(leaf->is_enabled_to_root());

    child->set_enabled(true);
    CHECK(events == Changes{
                        {child, true},
                        {leaf,  true}
    });
}

TEST_CASE("Only a successful change of inherited enablement notifies a moved subtree", "[tui][enabled]")
{
    jb::test::OperationalLogGuard logs;
    logs.capture->set_level(jb::core::LogLevel::Fatal);
    Changes     events;
    Application app{0, nullptr};
    Widget      enabled;
    Widget      disabled;
    disabled.set_enabled(false);
    auto* child = new RecordingWidget{&enabled};
    auto* leaf  = new RecordingWidget{child};
    observe(*child, events);
    observe(*leaf, events);
    child->enabled_changed.connect(child, [](bool) { FAIL("Reparenting changed a local flag"); });

    REQUIRE(child->set_parent(&disabled));
    CHECK(events == Changes{
                        {leaf,  false},
                        {child, false}
    });
    events.clear();
    REQUIRE(child->set_parent(&disabled));
    CHECK_FALSE(child->set_parent(leaf));
    CHECK(child->parent_widget() == &disabled);
    CHECK_FALSE(child->is_enabled_to_root());
    CHECK(events.empty());
    CHECK(logs.capture->records().size() == 1);

    REQUIRE(child->set_parent(&enabled));
    CHECK(events == Changes{
                        {child, true},
                        {leaf,  true}
    });
}

TEST_CASE("Nested changes supersede pending notifications even when the value changes back", "[tui][enabled]")
{
    Changes         events;
    Application     app{0, nullptr};
    RecordingWidget root;
    auto*           child = new RecordingWidget{&root};
    observe(root, events);
    observe(*child, events);

    bool nested = false;
    root.enabled_changed.connect(&root, [&](bool enabled) {
        if (!enabled && !nested) {
            nested = true;
            root.set_enabled(true);
            root.set_enabled(false);
        }
    });

    root.set_enabled(false);
    CHECK(events == Changes{
                        {&root, true },
                        {child, true },
                        {child, false},
                        {&root, false}
    });
}

TEST_CASE("Pending enabled events follow live ancestry after callback mutations", "[tui][enabled]")
{
    Changes         events;
    Application     app{0, nullptr};
    RecordingWidget root;
    auto*           first  = new RecordingWidget{&root};
    auto*           second = new RecordingWidget{&root};
    observe(root, events);
    observe(*first, events);
    observe(*second, events);

    SECTION("Disable visits a new descendant before its new parent")
    {
        root.enabled_changed.connect(second, [first, second](bool) { REQUIRE(second->set_parent(first)); });
        root.set_enabled(false);
        CHECK(events == Changes{
                            {second, false},
                            {first,  false},
                            {&root,  false}
        });
    }
    SECTION("Enable visits a new ancestor first and skips a deleted sibling")
    {
        auto* doomed = new RecordingWidget{&root};
        root.set_enabled(false);
        events.clear();
        observe(*doomed, events);
        root.notified.connect(first, [first, second, doomed](bool) {
            REQUIRE(first->set_parent(second));
            delete doomed;
        });
        root.set_enabled(true);
        CHECK(events == Changes{
                            {&root,  true},
                            {second, true},
                            {first,  true}
        });
    }
    SECTION("An event handler moves a pending sibling into an enabled tree")
    {
        Widget destination;
        first->notified.connect(second, [second, &destination](bool) { REQUIRE(second->set_parent(&destination)); });
        root.set_enabled(false);
        CHECK(events == Changes{
                            {first,  false},
                            {second, true },
                            {&root,  false}
        });
    }
}

TEST_CASE("A hide callback can supersede an inherited disable during reparenting", "[tui][enabled]")
{
    Changes     events;
    Application app{0, nullptr};
    Widget      shown;
    Widget      hidden;
    hidden.set_enabled(false);
    auto* child = new RecordingWidget{&shown};
    REQUIRE(child->show());
    REQUIRE(shown.show());
    observe(*child, events);
    child->hidden.connect(child, [&] {
        CHECK_FALSE(child->is_enabled_to_root());
        hidden.set_enabled(true);
    });

    REQUIRE(child->set_parent(&hidden));
    CHECK(events == Changes{
                        {child, true}
    });
}

TEST_CASE("A child rescued during parent teardown retains inherited state until transfer", "[tui][enabled]")
{
    Changes         events;
    Application     app{0, nullptr};
    Widget          destination;
    RecordingWidget root;
    auto*           owner = new Widget{&root};
    auto*           child = new RecordingWidget{owner};
    observe(root, events);
    observe(*child, events);

    owner->destroyed.connect(child, [child, &destination] {
        CHECK_FALSE(child->is_enabled_to_root());
        REQUIRE(child->set_parent(&destination));
    });
    root.enabled_changed.connect(&root, [owner](bool) { delete owner; });

    root.set_enabled(false);
    CHECK(events == Changes{
                        {child, true },
                        {&root, false}
    });
}
