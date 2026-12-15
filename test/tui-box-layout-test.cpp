#include "support/operational_log_capture.hpp"
#include "support/tui_layout.hpp"

#include <jb/tui/application.hpp>
#include <jb/tui/box_layout.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/layout.hpp>
#include <jb/tui/layout_priv.hpp>
#include <jb/tui/size_policy.hpp>
#include <jb/tui/widget.hpp>
#include <jb/tui/widget_priv.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <limits>
#include <memory>
#include <vector>

using jb::test::CountingBox;
using jb::test::OperationalLogGuard;
using jb::tui::Application;
using jb::tui::BoxLayout;
using jb::tui::HBoxLayout;
using jb::tui::Label;
using jb::tui::LayoutSizeHints;
using jb::tui::Orientation;
using jb::tui::Rect;
using jb::tui::Size;
using jb::tui::SizePolicy;
using jb::tui::VBoxLayout;
using jb::tui::Widget;
using enum jb::tui::SizePolicy;

namespace {

constexpr auto maximum = std::numeric_limits<int>::max();

struct HintWidgetPrivate : jb::tui::priv::WidgetPrivate {
    LayoutSizeHints hints;
};

class HintWidget final : public Widget {
public:
    HintWidget(Widget* parent, Size preferred, Size minimum)
        : Widget(*new HintWidgetPrivate, parent)
    {
        d_ptr<HintWidgetPrivate>()->hints = {.preferred = preferred, .minimum = minimum};
    }

    auto size_hint() const -> Size override { return d_ptr<HintWidgetPrivate>()->hints.preferred; }

    auto minimum_size_hint() const -> Size override { return d_ptr<HintWidgetPrivate>()->hints.minimum; }
};

// Express the same expected cells along either main axis.
struct Axes {
    Orientation direction;

    auto size(int main, int cross) const -> Size
    {
        return direction == Orientation::Horizontal ? Size{.width = main, .height = cross}
                                                    : Size{.width = cross, .height = main};
    }

    auto bounds(int start, int extent, int cross) const -> Rect
    {
        return direction == Orientation::Horizontal ? Rect{.x = start, .y = 0, .width = extent, .height = cross}
                                                    : Rect{.x = 0, .y = start, .width = cross, .height = extent};
    }

    void set_policy(Widget& item, SizePolicy main, SizePolicy cross) const
    {
        if (direction == Orientation::Horizontal) {
            item.set_size_policy(main, cross);
        }
        else {
            item.set_size_policy(cross, main);
        }
    }
};

} // namespace

TEST_CASE("Boxes shrink widgets, compress spacing and finally compress minima", "[tui][box-layout]")
{
    Application app{0, nullptr};

    struct Example {
        int available;
        int first;
        int second_start;
        int second;
    };

    constexpr std::array examples{
        Example{.available = 15, .first = 9, .second_start = 10, .second = 5},
        Example{.available = 13, .first = 8, .second_start = 9,  .second = 4},
        Example{.available = 9,  .first = 5, .second_start = 6,  .second = 3},
        Example{.available = 5,  .first = 2, .second_start = 3,  .second = 2},
        Example{.available = 4,  .first = 2, .second_start = 2,  .second = 2},
        Example{.available = 3,  .first = 2, .second_start = 2,  .second = 1},
        Example{.available = 1,  .first = 1, .second_start = 1,  .second = 0},
        Example{.available = 0,  .first = 0, .second_start = 0,  .second = 0}
    };

    Axes const axes{GENERATE(Orientation::Horizontal, Orientation::Vertical)};
    CAPTURE(axes.direction);
    Widget host;
    auto*  box    = new BoxLayout{axes.direction, &host};
    auto*  first  = new HintWidget{&host, axes.size(8, 3), axes.size(2, 2)};
    auto*  second = new HintWidget{&host, axes.size(4, 4), axes.size(2, 1)};
    axes.set_policy(*first, Preferred, Fixed);
    axes.set_policy(*second, Preferred, Expanding);
    REQUIRE(box->add_widget(first));
    box->add_spacing(1);
    REQUIRE(box->add_widget(second));
    REQUIRE(host.set_layout(box));
    REQUIRE(first->show());
    REQUIRE(second->show());
    CHECK(host.size_hint() == axes.size(13, 4));
    CHECK(host.minimum_size_hint() == axes.size(5, 3));

    for (auto const example : examples) {
        CAPTURE(example.available);
        host.resize(axes.size(example.available, 6));
        CHECK(first->geometry() == axes.bounds(0, example.first, 3));
        CHECK(second->geometry() == axes.bounds(example.second_start, example.second, 6));
    }
    host.resize(axes.size(9, 1));
    CHECK(first->geometry() == axes.bounds(0, 5, 1));
    host.resize(axes.size(9, 0));
    CHECK(second->geometry() == axes.bounds(6, 3, 0));
}

