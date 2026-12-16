#include "application.hpp"

#include "application_priv.hpp"
#include "widget.hpp"
#include "widget_priv.hpp"

#include <jb/core/logging.hpp>
#include <jb/core/scope_exit.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/input.hpp>

namespace jb::tui {
namespace {

void commit_focus(priv::ApplicationPrivate& data, priv::WidgetRef const& target, FocusReason reason)
{
    data.logical_focus  = target;
    data.pending_reason = reason;
    ++data.focus_revision;
}

} // namespace

auto Application::focus_widget() const -> Widget*
{
    return d_ptr<priv::ApplicationPrivate const>()->logical_focus.get();
}

auto Application::can_focus(Widget const& widget) const -> bool
{
    auto const* root = main_widget();
    return root != nullptr && root->parent() == nullptr && widget.focus_policy() != FocusPolicy::NoFocus &&
           !widget.in_dying_subtree() && widget.is_descendant_of_or_same(root) && widget.is_visible_to_root() &&
           widget.is_enabled_to_root();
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

void Application::clear_subtree_focus(Widget const& subtree, FocusReason reason)
{
    if (auto* current = focus_widget(); current && current->is_descendant_of_or_same(&subtree)) {
        change_focus(nullptr, reason);
    }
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
