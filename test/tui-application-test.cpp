#include <jb/tui/application.hpp>

#include "support/operational_log_capture.hpp"
#include "support/tui_layout.hpp"

#include <jb/core/application.hpp>
#include <jb/core/event.hpp>
#include <jb/core/logging.hpp>
#include <jb/core/scoped_event_loop.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/layout.hpp>
#include <jb/tui/widget.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <cstdlib>
#include <exception>
#include <memory>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using jb::core::Event;
using jb::core::LogLevel;
using jb::test::OperationalLogGuard;
using jb::tui::Application;
using jb::tui::EventTypes;
using jb::tui::Widget;

namespace {

class RegistrationProbe : public Widget {
public:

    auto event(Event& event) -> bool override
    {
        CHECK(event.type() != EventTypes::Show);
        CHECK(event.type() != EventTypes::Hide);
        return Widget::event(event);
    }
};

// Exercise fatal preconditions without aborting Catch2. Only explicit
// termination after a returning fatal logger counts as success in the child.
void require_lifetime_failure(void (*scenario)())
{
    auto const child = ::fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        OperationalLogGuard logs;
        logs.capture->set_level(LogLevel::Fatal);
        std::set_terminate([] {
            auto capture = std::dynamic_pointer_cast<jb::test::OperationalLogCapture>(jb::core::logger());
            std::_Exit(capture && capture->records().size() == 1 ? EXIT_SUCCESS : EXIT_FAILURE);
        });
        scenario();
        std::_Exit(EXIT_FAILURE);
    }

    int   status = 0;
    pid_t result;
    do {
        result = ::waitpid(child, &status, 0);
    } while (result < 0 && errno == EINTR);
    REQUIRE(result == child);
    REQUIRE(WIFEXITED(status));
    CHECK(WEXITSTATUS(status) == EXIT_SUCCESS);
}

} // namespace

TEST_CASE("TUI application lookup follows the core singleton", "[tui][application]")
{
    CHECK(Application::instance() == nullptr);
    CHECK(jb::core::Application::instance() == nullptr);

    {
        jb::core::Application core{0, nullptr};
        CHECK(jb::core::Application::instance() == &core);
        CHECK(Application::instance() == nullptr);
    }

    {
        Application app{0, nullptr};
        CHECK(jb::core::Application::instance() == &app);
        CHECK(Application::instance() == &app);
        CHECK(app.main_widget() == nullptr);
    }

    CHECK(Application::instance() == nullptr);
    CHECK(jb::core::Application::instance() == nullptr);
}

TEST_CASE("TUI application replaces and clears registration without taking ownership", "[tui][application]")
{
    Application       app{0, nullptr};
    auto              first = std::make_unique<RegistrationProbe>();
    RegistrationProbe second;

    REQUIRE(app.set_main_widget(first.get()));
    CHECK(app.main_widget() == first.get());
    CHECK(first->parent() == nullptr);

    REQUIRE(app.set_main_widget(&second));
    CHECK(app.main_widget() == &second);
    CHECK(second.parent() == nullptr);

    first.reset();
    CHECK(app.main_widget() == &second);

    REQUIRE(app.set_main_widget(nullptr));
    CHECK(app.main_widget() == nullptr);
    CHECK(second.parent() == nullptr);
    CHECK(app.children().empty());
}

TEST_CASE("TUI application rejects a parented main widget and preserves registration", "[tui][application]")
{
    OperationalLogGuard logs;
    logs.capture->set_level(LogLevel::Fatal);

    Application app{0, nullptr};
    Widget      root;
    auto*       child = new Widget{&root};
    REQUIRE(app.set_main_widget(&root));

    CHECK_FALSE(app.set_main_widget(child));

    CHECK(logs.capture->records().size() == 1);
    CHECK(app.main_widget() == &root);
    CHECK(child->parent_widget() == &root);
}

