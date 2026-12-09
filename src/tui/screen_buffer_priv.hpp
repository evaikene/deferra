#pragma once

#include <jb/tui/cell.hpp>

namespace jb::tui {

class ScreenBuffer;

namespace detail {

/// Compares stored cells using each buffer's own cluster pool.
[[nodiscard]] auto equal_cell_text(ScreenBuffer const& a, Cell const& ac, ScreenBuffer const& b, Cell const& bc)
    -> bool;
[[nodiscard]] auto equal_cells(ScreenBuffer const& a, Cell const& ac, ScreenBuffer const& b, Cell const& bc) -> bool;

} // namespace detail
} // namespace jb::tui