TEST_CASE("Both box directions select the first eligible surplus tier", "[tui][box-layout]")
{
    Application app{0, nullptr};
    Axes const  axes{GENERATE(Orientation::Horizontal, Orientation::Vertical)};
    CAPTURE(axes.direction);
    Widget host;
    auto*  box = new BoxLayout{axes.direction, &host};
    REQUIRE(host.set_layout(box));

    SECTION("Explicit weights are retained while a Fixed policy ignores them")
    {
        auto* first  = new HintWidget{&host, axes.size(2, 1), {}};
        auto* second = new HintWidget{&host, axes.size(2, 1), {}};
        REQUIRE(first->show());
        REQUIRE(second->show());
        REQUIRE(box->add_widget(first, 1));
        REQUIRE(box->add_widget(second, 3));
        host.resize(axes.size(12, 2));
        CHECK(first->geometry() == axes.bounds(0, 4, 2));
        CHECK(second->geometry() == axes.bounds(4, 8, 2));

        axes.set_policy(*second, Fixed, Minimum);
        box->set_geometry(host.contents_rect());
        CHECK(first->geometry() == axes.bounds(0, 10, 2));
        CHECK(second->geometry() == axes.bounds(10, 2, 2));
        axes.set_policy(*second, Minimum, Minimum);
        box->set_geometry(host.contents_rect());
        CHECK(second->geometry() == axes.bounds(4, 8, 2));
        host.resize(axes.size(3, 2));
        CHECK(second->geometry() == axes.bounds(1, 2, 2));
    }
    SECTION("An explicit weight takes priority over Expanding")
    {
        auto* first  = new HintWidget{&host, axes.size(4, 1), {}};
        auto* second = new HintWidget{&host, axes.size(4, 1), {}};
        axes.set_policy(*second, Expanding, Preferred);
        REQUIRE(first->show());
        REQUIRE(second->show());
        REQUIRE(box->add_widget(first));
        REQUIRE(box->add_widget(second));
        host.resize(axes.size(13, 1));
        CHECK(first->geometry() == axes.bounds(0, 4, 1));
        CHECK(second->geometry() == axes.bounds(4, 9, 1));

        box->clear();
        REQUIRE(box->add_widget(first, 1));
        REQUIRE(box->add_widget(second));
        box->set_geometry(host.contents_rect());
        CHECK(first->geometry() == axes.bounds(0, 9, 1));
        CHECK(second->geometry() == axes.bounds(9, 4, 1));
    }
    SECTION("Ties follow insertion order")
    {
        std::vector<Widget*> children;
        for (int i = 0; i < 3; ++i) {
            auto* item = new HintWidget{&host, axes.size(1, 1), {}};
            REQUIRE(item->show());
            REQUIRE(box->add_widget(item));
            children.push_back(item);
        }
        host.resize(axes.size(5, 1));
        CHECK(children[0]->geometry() == axes.bounds(0, 2, 1));
        CHECK(children[1]->geometry() == axes.bounds(2, 2, 1));
        CHECK(children[2]->geometry() == axes.bounds(4, 1, 1));
    }
    SECTION("Fixed items leave trailing space unless a spacer takes it")
    {
        auto* first  = new HintWidget{&host, axes.size(2, 1), {}};
        auto* second = new HintWidget{&host, axes.size(3, 1), {}};
        axes.set_policy(*first, Fixed, Fixed);
        axes.set_policy(*second, Fixed, Fixed);
        REQUIRE(first->show());
        REQUIRE(second->show());
        REQUIRE(box->add_widget(first));
        REQUIRE(box->add_widget(second));
        host.resize(axes.size(8, 1));
        CHECK(first->geometry() == axes.bounds(0, 2, 1));
        CHECK(second->geometry() == axes.bounds(2, 3, 1));

        box->clear();
        box->add_stretch();
        REQUIRE(box->add_widget(second));
        host.resize(axes.size(10, 1));
        CHECK(second->geometry() == axes.bounds(7, 3, 1));
    }
}

