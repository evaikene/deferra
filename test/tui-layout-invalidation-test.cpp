#include "application_priv.hpp"
#include "renderer_priv.hpp"
#include "support/fake_event_loop_backend.hpp"
#include "support/operational_log_capture.hpp"
#include "support/tui_layout.hpp"

#include <jb/core/application.hpp>
#include <jb/core/event.hpp>
#include <jb/core/event_loop.hpp>
#include <jb/core/event_loop_types.hpp>
#include <jb/core/object.hpp>
#include <jb/core/scope_exit.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/box_layout.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/input.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/painter.hpp>
#include <jb/tui/screen_buffer.hpp>
#include <jb/tui/size_policy.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

using jb::test::CountingBox;
using jb::test::ProbeLayout;
using jb::tui::Application;
using jb::tui::Label;
using jb::tui::Orientation;
using jb::tui::Rect;
using jb::tui::Size;
using jb::tui::SizePolicy;
using jb::tui::Widget;

namespace {

class FrameProbe : public Application {
public:
    FrameProbe()
        : Application(0, nullptr)
    {}

    void pump() { REQUIRE(process_events(jb::core::EventFlag::Tasks) != jb::core::ProcessEventsResult::Failed); }

    void pump_unrelated_work()
    {
        class Receiver final : public jb::core::Object {
        public:
            jb::core::Signal<> delivered;

            auto event(jb::core::Event& notification) -> bool override
            {
                if (notification.type() != jb::core::Event::User) {
                    return Object::event(notification);
                }
                emit(delivered);
                return true;
            }
        };

        Receiver receiver;
        bool     task_ran  = false;
        bool     event_ran = false;
        receiver.delivered.connect(&receiver, [&] { event_ran = true; });
        jb::core::Application::post_event(&receiver, std::make_unique<jb::core::Event>(jb::core::Event::User));
        REQUIRE(event_loop()->post([&] { task_ran = true; }));
        pump();
        REQUIRE(process_events(jb::core::EventFlag::Events) != jb::core::ProcessEventsResult::Failed);
        CHECK(task_ran);
        CHECK(event_ran);
    }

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

    auto layout_requested() const -> bool { return d_ptr<jb::tui::priv::ApplicationPrivate>()->pending_layout; }

    auto frame() const -> jb::tui::ScreenBuffer const&
    {
        return d_ptr<jb::tui::priv::ApplicationPrivate>()->renderer.front_buffer();
    }

    auto back_buffer() const -> jb::tui::ScreenBuffer const&
    {
        return d_ptr<jb::tui::priv::ApplicationPrivate>()->back_buffer;
    }

    auto row(int y = 0) const -> std::u32string
    {
        auto const& buffer = frame();
        REQUIRE(y >= 0);
        REQUIRE(y < buffer.size().height);
        std::u32string result;
        for (int x = 0; x < buffer.size().width; ++x) {
            result += buffer.cell_at({.x = x, .y = y}).text.codepoint;
        }
        return result;
    }
};

class RecordingOutput final : public jb::tui::detail::TerminalOutput {
public:
    std::vector<std::string> writes;
    bool                     accept = true;

    auto write(std::string_view bytes) -> bool override
    {
        writes.emplace_back(bytes);
        return accept;
    }
};

// Match ProbeLayout's row in the shared scheduler tests. The first of two
// items keeps its preferred width and the last takes the remaining cells.
template <typename LayoutType>
auto install(Widget& host, Widget& first, Widget* second = nullptr) -> LayoutType*
{
    LayoutType* layout = nullptr;
    if constexpr (std::is_same_v<LayoutType, CountingBox>) {
        layout = new CountingBox{Orientation::Horizontal, &host};
        first.set_size_policy(second ? SizePolicy::Fixed : SizePolicy::Preferred, SizePolicy::Preferred);
        REQUIRE(layout->add_widget(&first));
        if (second) {
            REQUIRE(layout->add_widget(second));
        }
    }
    else {
        layout = new ProbeLayout{&host};
        REQUIRE(layout->register_widget(&first));
        if (second) {
            REQUIRE(layout->register_widget(second));
        }
    }

    REQUIRE(first.show());
    if (second) {
        REQUIRE(second->show());
    }
    REQUIRE(host.set_layout(layout));
    return layout;
}

// Fail once so the same layout can recover when the traversal reaches it.
void interrupt_next_resize(Widget& host, auto& layout)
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

class ResizeHost final : public Widget {
public:
    using Widget::Widget;
    jb::core::Signal<char> notified;

    void move_event(jb::tui::MoveEvent& /*event*/) override { emit(notified, 'M'); }

    void resize_event(jb::tui::ResizeEvent& /*event*/) override { emit(notified, 'R'); }
};

class PaintHost final : public Widget {
public:
    using Widget::Widget;
    jb::core::Signal<> painted;

