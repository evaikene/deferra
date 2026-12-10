#pragma once

#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace jb::tui {

/// A rectangular grid of terminal cells for use on the UI thread.
/// Widths for printable ASCII, Latin-1 letters, box drawing and common CJK ideographs
/// are fixed. Other glyphs depend on the caller maintaining a UTF-8 LC_CTYPE for wcwidth.
/// Moving or swapping transfers cells and their cluster pool together. Moved-from
/// buffers are empty and reusable.
class ScreenBuffer {
public:
    ScreenBuffer()                                       = default;
    ~ScreenBuffer()                                      = default;
    ScreenBuffer(ScreenBuffer const&)                    = delete;
    auto operator=(ScreenBuffer const&) -> ScreenBuffer& = delete;
    ScreenBuffer(ScreenBuffer&& other) noexcept;
    auto operator=(ScreenBuffer&& other) noexcept -> ScreenBuffer&;

    /// Reinitializes the whole grid, including when its size is unchanged.
    /// Invalidates all cluster IDs and views. The fill must be a printable width-1 CodePoint.
    /// Negative dimensions, unrepresentable cell counts and invalid fills log fatal errors.
    /// If execution continues, negative dimensions become zero, excessive counts leave
    /// an empty grid and invalid fills are replaced with Cell{}.
    void clear(Size size, Cell const& fill_cell);

    [[nodiscard]] auto size() const -> Size { return _size; }

    /// Returns the grid bounds with origin (0, 0).
    [[nodiscard]] auto rect() const -> Rect { return {.width = _size.width, .height = _size.height}; }

    /// Borrows a cell until clear, move or destruction. Writes to that position update the value.
    /// An invalid position logs a fatal error and returns a process-lifetime blank if execution continues.
    [[nodiscard]] auto cell_at(Point pos) const -> Cell const&;

    /// Writes a printable CodePoint or local ClusterRef with its actual width (1 or 2).
    /// A wide glyph at the last column leaves the row intact. Otherwise both halves of
    /// any intersected wide glyph are cleared before writing the new cell and continuation.
    /// Invalid positions, references, text or widths log fatal errors and leave the grid intact.
    /// The repair fill must be a valid width-1 cell. Invalid fills log a fatal error
    /// and default to Cell{} if execution continues. Both inputs may borrow grid cells.
    void set_cell(Point pos, Cell const& cell, Cell const& clear_cell);

    /// Copies one printable UTF-8 base with optional U+0300–U+036F combining marks.
    /// Each call assigns a new one-based ID local to this buffer until clear().
    /// Invalid text logs a fatal error and stores U+FFFD if execution continues.
    /// Exhausting the ID space logs a fatal error and returns zero.
    [[nodiscard]] auto store_cluster(std::string_view utf8) -> std::uint32_t;

    /// Borrows stored UTF-8 until pool reallocation, clear, replacement or destruction.
    /// Views follow the pool on move and swap. Zero or missing IDs log a fatal error
    /// and return an empty view if execution continues.
    [[nodiscard]] auto cluster(std::uint32_t id) const -> std::string_view;

private:
    // Painter checks a repeated tile once before writing any part of the fill.
    friend class Painter;

    struct Cluster {
        std::string  text;
        std::uint8_t width;
    };

    [[nodiscard]] auto is_writable(Cell const& cell) const -> bool;
    void               repair_pair(std::size_t column, Cell const& fill);
    [[nodiscard]] auto contains(Point pos) const -> bool;
    [[nodiscard]] auto index(Point pos) const -> std::size_t;

    Size                 _size{};
    std::vector<Cell>    _cells;
    std::vector<Cluster> _clusters;
};

} // namespace jb::tui
