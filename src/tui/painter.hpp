#pragma once

#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>

#include <vector>

namespace jb::tui {

class ScreenBuffer;

/// Draws in local terminal-cell coordinates on the UI thread.
/// The target buffer must outlive the painter, and the painter must outlive its guards.
class Painter {
public:
    /// Starts with the default cell style, origin (0, 0), and the target's full bounds.
    explicit Painter(ScreenBuffer& buffer);
    Painter(Painter const&)                    = delete;
    auto operator=(Painter const&) -> Painter& = delete;

    [[nodiscard]] auto style() const -> CellStyle { return _state.style; }

    void set_style(CellStyle const& style) { _state.style = style; }

    /// Saves the current style, translation and clip together.
    void save();
    /// Restores the latest save. An unmatched restore logs fatal and leaves the state intact.
    void restore();

    [[nodiscard]] auto translation() const -> Point { return _state.translation; }

    /// Adds a local-origin offset, saturating each coordinate to the range of int.
    void translate(Point delta);

    /// Moves the local origin to this screen position while keeping the clip fixed on screen.
    void set_translation(Point absolute) { _state.translation = absolute; }

    /// Returns the effective clip in local coordinates, saturating unrepresentable origins.
    [[nodiscard]] auto clip_rect() const -> Rect;
    /// Narrows the current clip to the portion inside the supplied local rectangle.
    void               intersect_clip_rect(Rect const& local_rect);

    /// Writes a cell with its own style when its full width fits the clip and current buffer.
    /// Visible writes require a printable codepoint or target-buffer cluster of matching width.
    /// Invalid writes log fatal and leave the grid intact. Repairing an overwritten wide glyph
    /// may clear its other half to a default space just outside the clip.
    void draw_cell(Point pos, Cell const& cell);

private:
    struct State {
        CellStyle style{};
        Point     translation{};
        Rect      screen_clip{};
    };

    ScreenBuffer&      _buffer;
    State              _state;
    std::vector<State> _saved;
};

/// Pairs a save with one restore. Keep manual and guarded restores in stack order.
/// Moving transfers the pending restore. Move assignment first restores the destination's
/// active save, which must be the most recent on its painter.
class PainterStateGuard {
public:
    explicit PainterStateGuard(Painter& painter);
    ~PainterStateGuard();
    PainterStateGuard(PainterStateGuard const&)                    = delete;
    auto operator=(PainterStateGuard const&) -> PainterStateGuard& = delete;
    PainterStateGuard(PainterStateGuard&& other) noexcept;
    auto operator=(PainterStateGuard&& other) noexcept -> PainterStateGuard&;

private:
    Painter* _painter;
};

} // namespace jb::tui
