#include "support/operational_log_capture.hpp"
#include "support/tui_layout.hpp"

#include <jb/tui/application.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/layout.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>

using jb::test::OperationalLogGuard;
using jb::test::ProbeLayout;
using jb::tui::Application;
using jb::tui::Label;
using jb::tui::Rect;
using jb::tui::Size;
using jb::tui::Widget;

TEST_CASE("Layout construction owns only and installation is all or nothing", "[tui][layout]")
{
    Application app{0, nullptr};

    OperationalLogGuard logs;
    Widget              host;
    Widget              other;
    auto*               child   = new Widget{&host};
    auto*               foreign = new Widget{&other};
    auto*               active  = new ProbeLayout{&host};
    REQUIRE(active->parent_widget() == &host);
    REQUIRE_FALSE(active->widget());
    REQUIRE_FALSE(host.layout());
    REQUIRE_FALSE(active->register_widget(nullptr));
    auto item = active->register_widget(child);
    REQUIRE(item);
    REQUIRE_FALSE(active->register_widget(child));
    REQUIRE_FALSE(host.set_layout(nullptr));
    REQUIRE_FALSE(other.set_layout(active));

    auto invalid = active->register_widget(foreign);
    REQUIRE(invalid);
    REQUIRE_FALSE(host.set_layout(active));
    CHECK_FALSE(host.layout());
    CHECK(foreign->parent_widget() == &other);
    active->unregister_widget(invalid);
    REQUIRE(host.set_layout(active));
    REQUIRE(host.set_layout(active));
    CHECK(active->widget() == &host);
    CHECK_FALSE(child->visible());
    CHECK(active->probe().measurements == 0);
    CHECK(active->probe().arrangements == 0);
    CHECK_FALSE(active->register_widget(foreign));

    auto*       owned = new ProbeLayout{&host};
    ProbeLayout staged;
    REQUIRE(staged.register_widget(child));
    CHECK_FALSE(host.set_layout(owned));
    CHECK_FALSE(host.set_layout(&staged));
    CHECK(owned->parent_widget() == &host);
    CHECK_FALSE(staged.parent_widget());
    CHECK(host.layout() == active);
    CHECK_FALSE(logs.capture->records().empty());
}

TEST_CASE("Staged and detached layouts retain application affinity", "[tui][layout]")
{
    Application app{0, nullptr};
    Widget      host;
    auto*       child  = new Widget{&host};
    auto*       staged = new ProbeLayout;
    REQUIRE(staged->event_loop() == app.event_loop());
    REQUIRE(staged->register_widget(child));
    REQUIRE(host.set_layout(staged));
    CHECK(staged->thread_ctx() == child->thread_ctx());
    std::unique_ptr<jb::tui::Layout> detached{host.take_layout()};
    REQUIRE(detached.get() == staged);
    CHECK(detached->event_loop() == app.event_loop());
}

TEST_CASE("Taking a layout preserves borrowed items and revalidates them on installation", "[tui][layout]")
{
    Application app{0, nullptr};

    OperationalLogGuard logs;
    int                 destructions = 0;
    Widget              host;
    Widget              other;
    auto*               child = new Label{"one", &host};
    REQUIRE(child->show());
    auto* layout                 = new ProbeLayout;
    layout->probe().destructions = &destructions;
    REQUIRE(layout->register_widget(child));
    REQUIRE(host.set_layout(layout));
    host.resize({.width = 6, .height = 1});
    auto const bounds = child->geometry();
    REQUIRE(host.take_layout() == layout);
    REQUIRE_FALSE(host.take_layout());
    REQUIRE_FALSE(layout->parent_widget());
    CHECK_FALSE(layout->widget());
    CHECK(child->visible());
    CHECK(child->geometry() == bounds);
    CHECK(child->parent_widget() == &host);
    CHECK(layout->size_hint().width == 3);
    child->set_text("longer");
    CHECK(layout->size_hint().width == 6);

    REQUIRE_FALSE(other.set_layout(layout));
    REQUIRE(child->set_parent(&other));
    REQUIRE(other.set_layout(layout));
    delete layout;
    CHECK(destructions == 1);
    CHECK_FALSE(other.layout());
    CHECK(child->parent_widget() == &other);
    CHECK(child->geometry() == bounds);
}

TEST_CASE("Registrations track the creator and the particular insertion", "[tui][layout]")
{
    Application app{0, nullptr};

    OperationalLogGuard logs;
    Widget              host;
    auto*               child = new Widget{&host};
    ProbeLayout         first;
    ProbeLayout         second;
    auto                entry = first.register_widget(child);
    REQUIRE(entry);
    CHECK_FALSE(second.registered_widget(entry));
    CHECK(second.measure_widget(entry).status == ProbeLayout::WidgetMeasureStatus::Aborted);
    CHECK_FALSE(second.apply_widget_geometry(entry, {}));
    second.unregister_widget(entry);
    CHECK(first.registered_widget(entry) == child);
    first.unregister_widget(entry);
    first.unregister_widget(entry);
    REQUIRE(first.register_widget(child));
    CHECK_FALSE(first.registered_widget(entry));
    CHECK(first.measure_widget(entry).status == ProbeLayout::WidgetMeasureStatus::Excluded);
    delete child;
    CHECK(first.registered_widgets().empty());
    CHECK(first.size_hint() == Size{});
    CHECK_FALSE(logs.capture->records().empty());
}

