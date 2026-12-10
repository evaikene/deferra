#pragma once

#include <jb/tui/screen_buffer.hpp>

#include <string_view>

namespace jb::tui::detail {

/// Synchronous output for a complete frame delta. A failed write may have accepted a prefix.
class TerminalOutput {
public:
    virtual ~TerminalOutput()                                        = default;
    [[nodiscard]] virtual auto write(std::string_view bytes) -> bool = 0;
};

class NullTerminalOutput final : public TerminalOutput {
public:
    auto write(std::string_view /*bytes*/) -> bool override { return true; }
};

/// The sink must outlive the renderer. Only this renderer may write to it between presentations.
class AnsiRenderer {
public:
    explicit AnsiRenderer(TerminalOutput& output)
        : _output{output}
    {}

    AnsiRenderer(AnsiRenderer const&)                    = delete;
    auto operator=(AnsiRenderer const&) -> AnsiRenderer& = delete;

    /// On success, returns the previous front to the caller in back, even for an identical frame.
    /// On failure, retains both buffers so the caller can retry with a full redraw.
    [[nodiscard]] auto present(ScreenBuffer& back) -> bool;

    /// Borrows the last acknowledged frame until the next successful presentation.
    [[nodiscard]] auto front_buffer() const noexcept -> ScreenBuffer const& { return _front; }

    /// The next presentation resets and repaints the entire display.
    void invalidate_front() noexcept { _front_valid = false; }

private:
    TerminalOutput& _output;
    ScreenBuffer    _front;
    bool            _front_valid = false;
};

} // namespace jb::tui::detail
