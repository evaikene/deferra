#pragma once

#include "renderer_priv.hpp"

#include <jb/core/application_priv.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/screen_buffer.hpp>

#include <memory>
#include <optional>

namespace jb::tui {

class Application;

namespace priv {

struct RenderRequest {
    Application* target;
};

struct ApplicationPrivate : jb::core::priv::ApplicationPrivate {
    // All frame state belongs to the application thread. The renderer borrows the sink.
    detail::NullTerminalOutput null_output;
    detail::AnsiRenderer       renderer{null_output};
    ScreenBuffer               back_buffer;
    Size                       last_viewport{};

    // An engaged empty rectangle requests presentation of a zero-sized viewport.
    std::optional<Rect> pending_dirty;

    // The queued callable owns the request. Discarding an event-loop batch releases it.
    std::weak_ptr<RenderRequest> queued_render;
    bool                         rendering = false;
};

} // namespace priv
} // namespace jb::tui