    void paint_event(jb::tui::PaintEvent& /*event*/) override { emit(painted); }
};

class FocusLabel final : public Label {
public:
    using Label::Label;

    void paint_event(jb::tui::PaintEvent& event) override
    {
        auto&                      painter = event.painter();
        jb::tui::PainterStateGuard guard{painter};
        if (has_focus()) {
            auto style = painter.style();
            style.attributes.set(jb::tui::TextAttribute::Inverse);
            painter.set_style(style);
        }
        Label::paint_event(event);
    }
};

class ResizeLabel final : public Label {
public:
    using Label::Label;
    jb::core::Signal<> resized;

    void resize_event(jb::tui::ResizeEvent& /*event*/) override { emit(resized); }
};

template <typename LayoutType>
struct Row {
    FrameProbe   app;
    Widget       root;
    ResizeLabel* first  = new ResizeLabel{"ab", &root};
    Label*       last   = new Label{"xyz", &root};
    LayoutType*  layout = nullptr;

    Row()
    {
        root.resize({.width = 6, .height = 1});
        layout = install<LayoutType>(root, *first, last);
        REQUIRE(root.show());
        app.pump();
        REQUIRE(app.row() == U"abxyz ");
        REQUIRE_FALSE(app.queued());
    }
};

} // namespace

TEST_CASE("Focus damage survives interrupted notification and coalesces without layout", "[tui][layout][focus]")
{
    RecordingOutput output;
    FrameProbe      app;
    app.use_output(output);
    Widget root;
    root.resize({.width = 6, .height = 1});
    auto* first  = new FocusLabel{"ab", &root};
    auto* last   = new FocusLabel{"xyz", &root};
    auto* layout = install<CountingBox>(root, *first, last);
    first->set_focus_policy(jb::tui::FocusPolicy::TabFocus);
    last->set_focus_policy(jb::tui::FocusPolicy::TabFocus);
    REQUIRE(root.show());
    app.pump();

    auto const pairs        = layout->probe().pairs;
    auto const arrangements = layout->probe().arrangements;
    auto       focused      = [&](int x) {
        return app.frame().cell_at({.x = x}).style.attributes.test(jb::tui::TextAttribute::Inverse);
    };
    REQUIRE(first->set_focus());
    REQUIRE(last->set_focus());
    CHECK_FALSE(app.layout_requested());
    CHECK(output.writes.size() == 1);
    app.pump();
    CHECK(output.writes.size() == 2);
    CHECK_FALSE(focused(0));
    CHECK(focused(2));
    REQUIRE(last->set_focus());
    CHECK_FALSE(app.queued());

    auto const first_rect = first->geometry();
    auto const last_rect  = last->geometry();
    first->set_tab_index(2);
    last->set_tab_index(1);
    last->set_focus_policy(jb::tui::FocusPolicy::ClickFocus);
    CHECK(last->has_focus());
    CHECK_FALSE(app.queued());
    CHECK_FALSE(app.layout_requested());
    CHECK(first->geometry() == first_rect);
    CHECK(last->geometry() == last_rect);

    auto connection = app.focus_changed.connect(&root, [] { throw std::runtime_error{"interrupted"}; });
    CHECK_THROWS_AS(first->set_focus(), std::runtime_error);
    connection.disconnect();
    CHECK(first->has_focus());
    CHECK(app.queued());
    CHECK_FALSE(app.layout_requested());
    app.pump();
    CHECK(output.writes.size() == 3);
    CHECK(focused(0));
    CHECK_FALSE(focused(2));
    CHECK(layout->probe().pairs == pairs);
    CHECK(layout->probe().arrangements == arrangements);
}

TEST_CASE("Enabled changes repaint labels in place without measuring or arranging", "[tui][layout][enabled]")
{
    RecordingOutput output;
    FrameProbe      app;
    app.use_output(output);
    Widget root;
    root.resize({.width = 6, .height = 1});
    auto* first  = new Label{"ab", &root};
    auto* last   = new Label{"xyz", &root};
    auto* layout = install<CountingBox>(root, *first, last);
    REQUIRE(root.show());
    app.pump();

    auto const first_rect   = first->geometry();
    auto const last_rect    = last->geometry();
    auto const preferred    = root.size_hint();
    auto const minimum      = root.minimum_size_hint();
    auto const pairs        = layout->probe().pairs;
    auto const arrangements = layout->probe().arrangements;
    auto       check_frame  = [&](std::size_t presentations, bool dim) {
        CHECK(output.writes.size() == presentations);
        REQUIRE(app.row() == U"abxyz ");
        for (int x = 0; x < 5; ++x) {
            CHECK(app.frame().cell_at({.x = x}).style.attributes.test(jb::tui::TextAttribute::Dim) == dim);
        }
        CHECK_FALSE(app.layout_requested());
        CHECK(first->geometry() == first_rect);
        CHECK(last->geometry() == last_rect);
        CHECK(root.size_hint() == preferred);
        CHECK(root.minimum_size_hint() == minimum);
        CHECK(layout->probe().pairs == pairs);
        CHECK(layout->probe().arrangements == arrangements);
    };

    root.set_enabled(true);
    CHECK_FALSE(app.queued());
    check_frame(1, false);

    root.set_enabled(false);
    root.set_enabled(true);
    root.set_enabled(false);
    CHECK(app.queued());
    check_frame(1, false);
    app.pump();
    check_frame(2, true);

    // The local change is masked. Neither it nor a repeated disable needs a frame.
    first->set_enabled(false);
    first->set_enabled(true);
    root.set_enabled(false);
    CHECK_FALSE(app.queued());

    root.set_enabled(true);
    check_frame(2, true);
    app.pump();
    check_frame(3, false);
    CHECK_FALSE(app.queued());
}

