#pragma once

#include <jb/core/object_priv.hpp>
#include <jb/tui/layout.hpp>
#include <jb/tui/tui_object_priv.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace jb::tui::priv {

enum class LayoutResult : std::uint8_t {
    Complete,
    Invalidated,
    Failed
};

/// Support block for stateful Layout subclasses. The active context borrows
/// stack storage only for the duration of a guarded arrange() invocation.
struct LayoutPrivate : TuiObjectPrivate {
    Widget*                                                host = nullptr;
    std::weak_ptr<jb::core::priv::ObjectLifetime>          host_lifetime;
    std::vector<std::shared_ptr<LayoutWidgetRegistration>> registrations;
    bool                                                   tearing_down = false;
    std::uint64_t                                          attachment   = 0;

    // Assigned dimensions can change without changing intrinsic requirements.
    bool               dirty = true;
    Rect               last_target{};
    LayoutPassContext* context = nullptr;

    std::optional<LayoutSizeHints> hints;
    std::uint64_t                  requirements = 0;
    bool                           measuring    = false;
    std::uint64_t                  failures     = 0;
    LayoutResult                   last_failure = LayoutResult::Failed;
};

} // namespace jb::tui::priv
