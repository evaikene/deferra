#pragma once

#include "application_priv.hpp"

#include <jb/tui/input.hpp>

#include <cstdint>
#include <vector>

namespace jb::tui::priv {

// Scoped focus eligibility while a widget still exposes its old local state.
// The pending slot lets a nested setter cancel this request immediately.
class FocusExclusion {
public:
    FocusExclusion(Application& app, Widget& widget, bool include_descendants, FocusExclusion*& pending);
    ~FocusExclusion();

    FocusExclusion(FocusExclusion const&)                    = delete;
    auto operator=(FocusExclusion const&) -> FocusExclusion& = delete;

    void cancel();

    [[nodiscard]] auto active() const -> bool { return _active; }

    [[nodiscard]] auto excludes(Widget const& target) const -> bool;

private:
    friend class jb::tui::Application;

    ApplicationPrivate& _application;
    WidgetRef           _widget;
    FocusExclusion*&    _pending;
    FocusExclusion*     _previous;
    bool                _include_descendants;
    bool                _active = true;
};

// A snapshot includes structural anchors even when their policy or state
// prevents Tab focus. Only a selected target is handed to the focus driver.
class FocusOrder {
public:
    explicit FocusOrder(Application& app, Widget const* affected = nullptr);

    [[nodiscard]] auto advance(bool forward) const -> bool;
    auto               evacuate(FocusReason reason, Widget const* departing_subtree = nullptr) const -> bool;

private:
    struct Entry {
        WidgetRef widget;
        int       tab_index;
    };

    void               collect(Widget& widget);
    [[nodiscard]] auto is_current() const -> bool;
    [[nodiscard]] auto find_candidate(auto&& order, bool wrap, Widget const* departing_subtree = nullptr) const
        -> Widget*;

    Application&       _application;
    WidgetRef          _root;
    WidgetRef          _anchor;
    std::uint64_t      _registration_revision;
    std::uint64_t      _focus_revision;
    std::vector<Entry> _entries;
};

// Moves focus in Tab order. A single eligible target counts as a successful
// step even if it already has focus.
[[nodiscard]] auto advance_tab_focus(Application& application, bool forward) -> bool;

} // namespace jb::tui::priv