TEST_CASE("Reparenting and teardown release active membership before observers", "[tui][layout]")
{
    OperationalLogGuard logs;
    Application         app{0, nullptr};
    auto                host = std::make_unique<Widget>();
    Widget              other;
    auto*               layout = new ProbeLayout{host.get()};
    auto*               next   = new ProbeLayout{&other};
    auto*               item   = new Label{"a", host.get()};
    REQUIRE(layout->register_widget(item));
    REQUIRE(host->set_layout(layout));
    REQUIRE(other.set_layout(next));
    REQUIRE(item->show());
    REQUIRE(host->show());
    REQUIRE_FALSE(item->set_parent(item));
    REQUIRE(item->set_parent(host.get()));
    REQUIRE(layout->registered_widgets().size() == 1);

    SECTION("Successful transfer removes the old membership without inserting a new one")
    {
        REQUIRE(item->set_parent(&other));
        CHECK(layout->registered_widgets().empty());
        CHECK(next->registered_widgets().empty());
        REQUIRE(next->register_widget(item));
        delete item;
        CHECK(next->registered_widgets().empty());
    }
    SECTION("A child rescued during Core destruction can be managed immediately")
    {
        host->destroyed.connect(&other, [&] {
            CHECK_FALSE(layout->widget());
            REQUIRE(item->set_parent(&other));
            REQUIRE(next->register_widget(item));
        });
        host.reset();
        CHECK(other.size_hint().width == 1);
    }
}

TEST_CASE("Nested hints cache both answers, add margins once and stop at hidden containers", "[tui][layout]")
{
    Application app{0, nullptr};

    Widget root;
    auto*  outer  = new ProbeLayout{&root};
    auto*  middle = new Widget{&root};
    auto*  inner  = new ProbeLayout{middle};
    auto*  label  = new Label{"abc", middle};
    root.set_contents_margins(1, 0, 1, 0);
    middle->set_contents_margins(2, 0, 2, 0);
    REQUIRE(outer->register_widget(middle));
    REQUIRE(inner->register_widget(label));
    REQUIRE(root.set_layout(outer));
    REQUIRE(middle->set_layout(inner));
    REQUIRE(label->show());
    REQUIRE(middle->show());

    CHECK(root.size_hint().width == 9);
    CHECK(root.minimum_size_hint().width == 7);
    root.resize({.width = 20, .height = 2});
    CHECK(root.size_hint().width == 9);
    CHECK(outer->probe().measurements == 1);
    CHECK(inner->probe().measurements == 1);
    middle->hide();
    CHECK(root.size_hint().width == 2);
    label->set_text("length");
    CHECK(middle->size_hint().width == 10);
    CHECK(root.size_hint().width == 2);
    CHECK(outer->probe().measurements == 2);
    middle->visible_changed.connect(&root, [&](bool) { CHECK(root.size_hint().width == 12); });
    REQUIRE(middle->show());
    CHECK(outer->probe().measurements == 3);
}

TEST_CASE("Measurement failure propagates through nested layouts without caching a partial pair", "[tui][layout]")
{
    Application app{0, nullptr};

    OperationalLogGuard logs;
    Widget              host;
    auto*               inner = new ProbeLayout{&host};
    auto*               label = new Label{"text", &host};
    REQUIRE(inner->register_widget(label));
    REQUIRE(host.set_layout(inner));
    REQUIRE(label->show());
    SECTION("Accidental recursion is bounded")
    {
        inner->probe().before_measure = [&] { CHECK(inner->size_hint() == Size{}); };
        CHECK(host.size_hint() == Size{});
        CHECK(logs.capture->records().size() == 1);
    }
    SECTION("An invalidation during a query aborts the pair")
    {
        inner->probe().before_measure = [&] { inner->invalidate(); };
        CHECK(host.minimum_size_hint() == Size{});
    }
    SECTION("A throwing computation restores the guard")
    {
        inner->probe().before_measure = [] { throw std::runtime_error{"hint"}; };
        CHECK_THROWS_AS(host.size_hint(), std::runtime_error);
    }
    inner->probe().before_measure = {};
    CHECK(host.size_hint().width == 4);
    CHECK(host.minimum_size_hint().width == 1);
    CHECK(inner->probe().measurements == 2);
}

