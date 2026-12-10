#include <jb/core/scope_exit.hpp>

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

using jb::core::ScopeExit;

namespace {

struct CopyState {
    int  calls       = 0;
    int  copies      = 0;
    bool reject_copy = false;
};

struct CopyProbe {
    CopyState& state;

    explicit CopyProbe(CopyState& state)
        : state(state)
    {}

    CopyProbe(CopyProbe const& other)
        : state(other.state)
    {
        ++state.copies;
        if (state.reject_copy) {
            throw std::runtime_error{"copy interrupted"};
        }
    }
};

// Moving would empty the shared pointer before copying the potentially throwing probe.
// Cleanup counts only if the original callable still has its state.
struct CopyAction {
    std::shared_ptr<CopyState> state;
    CopyProbe                  probe;

    void operator()() const noexcept
    {
        if (state) {
            ++state->calls;
        }
    }
};

} // namespace

TEST_CASE("ScopeExit runs active actions on return and exception unwinding", "[core][scope-exit]")
{
    int  calls = 0;
    auto leave = [&](bool unwind) {
        ScopeExit guard{[&calls] { ++calls; }};
        if (unwind) {
            throw std::runtime_error{"leave scope"};
        }
    };

    leave(false);
    CHECK(calls == 1);
    REQUIRE_THROWS_AS(leave(true), std::runtime_error);
    CHECK(calls == 2);
}

TEST_CASE("ScopeExit transfers or releases a move-only action", "[core][scope-exit]")
{
    int  observed = 0;
    auto action   = [value = std::make_unique<int>(7), &observed] { observed += *value; };
    using Guard   = ScopeExit<decltype(action)>;
    STATIC_REQUIRE(std::is_nothrow_move_constructible_v<Guard>);
    STATIC_REQUIRE_FALSE(std::is_copy_constructible_v<Guard>);
    STATIC_REQUIRE_FALSE(std::is_copy_assignable_v<Guard>);
    STATIC_REQUIRE_FALSE(std::is_move_assignable_v<Guard>);

    SECTION("An active guard transfers its action exactly once")
    {
        {
            ScopeExit original{std::move(action)};
            auto      destination = std::move(original);
            CHECK(observed == 0);
        }
        CHECK(observed == 7);
    }

    SECTION("A released guard stays released after a move")
    {
        {
            ScopeExit original{std::move(action)};
            original.release();
            original.release();
            auto destination = std::move(original);
        }
        CHECK(observed == 0);
    }
}

TEST_CASE("ScopeExit preserves cleanup across potentially throwing callable construction", "[core][scope-exit]")
{
    auto       state = std::make_shared<CopyState>();
    CopyAction action{.state = state, .probe = CopyProbe{*state}};

    STATIC_REQUIRE_FALSE(std::is_nothrow_move_constructible_v<ScopeExit<CopyAction>>);

    SECTION("Copy failure while arming invokes the original action before propagating")
    {
        state->reject_copy = true;
        REQUIRE_THROWS_AS(ScopeExit{std::move(action)}, std::runtime_error);
        CHECK(state->copies == 1);
        CHECK(state->calls == 1);
    }

    SECTION("Moving a guard copies a potentially throwing move action")
    {
        {
            ScopeExit source{action};
            ScopeExit destination{std::move(source)};
            CHECK(state->copies == 2);
            CHECK(state->calls == 0);
        }
        CHECK(state->calls == 1);
    }

    SECTION("A failed transfer leaves the source armed")
    {
        {
            ScopeExit source{action};
            state->reject_copy = true;
            REQUIRE_THROWS_AS(ScopeExit{std::move(source)}, std::runtime_error);
            CHECK(state->calls == 0);
        }
        CHECK(state->calls == 1);
    }
    CHECK(action.state == state);
}

TEST_CASE("ScopeExit can explicitly borrow a callable lvalue", "[core][scope-exit]")
{
    auto       state = std::make_shared<CopyState>();
    CopyAction action{.state = state, .probe = CopyProbe{*state}};
    {
        ScopeExit<CopyAction&> original{action};
        auto                   destination = std::move(original);
    }
    CHECK(state->calls == 1);
    CHECK(state->copies == 0);
    CHECK(action.state == state);

    // An owning function wrapper built by implicit conversion would already be gone at scope exit.
    STATIC_REQUIRE_FALSE(std::is_constructible_v<ScopeExit<std::function<void()> const&>, CopyAction&>);
    STATIC_REQUIRE_FALSE(std::is_constructible_v<ScopeExit<CopyAction const&>, CopyAction&&>);
}