TEST_CASE("TUI application clears the main widget before its destruction signal", "[tui][application]")
{
    bool        destroyed = false;
    Application app{0, nullptr};
    auto        widget = std::make_unique<Widget>();
    widget->destroyed.connect(&app, [&app, &destroyed]() -> void {
        CHECK(app.main_widget() == nullptr);
        destroyed = true;
    });

    REQUIRE(app.set_main_widget(widget.get()));
    widget.reset();

    CHECK(destroyed);
    CHECK(app.main_widget() == nullptr);
}

TEST_CASE("Successive TUI applications each start with an empty main-widget slot", "[tui][application]")
{
    for (int i = 0; i < 2; ++i) {
        Application app{0, nullptr};
        CHECK(app.main_widget() == nullptr);
        Widget root;
        REQUIRE(app.set_main_widget(&root));
        CHECK(app.main_widget() == &root);
    }
}

TEST_CASE("Child widgets inherit the application loop while a temporary loop is current", "[tui][application]")
{
    Application     app{0, nullptr};
    Widget          root;
    Widget*         child = nullptr;
    jb::tui::Label* label = nullptr;

    {
        auto loop = jb::core::ScopedEventLoop::create();
        REQUIRE(loop);
        child = new Widget{&root};
        label = new jb::tui::Label{"text", child};
        REQUIRE(child->event_loop() == app.event_loop());
        REQUIRE(label->event_loop() == app.event_loop());
    }

    // Both children outlive the temporary loop.
    CHECK(child->thread_ctx() == app.thread_ctx());
    CHECK(label->thread_ctx() == app.thread_ctx());
}

TEST_CASE("Widgets and layouts require the live TUI application and its thread", "[tui][application]")
{
    SECTION("Widget without an application")
    {
        require_lifetime_failure([] { Widget widget; });
    }
    SECTION("Detached layout without an application")
    {
        require_lifetime_failure([] { jb::test::ProbeLayout layout; });
    }
    SECTION("Label with a Core-only application")
    {
        require_lifetime_failure([] {
            jb::core::Application core{0, nullptr};
            jb::tui::Label        label{"text"};
        });
    }
    SECTION("Construction on a different thread")
    {
        require_lifetime_failure([] {
            Application app{0, nullptr};
            std::thread worker{[] { Widget widget; }};
            worker.join();
        });
    }
    SECTION("A temporary event loop would leave a root widget with dangling affinity")
    {
        require_lifetime_failure([] {
            Application app{0, nullptr};
            auto        loop = jb::core::ScopedEventLoop::create();
            if (!loop) {
                std::_Exit(EXIT_FAILURE);
            }
            Widget root;
        });
    }
    SECTION("A temporary event loop would leave the layout with dangling affinity")
    {
        require_lifetime_failure([] {
            Application app{0, nullptr};
            auto        loop = jb::core::ScopedEventLoop::create();
            if (!loop) {
                std::_Exit(EXIT_FAILURE);
            }
            jb::test::ProbeLayout layout;
        });
    }
    SECTION("Destruction on a different thread")
    {
        require_lifetime_failure([] {
            Application app{0, nullptr};
            auto        widget = std::make_unique<Widget>();
            std::thread worker{[&] { widget.reset(); }};
            worker.join();
        });
    }
}

TEST_CASE("TUI application shutdown requires complete widget and layout teardown", "[tui][application]")
{
    SECTION("Hidden unregistered widget")
    {
        require_lifetime_failure([] {
            auto   app = std::make_unique<Application>(0, nullptr);
            Widget hidden;
            app.reset();
        });
    }
    SECTION("Taken layout after its host has been destroyed")
    {
        require_lifetime_failure([] {
            auto                             app = std::make_unique<Application>(0, nullptr);
            std::unique_ptr<jb::tui::Layout> detached;
            {
                Widget host;
                if (!host.set_layout(new jb::test::ProbeLayout{&host})) {
                    std::_Exit(EXIT_FAILURE);
                }
                detached.reset(host.take_layout());
            }
            app.reset();
        });
    }
    SECTION("Core destruction observers are still running")
    {
        require_lifetime_failure([] {
            auto   app = std::make_unique<Application>(0, nullptr);
            Widget last;
            last.destroyed.connect(app.get(), [&] { app.reset(); });
        });
    }
}