TEST_CASE("Only published box hints saturate at the integer limit", "[tui][box-layout]")
{
    Application app{0, nullptr};
    Axes const  axes{GENERATE(Orientation::Horizontal, Orientation::Vertical)};
    Widget      host;
    auto*       box = new BoxLayout{axes.direction, &host};
    REQUIRE(host.set_layout(box));

    auto const weight = GENERATE(1, maximum);
    auto const extent = GENERATE(0, maximum);
    auto const hint   = axes.size(extent, 0);
    auto*      first  = new HintWidget{&host, hint, hint};
    auto*      second = new HintWidget{&host, hint, hint};
    REQUIRE(first->show());
    REQUIRE(second->show());
    REQUIRE(box->add_widget(first, weight));
    REQUIRE(box->add_widget(second, weight));
    CHECK(host.size_hint() == hint);
    CHECK(host.minimum_size_hint() == hint);

    // Split the same budget by explicit stretch or by two oversized minima.
    host.resize(axes.size(maximum, 1));
    CHECK(first->geometry() == axes.bounds(0, 1073741824, 1));
    CHECK(second->geometry() == axes.bounds(1073741824, 1073741823, 1));
}

TEST_CASE("Explicit box targets clip to contents without collapsing either axis", "[tui][box-layout]")
{
    Application         app{0, nullptr};
    OperationalLogGuard logs;
    Widget              host;
    host.set_contents_margins(3, 4, 2, 1);
    host.resize({.width = 15, .height = 10});
    auto* box   = new HBoxLayout{&host};
    auto* child = new Widget{&host};
    REQUIRE(child->show());
    REQUIRE(box->add_widget(child));
    REQUIRE(host.set_layout(box));

    box->set_geometry({.x = 0, .y = 2, .width = 9, .height = 7});
    CHECK(child->geometry() == Rect{.x = 3, .y = 4, .width = 6, .height = 5});
    box->set_geometry({.x = maximum - 1, .y = 5, .width = 10, .height = 3});
    CHECK(child->geometry() == Rect{.x = 13, .y = 5, .width = 0, .height = 3});
    box->set_geometry({.x = 4, .y = 6, .width = maximum, .height = -1});
    CHECK(child->geometry() == Rect{.x = 4, .y = 6, .width = 9, .height = 0});
    CHECK(logs.capture->records().size() == 1);

    box->set_orientation(Orientation::Vertical);
    box->set_geometry({.x = 4, .y = 5, .width = 0, .height = maximum});
    CHECK(child->geometry() == Rect{.x = 4, .y = 5, .width = 0, .height = 4});
}

TEST_CASE("Box mutation normalizes invalid inputs and leaves clean targets alone on no-ops", "[tui][box-layout]")
{
    Application         app{0, nullptr};
    OperationalLogGuard logs;
    Widget              host;
    Widget              other;
    auto const          invalid = static_cast<Orientation>(255);
    auto*               box     = new CountingBox{invalid, &host};
    CHECK(box->orientation() == Orientation::Horizontal);
    CHECK_FALSE(host.layout());
    REQUIRE(host.set_layout(box));
    host.resize({.width = 10, .height = 4});
    CHECK(host.size_hint() == Size{});
    box->clear();
    box->set_orientation(invalid);
    CHECK_FALSE(box->remove_at(-1));
    CHECK_FALSE(box->remove_at(0));
    CHECK_FALSE(box->remove_widget(&other));
    CHECK_FALSE(box->add_widget(nullptr));
    CHECK_FALSE(box->add_widget(&other));
    CHECK(box->count() == 0);
    CHECK(host.minimum_size_hint() == Size{});
    box->set_geometry(host.contents_rect());
    CHECK(box->probe().pairs == 1);
    CHECK(box->probe().arrangements == 1);

    box->add_stretch(0);
    CHECK(host.size_hint() == Size{});
    box->set_geometry(host.contents_rect());
    box->add_spacing(-1);
    box->add_spacing(2);
    CHECK(box->count() == 3);
    CHECK(host.minimum_size_hint() == Size{.width = 2, .height = 0});
    box->set_geometry(host.contents_rect());
    box->clear();
    CHECK(host.size_hint() == Size{});

    auto* item = new Widget{&host};
    REQUIRE(box->add_widget(item, -2));
    REQUIRE_FALSE(box->add_widget(item));
    CHECK_FALSE(item->visible());
    REQUIRE(item->show());
    box->add_stretch(-1);
    box->set_geometry(host.contents_rect());
    CHECK(item->geometry() == Rect{.x = 0, .y = 0, .width = 0, .height = 4});
    CHECK(box->count() == 2);
    CHECK(logs.capture->records().size() == 9);
}

