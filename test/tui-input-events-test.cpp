#include <jb/tui/events.hpp>
#include <jb/tui/input.hpp>

#include "support/operational_log_capture.hpp"

#include <jb/core/application.hpp>
#include <jb/core/event.hpp>
#include <jb/core/logging.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <string>

using jb::core::Application;
using jb::core::Event;
using jb::tui::EnabledChangeEvent;
using jb::tui::EventTypes;
using jb::tui::FocusInEvent;
using jb::tui::FocusOutEvent;
using jb::tui::FocusReason;
using jb::tui::Key;
using jb::tui::KeyEvent;
using jb::tui::KeyModifier;
using jb::tui::KeyModifiers;
using jb::tui::MouseButton;
using jb::tui::MouseButtons;
using jb::tui::MouseEvent;
using jb::tui::Point;
using jb::tui::Widget;

namespace {

class RecordingWidget : public Widget {
public:

    using Widget::Widget;

    // Identify the actual handler independently of the incoming event's numeric ID.
    jb::core::Signal<Event::Type, Event*> received;

protected:

    void enabled_change_event(EnabledChangeEvent& event) override { record(EventTypes::EnabledChange, event); }

    void focus_in_event(FocusInEvent& event) override { record(EventTypes::FocusIn, event); }

    void focus_out_event(FocusOutEvent& event) override { record(EventTypes::FocusOut, event); }

    void key_press_event(KeyEvent& event) override { record(EventTypes::KeyPress, event); }

    void key_release_event(KeyEvent& event) override { record(EventTypes::KeyRelease, event); }

    void mouse_press_event(MouseEvent& event) override { record(EventTypes::MousePress, event); }

    void mouse_release_event(MouseEvent& event) override { record(EventTypes::MouseRelease, event); }

    void mouse_move_event(MouseEvent& event) override { record(EventTypes::MouseMove, event); }

private:

    void record(Event::Type handler, Event& event) { emit(received, handler, &event); }
};

struct InputEvents {
    KeyEvent   press{EventTypes::KeyPress, Key::Tab};
    KeyEvent   release{EventTypes::KeyRelease, Key::Tab};
    MouseEvent down{EventTypes::MousePress, {}, MouseButton::Left};
    MouseEvent up{EventTypes::MouseRelease, {}, MouseButton::Left};
    MouseEvent move{EventTypes::MouseMove, {}};

    auto all() -> std::array<Event*, 5> { return {&press, &release, &down, &up, &move}; }
};

} // namespace

TEST_CASE("Key modifiers are independent flags", "[tui][input]")
{
    constexpr std::array modifiers{KeyModifier::Shift, KeyModifier::Ctrl, KeyModifier::Alt, KeyModifier::Meta};
    KeyModifiers         held;
    CHECK(held.none());
    for (auto modifier : modifiers) {
        CHECK_FALSE(held.test(modifier));
        held.set(modifier);
        CHECK(held.test(modifier));
    }

    held.clear(KeyModifier::Ctrl);
    CHECK_FALSE(held.test(KeyModifier::Ctrl));
    CHECK(held.test({KeyModifier::Shift, KeyModifier::Alt, KeyModifier::Meta}));
}

TEST_CASE("Key events own the original UTF-8 bytes and repeat state", "[tui][input]")
{
    auto const press = [] {
        std::string const source = "e\u0301界\t\n";
        return KeyEvent{
            EventTypes::KeyPress,
            Key::Character,
            {KeyModifier::Shift, KeyModifier::Alt},
            source,
            true
        };
    }();

    CHECK(press.type() == EventTypes::KeyPress);
    CHECK(press.key() == Key::Character);
    CHECK(press.modifiers().bits() == KeyModifiers{KeyModifier::Shift, KeyModifier::Alt}.bits());
    CHECK(press.text() == "e\u0301界\t\n");
    CHECK(press.auto_repeat());

    KeyEvent const release{EventTypes::KeyRelease, Key::Character, {}, std::string{"ä"}};
    CHECK(release.type() == EventTypes::KeyRelease);
    CHECK(release.text() == "ä");
    CHECK(release.modifiers().none());
    CHECK_FALSE(release.auto_repeat());
}