TEST_CASE("An interrupted enabled notification preserves committed repaint work", "[tui][layout][enabled]")
{
    Row<CountingBox> row;
    row.first->set_focus_policy(jb::tui::FocusPolicy::TabFocus);
    REQUIRE(row.first->set_focus());
    row.app.pump();
    row.root.enabled_changed.connect(&row.root, [](bool enabled) {
        if (!enabled) {
            throw std::runtime_error{"interrupted disable"};
        }
    });

    REQUIRE_THROWS_AS(row.root.set_enabled(false), std::runtime_error);
    CHECK_FALSE(row.first->is_enabled_to_root());
    CHECK(row.app.focus_widget() == nullptr);
    CHECK(row.app.queued());
    CHECK_FALSE(row.app.layout_requested());
    row.app.pump();
    CHECK(row.app.frame().cell_at({}).style.attributes.test(jb::tui::TextAttribute::Dim));
    CHECK(row.app.frame().cell_at({.x = 2}).style.attributes.test(jb::tui::TextAttribute::Dim));

    row.root.set_enabled(true);
    CHECK(row.app.focus_widget() == nullptr);
    row.app.pump();
    CHECK_FALSE(row.app.frame().cell_at({}).style.attributes.test(jb::tui::TextAttribute::Dim));
}

TEST_CASE("Nested boxes resize immediately and share a frame with deferred label negotiation", "[tui][layout]")
{
    RecordingOutput output;
    FrameProbe      app;
    app.use_output(output);
    Widget root;
    root.resize({.width = 20, .height = 7});
    root.set_contents_margins(1, 1, 1, 1);
    auto* title = new Label{"Status", &root};
    auto* row   = new Widget{&root};
    auto* left  = new Label{"alpha", row};
    auto* right = new Label{"bravo", row};

    auto* horizontal = new CountingBox{Orientation::Horizontal, row};
    REQUIRE(horizontal->add_widget(left, 1));
    horizontal->add_spacing(1);
    REQUIRE(horizontal->add_widget(right, 1));
    REQUIRE(row->set_layout(horizontal));

    auto* vertical = new CountingBox{Orientation::Vertical, &root};
    REQUIRE(vertical->add_widget(title));
    vertical->add_spacing(1);
    REQUIRE(vertical->add_widget(row, 1));
    REQUIRE(root.set_layout(vertical));
    REQUIRE(title->show());
    REQUIRE(left->show());
    REQUIRE(right->show());
    REQUIRE(row->show());
    REQUIRE(root.show());

    auto check_layout = [&](int width, int height, int left_width, int right_width, int passes) {
        CHECK(root.contents_rect() == Rect{.x = 1, .y = 1, .width = width, .height = height});
        CHECK(title->geometry() == Rect{.x = 1, .y = 1, .width = width, .height = 1});
        CHECK(row->geometry() == Rect{.x = 1, .y = 3, .width = width, .height = height - 2});
        CHECK(left->geometry() == Rect{.width = left_width, .height = 1});
        CHECK(right->geometry() == Rect{.x = left_width + 1, .width = right_width, .height = 1});
        CHECK(vertical->probe().arrangements == passes);
        CHECK(horizontal->probe().arrangements == passes);
    };
    auto check_initial_frame = [&] {
        CHECK(output.writes.size() == 1);
        CHECK(app.frame().size() == Size{.width = 20, .height = 7});
        CHECK(app.row(1) == U" Status             ");
        CHECK(app.row(3) == U" alpha     bravo    ");
    };

    app.pump();
    check_layout(18, 5, 9, 8, 1);
    check_initial_frame();
    CHECK_FALSE(app.queued());

    // Both layouts finish synchronously. The new hint waits for the queued frame.
    root.resize({.width = 10, .height = 5});
    check_layout(8, 3, 4, 3, 2);
    check_initial_frame();
    right->set_text("ready!");
    check_layout(8, 3, 4, 3, 2);
    check_initial_frame();

    app.pump();
    check_layout(8, 3, 3, 4, 3);
    REQUIRE(output.writes.size() == 2);
    // Shrinking must also erase the old 'bravo' outside the new viewport.
    CHECK(output.writes.back().starts_with("\x1b[0m\x1b[2J"));
    // Exactly one presentation returns the original front as the next back buffer.
    REQUIRE(app.back_buffer().size() == Size{.width = 20, .height = 7});
    CHECK(app.back_buffer().cell_at({.x = 11, .y = 3}).text.codepoint == U'b');
    CHECK(app.frame().size() == Size{.width = 10, .height = 5});
    CHECK(app.row(0) == U"          ");
    CHECK(app.row(1) == U" Status   ");
    CHECK(app.row(2) == U"          ");
    CHECK(app.row(3) == U" al… rea… ");
    CHECK(app.row(4) == U"          ");
    CHECK_FALSE(app.queued());

    right->set_text("busy!!");
    app.pump();
    check_layout(8, 3, 3, 4, 3);
    CHECK(output.writes.size() == 3);
    REQUIRE(app.back_buffer().size() == Size{.width = 10, .height = 5});
    CHECK(app.back_buffer().cell_at({.x = 5, .y = 3}).text.codepoint == U'r');
    CHECK(app.row(3) == U" al… bus… ");
    CHECK_FALSE(app.queued());
}

