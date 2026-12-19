#pragma once

#include "renderer_priv.hpp"

#include <jb/core/application_priv.hpp>
#include <jb/core/object_priv.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/input.hpp>
#include <jb/tui/screen_buffer.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace jb::tui {

class Application;
class Widget;

namespace priv {

class FocusExclusion;

struct WidgetRef {
    Widget*                                       pointer = nullptr;
    std::weak_ptr<jb::core::priv::ObjectLifetime> lifetime;

    [[nodiscard]] auto get() const -> Widget*
    {
        auto const token = lifetime.lock();
        return token && token->alive.load() ? pointer : nullptr;
    }
};

struct RenderRequest {
    Application* target;
};

enum class FramePhase : std::uint8_t {
    Idle,
    Layout,
    Paint
};

struct ApplicationPrivate : jb::core::priv::ApplicationPrivate {
    // Counts Widget and Layout private blocks through Core destruction,
    // independently of visibility, registration and layout installation.
    std::size_t live_objects = 0;

    // A callback may replace the root even while a previous replacement is pending.
    std::uint64_t registration_revision = 0;

    // Logical focus changes immediately. Only a delivered FocusIn earns
    // a matching FocusOut, even if several requests arrive in one callback.
    WidgetRef       logical_focus;
    WidgetRef       notified_focus;
    std::uint64_t   focus_revision    = 0;
    std::uint64_t   signaled_revision = 0;
    FocusReason     pending_reason    = FocusReason::Programmatic;
    bool            delivering_focus  = false;
    FocusExclusion* focus_exclusion   = nullptr;

    // All frame state belongs to the application thread. The renderer borrows the sink.
    detail::NullTerminalOutput null_output;
    detail::AnsiRenderer       renderer{null_output};
    ScreenBuffer               back_buffer;
    Size                       last_viewport{};

    // An engaged empty rectangle requests presentation of a zero-sized viewport.
    std::optional<Rect> pending_dirty;

    // The queued callable owns the request. Discarding an event-loop batch releases it.
    std::weak_ptr<RenderRequest> queued_render;

    // Only fresh requests can post. An interrupted pass retains dirty widgets
    // separately so a later external repaint can retry without a busy loop.
    bool       pending_layout = false;
    FramePhase phase          = FramePhase::Idle;
};

} // namespace priv
} // namespace jb::tui
