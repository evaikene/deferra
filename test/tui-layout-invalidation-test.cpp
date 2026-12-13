#include "application_priv.hpp"
#include "renderer_priv.hpp"
#include "support/fake_event_loop_backend.hpp"
#include "support/operational_log_capture.hpp"
#include "support/tui_layout.hpp"

#include <jb/core/event_loop.hpp>
#include <jb/core/event_loop_types.hpp>
#include <jb/core/scope_exit.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/screen_buffer.hpp>
#include <jb/tui/size_policy.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

using jb::test::ProbeLayout;
using jb::tui::Application;
using jb::tui::Label;
using jb::tui::Rect;
using jb::tui::Size;
using jb::tui::Widget;

namespace {

class FrameProbe : public Application {
public:
    FrameProbe()
        : Application(0, nullptr)
    {}

    void pump() { REQUIRE(process_events(jb::core::EventFlag::Tasks) != jb::core::ProcessEventsResult::Failed); }

    void reject_post(Widget& widget)
    {
        // Route only the synchronous posting attempt through the rejecting backend.
        auto fake                    = jb::core::priv::make_fake_event_loop();
        fake.backend->wakeup_result  = false;
        auto&               loop     = d_ptr<jb::tui::priv::ApplicationPrivate>()->event_loop;
        auto*               previous = std::exchange(loop, fake.loop.get());
        jb::core::ScopeExit restore{[&] { loop = previous; }};
        widget.update_geometry();
    }

    void use_output(jb::tui::detail::TerminalOutput& output)
    {
        // The renderer borrows its output for life. Replace it before the first
        // frame with one borrowing the fixture's longer-lived output.
        auto* renderer = &d_ptr<jb::tui::priv::ApplicationPrivate>()->renderer;
        std::destroy_at(renderer);
        std::construct_at(renderer, output);
    }

    auto queued() const -> bool { return !d_ptr<jb::tui::priv::ApplicationPrivate>()->queued_render.expired(); }

    auto frame() const -> jb::tui::ScreenBuffer const&
    {
        return d_ptr<jb::tui::priv::ApplicationPrivate>()->renderer.front_buffer();
    }

    auto row() const -> std::u32string
    {
        auto const& buffer = frame();
        REQUIRE(buffer.size().height > 0);
        std::u32string result;
        for (int x = 0; x < buffer.size().width; ++x) {
            result += buffer.cell_at({.x = x}).text.codepoint;
        }
        return result;
    }
};

auto install(Widget& host, Widget& first, Widget* second = nullptr) -> ProbeLayout*
{
    auto* layout = new ProbeLayout{&host};
    REQUIRE(layout->register_widget(&first));
    REQUIRE(first.show());
    if (second) {
        REQUIRE(layout->register_widget(second));
        REQUIRE(second->show());
    }
    REQUIRE(host.set_layout(layout));
    return layout;
}

// Fail once so the same layout can recover when the traversal reaches it.
void interrupt_next_resize(Widget& host, ProbeLayout& layout)
{
    auto interrupt = [once = true]() mutable {
        if (std::exchange(once, false)) {
            throw std::runtime_error{"interrupted"};
        }
    };
    SECTION("Notification")
    {
        host.geometry_changed.connect(&host, [interrupt](Rect) mutable { interrupt(); });
    }
    SECTION("Synchronous arrangement")
    {
        layout.probe().before_arrange = interrupt;
    }
}

struct Row {
    FrameProbe   app;
    Widget       root;
    Label*       first  = new Label{"ab", &root};
    Label*       last   = new Label{"xyz", &root};
    ProbeLayout* layout = nullptr;

    Row()
    {
        root.resize({.width = 6, .height = 1});
        layout = install(root, *first, last);
        REQUIRE(root.show());
        app.pump();
        REQUIRE(app.row() == U"abxyz ");
        REQUIRE_FALSE(app.queued());
    }
};

} // namespace

