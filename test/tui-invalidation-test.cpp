#include "application_priv.hpp"
#include "support/operational_log_capture.hpp"

#include <jb/core/event_loop.hpp>
#include <jb/core/event_loop_types.hpp>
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
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

using jb::core::EventFlag;
using jb::tui::Application;
using jb::tui::Label;
using jb::tui::PaintEvent;
using jb::tui::Rect;
using jb::tui::ScreenBuffer;
using jb::tui::Size;
using jb::tui::SizePolicy;
using jb::tui::TextElideMode;
using jb::tui::Widget;

namespace {

class FrameProbe : public Application {
public:
    FrameProbe()
        : Application(0, nullptr)
    {}

    void pump() { REQUIRE(process_events(EventFlag::Tasks) != jb::core::ProcessEventsResult::Failed); }

    auto pending_damage() const -> std::optional<Rect>
    {
        return d_ptr<jb::tui::priv::ApplicationPrivate const>()->pending_dirty;
    }

    auto render_queued() const -> bool
    {
        return !d_ptr<jb::tui::priv::ApplicationPrivate const>()->queued_render.expired();
    }

    auto frame() const -> ScreenBuffer const&
    {
        return d_ptr<jb::tui::priv::ApplicationPrivate const>()->renderer.front_buffer();
    }

    auto row(int y = 0) const -> std::u32string
    {
        auto const& buffer = frame();
        REQUIRE(y < buffer.size().height);
        std::u32string result;
        for (int x = 0; x < buffer.size().width; ++x) {
            result += buffer.cell_at({.x = x, .y = y}).text.codepoint;
        }
        return result;
    }
};

class PaintedWidget : public Widget {
public:
    explicit PaintedWidget(char32_t glyph, Widget* parent = nullptr)
        : Widget(parent)
    {
        painted.connect(this, [glyph](PaintEvent* event) { event->painter().fill_rect(event->rect(), glyph); });
    }

    void count_paints(int& count)
    {
        painted.connect(this, [&count](PaintEvent*) { ++count; });
    }

    jb::core::Signal<PaintEvent*> painted;

protected:
    void paint_event(PaintEvent& event) override { emit(painted, &event); }
};

auto add_child(Widget& parent, Rect bounds, char32_t glyph) -> PaintedWidget*
{
    auto* child = new PaintedWidget{glyph, &parent};
    child->set_geometry(bounds);
    REQUIRE(child->show());
    return child;
}

} // namespace

TEST_CASE("Label property changes repaint on the next frame without resizing", "[tui][label][invalidation]")
{
    FrameProbe    app;
    int           paints = 0;
    PaintedWidget root{U'.'};
    root.count_paints(paints);
    root.resize({.width = 7, .height = 1});
    auto*      label = new Label{"abcdef", &root};
    Rect const bounds{.x = 1, .width = 5, .height = 1};
    label->set_geometry(bounds);
    REQUIRE(label->show());
    REQUIRE(root.show());
    app.pump();
    REQUIRE(app.row() == U".abcd….");
    REQUIRE(paints == 1);

    // Omitting the horizontal axis still selects the initial left alignment.
    label->set_text("abcdef");
    label->set_alignment(jb::tui::AlignVCenter);
    label->set_text_elide_mode(TextElideMode::ElideRight);
    CHECK_FALSE(app.pending_damage());
    CHECK_FALSE(app.render_queued());
    app.pump();
    CHECK(paints == 1);

    label->set_text_elide_mode(TextElideMode::ElideLeft);
    CHECK(app.row() == U".abcd….");
    app.pump();
    CHECK(app.row() == U".…cdef.");
    CHECK(paints == 2);

    // Coalesce both changes and expose the parent's background under the old text.
    label->set_text("longer still");
    label->set_text("ok");
    // Changed intrinsic hints request negotiation and a full frame.
    CHECK(app.pending_damage() == root.rect());
    CHECK(app.row() == U".…cdef.");
    app.pump();
    CHECK(app.row() == U".ok....");
    CHECK(paints == 3);

    label->set_alignment(jb::tui::AlignRight);
    CHECK(app.row() == U".ok....");
    app.pump();
    CHECK(app.row() == U"....ok.");
    CHECK(paints == 4);
    CHECK(label->geometry() == bounds);
    CHECK_FALSE(app.render_queued());
}

