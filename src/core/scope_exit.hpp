#pragma once

#include <type_traits>
#include <utility>

namespace jb::core {

/// Invokes a nullary action once on scope exit, including exception unwinding.
/// Bind the guard to a local variable. Type deduction stores the callable by value.
/// An explicit lvalue-reference action borrows a compatible lvalue. It and any
/// objects needed by the cleanup must outlive the guard. The cleanup must not throw.
///
/// Moving a guard transfers its responsibility. release() cancels it permanently.
template <typename Action>
    requires(std::is_object_v<Action> || std::is_lvalue_reference_v<Action>) && std::is_invocable_v<Action&>
class [[nodiscard]] ScopeExit {
    // Reference actions must bind directly: an implicit conversion could create a temporary.
    template <typename Fn>
    static constexpr bool safe_binding =
        !std::is_reference_v<Action> ||
        (std::is_lvalue_reference_v<Fn> && std::is_convertible_v<std::add_pointer_t<Fn>, std::add_pointer_t<Action>>);

    template <typename Fn>
    static constexpr bool accepts_source =
        !std::is_same_v<std::remove_cvref_t<Fn>, ScopeExit> && std::is_invocable_v<Fn&> && safe_binding<Fn> &&
        std::is_constructible_v<Action, Fn>;

    using TransferSource = std::conditional_t<std::is_nothrow_move_constructible_v<Action>, Action&&, Action const&>;

public:
    /// Arms the guard by storing the supplied action.
    template <typename Fn>
        requires accepts_source<Fn> && std::is_nothrow_constructible_v<Action, Fn>
    constexpr explicit ScopeExit(Fn&& action) noexcept
        : _action(std::forward<Fn>(action))
    {}

    /// If forwarding could throw, construct from the intact source as an lvalue.
    /// @throws Any exception from storing the action, after invoking the source action.
    template <typename Fn>
        requires accepts_source<Fn> && (!std::is_nothrow_constructible_v<Action, Fn>) &&
                 std::is_constructible_v<Action, Fn&>
    constexpr explicit ScopeExit(Fn&& action) noexcept(std::is_nothrow_constructible_v<Action, Fn&>)
        : ScopeExit(action, ScopeExit<Fn&>{action})
    {}

    /// Transfers an active or released guard, copying the action if moving it could throw.
    /// @throws Any exception from copying the action. The source retains its responsibility.
    constexpr ScopeExit(ScopeExit&& other) noexcept(std::is_nothrow_constructible_v<Action, TransferSource>)
        requires(std::is_nothrow_move_constructible_v<Action> || std::is_copy_constructible_v<Action>)
        : _action(static_cast<TransferSource>(other._action))
        , _active(std::exchange(other._active, false))
    {}

    ScopeExit(ScopeExit const&)                    = delete;
    auto operator=(ScopeExit const&) -> ScopeExit& = delete;
    auto operator=(ScopeExit&&) -> ScopeExit&      = delete;

    constexpr ~ScopeExit() noexcept
    {
        if (_active) {
            _action();
        }
    }

    /// Disarms the guard without running the action. Repeated calls are harmless.
    constexpr void release() noexcept { _active = false; }

private:
    // The temporary guard borrows the original callable. It runs if member initialization
    // unwinds and is released only once this guard owns a fully constructed action.
    template <typename Fn>
    constexpr ScopeExit(Fn& action, ScopeExit<Fn&>&& on_failure) noexcept(std::is_nothrow_constructible_v<Action, Fn&>)
        : _action(action)
    {
        on_failure.release();
    }

    [[no_unique_address]] Action _action;
    bool                         _active = true;
};

template <typename Action>
ScopeExit(Action) -> ScopeExit<Action>;

} // namespace jb::core