TEST_CASE("Direct widget resize notifies before synchronous arrangement and excludes nested frames", "[tui][layout]")
{
    class Host final : public Widget {
    public:
        jb::core::Signal<char> notified;

        void move_event(jb::tui::MoveEvent& /*event*/) override { emit(notified, 'M'); }

        void resize_event(jb::tui::ResizeEvent& /*event*/) override { emit(notified, 'R'); }
    };

    FrameProbe app;
    Host       root;
    root.resize({.width = 3, .height = 1});
    auto* label  = new Label{"abcdef", &root};
    auto* layout = install(root, *label);
    REQUIRE(root.show());
    app.pump();
    REQUIRE(app.row() == U"ab…");

    bool unrelated = false;
    root.update();
    REQUIRE(app.event_loop()->post([&] { unrelated = true; }));
    std::string order;
    auto        observe = [&](char event) {
        order += event;
        CHECK(root.width() == 5);
        CHECK(label->width() == 3);
        if (event == 'R') {
            app.pump();
            CHECK(unrelated);
            CHECK(app.row() == U"ab…");
            CHECK(label->width() == 3);
        }
    };
    root.geometry_changed.connect(&root, [&](Rect) { observe('G'); });
    root.notified.connect(&root, observe);
    SECTION("resize")
    {
        root.resize({.width = 5, .height = 1});
        CHECK(order == "GR");
    }
    SECTION("set_geometry with movement")
    {
        root.set_geometry({.x = 1, .width = 5, .height = 1});
        CHECK(order == "GMR");
    }

    CHECK(label->geometry() == root.contents_rect());
    CHECK(layout->probe().arrangements == 2);
    CHECK(app.row() == U"ab…");
    app.pump();
    CHECK(app.row() == (root.pos().x == 0 ? U"abcd…" : U" abcd"));
    CHECK(layout->probe().arrangements == 2);
    CHECK_FALSE(app.queued());
    root.set_geometry(root.geometry());
    CHECK_FALSE(app.queued());
}

TEST_CASE("A hidden unregistered host arranges descendants before the first event pump even with empty axes",
          "[tui][layout]")
{
    FrameProbe app;
    Widget     root;
    auto*      child = new Widget{&root};
    auto*      label = new Label{"abc", child};
    auto*      inner = install(*child, *label);
    auto*      outer = install(root, *child);
    REQUIRE_FALSE(app.main_widget());
    root.resize({.width = 7, .height = 2});
    CHECK(label->geometry() == root.rect());
    root.move({.x = 1});
    CHECK(outer->probe().arrangements == 1);
    CHECK(inner->probe().arrangements == 1);

    root.resize({.height = 3});
    CHECK(label->geometry() == Rect{.height = 3});
    root.resize({.width = 5});
    CHECK(label->geometry() == Rect{.width = 5});
    label->hide();
    root.resize({.width = 2, .height = 1});
    CHECK(child->geometry() == root.rect());
    CHECK(label->geometry() == Rect{.width = 5});
    CHECK_FALSE(app.queued());
}

TEST_CASE("Direct layout calls leave child arrangement to the next top-down pass", "[tui][layout]")
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 6, .height = 1});
    auto* child = new Widget{&root};
    auto* label = new Label{"abcdef", child};
    auto* inner = install(*child, *label);
    auto* outer = install(root, *child);
    REQUIRE(root.show());
    app.pump();
    REQUIRE(label->width() == 6);

    root.set_contents_margins(1, 0, 1, 0);
    outer->probe().before_arrange = [&] {
        app.pump();
        CHECK(app.row() == U"abcdef");
    };
    outer->set_geometry(root.contents_rect());
    CHECK(child->width() == 4);
    CHECK(label->width() == 6);
    app.pump();
    CHECK(label->width() == 4);
    CHECK(app.row() == U" abc… ");
    CHECK(inner->probe().arrangements == 2);
    CHECK(outer->probe().arrangements == 2);
    CHECK_FALSE(app.queued());

    root.set_contents_margins({});
    outer->probe().before_arrange = {};
    app.pump();
    CHECK(label->width() == 6);
    CHECK(inner->probe().arrangements == 3);
    CHECK_FALSE(app.queued());
}