TEST_CASE("Hidden items keep their last bounds while explicit gaps and stretch remain", "[tui][box-layout]")
{
    Application app{0, nullptr};
    Widget      host;
    auto*       box    = new HBoxLayout{&host};
    auto*       first  = new Label{"one", &host};
    auto*       second = new Label{"two", &host};
    REQUIRE(first->show());
    REQUIRE(second->show());
    REQUIRE(box->add_widget(first));
    box->add_spacing(2);
    box->add_stretch();
    REQUIRE(box->add_widget(second, 1));
    REQUIRE(host.set_layout(box));
    host.resize({.width = 12, .height = 4});
    CHECK(first->geometry() == Rect{.x = 0, .y = 0, .width = 3, .height = 1});
    CHECK(second->geometry() == Rect{.x = 7, .y = 0, .width = 5, .height = 1});

    first->hide();
    CHECK(box->count() == 4);
    CHECK(host.size_hint() == Size{.width = 5, .height = 1});
    CHECK(host.minimum_size_hint() == Size{.width = 3, .height = 1});
    host.resize({.width = 11, .height = 3});
    CHECK(first->geometry() == Rect{.x = 0, .y = 0, .width = 3, .height = 1});
    CHECK(second->geometry() == Rect{.x = 5, .y = 0, .width = 6, .height = 1});

    first->set_text("longer");
    CHECK(host.size_hint() == Size{.width = 5, .height = 1});
    REQUIRE(first->show());
    CHECK(host.size_hint() == Size{.width = 11, .height = 1});
    box->set_orientation(Orientation::Vertical);
    CHECK(host.size_hint() == Size{.width = 6, .height = 4});
    box->set_geometry(host.contents_rect());
    CHECK(first->geometry() == Rect{.x = 0, .y = 0, .width = 11, .height = 1});
    CHECK(second->geometry() == Rect{.x = 0, .y = 2, .width = 11, .height = 1});
}

TEST_CASE("Box indices track live registrations across removal, reparenting and destruction", "[tui][box-layout]")
{
    Application         app{0, nullptr};
    OperationalLogGuard logs;
    Widget              host;
    Widget              other;
    auto*               box    = new HBoxLayout{&host};
    auto*               first  = new Label{"first", &host};
    auto*               second = new Label{"second", &host};
    REQUIRE(first->show());
    REQUIRE(second->show());
    REQUIRE(box->add_widget(first));
    box->add_spacing(1);
    REQUIRE(box->add_widget(second));
    REQUIRE(host.set_layout(box));
    host.resize({.width = 12, .height = 1});

    REQUIRE(box->remove_widget(first));
    CHECK_FALSE(box->remove_widget(first));
    CHECK(first->geometry() == Rect{.x = 0, .y = 0, .width = 5, .height = 1});
    REQUIRE(first->set_parent(&other));
    REQUIRE_FALSE(box->add_widget(first));
    REQUIRE(first->set_parent(&host));
    REQUIRE(box->add_widget(first));
    box->set_geometry(host.contents_rect());
    CHECK(second->geometry() == Rect{.x = 1, .y = 0, .width = 6, .height = 1});
    CHECK(first->geometry() == Rect{.x = 7, .y = 0, .width = 5, .height = 1});

    REQUIRE(second->set_parent(&other));
    REQUIRE(box->remove_at(1));
    CHECK(box->count() == 1);
    CHECK(host.size_hint() == Size{.width = 1, .height = 0});
    REQUIRE(box->add_widget(first));
    delete first;
    CHECK(box->count() == 1);
    REQUIRE(box->remove_at(0));
    CHECK(box->count() == 0);

    REQUIRE(second->set_parent(&host));
    REQUIRE(box->add_widget(second));
    box->clear();
    CHECK(second->parent_widget() == &host);
    CHECK(second->visible());
    CHECK(second->geometry() == Rect{.x = 1, .y = 0, .width = 6, .height = 1});
    REQUIRE(box->add_widget(second));
}