TEST_CASE("Label tabs use the configured local margin at every size and parent position", "[tui][label][invalidation]")
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 16, .height = 1});
    auto* parent = new Widget{&root};
    parent->resize({.width = 11, .height = 1});
    auto* label = new Label{"\tX", parent};
    label->set_contents_margins(5, 0, 2, 0);

    Size const preferred{.width = 11, .height = 1};
    label->resize({.width = 1, .height = 1});
    CHECK(label->size_hint() == preferred);
    label->resize({.width = 100, .height = 1});
    CHECK(label->size_hint() == preferred);
    label->resize(preferred);
    REQUIRE(label->show());
    REQUIRE(parent->show());
    REQUIRE(root.show());
    app.pump();
    CHECK(app.row() == U"        X       ");

    // A manually positioned child can draw even in its parent's margin.
    parent->set_contents_margins(10, 0, 0, 0);
    parent->move({.x = 3});
    app.pump();
    CHECK(label->size_hint() == preferred);
    CHECK(app.row() == U"           X    ");
}

TEST_CASE("Margin and policy changes repaint only on effective changes", "[tui][label][invalidation]")
{
    FrameProbe app;
    Label      label{"abcdef"};
    label.resize({.width = 6, .height = 1});
    REQUIRE(label.show());
    app.pump();
    REQUIRE(app.row() == U"abcdef");

    label.set_contents_margins(1, 0, 1, 0);
    CHECK(app.pending_damage() == label.rect());
    CHECK(app.row() == U"abcdef");
    app.pump();
    CHECK(app.row() == U" abc… ");
    CHECK_FALSE(app.render_queued());

    label.set_size_policy(SizePolicy::Preferred, SizePolicy::Expanding);
    CHECK(app.render_queued());
    app.pump();
    CHECK(app.row() == U" abc… ");
    CHECK_FALSE(app.render_queued());

    jb::test::OperationalLogGuard logs;
    label.set_contents_margins(label.contents_margins());
    label.set_contents_margins(1, -2, 1, -3);
    label.set_size_policy(SizePolicy::Preferred, SizePolicy::Expanding);
    label.set_size_policy(static_cast<SizePolicy>(255), SizePolicy::Expanding);
    CHECK(logs.capture->records().size() == 2);
    CHECK_FALSE(app.pending_damage());
    CHECK_FALSE(app.render_queued());

    label.set_contents_margins(6, 0, 1, 0);
    app.pump();
    CHECK(app.row() == U"      ");
    CHECK(label.size() == Size{.width = 6, .height = 1});
    CHECK_FALSE(app.render_queued());
}

TEST_CASE("Hidden label changes wait for the next show", "[tui][label][invalidation]")
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 5, .height = 2});
    auto* label = new Label{"old", &root};
    label->resize(root.size());
    REQUIRE(label->show());
    REQUIRE(root.show());
    app.pump();
    REQUIRE(app.row() == U"old  ");

    label->hide();
    app.pump();
    REQUIRE(app.row() == U"     ");

    label->set_text("abcdef");
    label->set_alignment(jb::tui::AlignBottom);
    label->set_text_elide_mode(TextElideMode::ElideMiddle);
    CHECK_FALSE(app.pending_damage());
    CHECK_FALSE(app.render_queued());

    REQUIRE(label->show());
    app.pump();
    CHECK(app.row() == U"     ");
    CHECK(app.row(1) == U"ab…ef");
}