TEMPLATE_TEST_CASE("Direct widget resize notifies before synchronous arrangement and excludes nested frames",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    FrameProbe app;
    ResizeHost root;
    root.resize({.width = 3, .height = 1});
    auto* label  = new Label{"abcdef", &root};
    auto* layout = install<TestType>(root, *label);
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
    CHECK(layout->probe().arrangements == 2);
    CHECK_FALSE(app.queued());
}

TEMPLATE_TEST_CASE("A hidden unregistered host arranges descendants before the first event pump even with empty axes",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    FrameProbe app;
    ResizeHost root;
    auto*      child = new ResizeHost{&root};
    auto*      label = new ResizeLabel{"abc", child};
    auto*      inner = install<TestType>(*child, *label);
    auto*      outer = install<TestType>(root, *child);
    REQUIRE_FALSE(app.main_widget());

    // Each container finishes its resize notification before descending to its child.
    std::string order;
    root.notified.connect(&root, [&](char event) { order += event; });
    child->notified.connect(child, [&](char event) {
        REQUIRE(event == 'R');
        order += 'C';
    });
    label->resized.connect(label, [&] { order += 'L'; });

    root.resize({.width = 7, .height = 2});
    CHECK(order == "RCL");
    CHECK(label->geometry() == root.rect());
    root.move({.x = 1});
    CHECK(order == "RCLM");
    CHECK(outer->probe().arrangements == 1);
    CHECK(inner->probe().arrangements == 1);

    for (auto size : {Size{.height = 3}, Size{.width = 5}}) {
        order.clear();
        root.resize(size);
        CHECK(order == "RCL");
        CHECK(label->geometry() == root.rect());
    }
    label->hide();
    root.resize({.width = 2, .height = 1});
    CHECK(child->geometry() == root.rect());
    CHECK(label->geometry() == Rect{.width = 5});
    CHECK_FALSE(app.queued());
}

