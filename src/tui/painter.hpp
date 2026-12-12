#pragma once

#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/text.hpp>

#include <cstdint>
#include <string_view>
#include <vector>

namespace jb::tui {

class ScreenBuffer;

/// Built-in sets of corner and edge glyphs.
enum class BoxStyle : std::uint8_t {
    Single,
    Double,
    Rounded,
    Ascii
};

/// One printable, single-column glyph per corner and edge direction. Defaults to Single.
struct BoxChars {
    char32_t top_left     = U'┌';
    char32_t top_right    = U'┐';
    char32_t bottom_left  = U'└';
    char32_t bottom_right = U'┘';
    char32_t horizontal   = U'─';
    char32_t vertical     = U'│';
};

/// Returns the corner and edge glyphs for a built-in box style.
[[nodiscard]] auto box_chars(BoxStyle style) -> BoxChars;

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

    /// Draws the first line of UTF-8 text in the current style, leaving unused cells
    /// intact except for wide-cell repairs as in draw_cell(). Skips terminal sequences
    /// and forbidden controls, replaces malformed or unsupported glyphs with U+FFFD,
    /// and stops at the first CR or LF outside a skipped sequence.
    ///
    /// Tabs advance to eight-column stops starting from local pos.x. A negative pos.x
    /// uses zero for tab calculations only. Clipping skips whole glyphs and tabs
    /// without shifting subsequent text. The painter state is unchanged.
    void draw_text(Point pos, std::string_view text);

    /// Draws the sanitized first line in the current style, aligned within the original
    /// local rectangle. Tabs expand from max(0, rect.x) before elision and alignment.
    /// Each tab must fit as a whole, then its spaces clip individually.
    /// ElideNone keeps the longest fitting prefix. Centering rounds offsets down.
    ///
    /// Clipping never changes placement or the width budget. Empty or fully clipped
    /// rectangles skip validation. Visible calls use the error and fallback rules of
    /// Alignment and TextMetrics::elided_text(). Leaves painter state and unused cells
    /// intact except for wide-cell repairs as in draw_cell(). Does not wrap or pad.
    /// Use explicit Point or Rect arguments for ambiguous two-argument calls.
    void draw_text(Rect             rect,
                   std::string_view text,
                   Alignment        alignment = AlignLeft | AlignTop,
                   TextElideMode    elide     = TextElideMode::ElideNone);

    /// Fills the visible rectangle with the current style. A glyph that is not printable
    /// in one column logs fatal and falls back to a space if execution continues.
    void fill_rect(Rect const& rect, char32_t ch = U' ');
    /// Tiles a width-1 cell with its own style. A cluster must belong to the target buffer.
    /// An invalid tile for a visible fill logs fatal and leaves the grid intact.
    void fill_rect(Rect const& rect, Cell const& cell);

    /// Draws rightward in the current style. Nonpositive lengths draw nothing.
    /// An invalid visible glyph logs fatal and falls back to '-'.
    void draw_hline(Point pos, int width, char32_t ch = U'─');
    /// Draws downward in the current style. Nonpositive lengths draw nothing.
    /// An invalid visible glyph logs fatal and falls back to '|'.
    void draw_vline(Point pos, int height, char32_t ch = U'│');

    /// Draws the visible perimeter in the current style. A 1×1 box draws '+',
    /// a single row or column uses its edge glyph, and an empty rectangle draws nothing.
    void draw_box(Rect const& rect, BoxStyle style = BoxStyle::Single);
    /// As above, using custom glyphs. Each invalid glyph logs fatal and falls back
    /// to the corresponding ASCII corner or edge if execution continues.
    void draw_box(Rect const& rect, BoxChars const& chars);

private:
    struct State {
        CellStyle style{};
        Point     translation{};
        Rect      screen_clip{};
    };

    [[nodiscard]] auto visible_rect(Rect const& local_rect) const -> Rect;
    void draw_text_line(std::int64_t local_x, std::int64_t local_y, std::string_view text, int tab_origin);
    void fill_glyph(Rect const& rect, char32_t ch, char32_t fallback);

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