TEST_CASE("Widget updates coalesce in screen coordinates after clipping each ancestor", "[tui][invalidation]")
{
    FrameProbe    app;
    int           root_paints = 0;
    PaintedWidget root{U'r'};
    root.count_paints(root_paints);
    root.set_geometry({.x = 1, .y = 1, .width = 8, .height = 3});
    REQUIRE(root.show());
    auto* parent       = add_child(root, {.x = -2, .width = 5, .height = 2}, U'p');
    auto* child        = add_child(*parent, {.x = 1, .y = -1, .width = 6, .height = 3}, U'c');
    int   child_paints = 0;
    child->count_paints(child_paints);
    app.pump();
    CHECK(app.row(0) == U"        ");
    CHECK(app.row(1) == U" cccrrrr");
    CHECK(app.row(2) == U" cccrrrr");

    child->update({.width = 1, .height = 3});         // clipped by root
    child->update({.x = 4, .width = 2, .height = 3}); // clipped by parent
    child->update({.width = 6, .height = 1});         // above parent
    child->update({});
    child->update({.x = std::numeric_limits<int>::max(), .width = 2, .height = 1});
    CHECK_FALSE(app.pending_damage());
    app.pump();
    CHECK(root_paints == 1);

    child->update({.x = 2, .y = 1, .width = 1, .height = 1});
    CHECK(app.pending_damage() == Rect{.x = 2, .y = 1, .width = 1, .height = 1});
    child->update();
    root.update({.x = 5, .y = 1, .width = 1, .height = 1});
    CHECK(app.pending_damage() == Rect{.x = 1, .y = 1, .width = 6, .height = 2});
    CHECK(root_paints == 1);

    app.pump();
    app.pump();
    CHECK(root_paints == 2);
    CHECK(child_paints == 2);
}

TEST_CASE("Old widget coverage is erased after geometry, visibility and parent changes", "[tui][invalidation]")
{
    FrameProbe    app;
    int           root_paints = 0;
    PaintedWidget root{U'.'};
    root.count_paints(root_paints);
    root.resize({.width = 6, .height = 1});
    REQUIRE(root.show());
    auto* child = add_child(root, {.width = 3, .height = 1}, U'x');
    app.pump();
    CHECK(app.row() == U"xxx...");

    child->move({.x = 2});
    child->resize({.width = 2, .height = 1});
    app.pump();
    CHECK(root_paints == 2);
    CHECK(app.row() == U"..xx..");

    child->hide();
    app.pump();
    CHECK(app.row() == U"......");
    REQUIRE(child->show());
    app.pump();
    CHECK(app.row() == U"..xx..");

    Widget other;
    REQUIRE(child->set_parent(&other));
    app.pump();
    CHECK(app.row() == U"......");
    REQUIRE(child->set_parent(&root));
    app.pump();
    CHECK(app.row() == U"..xx..");

    delete child;
    app.pump();
    CHECK(app.row() == U"......");
}

TEST_CASE("Invalid, unchanged and invisible requests leave the render task lane idle", "[tui][invalidation]")
{
    FrameProbe    app;
    int           root_paints = 0;
    PaintedWidget root{U'r'};
    root.count_paints(root_paints);
    root.update();
    CHECK_FALSE(app.render_queued());
    root.resize({.width = 5, .height = 1});
    REQUIRE(root.show());
    auto* parent = add_child(root, root.rect(), U'p');
    auto* child  = add_child(*parent, root.rect(), U'c');
    parent->hide();
    auto* offscreen = add_child(root, {.x = 5, .width = 1, .height = 1}, U'x');
    app.pump();

    jb::test::OperationalLogGuard logs;
    PaintedWidget                 other{U'o'};
    REQUIRE_FALSE(other.show());
    REQUIRE_FALSE(app.set_main_widget(child));
    REQUIRE_FALSE(parent->set_parent(child));
    CHECK(logs.capture->records().size() == 3);

    other.update();
    parent->update();
    child->update();
    offscreen->update();
    REQUIRE(root.show());
    REQUIRE(app.set_main_widget(&root));
    parent->hide();
    REQUIRE(child->set_parent(parent));
    root.set_geometry(root.geometry());
    CHECK_FALSE(app.pending_damage());
    app.pump();
    CHECK(root_paints == 1);

    REQUIRE(app.set_main_widget(nullptr));
    app.pump();
    root.update(); // Locally visible but no longer registered.
    CHECK_FALSE(app.pending_damage());
    CHECK(root_paints == 1);
}

