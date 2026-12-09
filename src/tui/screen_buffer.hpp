#pragma once

#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>

#include <cstddef>
#include <vector>

namespace jb::tui {

/// A rectangular grid of terminal cells for use on the UI thread.
/// Currently accepts only width-1 CodePoint cells containing printable ASCII (U+0020–U+007E).
/// Moving transfers the grid and leaves the source empty and reusable.
class ScreenBuffer {
public:
    ScreenBuffer()                                       = default;
    ~ScreenBuffer()                                      = default;
    ScreenBuffer(ScreenBuffer const&)                    = delete;
    auto operator=(ScreenBuffer const&) -> ScreenBuffer& = delete;
    ScreenBuffer(ScreenBuffer&& other) noexcept;
    auto operator=(ScreenBuffer&& other) noexcept -> ScreenBuffer&;

    /// Reinitializes the whole grid, including when its size is unchanged.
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

    /// Replaces one cell. An invalid position or unsupported cell logs a fatal error and leaves the grid intact.
    /// The repair fill must also be a valid cell. Invalid fills log a fatal error and default to Cell{}
    /// if execution continues. Single-column writes never need to clear a neighboring column.
    void set_cell(Point pos, Cell const& cell, Cell const& clear_cell);

private:
    [[nodiscard]] auto contains(Point pos) const -> bool;
    [[nodiscard]] auto index(Point pos) const -> std::size_t;

    Size              _size{};
    std::vector<Cell> _cells;
};

} // namespace jb::tui