TEST_CASE("Deleting a managed container releases both private blocks and reallocates its cells", "[tui][box-layout]")
{
    struct ContainerPrivate final : jb::tui::priv::WidgetPrivate {
        explicit ContainerPrivate(int& count)
            : destructions(count)
        {}

        ~ContainerPrivate() override { ++destructions; }

        int& destructions;
    };

    class Container final : public Widget {
    public:
        Container(Widget* parent, int& destructions)
            : Widget(*new ContainerPrivate{destructions}, parent)
        {}
    };

    Application app{0, nullptr};
    int         containers = 0;
    int         layouts    = 0;
    Widget      root;
    auto*       box             = new HBoxLayout{&root};
    auto*       container       = new Container{&root, containers};
    auto*       inner           = new jb::test::ProbeLayout{container};
    inner->probe().destructions = &layouts;
    REQUIRE(container->set_layout(inner));
    auto* survivor = new Widget{&root};
    REQUIRE(box->add_widget(container));
    REQUIRE(box->add_widget(survivor));
    REQUIRE(root.set_layout(box));
    REQUIRE(container->show());
    REQUIRE(survivor->show());
    root.resize({.width = 8, .height = 1});
    REQUIRE(survivor->width() == 4);

    delete container;
    CHECK(containers == 1);
    CHECK(layouts == 1);
    CHECK(box->count() == 1);
    box->set_geometry(root.contents_rect());
    CHECK(survivor->geometry() == root.rect());
}

TEST_CASE("Dormant boxes release expired registrations during pruning", "[tui][box-layout]")
{
    Application app{0, nullptr};
    CountingBox box{Orientation::Horizontal, nullptr};

    // Observe the metadata without retaining it or asking the base for a fresh snapshot.
    std::weak_ptr<jb::tui::priv::LayoutWidgetRegistration> registration;
    {
        Widget staged;
        REQUIRE(box.add_widget(&staged));
        registration = box.probe().registrations.back();
    }

    SECTION("Counting releases only expired entries without invalidating the box")
    {
        Widget survivor;
        REQUIRE(box.add_widget(&survivor));
        auto const revision = box.probe().requirements;
        CHECK(box.count() == 1);
        CHECK(registration.expired());
        CHECK(box.probe().registrations.size() == 1);
        CHECK(box.probe().requirements == revision);
        REQUIRE(box.remove_widget(&survivor));
    }
    SECTION("Clearing an otherwise empty box releases the last expired entry")
    {
        auto const revision = box.probe().requirements;
        box.clear();
        CHECK(registration.expired());
        CHECK(box.count() == 0);
        CHECK(box.probe().requirements == revision);
    }
}

TEST_CASE("Detached boxes remeasure staged items and revalidate the surviving order", "[tui][box-layout]")
{
    Application         app{0, nullptr};
    OperationalLogGuard logs;
    Widget              host;
    Widget              other;
    auto*               box    = new VBoxLayout{&host};
    auto*               first  = new Label{"a", &host};
    auto*               second = new Label{"bb", &host};
    REQUIRE(first->show());
    REQUIRE(second->show());
    REQUIRE(box->add_widget(first));
    box->add_spacing(2);
    REQUIRE(box->add_widget(second));
    REQUIRE(host.set_layout(box));
    host.resize({.width = 5, .height = 4});
    CHECK(host.size_hint() == Size{.width = 2, .height = 4});

    REQUIRE(host.take_layout() == box);
    CHECK(second->geometry() == Rect{.x = 0, .y = 3, .width = 5, .height = 1});
    CHECK(box->size_hint() == Size{.width = 2, .height = 4});
    second->set_text("longer");
    CHECK(box->size_hint() == Size{.width = 6, .height = 4});
    delete first;
    REQUIRE(box->remove_at(0));
    CHECK(box->count() == 1);
    CHECK(box->size_hint() == Size{.width = 6, .height = 1});

    REQUIRE_FALSE(other.set_layout(box));
    CHECK_FALSE(box->parent_widget());
    CHECK(second->parent_widget() == &host);
    REQUIRE(second->set_parent(&other));
    REQUIRE(other.set_layout(box));
    other.resize({.width = 8, .height = 3});
    CHECK(second->geometry() == Rect{.x = 0, .y = 0, .width = 8, .height = 1});
}