TEST_CASE("Root changes present the current viewport including empty and blank frames", "[tui][invalidation]")
{
    FrameProbe    app;
    PaintedWidget replacement{U'b'};
    replacement.resize({.width = 2, .height = 1});
    REQUIRE(replacement.show());
    REQUIRE(app.set_main_widget(nullptr)); // Remains locally visible for replacement below.

    auto root = std::make_unique<PaintedWidget>(U'a');
    root->resize({.width = 5, .height = 1});
    REQUIRE(root->show());
    app.pump();
    CHECK(app.row() == U"aaaaa");

    root->hide();
    app.pump();
    CHECK(app.main_widget() == root.get());
    CHECK(app.row() == U"     ");
    REQUIRE(root->show());
    root->resize({});
    app.pump();
    CHECK(app.frame().size() == Size{});
    root->resize({.width = 4, .height = 1});
    app.pump();
    CHECK(app.row() == U"aaaa");

    REQUIRE(app.set_main_widget(&replacement));
    root.reset();
    app.pump();
    CHECK(app.row() == U"bb");
    REQUIRE(app.set_main_widget(nullptr));
    app.pump();
    CHECK(app.row() == U"  ");

    auto last = std::make_unique<PaintedWidget>(U'z');
    last->resize({.width = 3, .height = 1});
    REQUIRE(last->show());
    app.pump();
    CHECK(app.row() == U"zzz");
    last.reset();
    REQUIRE(app.main_widget() == nullptr);
    app.pump();
    CHECK(app.row() == U"   ");
}

TEST_CASE("Changes during paint converge on a later pass despite a nested task pump", "[tui][invalidation]")
{
    FrameProbe    app;
    int           root_paints = 0;
    PaintedWidget root{U'.'};
    root.count_paints(root_paints);
    root.resize({.width = 5, .height = 1});
    REQUIRE(root.show());
    auto* parent = add_child(root, {.x = 2, .width = 3, .height = 1}, U'p');
    auto* child  = add_child(root, {.width = 1, .height = 1}, U'c');
    auto* hidden = add_child(root, {.x = 1, .width = 1, .height = 1}, U'h');
    app.pump();
    CHECK(app.row() == U"chppp");

    root.painted.connect(&root, [&](PaintEvent*) {
        if (root_paints == 2) {
            root.update();
            REQUIRE(child->set_parent(parent));
            hidden->hide();
            app.pump();
            CHECK(root_paints == 2);
            CHECK(app.row() == U"chppp");
        }
    });
    root.update();
    app.pump();
    CHECK(root_paints == 2);
    app.pump();
    CHECK(root_paints == 3);
    CHECK(app.row() == U"..cpp");
    app.pump();
    CHECK(root_paints == 3);
}

TEST_CASE("A later update can paint after a paint handler unwinds", "[tui][invalidation]")
{
    FrameProbe    app;
    PaintedWidget root{U'r'};
    root.resize({.width = 2, .height = 1});
    REQUIRE(root.show());

    auto connection = root.painted.connect(&root, [](PaintEvent*) { throw std::runtime_error{"paint interrupted"}; });
    REQUIRE_THROWS_AS(app.process_events(EventFlag::Tasks), std::runtime_error);
    CHECK(app.frame().size() == Size{});

    connection.disconnect();
    root.update();
    app.pump();
    CHECK(app.row() == U"rr");
}

TEST_CASE("A discarded render task can be replaced by a later update", "[tui][invalidation]")
{
    FrameProbe    app;
    int           paints = 0;
    PaintedWidget root{U'r'};
    root.count_paints(paints);
    root.resize({.width = 2, .height = 1});
    REQUIRE(root.show());
    app.pump();

    // Both tasks enter the same batch. The first discards the queued render when it unwinds.
    REQUIRE(app.event_loop()->post([] { throw std::runtime_error{"task interrupted"}; }));
    root.update();
    REQUIRE_THROWS_AS(app.process_events(EventFlag::Tasks), std::runtime_error);
    REQUIRE(paints == 1);

    root.update();
    root.update();
    app.pump();
    app.pump();
    CHECK(paints == 2);
    CHECK_FALSE(app.pending_damage());
}