TEST_CASE("Resize notifications may change the attachment or resize again", "[tui][layout]")
{
    Row  row;
    bool once = true;
    SECTION("Removal")
    {
        row.root.geometry_changed.connect(&row.root, [&](Rect) {
            REQUIRE(row.root.take_layout() == row.layout);
            delete row.layout;
        });
        row.root.resize({.width = 9, .height = 1});
        CHECK(row.last->width() == 4);
    }
    SECTION("Replacement")
    {
        row.root.geometry_changed.connect(&row.root, [&](Rect) {
            delete row.root.take_layout();
            row.layout = install(row.root, *row.last);
        });
        row.root.resize({.width = 9, .height = 1});
        CHECK(row.last->width() == 9);
        CHECK(row.layout->probe().arrangements == 1);
    }
    SECTION("The most recent resize wins")
    {
        row.root.geometry_changed.connect(&row.root, [&](Rect) {
            if (std::exchange(once, false)) {
                row.root.resize({.width = 10, .height = 1});
            }
        });
        row.root.resize({.width = 9, .height = 1});
        CHECK(row.last->width() == 8);
        CHECK(row.layout->probe().arrangements == 2);
    }
    SECTION("A running layout cannot recursively assign its siblings")
    {
        row.first->geometry_changed.connect(&row.root, [&](Rect) {
            if (std::exchange(once, false)) {
                row.root.resize({.width = 10, .height = 2});
            }
        });
        row.root.resize({.width = 9, .height = 2});
        CHECK(row.root.width() == 10);
        CHECK(row.last->width() == 4);
        CHECK(row.layout->probe().arrangements == 2);
        row.app.pump();
        CHECK(row.last->width() == 8);
        CHECK(row.layout->probe().arrangements == 3);
    }
    row.app.pump();
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("An interrupted direct resize retains committed geometry and recovers before paint", "[tui][layout]")
{
    Row row;
    interrupt_next_resize(row.root, *row.layout);
    CHECK_THROWS_AS(row.root.resize({.width = 8, .height = 1}), std::runtime_error);
    CHECK(row.root.width() == 8);
    CHECK(row.last->width() == 4);
    CHECK(row.app.row() == U"abxyz ");
    REQUIRE(row.app.queued());
    row.app.pump();
    CHECK(row.last->width() == 6);
    CHECK(row.app.row() == U"abxyz   ");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("A caught resize failure in an already visited sibling defers painting", "[tui][layout]")
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 6, .height = 1});

    // Neither sibling is managed by the root. The traversal visits the
    // label's host before the sibling that later resizes it.
    auto* host = new Widget{&root};
    host->resize(root.size());
    auto* label = new Label{"abcdef", host};
    auto* first = install(*host, *label);
    REQUIRE(host->show());
    auto* sibling = new Widget{&root};
    auto* second  = install(*sibling, *new Widget{sibling});
    REQUIRE(sibling->show());
    REQUIRE(root.show());
    app.pump();
    REQUIRE(app.row() == U"abcdef");
    REQUIRE_FALSE(app.queued());

    interrupt_next_resize(*host, *first);

    bool caught                    = false;
    second->probe().before_arrange = [&] {
        try {
            host->resize({.width = 3, .height = 1});
        }
        catch (std::runtime_error const&) {
            caught = true;
        }
    };
    second->invalidate();
    app.pump();
    REQUIRE(caught);
    CHECK(host->width() == 3);
    CHECK(label->width() == 6);
    CHECK(app.row() == U"abcdef");
    REQUIRE(app.queued());

    app.pump();
    CHECK(label->width() == 3);
    CHECK(app.row() == U"ab…   ");
    CHECK_FALSE(app.queued());
}