TEST_CASE("Boxes normalize each public override even when a child has an installed layout", "[tui][box-layout]")
{
    Application         app{0, nullptr};
    OperationalLogGuard logs;
    Widget              host;
    auto*               box   = new HBoxLayout{&host};
    auto*               first = new HintWidget{
        &host,
        {.width = 10, .height = 2},
        {.width = 1,  .height = 1}
    };
    auto* second = new HintWidget{
        &host,
        {.width = 0, .height = -1},
        {.width = 1, .height = 3 }
    };
    auto* nested = new HBoxLayout{second};
    nested->add_spacing(20);
    REQUIRE(second->set_layout(nested));
    REQUIRE(first->show());
    REQUIRE(second->show());
    REQUIRE(box->add_widget(first));
    REQUIRE(box->add_widget(second));
    REQUIRE(host.set_layout(box));

    CHECK(host.size_hint() == Size{.width = 11, .height = 3});
    CHECK(host.minimum_size_hint() == Size{.width = 2, .height = 3});
    CHECK(logs.capture->records().size() == 1);
    host.resize({.width = 11, .height = 3});
    CHECK(second->geometry() == Rect{.x = 10, .y = 0, .width = 1, .height = 3});
}

TEST_CASE("Nested boxes apply margins once and finish resizing before event processing", "[tui][box-layout]")
{
    Application app{0, nullptr};
    Widget      root;
    root.set_contents_margins(1, 2, 3, 1);
    auto* outer = new VBoxLayout{&root};
    auto* row   = new Widget{&root};
    row->set_contents_margins(2, 1, 1, 0);
    auto* inner = new HBoxLayout{row};
    auto* label = new Label{"abc", row};
    label->set_contents_margins(1, 0, 1, 0);
    REQUIRE(inner->add_widget(label));
    REQUIRE(row->set_layout(inner));
    REQUIRE(outer->add_widget(row));
    REQUIRE(root.set_layout(outer));
    REQUIRE(label->show());
    REQUIRE(row->show());

    // The hidden root still measures and arranges locally shown children.
    CHECK(inner->size_hint() == Size{.width = 5, .height = 1});
    CHECK(outer->size_hint() == Size{.width = 8, .height = 2});
    CHECK(root.size_hint() == Size{.width = 12, .height = 5});
    CHECK(root.minimum_size_hint() == Size{.width = 10, .height = 5});
    root.resize({.width = 18, .height = 8});
    CHECK(row->geometry() == Rect{.x = 1, .y = 2, .width = 14, .height = 5});
    CHECK(label->geometry() == Rect{.x = 2, .y = 1, .width = 11, .height = 1});

    root.resize({.width = 3, .height = 7});
    CHECK(row->geometry() == Rect{.x = 1, .y = 2, .width = 0, .height = 4});
    CHECK(label->geometry() == Rect{.x = 0, .y = 1, .width = 0, .height = 1});
    root.resize({.width = 15, .height = 2});
    CHECK(row->geometry() == Rect{.x = 1, .y = 2, .width = 11, .height = 0});
    CHECK(label->geometry() == Rect{.x = 2, .y = 0, .width = 8, .height = 0});
}

namespace {

struct CountingWidgetPrivate : jb::tui::priv::WidgetPrivate {
    int queries = 0;
};

class CountingWidget final : public Widget {
public:
    explicit CountingWidget(Widget* parent)
        : Widget(*new CountingWidgetPrivate, parent)
    {}

    auto queries() const -> int { return d_ptr<CountingWidgetPrivate>()->queries; }

    auto size_hint() const -> Size override
    {
        ++d_ptr<CountingWidgetPrivate>()->queries;
        return Widget::size_hint();
    }

    auto minimum_size_hint() const -> Size override
    {
        ++d_ptr<CountingWidgetPrivate>()->queries;
        return Widget::minimum_size_hint();
    }
};

} // namespace