TEST_CASE("Committed widget mutations repaint when notification unwinds", "[tui][invalidation]")
{
    FrameProbe    app;
    PaintedWidget root{U'.'};
    root.resize({.width = 4, .height = 1});
    REQUIRE(root.show());
    app.pump();

    SECTION("Hiding the registered root clears its old cells")
    {
        root.visible_changed.connect(&root, [](bool) { throw std::runtime_error{"hide interrupted"}; });
        REQUIRE_THROWS_AS(root.hide(), std::runtime_error);
        app.pump();
        CHECK(app.row() == U"    ");
    }

    SECTION("Showing a newly registered root presents its viewport even when fully clipped")
    {
        REQUIRE(app.set_main_widget(nullptr));
        app.pump();

        PaintedWidget replacement{U'x'};
        replacement.set_geometry({.x = 2, .width = 2, .height = 1});
        replacement.visible_changed.connect(&replacement, [](bool) { throw std::runtime_error{"show interrupted"}; });
        REQUIRE_THROWS_AS(replacement.show(), std::runtime_error);
        REQUIRE(app.main_widget() == &replacement);
        app.pump();
        CHECK(app.row() == U"  ");
    }

    SECTION("Moving a child repaints both its old and new cells")
    {
        auto* child = add_child(root, {.width = 2, .height = 1}, U'x');
        app.pump();
        child->geometry_changed.connect(child, [](Rect) { throw std::runtime_error{"move interrupted"}; });
        REQUIRE_THROWS_AS(child->move({.x = 2}), std::runtime_error);
        app.pump();
        CHECK(app.row() == U"..xx");
    }

    SECTION("Shrinking the root to zero still presents the new viewport")
    {
        root.geometry_changed.connect(&root, [](Rect) { throw std::runtime_error{"resize interrupted"}; });
        REQUIRE_THROWS_AS(root.resize({}), std::runtime_error);
        app.pump();
        CHECK(app.frame().size() == Size{});
    }

    SECTION("Reparenting under a hidden widget clears the previous coverage")
    {
        class Child : public PaintedWidget {
        public:
            using PaintedWidget::PaintedWidget;

            void hide_event(jb::tui::HideEvent& /*event*/) override
            {
                throw std::runtime_error{"reparent interrupted"};
            }
        };

        auto* hidden = new Widget{&root};
        auto* child  = new Child{U'x', &root};
        child->set_geometry(root.rect());
        REQUIRE(child->show());
        app.pump();
        REQUIRE(app.row() == U"xxxx");

        REQUIRE_THROWS_AS(child->set_parent(hidden), std::runtime_error);
        app.pump();
        CHECK(app.row() == U"....");
    }
}

TEST_CASE("An update requested during an interrupted paint runs on the next pump", "[tui][invalidation]")
{
    FrameProbe    app;
    int           paints = 0;
    PaintedWidget root{U'r'};
    root.count_paints(paints);
    root.resize({.width = 2, .height = 1});
    REQUIRE(root.show());

    root.painted.connect(&root, [&](PaintEvent*) {
        if (paints == 1) {
            root.update();
            app.pump();
            REQUIRE(paints == 1);
            throw std::runtime_error{"paint interrupted after update"};
        }
    });
    REQUIRE_THROWS_AS(app.process_events(EventFlag::Tasks), std::runtime_error);
    REQUIRE(app.frame().size() == Size{});

    app.pump();
    CHECK(app.row() == U"rr");
    app.pump();
    CHECK(paints == 2);
}

TEST_CASE("Deferred child deletion leaves the following frame clean", "[tui][invalidation]")
{
    FrameProbe    app;
    PaintedWidget root{U'.'};
    root.resize({.width = 2, .height = 1});
    REQUIRE(root.show());
    auto* child = add_child(root, root.rect(), U'x');
    child->painted.connect(child, [child](PaintEvent*) { child->delete_later(); });
    app.pump();
    CHECK(app.row() == U"xx");
    CHECK(root.children().empty());
    app.pump();
    CHECK(app.row() == U"..");
}

TEST_CASE("Queued renders expire with their application and the next application starts idle", "[tui][invalidation]")
{
    int paints = 0;
    {
        FrameProbe app;
        {
            PaintedWidget root{U's'};
            root.count_paints(paints);
            root.resize({.width = 1, .height = 1});
            REQUIRE(root.show());
        }
        REQUIRE_FALSE(app.main_widget());
        REQUIRE(app.render_queued());
        // Object teardown still owns the loop while delivering destroyed.
        auto* loop = app.event_loop();
        app.destroyed.connect([loop] { loop->process_events(EventFlag::Tasks); });
    }
    CHECK(paints == 0);

    FrameProbe next;
    next.pump();
    CHECK_FALSE(next.pending_damage());
    CHECK(next.frame().size() == Size{});
    PaintedWidget replacement{U'r'};
    replacement.resize({.width = 1, .height = 1});
    REQUIRE(replacement.show());
    next.pump();
    CHECK(next.row() == U"r");
}
