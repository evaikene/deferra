#include "core_check.hpp"

#include <jb/core/application.hpp>
#include <jb/core/application_priv.hpp>
#include <jb/core/command_argv.hpp>
#include <jb/core/event_thread.hpp>
#include <jb/core/json.hpp>
#include <jb/core/object.hpp>
#include <jb/core/scope_exit.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace {

enum class Teardown : std::uint8_t {
    DerivedPrivate,
    EventThread
};

struct TestApplicationPrivate final : jb::core::priv::ApplicationPrivate {
    explicit TestApplicationPrivate(std::vector<Teardown>& events)
        : teardown(events)
    {}

    ~TestApplicationPrivate() override { teardown.push_back(Teardown::DerivedPrivate); }

    std::vector<Teardown>& teardown;
};

class TestApplication final : public jb::core::Application {
public:
    explicit TestApplication(std::vector<Teardown>& teardown)
        : jb::core::Application(*new TestApplicationPrivate(teardown), 0, nullptr)
    {}

    auto owns_thread() const -> bool { return d_ptr<TestApplicationPrivate>()->event_thread.get() == thread(); }
};

auto check_application_lifetime() -> bool
{
    std::vector<Teardown> teardown;
    {
        TestApplication app{teardown};
        if (jb::core::Application::instance() != &app || !app.thread() || !app.owns_thread()) {
            return false;
        }

        app.thread()->destroyed.connect([&teardown] { teardown.push_back(Teardown::EventThread); });
    }

    // The inherited unique_ptr releases the thread after the derived destructor runs.
    return jb::core::Application::instance() == nullptr &&
           teardown == std::vector{Teardown::DerivedPrivate, Teardown::EventThread};
}

class Source final : public jb::core::Object {
public:
    jb::core::Signal<int> changed;

    void publish(int value) { emit(changed, value); }
};

} // namespace

auto check_core_sdk() -> int
{
    // A second application must start cleanly in the same process.
    if (!check_application_lifetime() || !check_application_lifetime()) {
        return 6;
    }

    bool scope_exited = false;
    {
        jb::core::ScopeExit cleanup{[&scope_exited] { scope_exited = true; }};
    }
    if (!scope_exited) {
        return 7;
    }

    // JSON calls pull the compiled implementation into both the executable and
    // shared-library consumers, rather than merely checking inline declarations.
    auto parsed = jb::core::parse_json("{\"answer\":42}");
    if (!parsed) {
        return 1;
    }
    auto serialized = jb::core::serialize_json(parsed.value());
    if (!serialized || serialized.value() != "{\"answer\":42}") {
        return 2;
    }

    auto commented = jb::core::parse_json_with_comments("// SDK consumer\n{\"answer\":42}");
    if (!commented || *commented != *parsed || jb::core::parse_json("// SDK consumer\n{\"answer\":42}")) {
        return 4;
    }

    // Exercise the installed tokenizer's compiled symbol through Core alone, including the shared-library consumer.
    auto arguments = jb::core::parse_command_argv(R"("/opt/My Tools/worker" --verbose '')");
    if (!arguments || *arguments != std::vector<std::string>{"/opt/My Tools/worker", "--verbose", ""}) {
        return 5;
    }

    int              observed = 0;
    jb::core::Object receiver;
    Source           source;
    source.changed.connect(&receiver, [&](int value) { observed = value; });
    source.publish(42);
    return observed == 42 ? 0 : 3;
}