TEST_CASE("A clipped sibling that recovers later in the pass allows the visible update to paint", "[tui][layout]")
{
    Row row;

    // The root layout manages only the two labels. This sibling lies outside
    // the viewport, so resizing it cannot post a repaint to rescue a lost frame.
    auto* sibling = new Widget{&row.root};
    sibling->set_geometry({.x = 10, .width = 6, .height = 1});
    auto* child  = new Widget{sibling};
    auto* layout = install(*sibling, *child);
    REQUIRE(sibling->show());
    row.app.pump();
    REQUIRE(child->width() == 6);
    REQUIRE_FALSE(row.app.queued());

    interrupt_next_resize(*sibling, *layout);

    bool caught                        = false;
    row.layout->probe().before_arrange = [&] {
        try {
            sibling->resize({.width = 3, .height = 1});
        }
        catch (std::runtime_error const&) {
            caught = true;
            CHECK(child->width() == 6);
        }
    };
    row.first->set_text("more");
    row.app.pump();
    REQUIRE(caught);
    CHECK(child->width() == 3);
    CHECK(row.app.row() == U"morex…");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("Only changed hints renegotiate, and repeated requests coalesce before painting", "[tui][layout]")
{
    Row row;
    row.first->set_text("hi");
    row.app.pump();
    CHECK(row.layout->probe().arrangements == 1);
    CHECK(row.app.row() == U"hixyz ");
    row.first->set_text("more");
    CHECK(row.root.size_hint().width == 7);
    row.first->update_geometry();
    row.first->update_geometry();
    row.first->set_size_policy(jb::tui::SizePolicy::Fixed, jb::tui::SizePolicy::Fixed);
    CHECK(row.last->width() == 4);
    row.app.pump();
    CHECK(row.layout->probe().arrangements == 2);
    CHECK(row.last->width() == 2);
    CHECK(row.app.row() == U"morex…");
    CHECK_FALSE(row.app.queued());

    row.last->move({.x = 50});
    CHECK(row.last->pos().x == 50);
    row.app.pump();
    CHECK(row.last->pos().x == 4);
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("Label changes compare both virtual hints and recover from a post-commit throw", "[tui][layout]")
{
    class CustomLabel final : public Label {
    public:
        using Label::Label;

        auto size_hint() const -> Size override { return {.width = 4, .height = 1}; }

        auto minimum_size_hint() const -> Size override
        {
            if (text() == "bad") {
                throw std::runtime_error{"minimum"};
            }
            return {.width = text() == "wide" ? 2 : 1, .height = 1};
        }
    };

    FrameProbe app;
    Widget     root;
    root.resize({.width = 4, .height = 1});
    auto* label  = new CustomLabel{"a", &root};
    auto* layout = install(root, *label);
    REQUIRE(root.show());
    app.pump();
    label->set_text("abc");
    app.pump();
    CHECK(layout->probe().arrangements == 1);
    CHECK(app.row() == U"abc ");
    label->set_text("wide");
    CHECK(root.minimum_size_hint().width == 2);
    app.pump();
    CHECK(layout->probe().arrangements == 2);
    CHECK_THROWS_AS(label->set_text("bad"), std::runtime_error);
    CHECK(label->text() == "bad");
    CHECK(app.queued());
}

TEST_CASE("Clipping and zero sizes do not stop negotiation but hidden items do", "[tui][layout]")
{
    Row row;
    row.first->set_text("abcdef");
    row.app.pump();
    REQUIRE(row.last->width() == 0);
    row.last->set_text("z");
    CHECK(row.app.queued());
    row.app.pump();
    row.last->hide();
    row.app.pump();
    row.last->set_text("invisible");
    CHECK_FALSE(row.app.queued());
    row.first->geometry_changed.connect(&row.root, [&](Rect) { row.last->set_text("hidden"); });
    row.root.set_contents_margins(1, 0, 0, 0);
    row.app.pump();
    CHECK(row.app.row() == U" abcd…");
    CHECK_FALSE(row.app.queued());
    REQUIRE(row.last->show());
    row.app.pump();
    CHECK_FALSE(row.app.queued());

    REQUIRE(row.app.set_main_widget(nullptr));
    row.app.pump();
    row.first->set_text("x");
    CHECK_FALSE(row.app.queued());
    REQUIRE(row.root.show());
    row.app.pump();
    CHECK(row.last->width() == 4);
}

TEST_CASE("A stale posted plan preserves the old frame and skips pending siblings", "[tui][layout]")
{
    Row   row;
    bool  once    = true;
    auto  old     = row.last->geometry();
    auto* layout  = row.layout;
    bool  removed = false;
    row.first->set_text("abcd");
    SECTION("Change a participating hint")
    {
        row.first->geometry_changed.connect(&row.root, [&](Rect) { row.last->set_text("q"); });
    }
    SECTION("Remove and add the same item")
    {
        row.first->geometry_changed.connect(&row.root, [&](Rect) {
            layout->unregister_widget(layout->registered_widgets().back());
            REQUIRE(layout->register_widget(row.last));
        });
    }
    SECTION("Destroy the pending item")
    {
        row.first->geometry_changed.connect(&row.root, [&](Rect) {
            if (std::exchange(once, false)) {
                delete row.last;
                removed = true;
            }
        });
    }
    SECTION("Detach and reinstall the executing layout")
    {
        row.first->geometry_changed.connect(&row.root, [&](Rect) {
            REQUIRE(row.root.take_layout() == layout);
            REQUIRE(row.root.set_layout(layout));
        });
    }
    row.app.pump();
    CHECK(row.app.row() == U"abxyz ");
    if (!removed) {
        CHECK(row.last->geometry() == old);
    }
    REQUIRE(row.app.queued());
    row.app.pump();
    CHECK(row.app.row().starts_with(U"abcd"));
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("A failed frame retains dirty work without turning assignment damage into a request", "[tui][layout]")
{
    Row  row;
    bool fresh = false;
    row.first->set_text("abcd");
    SECTION("An external repaint retries interrupted work")
    {}
    SECTION("An explicit update during assignment remains pending")
    {
        fresh = true;
        row.first->geometry_changed.connect(&row.root, [&](Rect) { row.root.update(); });
    }
    row.layout->probe().after_arrange = [] { throw std::runtime_error{"arrange"}; };
    REQUIRE_THROWS_AS(row.app.process_events(jb::core::EventFlag::Tasks), std::runtime_error);
    CHECK(row.first->width() == 4);
    CHECK(row.app.row() == U"abxyz ");
    CHECK(row.app.queued() == fresh);
    row.layout->probe().after_arrange = {};
    if (!fresh) {
        row.root.update();
    }
    row.app.pump();
    CHECK(row.layout->probe().arrangements == 3);
    CHECK(row.app.row() == U"abcdx…");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("Failed recursive calls do not present fallback geometry or self-post", "[tui][layout]")
{
    jb::test::OperationalLogGuard logs;
    Row                           row;
    auto&                         state = row.layout->probe();
    row.first->set_text("abc");
    SECTION("Recursive arrangement")
    {
        state.before_arrange = [&] { row.layout->set_geometry(row.root.rect()); };
    }
    SECTION("Recursive measurement")
    {
        state.before_arrange = [&] { CHECK(row.layout->size_hint() == Size{}); };
        state.before_measure = [&] { CHECK(row.layout->minimum_size_hint() == Size{}); };
    }
    row.app.pump();
    CHECK_FALSE(logs.capture->records().empty());
    CHECK(row.app.row() == U"abxyz ");
    CHECK_FALSE(row.app.queued());
    state.before_arrange = {};
    state.before_measure = {};
    row.root.update();
    row.app.pump();
    CHECK(row.app.row() == U"abcxyz");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("Repeated invalidation permits one attempt per drain and no partial frame", "[tui][layout]")
{
    Row row;
    row.layout->probe().before_arrange = [&] { row.layout->invalidate(); };
    row.first->set_text("abc");
    for (int attempt = 1; attempt <= 3; ++attempt) {
        row.app.pump();
        CHECK(row.layout->probe().arrangements == 1 + attempt);
        CHECK(row.app.row() == U"abxyz ");
        CHECK(row.app.queued());
    }
    row.layout->probe().before_arrange = [&] { row.root.update(); };
    row.app.pump();
    CHECK(row.app.row() == U"abcxyz");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("A hidden registered root arranges its locally shown tree without posting", "[tui][layout]")
{
    FrameProbe app;
    Widget     root;
    auto*      child = new Widget{&root};
    auto*      label = new Label{"text", child};
    install(*child, *label);
    install(root, *child);
    REQUIRE(root.show());
    root.hide();
    app.pump();
    REQUIRE_FALSE(app.queued());

    root.resize({.width = 3, .height = 1});
    CHECK(label->geometry() == root.rect());
    CHECK_FALSE(app.queued());
    REQUIRE(root.show());
    app.pump();
    CHECK(app.row() == U"te…");
}

TEST_CASE("Changing registration during layout stops the original root's pending assignments", "[tui][layout]")
{
    Row    row;
    Widget replacement;
    replacement.resize({.width = 2, .height = 1});
    auto const previous = row.last->geometry();
    row.first->geometry_changed.connect(&replacement, [&](Rect) {
        REQUIRE(row.app.set_main_widget(&replacement));
        REQUIRE(replacement.show());
    });
    row.first->set_text("abcd");
    row.app.pump();
    CHECK(row.last->geometry() == previous);
    CHECK(row.app.row() == U"abxyz ");
    REQUIRE(row.app.queued());
    row.app.pump();
    CHECK(row.app.row() == U"  ");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("A direct arrangement failure retains the host marker for an already queued repaint", "[tui][layout]")
{
    Row row;
    row.root.update();
    row.layout->probe().after_arrange = [] { throw std::runtime_error{"after assignment"}; };
    REQUIRE_THROWS_AS(row.layout->set_geometry({.width = 3, .height = 1}), std::runtime_error);
    REQUIRE(row.last->width() == 1);
    row.layout->probe().after_arrange = {};
    row.app.pump();
    CHECK(row.last->width() == 4);
    CHECK(row.app.row() == U"abxyz ");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("An explicit call during posted layout is synchronous and invalidates the frame", "[tui][layout]")
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 6, .height = 1});
    auto* child = new Widget{&root};
    auto* label = new Label{"abcdef", child};
    auto* inner = install(*child, *label);
    auto* outer = install(root, *child);
    REQUIRE(root.show());
    app.pump();
    bool once                     = true;
    outer->probe().before_arrange = [&] {
        if (std::exchange(once, false)) {
            inner->set_geometry({.width = 2, .height = 1});
            CHECK(label->width() == 2);
        }
    };
    outer->invalidate();
    app.pump();
    CHECK(app.row() == U"abcdef");
    CHECK(label->width() == 2);
    REQUIRE(app.queued());
    app.pump();
    CHECK(label->width() == 6);
    CHECK_FALSE(app.queued());
}

TEST_CASE("Replacing a pending descendant's layout skips the old snapshot", "[tui][layout]")
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 6, .height = 1});
    auto* first = new Label{"a", &root};
    auto* child = new Widget{&root};
    auto* label = new Label{"hello", child};
    auto* old   = install(*child, *label);
    install(root, *first, child);
    REQUIRE(root.show());
    app.pump();
    ProbeLayout* replacement = nullptr;
    first->geometry_changed.connect(child, [&](Rect) {
        REQUIRE(child->take_layout() == old);
        delete old;
        replacement = install(*child, *label);
    });
    first->set_text("abc");
    app.pump();
    REQUIRE(replacement);
    CHECK(replacement->probe().arrangements == 0);
    CHECK(app.row() == U"ahello");
    app.pump();
    CHECK(replacement->probe().arrangements == 1);
    CHECK(app.row() == U"abche…");
    CHECK_FALSE(app.queued());
}

TEST_CASE("A clipped widget still requests geometry negotiation", "[tui][layout]")
{
    Row   row;
    auto* clipped = new Label{"x", &row.root};
    clipped->set_geometry({.x = 20, .width = 3, .height = 1});
    REQUIRE(clipped->show());
    row.app.pump();
    clipped->update();
    REQUIRE_FALSE(row.app.queued());
    clipped->set_text("yz");
    CHECK(row.app.queued());
    row.app.pump();
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("A discarded task batch releases the queued token without losing negotiation", "[tui][layout]")
{
    Row row;
    REQUIRE(row.app.event_loop()->post([] { throw std::runtime_error{"earlier task"}; }));
    row.first->set_text("abcd");
    REQUIRE_THROWS_AS(row.app.process_events(jb::core::EventFlag::Tasks), std::runtime_error);
    CHECK_FALSE(row.app.queued());
    row.root.update();
    row.app.pump();
    CHECK(row.app.row() == U"abcdx…");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("A rejected post retains negotiation for a later ordinary update", "[tui][layout]")
{
    jb::test::OperationalLogGuard logs;
    Row                           row;
    row.app.reject_post(*row.first);
    CHECK_FALSE(row.app.queued());
    CHECK(logs.capture->records().size() == 1);
    row.root.update();
    row.app.pump();
    CHECK(row.layout->probe().arrangements == 2);
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("A failed write waits for a new request and retries without redundant layout", "[tui][layout]")
{
    class Output final : public jb::tui::detail::TerminalOutput {
    public:
        int writes = 0;

        auto write(std::string_view /*bytes*/) -> bool override { return ++writes != 1; }
    };

    jb::test::OperationalLogGuard logs;
    Output                        output;
    FrameProbe                    app;
    app.use_output(output);
    Widget root;
    root.resize({.width = 3, .height = 1});
    auto* label  = new Label{"abc", &root};
    auto* layout = install(root, *label);
    REQUIRE(root.show());
    app.pump();
    CHECK(output.writes == 1);
    CHECK_FALSE(app.queued());
    CHECK(logs.capture->records().size() == 1);
    root.update();
    app.pump();
    CHECK(output.writes == 2);
    CHECK(app.row() == U"abc");
    CHECK(layout->probe().arrangements == 1);
    CHECK_FALSE(app.queued());
}

TEST_CASE("A layout call during paint applies now and schedules a coherent follow-up", "[tui][layout]")
{
    class Host final : public Widget {
    public:
        jb::core::Signal<> painted;

        void paint_event(jb::tui::PaintEvent& /*event*/) override { emit(painted); }
    };

    FrameProbe app;
    Host       root;
    root.resize({.width = 5, .height = 1});
    auto* label  = new Label{"hello", &root};
    auto* layout = install(root, *label);
    REQUIRE(root.show());
    app.pump();
    bool once = true;
    root.painted.connect(layout, [&] {
        if (std::exchange(once, false)) {
            layout->set_geometry({.width = 2, .height = 1});
            CHECK(label->width() == 2);
            app.pump();
            CHECK(layout->probe().arrangements == 2);
        }
    });
    root.update();
    app.pump();
    CHECK(label->width() == 2);
    REQUIRE(app.queued());
    app.pump();
    CHECK(app.row() == U"hello");
    CHECK(layout->probe().arrangements == 3);
    CHECK_FALSE(app.queued());
}