TEST_CASE("Mouse events distinguish the changed button from held buttons", "[tui][input]")
{
    Point              position{.x = -2, .y = 7};
    MouseButtons const held{MouseButton::Left, MouseButton::Right};
    MouseEvent const   release{EventTypes::MouseRelease, position, MouseButton::Middle, held, KeyModifier::Ctrl};
    position = {};

    CHECK(release.type() == EventTypes::MouseRelease);
    CHECK(release.screen_pos() == Point{.x = -2, .y = 7});
    CHECK(release.button() == MouseButton::Middle);
    CHECK(release.buttons().test(held));
    CHECK_FALSE(release.buttons().test(MouseButton::Middle));
    CHECK(release.modifiers().test(KeyModifier::Ctrl));

    MouseEvent const motion{EventTypes::MouseMove, {}};
    CHECK(motion.button() == MouseButton::None);
    CHECK(motion.buttons().none());
    CHECK(motion.modifiers().none());
}

TEST_CASE("Hidden widgets receive typed state notifications but suppress direct input", "[tui][input]")
{
    jb::tui::Application app{0, nullptr};
    RecordingWidget      widget;
    REQUIRE_FALSE(widget.visible());
    EnabledChangeEvent disabled{false};
    FocusInEvent       gained{FocusReason::Backtab};
    FocusOutEvent      lost{FocusReason::Disabled};
    CHECK_FALSE(disabled.enabled());
    CHECK(gained.reason() == FocusReason::Backtab);
    CHECK(lost.reason() == FocusReason::Disabled);

    int calls = 0;
    widget.received.connect(&widget, [&](Event::Type handler, Event* event) {
        ++calls;
        CHECK(handler == event->type());
    });

    for (auto* event : std::array<Event*, 3>{&disabled, &gained, &lost}) {
        CHECK_FALSE(event->accepted());
        CHECK(Application::send_event(&widget, *event));
        CHECK_FALSE(event->accepted());
    }
    CHECK(calls == 3);

    InputEvents input;
    for (auto* event : input.all()) {
        event->accept();
        CHECK(Application::send_event(&widget, *event));
        CHECK_FALSE(event->accepted());
    }
    CHECK(calls == 3);
}

TEST_CASE("Direct input is ignored during local or inherited disablement", "[tui][input]")
{
    jb::tui::Application app{0, nullptr};
    Widget               root;
    auto*                child = new RecordingWidget{&root};
    REQUIRE(child->show());
    REQUIRE(root.show());

    bool const inherited = GENERATE(false, true);
    CAPTURE(inherited);
    auto* target = inherited ? &root : child;

    int notifications = 0;
    int inputs        = 0;
    child->received.connect(child, [&](Event::Type type, Event*) {
        if (type == EventTypes::EnabledChange || type == EventTypes::FocusOut) {
            ++notifications;
        }
        else {
            ++inputs;
        }
    });

    target->set_enabled(false);
    CHECK(child->is_enabled() == inherited);
    FocusOutEvent lost{FocusReason::Disabled};
    CHECK(Application::send_event(child, lost));
    CHECK(notifications == 2);

    InputEvents input;
    for (auto* event : input.all()) {
        event->accept();
        CHECK(Application::send_event(child, *event));
        CHECK_FALSE(event->accepted());
        Event forged{event->type()};
        CHECK_FALSE(Application::send_event(child, forged));
    }
    CHECK(inputs == 0);

    target->set_enabled(true);
    CHECK(notifications == 3);
    for (auto* event : input.all()) {
        CHECK(Application::send_event(child, *event));
    }
    CHECK(inputs == 5);
}