TEST_CASE("Nested boxes measure a single pair per revision with linear public hint queries", "[tui][box-layout]")
{
    Application                  app{0, nullptr};
    Widget                       root;
    std::vector<CountingWidget*> children;
    std::vector<CountingBox*>    boxes;
    Widget*                      parent = &root;
    constexpr int                depth  = 24;
    for (int i = 0; i < depth; ++i) {
        auto const axis  = i % 2 == 0 ? Orientation::Horizontal : Orientation::Vertical;
        auto*      box   = new CountingBox{axis, parent};
        auto*      child = new CountingWidget{parent};
        REQUIRE(box->add_widget(child));
        REQUIRE(parent->set_layout(box));
        REQUIRE(child->show());
        boxes.push_back(box);
        children.push_back(child);
        parent = child;
    }

    for (int revision = 1; revision <= 2; ++revision) {
        parent->set_contents_margins(revision, 0, 0, 0);
        CHECK(root.size_hint() == Size{.width = revision, .height = 0});
        CHECK(root.minimum_size_hint() == Size{.width = revision, .height = 0});
        root.resize({.width = 10 + revision, .height = 5});
        CHECK(parent->geometry() == Rect{.x = 0, .y = 0, .width = 10 + revision, .height = 5});
        CHECK(root.size_hint() == Size{.width = revision, .height = 0});

        for (auto const* box : boxes) {
            CHECK(box->probe().pairs == revision);
            CHECK(box->probe().arrangements == revision);
        }
        int queries = 0;
        for (auto const* child : children) {
            queries += child->queries();
        }
        // Allow both public getters for measurement and again for placement at each level.
        CHECK(queries <= 4 * depth * revision);
    }
}

TEST_CASE("An interrupted box measurement publishes no partial hints or rectangles", "[tui][box-layout]")
{
    Application app{0, nullptr};
    Widget      host;
    auto*       box    = new HBoxLayout{&host};
    auto*       first  = new Label{"abc", &host};
    auto*       second = new Widget{&host};
    auto*       inner  = new jb::test::ProbeLayout{second};
    second->set_contents_margins(2, 0, 0, 0);
    REQUIRE(second->set_layout(inner));
    REQUIRE(first->show());
    REQUIRE(second->show());
    REQUIRE(box->add_widget(first));
    REQUIRE(box->add_widget(second));
    REQUIRE(host.set_layout(box));

    // Deliberately break the observational hint contract from inside the second child.
    inner->probe().before_measure = [&] { box->invalidate(); };
    CHECK(host.size_hint() == Size{});
    inner->invalidate();
    host.resize({.width = 9, .height = 1});
    CHECK(first->geometry() == Rect{});
    inner->probe().before_measure = {};
    CHECK(host.size_hint() == Size{.width = 5, .height = 1});
    box->set_geometry(host.contents_rect());
    CHECK(first->geometry() == Rect{.x = 0, .y = 0, .width = 5, .height = 1});
    CHECK(second->geometry() == Rect{.x = 5, .y = 0, .width = 4, .height = 1});
}

TEST_CASE("A re-added widget cannot receive a pending assignment from its old registration", "[tui][box-layout]")
{
    Application app{0, nullptr};
    Widget      host;
    auto*       box    = new HBoxLayout{&host};
    auto*       first  = new Widget{&host};
    auto*       second = new Widget{&host};
    REQUIRE(first->show());
    REQUIRE(second->show());
    REQUIRE(box->add_widget(first));
    REQUIRE(box->add_widget(second));
    REQUIRE(host.set_layout(box));

    bool changed = false;
    first->geometry_changed.connect(box, [&](Rect) {
        if (!changed) {
            changed = true;
            REQUIRE(box->remove_widget(second));
            REQUIRE(box->add_widget(second, 1));
        }
    });
    host.resize({.width = 10, .height = 1});
    CHECK(first->geometry() == Rect{.x = 0, .y = 0, .width = 5, .height = 1});
    CHECK(second->geometry() == Rect{});
    box->set_geometry(host.contents_rect());
    CHECK(first->geometry() == Rect{.x = 0, .y = 0, .width = 0, .height = 1});
    CHECK(second->geometry() == Rect{.x = 0, .y = 0, .width = 10, .height = 1});
}
