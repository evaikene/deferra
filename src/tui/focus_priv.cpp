#include "focus_priv.hpp"

#include "application.hpp"
#include "application_priv.hpp"
#include "widget.hpp"
#include "widget_priv.hpp"

#include <jb/core/logging.hpp>
#include <jb/core/scope_exit.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/input.hpp>

#include <algorithm>
#include <iterator>
#include <ranges>
#include <utility>

namespace jb::tui {
namespace {

void commit_focus(priv::ApplicationPrivate& data, priv::WidgetRef const& target, FocusReason reason)
{
    data.logical_focus  = target;
    data.pending_reason = reason;
    ++data.focus_revision;
}

} // namespace

priv::FocusExclusion::FocusExclusion(Application&     app,
                                     Widget&          widget,
                                     bool             include_descendants,
                                     FocusExclusion*& pending)
    : _application(*app.d_ptr<ApplicationPrivate>())
    , _widget{.pointer = &widget, .lifetime = widget.d_ptr<WidgetPrivate>()->lifetime}
    , _pending(pending)
    , _previous(_application.focus_exclusion)
    , _include_descendants(include_descendants)
{
    _pending                     = this;
    _application.focus_exclusion = this;
}

priv::FocusExclusion::~FocusExclusion()
{
    // Cancelled entries remain in the stack until their original calls unwind.
    cancel();
    _application.focus_exclusion = _previous;
}

void priv::FocusExclusion::cancel()
{
    if (_active && _widget.get()) {
        _pending = nullptr;
    }
    _active = false;
}

auto priv::FocusExclusion::excludes(Widget const& target) const -> bool
{
    auto const* widget = _active ? _widget.get() : nullptr;
    return widget != nullptr &&
           (&target == widget || (_include_descendants && target.is_descendant_of_or_same(widget)));
}

priv::FocusOrder::FocusOrder(Application& app, Widget const* affected)
    : _application(app)
    , _anchor(app.d_ptr<ApplicationPrivate>()->logical_focus)
    , _registration_revision(app.d_ptr<ApplicationPrivate>()->registration_revision)
    , _focus_revision(app.d_ptr<ApplicationPrivate>()->focus_revision)
{
    auto const* focused = _anchor.get();
    if (affected && (!focused || !focused->is_descendant_of_or_same(affected))) {
        return;
    }

    if (auto* root = app.main_widget()) {
        _root = {.pointer = root, .lifetime = root->d_ptr<WidgetPrivate>()->lifetime};
        collect(*root);

        // The stable sort preserves ownership preorder for an equal rank.
        std::ranges::stable_sort(_entries, {}, [](Entry const& entry) {
            return std::pair{entry.tab_index < 0, entry.tab_index};
        });
    }
}

void priv::FocusOrder::collect(Widget& widget)
{
    auto const& lifetime = widget.d_ptr<WidgetPrivate>()->lifetime;
    if (lifetime->alive.load()) {
        _entries.push_back({
            .widget    = {.pointer = &widget, .lifetime = lifetime},
            .tab_index = widget.tab_index()
        });
    }

    // Walk the Core ownership order without consulting layout or coverage.
    for (auto* child : widget.children()) {
        if (auto* candidate = widget.live_widget_child(child)) {
            collect(*candidate);
        }
    }
}

auto priv::FocusOrder::is_current() const -> bool
{
    auto const* data = _application.d_ptr<ApplicationPrivate const>();
    auto const* root = _root.get();
    return root != nullptr && root == _application.main_widget() &&
           _registration_revision == data->registration_revision && _focus_revision == data->focus_revision;
}

auto priv::FocusOrder::find_candidate(auto&& order, bool wrap, Widget const* departing_subtree) const -> Widget*
{
    auto const* anchor    = _anchor.get();
    auto const  at_anchor = std::ranges::find(order, anchor, [](Entry const& entry) { return entry.widget.pointer; });
    auto const  end       = std::ranges::end(order);
    auto const  after_anchor = at_anchor == end ? std::ranges::begin(order) : std::next(at_anchor);
    auto const  is_candidate = [this, departing_subtree](Entry const& entry) {
        auto* widget = entry.widget.get();
        return widget &&
               (widget->focus_policy() == FocusPolicy::TabFocus ||
                widget->focus_policy() == FocusPolicy::StrongFocus) &&
               (!departing_subtree || !widget->is_descendant_of_or_same(departing_subtree)) &&
               _application.can_focus(*widget);
    };

    if (auto const next = std::find_if(after_anchor, end, is_candidate); next != end) {
        return next->widget.get();
    }
    if (wrap) {
        auto const first = std::ranges::begin(order);
        // Including the anchor allows an already-focused sole candidate.
        if (auto const next = std::find_if(first, after_anchor, is_candidate); next != after_anchor) {
            return next->widget.get();
        }
    }
    return nullptr;
}

auto priv::FocusOrder::advance(bool forward) const -> bool
{
    if (!is_current()) {
        return false;
    }

    auto* target = forward ? find_candidate(_entries, true) : find_candidate(_entries | std::views::reverse, true);
    if (!target) {
        return false;
    }
    _application.change_focus(target, forward ? FocusReason::Tab : FocusReason::Backtab);
    return true;
}

auto priv::FocusOrder::evacuate(FocusReason reason, Widget const* departing_subtree) const -> bool
{
    if (!is_current() || !_anchor.get()) {
        return false;
    }

    auto* target = find_candidate(_entries, false, departing_subtree);
    if (!target) {
        target = find_candidate(_entries | std::views::reverse, false, departing_subtree);
    }

    // No snapshot entry is used after a callback. The driver owns a fresh
    // lifetime reference and respects any requests made during notifications.
    _application.change_focus(target, reason);
    return true;
}

auto priv::advance_tab_focus(Application& application, bool forward) -> bool
{
    return FocusOrder{application}.advance(forward);
}

auto Application::focus_widget() const -> Widget*
{
    return d_ptr<priv::ApplicationPrivate const>()->logical_focus.get();
}

auto Application::can_focus(Widget const& widget) const -> bool
{
    auto const* root = main_widget();
    if (!root || root->parent() || widget.focus_policy() == FocusPolicy::NoFocus || widget.in_dying_subtree() ||
        !widget.is_descendant_of_or_same(root) || !widget.is_visible_to_root() || !widget.is_enabled_to_root()) {
        return false;
    }

    for (auto const* exclusion = d_ptr<priv::ApplicationPrivate const>()->focus_exclusion; exclusion;
         exclusion             = exclusion->_previous) {
        if (exclusion->excludes(widget)) {
            return false;
        }
    }
    return true;
}

auto Application::set_focus_widget(Widget* target) -> bool
{
    if (target && !can_focus(*target)) {
        return false;
    }
    change_focus(target, FocusReason::Programmatic);
    return true;
}

void Application::clear_focus()
{
    change_focus(nullptr, FocusReason::Programmatic);
}

void Application::revalidate_focus(FocusReason reason)
{
    // A precommit callback could have selected another target affected by
    // the mutation. Check the latest choice against the committed tree.
    if (auto* current = focus_widget(); current && !can_focus(*current)) {
        change_focus(nullptr, reason);
    }
}

auto Application::forget_dying_subtree(Widget const& subtree) -> bool
{
    // The logical and last notified targets can be in different subtrees.
    // Drop only the dying notification endpoint, before observers can run.
    auto* data = d_ptr<priv::ApplicationPrivate>();
    if (auto* widget = data->notified_focus.get(); widget && widget->is_descendant_of_or_same(&subtree)) {
        data->notified_focus = {};
    }
    auto* current = focus_widget();
    if (!current || !current->is_descendant_of_or_same(&subtree)) {
        return false;
    }

    // Widget teardown owns damage and must close the receiver before a
    // synchronous signal can run. An active driver will pick up this revision.
    commit_focus(*data, {}, FocusReason::Destruction);
    return !data->delivering_focus;
}

void Application::change_focus(Widget* target, FocusReason reason)
{
    auto*      data     = d_ptr<priv::ApplicationPrivate>();
    auto const previous = data->logical_focus;
    if (previous.get() == target) {
        return;
    }

    priv::WidgetRef next;
    if (target) {
        next = {.pointer = target, .lifetime = target->d_ptr<priv::WidgetPrivate>()->lifetime};
    }
    commit_focus(*data, next, reason);

    // Each commit owns its damage even if callbacks throw, redirect focus
    // or delete a pending target. Teardown handles its own exposed region.
    jb::core::ScopeExit repaint{[&] {
        for (auto const& ref : {previous, next}) {
            if (auto* widget = ref.get(); widget && !widget->in_dying_subtree()) {
                widget->update();
            }
        }
    }};
    if (!data->delivering_focus) {
        deliver_focus_notifications();
    }
}

void Application::deliver_focus_notifications()
{
    auto* data             = d_ptr<priv::ApplicationPrivate>();
    data->delivering_focus = true;
    jb::core::ScopeExit finish{[&] { data->delivering_focus = false; }};

    // Advance exactly one notification at a time. Publish its progress before
    // calling out, then reread both references and the reason on every turn.
    constexpr int notification_limit = 128;
    int           delivered          = 0;
    for (;;) {
        auto*      current        = focus_widget();
        auto*      notified       = data->notified_focus.get();
        bool const signal_pending = data->signaled_revision != data->focus_revision;
        if (!signal_pending && current == notified) {
            return;
        }
        if (delivered == notification_limit) {
            jb::core::log_fatal("Application: focus notifications did not converge");
            return;
        }

        if (signal_pending) {
            data->signaled_revision = data->focus_revision;
            ++delivered;
            emit(focus_changed);
            continue;
        }

        if (notified) {
            data->notified_focus = {};
            if (!notified->in_dying_subtree()) {
                FocusOutEvent event{data->pending_reason};
                ++delivered;
                send_event(notified, event);
            }
            continue;
        }

        // Only the latest eligible target receives FocusIn. Mark it notified
        // first so a request from its own handler will balance it with FocusOut.
        if (!can_focus(*current)) {
            change_focus(nullptr, data->pending_reason);
            continue;
        }
        data->notified_focus = data->logical_focus;
        FocusInEvent event{data->pending_reason};
        ++delivered;
        send_event(current, event);
    }
}

} // namespace jb::tui
