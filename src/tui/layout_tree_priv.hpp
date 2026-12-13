#pragma once

#include "layout_priv.hpp"

#include <cstdint>

namespace jb::tui {
class Application;

namespace priv {

enum class LayoutOrigin : std::uint8_t {
    Explicit,
    Resize,
    Frame
};

struct LayoutPassContext {
    LayoutOrigin       origin;
    Rect               target;
    LayoutPassContext* outer = nullptr;

    // During a posted pass, registration or structure can change outside
    // this layout's own ancestry. Stop before assigning the next item.
    bool const*  pending_layout = nullptr;
    LayoutResult result         = LayoutResult::Complete;

    // A descendant callback can invalidate an enclosing synchronous resize.
    auto current() const -> bool;
    void stop(LayoutResult cause);
};

// Direct calls can pump an already posted frame. Only the outermost call
// owns the phase and may reschedule those requests on exit.
class FrameExclusion {
public:
    explicit FrameExclusion(bool acquire);
    ~FrameExclusion();
    FrameExclusion(FrameExclusion const&)                    = delete;
    auto operator=(FrameExclusion const&) -> FrameExclusion& = delete;

    [[nodiscard]] auto nested() const -> bool { return _nested; }

private:
    Application* _owner  = nullptr;
    bool         _nested = false;
};

auto run_layout_pass(Widget& root, bool const& pending_layout) -> LayoutResult;

} // namespace priv
} // namespace jb::tui