TEMPLATE_TEST_CASE("Direct layout calls leave child arrangement to the next top-down pass",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 6, .height = 1});
    auto* child = new Widget{&root};
    auto* label = new Label{"abcdef", child};
    auto* inner = install<TestType>(*child, *label);
    auto* outer = install<TestType>(root, *child);
    REQUIRE(root.show());
    app.pump();
    REQUIRE(label->width() == 6);

    root.set_contents_margins(1, 0, 1, 0);
    outer->probe().before_arrange = [&] {
        app.pump_unrelated_work();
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

TEMPLATE_TEST_CASE("Resize notifications may change the attachment or resize again",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;
    bool          once = true;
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
            row.layout = install<TestType>(row.root, *row.last);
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

TEMPLATE_TEST_CASE("An interrupted direct resize retains committed geometry and recovers before paint",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;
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

TEMPLATE_TEST_CASE("A caught resize failure in an already visited sibling defers painting",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 6, .height = 1});

    // Neither sibling is managed by the root. The traversal visits the
    // label's host before the sibling that later resizes it.
    auto* host = new Widget{&root};
    host->resize(root.size());
    auto* label = new Label{"abcdef", host};
    auto* first = install<TestType>(*host, *label);
    REQUIRE(host->show());
    auto* sibling = new Widget{&root};
    auto* second  = install<TestType>(*sibling, *new Widget{sibling});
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

TEMPLATE_TEST_CASE("A clipped sibling that recovers later in the pass allows the visible update to paint",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;

    // The root layout manages only the two labels. This sibling lies outside
    // the viewport, so resizing it cannot post a repaint to rescue a lost frame.
    auto* sibling = new Widget{&row.root};
    sibling->set_geometry({.x = 10, .width = 6, .height = 1});
    auto* child  = new Widget{sibling};
    auto* layout = install<TestType>(*sibling, *child);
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

TEMPLATE_TEST_CASE("Only changed hints renegotiate, and repeated requests coalesce before painting",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;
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

TEMPLATE_TEST_CASE("Label changes compare both virtual hints and recover from a post-commit throw",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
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
    auto* layout = install<TestType>(root, *label);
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

TEMPLATE_TEST_CASE("Clipping and zero sizes do not stop negotiation but hidden items do",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;
    row.first->set_text("abcdef");
    row.app.pump();
    REQUIRE(row.last->width() == 0);
    REQUIRE_FALSE(row.app.queued());

    auto const before = row.layout->probe().arrangements;
    row.last->set_text("z");
    CHECK(row.app.queued());
    CHECK(row.layout->probe().arrangements == before);
    row.app.pump();
    CHECK(row.layout->probe().arrangements == before + 1);
    CHECK_FALSE(row.app.queued());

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
    Row<ProbeLayout> row;
    bool             once    = true;
    auto             old     = row.last->geometry();
    auto*            layout  = row.layout;
    bool             removed = false;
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

TEMPLATE_TEST_CASE("A failed frame retains dirty work without turning assignment damage into a request",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;
    bool          fresh = false;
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

TEMPLATE_TEST_CASE("Failed recursive calls do not present fallback geometry or self-post",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    jb::test::OperationalLogGuard logs;
    Row<TestType>                 row;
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

TEMPLATE_TEST_CASE("Repeated invalidation permits one attempt per drain and no partial frame",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;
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

TEMPLATE_TEST_CASE("A hidden registered root arranges its locally shown tree without posting",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    FrameProbe app;
    Widget     root;
    auto*      child = new Widget{&root};
    auto*      label = new Label{"text", child};
    install<TestType>(*child, *label);
    install<TestType>(root, *child);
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

TEMPLATE_TEST_CASE("Changing registration during layout stops the original root's pending assignments",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;
    Widget        replacement;
    replacement.resize({.width = 2, .height = 1});
    auto const          previous = row.last->geometry();
    std::u32string_view expected;
    SECTION("Replace with another laid-out root")
    {
        install<TestType>(replacement, *new Label{"ok", &replacement});
        row.first->geometry_changed.connect(&replacement, [&](Rect) {
            REQUIRE(row.app.set_main_widget(&replacement));
            REQUIRE(replacement.show());
        });
        expected = U"ok";
    }
    SECTION("Unregister without a replacement")
    {
        row.first->geometry_changed.connect(&row.root, [&](Rect) { REQUIRE(row.app.set_main_widget(nullptr)); });
        expected = U"      ";
    }

    row.first->set_text("abcd");
    row.app.pump();
    CHECK(row.last->geometry() == previous);
    CHECK(row.app.row() == U"abxyz ");
    REQUIRE(row.app.queued());
    row.app.pump();
    CHECK(row.app.row() == expected);
    CHECK_FALSE(row.app.queued());
}

TEMPLATE_TEST_CASE("A direct arrangement failure retains the host marker for an already queued repaint",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;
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

TEMPLATE_TEST_CASE("An explicit call during posted layout is synchronous and invalidates the frame",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 6, .height = 1});
    auto* child = new Widget{&root};
    auto* label = new Label{"abcdef", child};
    auto* inner = install<TestType>(*child, *label);
    auto* outer = install<TestType>(root, *child);
    REQUIRE(root.show());
    app.pump();
    bool once                     = true;
    outer->probe().before_arrange = [&] {
        if (std::exchange(once, false)) {
            inner->set_geometry({.width = 2, .height = 1});
            app.pump_unrelated_work();
            CHECK(app.row() == U"abcdef");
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

TEMPLATE_TEST_CASE("Replacing a pending descendant's layout skips the old snapshot",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 6, .height = 1});
    auto* first = new Label{"a", &root};
    auto* child = new Widget{&root};
    auto* label = new Label{"hello", child};
    auto* old   = install<TestType>(*child, *label);
    install<TestType>(root, *first, child);
    REQUIRE(root.show());
    app.pump();
    TestType* replacement = nullptr;
    first->geometry_changed.connect(child, [&](Rect) {
        REQUIRE(child->take_layout() == old);
        delete old;
        replacement = install<TestType>(*child, *label);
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

TEMPLATE_TEST_CASE("A clipped widget still requests geometry negotiation", "[tui][layout]", ProbeLayout, CountingBox)
{
    Row<TestType> row;
    auto*         clipped = new Label{"x", &row.root};
    clipped->set_geometry({.x = 20, .width = 3, .height = 1});
    REQUIRE(clipped->show());
    row.app.pump();
    clipped->update();
    REQUIRE_FALSE(row.app.queued());

    auto const before = row.layout->probe().arrangements;
    clipped->set_text("yz");
    CHECK(row.app.queued());
    CHECK(row.layout->probe().arrangements == before);
    row.app.pump();
    CHECK(row.layout->probe().arrangements == before + 1);
    CHECK_FALSE(row.app.queued());
}

TEMPLATE_TEST_CASE("A discarded task batch releases the queued token without losing negotiation",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    Row<TestType> row;
    REQUIRE(row.app.event_loop()->post([] { throw std::runtime_error{"earlier task"}; }));
    row.first->set_text("abcd");
    REQUIRE_THROWS_AS(row.app.process_events(jb::core::EventFlag::Tasks), std::runtime_error);
    CHECK_FALSE(row.app.queued());
    row.root.update();
    row.app.pump();
    CHECK(row.app.row() == U"abcdx…");
    CHECK_FALSE(row.app.queued());
}

TEMPLATE_TEST_CASE("A rejected post retains negotiation for a later ordinary update",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    jb::test::OperationalLogGuard logs;
    Row<TestType>                 row;
    row.app.reject_post(*row.first);
    CHECK_FALSE(row.app.queued());
    CHECK(logs.capture->records().size() == 1);
    row.root.update();
    row.app.pump();
    CHECK(row.layout->probe().arrangements == 2);
    CHECK_FALSE(row.app.queued());
}

TEMPLATE_TEST_CASE("A failed write waits for a new request and retries without redundant layout",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    jb::test::OperationalLogGuard logs;
    RecordingOutput               output;
    output.accept = false;
    FrameProbe app;
    app.use_output(output);
    PaintHost root;
    root.resize({.width = 3, .height = 1});
    auto* label  = new Label{"abc", &root};
    auto* layout = install<TestType>(root, *label);
    REQUIRE(root.show());

    bool changed_during_paint = false;
    SECTION("No new requests during paint")
    {}
    SECTION("A new request during paint survives the failed write")
    {
        root.painted.connect(label, [label, once = true]() mutable {
            if (std::exchange(once, false)) {
                label->set_text("go");
            }
        });
        changed_during_paint = true;
    }

    app.pump();
    CHECK(output.writes.size() == 1);
    CHECK(app.frame().size() == Size{});
    CHECK(app.layout_requested() == changed_during_paint);
    CHECK_FALSE(app.queued());
    CHECK(logs.capture->records().size() == 1);

    output.accept = true;
    root.update();
    app.pump();
    REQUIRE(output.writes.size() == 2);
    CHECK(output.writes.back().starts_with("\x1b[0m\x1b[2J"));
    CHECK(app.row() == (changed_during_paint ? U"go " : U"abc"));
    CHECK(layout->probe().arrangements == (changed_during_paint ? 2 : 1));
    CHECK_FALSE(app.queued());
}

TEMPLATE_TEST_CASE("A layout call during paint applies now and schedules a coherent follow-up",
                   "[tui][layout]",
                   ProbeLayout,
                   CountingBox)
{
    FrameProbe app;
    PaintHost  root;
    root.resize({.width = 5, .height = 1});
    auto* label  = new Label{"hello", &root};
    auto* layout = install<TestType>(root, *label);
    REQUIRE(root.show());
    app.pump();
    bool once = true;
    root.painted.connect(layout, [&] {
        if (std::exchange(once, false)) {
            layout->set_geometry({.width = 2, .height = 1});
            CHECK(label->width() == 2);
            app.pump_unrelated_work();
            CHECK(app.row() == U"hello");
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

TEST_CASE("A resize handler invalidates pending box assignments until a fresh snapshot", "[tui][layout]")
{
    Row<CountingBox>    row;
    Widget              other;
    auto const          previous = row.last->geometry();
    std::u32string_view expected = U"NEW   ";
    Label*              inserted = nullptr;

    SECTION("Change the pending label's preferred width")
    {
        row.first->resized.connect(row.last, [&] { row.last->set_text("go"); });
        expected = U"NEWgo ";
    }
    SECTION("Change the pending label's margins")
    {
        row.first->resized.connect(row.last, [&] { row.last->set_contents_margins(1, 0, 0, 0); });
        expected = U"NEW x…";
    }
    SECTION("Change the pending label's minimum through its policy")
    {
        row.first->resized.connect(row.last, [&] {
            row.last->set_size_policy(SizePolicy::Minimum, SizePolicy::Fixed);
            CHECK(row.root.minimum_size_hint().width == 6);
        });
        expected = U"NEWxyz";
    }
    SECTION("Remove the item but leave the widget visible at its old position")
    {
        row.first->resized.connect(row.layout, [&] { REQUIRE(row.layout->remove_widget(row.last)); });
        expected = U"NExyz ";
    }
    SECTION("Move the pending item to a hidden parent")
    {
        row.first->resized.connect(&other, [&] { REQUIRE(row.last->set_parent(&other)); });
    }
    SECTION("Hide the pending item")
    {
        row.first->resized.connect(row.last, [&] { row.last->hide(); });
    }
    SECTION("Destroy the pending item")
    {
        row.first->resized.connect(&row.root, [&] { delete std::exchange(row.last, nullptr); });
    }
    SECTION("Append a new item while the box is assigning geometry")
    {
        row.first->resized.connect(row.layout, [&] {
            inserted = new Label{"!", &row.root};
            REQUIRE(row.layout->add_widget(inserted));
            REQUIRE(inserted->show());
        });
        expected = U"NEWx…!";
    }
    SECTION("Take and reinstall the same executing box")
    {
        row.first->resized.connect(row.layout, [&] {
            REQUIRE(row.root.take_layout() == row.layout);
            REQUIRE(row.root.set_layout(row.layout));
        });
        expected = U"NEWxyz";
    }

    row.first->set_text("NEW");
    row.app.pump();
    CHECK(row.first->width() == 3);
    if (row.last) {
        CHECK(row.last->geometry() == previous);
    }
    if (inserted) {
        CHECK(inserted->geometry() == Rect{});
    }
    CHECK(row.layout->probe().arrangements == 2);
    CHECK(row.app.row() == U"abxyz ");
    REQUIRE(row.app.queued());

    row.app.pump();
    CHECK(row.layout->probe().arrangements == 3);
    CHECK(row.app.row() == expected);
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("A hidden sibling's new hint does not interrupt the visible box", "[tui][layout]")
{
    Row<CountingBox> row;
    auto*            hidden = new Label{"x", &row.root};
    REQUIRE(row.layout->add_widget(hidden));
    row.app.pump();
    REQUIRE_FALSE(row.app.queued());
    auto const before = row.layout->probe().arrangements;

    row.first->resized.connect(hidden, [&] {
        hidden->set_text("longer");
        CHECK(hidden->size_hint().width == 6);
        CHECK(row.root.size_hint().width == 6);
    });
    row.first->set_text("NEW");
    row.app.pump();
    CHECK(row.last->pos().x == 3);
    CHECK(row.app.row() == U"NEWxyz");
    CHECK(row.layout->probe().arrangements == before + 1);
    CHECK_FALSE(row.app.queued());

    REQUIRE(hidden->show());
    CHECK(row.root.size_hint().width == 12);
    row.app.pump();
    CHECK(hidden->width() == 2);
    CHECK(row.app.row() == U"NEW…l…");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("An executing box can be retired after dispatch without losing its replacement", "[tui][layout]")
{
    bool             destroyed = false;
    Row<CountingBox> row;
    auto*            old = row.layout;
    old->destroyed.connect(&row.root, [&] { destroyed = true; });
    row.first->resized.connect(old, [&] {
        REQUIRE(row.root.take_layout() == old);
        // No nested pump here. Deferred deletion must wait for the old box to return.
        old->delete_later();
        row.layout = install<CountingBox>(row.root, *row.last, row.first);
        CHECK_FALSE(destroyed);
    });

    row.first->set_text("NEW");
    row.app.pump();
    CHECK(destroyed);
    CHECK(row.last->pos().x == 2);
    CHECK(row.app.row() == U"abxyz ");
    REQUIRE(row.app.queued());

    row.app.pump();
    CHECK(row.app.row() == U"xyzNEW");
    CHECK(row.layout->probe().arrangements == 1);
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("A box retries interrupted measurement or assignment only on fresh damage", "[tui][layout]")
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 6, .height = 1});
    auto* first = new Label{"ab", &root};
    auto* child = new Widget{&root};
    auto* last  = new Label{"xyz", child};
    auto* inner = install<CountingBox>(*child, *last);
    auto* outer = install<CountingBox>(root, *first, child);
    REQUIRE(root.show());
    app.pump();
    REQUIRE(app.row() == U"abxyz ");

    int committed_width = 2;
    SECTION("A nested hint query throws before the first assignment")
    {
        inner->probe().before_measure = [] { throw std::runtime_error{"hint"}; };
        inner->invalidate();
    }
    SECTION("An observer throws after the first assignment commits")
    {
        first->geometry_changed.connect(&root, [](Rect) { throw std::runtime_error{"observer"}; });
        committed_width = 4;
    }

    first->set_text("more");
    REQUIRE_THROWS_AS(app.process_events(jb::core::EventFlag::Tasks), std::runtime_error);
    CHECK(outer->probe().arrangements == 2);
    CHECK(first->width() == committed_width);
    CHECK(child->pos().x == 2);
    CHECK(app.row() == U"abxyz ");
    CHECK_FALSE(app.queued());

    inner->probe().before_measure = {};
    root.update();
    app.pump();
    CHECK(outer->probe().arrangements == 3);
    CHECK(child->pos().x == 4);
    CHECK(last->width() == 2);
    CHECK(app.row() == U"morex…");
    CHECK_FALSE(app.queued());
}

TEST_CASE("Manual geometry during a box assignment retains its public origin", "[tui][layout]")
{
    Row<CountingBox> row;
    auto*            unmanaged = new Label{"!", &row.root};
    REQUIRE(unmanaged->show());
    row.app.pump();

    row.first->resized.connect(&row.root, [&] {
        unmanaged->set_geometry({.x = 5, .width = 1, .height = 1});
        row.last->set_geometry({.x = 1, .width = 1, .height = 1});
    });
    row.first->set_text("NEW");
    row.app.pump();
    CHECK(row.last->pos().x == 1);
    CHECK(unmanaged->pos().x == 5);
    CHECK(row.app.row() == U"abxyz ");
    REQUIRE(row.app.queued());

    row.app.pump();
    CHECK(row.last->geometry() == Rect{.x = 3, .width = 3, .height = 1});
    CHECK(unmanaged->geometry() == Rect{.x = 5, .width = 1, .height = 1});
    CHECK(row.app.row() == U"NEWxy!");
    CHECK_FALSE(row.app.queued());
}

TEST_CASE("Re-registering a clean visible root arranges its entire visible subtree once", "[tui][layout]")
{
    FrameProbe app;
    Widget     root;
    root.resize({.width = 4, .height = 1});
    auto* child = new Widget{&root};
    auto* label = new Label{"text", child};
    auto* inner = install<CountingBox>(*child, *label);
    auto* outer = install<CountingBox>(root, *child);
    REQUIRE(root.show());
    app.pump();
    REQUIRE(app.row() == U"text");

    REQUIRE(app.set_main_widget(nullptr));
    app.pump();
    REQUIRE(app.row() == U"    ");
    REQUIRE(root.visible());
    REQUIRE_FALSE(app.queued());

    // Keep both targets and all hints unchanged so only registration can trigger arrangement.
    REQUIRE(app.set_main_widget(&root));
    CHECK(outer->probe().arrangements == 1);
    CHECK(inner->probe().arrangements == 1);
    REQUIRE(app.queued());
    app.pump();
    CHECK(outer->probe().arrangements == 2);
    CHECK(inner->probe().arrangements == 2);
    CHECK(app.row() == U"text");
    CHECK_FALSE(app.queued());
}

TEST_CASE("A box presents empty axes and clears its old viewport when the root leaves", "[tui][layout]")
{
    FrameProbe app;
    auto       root = std::make_unique<Widget>();
    root->resize({.width = 4, .height = 1});
    auto* label  = new Label{"old", root.get()};
    auto* layout = install<CountingBox>(*root, *label);
    label->set_text("start");
    CHECK_FALSE(app.queued());
    REQUIRE(root->show());
    app.pump();
    REQUIRE(app.row() == U"sta…");

    SECTION("A zero width or height still reaches the layout and renderer")
    {
        for (auto size : {Size{.height = 2}, Size{.width = 4}}) {
            root->resize(size);
            CHECK(label->size() == size);
            REQUIRE(app.queued());
            app.pump();
            CHECK(app.frame().size() == size);
            CHECK_FALSE(app.queued());
        }
        CHECK(layout->probe().arrangements == 3);
    }
    SECTION("A hidden root retains hints without scheduling more frames")
    {
        root->hide();
        app.pump();
        CHECK(app.row() == U"    ");
        label->set_text("show");
        CHECK_FALSE(app.queued());
        REQUIRE(root->show());
        app.pump();
        CHECK(app.row() == U"show");
    }
    SECTION("Re-registering a visible root arranges retained changes")
    {
        REQUIRE(app.set_main_widget(nullptr));
        app.pump();
        CHECK(app.row() == U"    ");
        REQUIRE(root->visible());
        root->set_contents_margins(1, 0, 0, 0);
        CHECK_FALSE(app.queued());
        REQUIRE(app.set_main_widget(root.get()));
        app.pump();
        CHECK(layout->probe().arrangements == 2);
        CHECK(app.row() == U" st…");
    }
    SECTION("The root dies with a layout request queued")
    {
        label->set_text("changed");
        REQUIRE(app.queued());
        root.reset();
        app.pump();
        CHECK_FALSE(app.main_widget());
        CHECK(app.row() == U"    ");
    }
    CHECK_FALSE(app.queued());
}