TEST_CASE("Explicit layout targets clip independent axes and skip a repeated clean target", "[tui][layout]")
{
    Application app{0, nullptr};

    OperationalLogGuard logs;
    Widget              host;
    host.resize({.width = 10, .height = 10});
    host.set_contents_margins(3, 4, 0, 1);
    auto* child = new Widget{&host};
    REQUIRE(child->show());
    auto* layout = new ProbeLayout{&host};
    REQUIRE(layout->register_widget(child));
    layout->set_geometry(host.rect());
    REQUIRE(child->geometry() == Rect{});
    REQUIRE(host.set_layout(layout));
    layout->set_geometry({.x = std::numeric_limits<int>::max() - 1, .width = 10, .height = 10});
    CHECK(child->geometry() == Rect{.x = 10, .y = 4, .height = 5});
    layout->set_geometry({.width = 10, .height = -1});
    CHECK(child->geometry() == Rect{.x = 3, .y = 4, .width = 7});
    layout->set_geometry({.width = 10});
    CHECK(layout->probe().arrangements == 2);
    CHECK(logs.capture->records().size() == 2);
}

TEST_CASE("A custom Widget cannot conceal a nested measurement failure with a valid-looking size", "[tui][layout]")
{
    Application app{0, nullptr};

    class Container final : public Widget {
    public:
        using Widget::Widget;

        auto size_hint() const -> Size override
        {
            try {
                auto size   = Widget::size_hint();
                size.width += 2;
                return size;
            }
            catch (std::runtime_error const&) {
                return {.width = 99, .height = 1};
            }
        }
    };

    Widget root;
    auto*  label     = new Label{"ab", &root};
    auto*  container = new Container{&root};
    auto*  inner     = new ProbeLayout{container};
    auto*  outer     = new ProbeLayout{&root};
    REQUIRE(container->set_layout(inner));
    REQUIRE(label->show());
    REQUIRE(container->show());
    REQUIRE(outer->register_widget(label));
    REQUIRE(outer->register_widget(container));
    REQUIRE(root.set_layout(outer));
    inner->probe().before_measure = [] { throw std::runtime_error{"nested"}; };
    CHECK(root.size_hint() == Size{});
    inner->probe().before_measure = {};
    CHECK(root.size_hint().width == 4);
    CHECK(outer->probe().measurements == 2);
}

TEST_CASE("An aborted item poisons the entire measurement even if a partial pair was returned", "[tui][layout]")
{
    Application app{0, nullptr};

    class ChangingWidget final : public Widget {
    public:
        using Widget::Widget;

        auto size_hint() const -> Size override
        {
            // Deliberately violate the observational contract in a virtual query.
            parent_widget()->update_geometry();
            return {.width = 3};
        }
    };

    Widget root;
    auto*  label    = new Label{"abc", &root};
    auto*  changing = new ChangingWidget{&root};
    auto*  layout   = new ProbeLayout{&root};
    REQUIRE(label->show());
    REQUIRE(changing->show());
    REQUIRE(layout->register_widget(label));
    REQUIRE(layout->register_widget(changing));
    REQUIRE(root.set_layout(layout));
    CHECK(root.size_hint() == Size{});
    changing->hide();
    CHECK(root.size_hint().width == 3);
    CHECK(layout->probe().measurements == 2);
}

TEST_CASE("Widget metrics normalize negative values and promote each minimum before aggregation", "[tui][layout]")
{
    Application app{0, nullptr};

    class UnusualHints final : public Widget {
    public:
        using Widget::Widget;

        auto size_hint() const -> Size override { return {.width = -3, .height = 1}; }

        auto minimum_size_hint() const -> Size override { return {.width = 1}; }
    };

    OperationalLogGuard logs;
    Widget              host;
    auto*               layout = new ProbeLayout{&host};
    auto*               first  = new Label{"abcdefghij", &host};
    auto*               second = new UnusualHints{&host};
    REQUIRE(first->show());
    REQUIRE(second->show());
    REQUIRE(layout->register_widget(first));
    REQUIRE(layout->register_widget(second));
    REQUIRE(host.set_layout(layout));
    CHECK(host.size_hint().width == 11);
    CHECK(host.minimum_size_hint().width == 2);
    CHECK(logs.capture->records().size() == 1);
}

TEST_CASE("Address reuse does not resurrect a borrowed item or a previous creator", "[tui][layout]")
{
    Application app{0, nullptr};

    OperationalLogGuard        logs;
    std::optional<Widget>      item{std::in_place};
    std::optional<ProbeLayout> layout{std::in_place};
    auto                       original = layout->register_widget(&*item);
    REQUIRE(original);
    item.emplace();
    CHECK_FALSE(layout->registered_widget(original));
    auto replacement = layout->register_widget(&*item);
    REQUIRE(replacement);
    layout.emplace();
    CHECK_FALSE(layout->registered_widget(replacement));
    CHECK(logs.capture->records().size() == 1);
}