TEST_CASE("A dying ancestor blocks direct input without changing the enabled flags", "[tui][input]")
{
    jb::tui::Application app{0, nullptr};
    auto*                owner = new Widget;
    auto*                child = new RecordingWidget{owner};
    REQUIRE(child->show());
    child->received.connect(child, [](Event::Type, Event*) { FAIL("Input during teardown"); });
    owner->destroyed.connect(child, [child] {
        CHECK(child->is_enabled_to_root());
        InputEvents input;
        CHECK(Application::send_event(child, input.press));
        CHECK_FALSE(input.press.accepted());
    });
    delete owner;
}

TEST_CASE("Direct Core input reaches just the named widget regardless of acceptance", "[tui][input]")
{
    jb::tui::Application app{0, nullptr};
    RecordingWidget      root;
    auto*                child = new RecordingWidget{&root};
    REQUIRE(root.show());
    REQUIRE(child->show());
    root.received.connect(&root, [](Event::Type, Event*) { FAIL("Direct input bubbled to the parent"); });

    InputEvents input;
    Event*      received = nullptr;
    int         calls    = 0;
    child->received.connect(child, [&](Event::Type handler, Event* event) {
        ++calls;
        received = event;
        CHECK(handler == event->type());
        if (handler == EventTypes::KeyPress || handler == EventTypes::MousePress) {
            event->accept();
        }
        else {
            event->ignore();
        }
    });

    for (auto* event : input.all()) {
        calls = 0;
        CHECK_FALSE(event->accepted());
        CHECK(Application::send_event(child, *event));
        CHECK(calls == 1);
        CHECK(received == event);
        bool const consumed = event == &input.press || event == &input.down;
        CHECK(event->accepted() == consumed);
    }
}

TEST_CASE("Default widget handlers recognize input without consuming it", "[tui][input]")
{
    jb::tui::Application app{0, nullptr};
    Widget               widget;
    REQUIRE(widget.show());
    InputEvents input;
    for (auto* event : input.all()) {
        CHECK(Application::send_event(&widget, *event));
        CHECK_FALSE(event->accepted());
    }
}

TEST_CASE("A numeric event ID alone cannot invoke a typed handler", "[tui][input]")
{
    jb::tui::Application app{0, nullptr};
    RecordingWidget      widget;
    widget.received.connect(&widget, [](Event::Type, Event*) { FAIL("Delivered a forged event"); });
    SECTION("The receiver is visible")
    {
        REQUIRE(widget.show());
    }
    SECTION("The receiver is hidden")
    {
        REQUIRE_FALSE(widget.visible());
    }

    for (auto type = EventTypes::EnabledChange; type <= EventTypes::MouseMove; ++type) {
        Event forged{type};
        CHECK_FALSE(Application::send_event(&widget, forged));
    }
}

TEST_CASE("Invalid key and mouse types diagnose and cannot impersonate other events", "[tui][input]")
{
    jb::tui::Application app{0, nullptr};
    RecordingWidget      widget;
    REQUIRE(widget.show());
    widget.received.connect(&widget, [](Event::Type, Event*) { FAIL("Delivered invalid input"); });

    jb::test::OperationalLogGuard logs;
    logs.capture->set_abort_on_fatal_error(false);
    KeyEvent   geometry{EventTypes::Move, Key::Tab};
    KeyEvent   mouse{EventTypes::MouseMove, Key::Tab};
    MouseEvent focus{EventTypes::FocusIn, {}};
    MouseEvent key{EventTypes::KeyPress, {}};

    auto const records = logs.capture->records();
    REQUIRE(records.size() == 4);
    for (auto const& record : records) {
        CHECK(record.level == jb::core::LogLevel::Fatal);
    }
    for (auto* event : std::array<Event*, 4>{&geometry, &mouse, &focus, &key}) {
        CHECK(event->type() == Event::None);
        CHECK_FALSE(Application::send_event(&widget, *event));
        CHECK_FALSE(event->accepted());
    }
}
