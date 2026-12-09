#include "screen_buffer.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace jb::tui {
namespace {

auto is_writable(Cell const& cell) -> bool
{
    return cell.width == 1 && cell.text.kind == CellText::Kind::CodePoint && cell.text.codepoint >= U' ' &&
           cell.text.codepoint <= U'~';
}

auto validated_fill(Cell const& cell) -> Cell
{
    if (!is_writable(cell)) {
        jb::core::log_fatal("ScreenBuffer: fill must be a single printable ASCII cell");
        return {};
    }
    return cell;
}

} // anonymous namespace

ScreenBuffer::ScreenBuffer(ScreenBuffer&& other) noexcept
    : _size{std::exchange(other._size, Size{})}
    , _cells{std::move(other._cells)}
{}

auto ScreenBuffer::operator=(ScreenBuffer&& other) noexcept -> ScreenBuffer&
{
    if (this != &other) {
        _size  = std::exchange(other._size, Size{});
        _cells = std::move(other._cells);
    }
    return *this;
}

void ScreenBuffer::clear(Size size, Cell const& fill_cell)
{
    if (size.width < 0 || size.height < 0) {
        jb::core::log_fatal("ScreenBuffer::clear: negative dimensions");
        size.width  = std::max(size.width, 0);
        size.height = std::max(size.height, 0);
    }

    // Checking the vector limit before multiplication also guards size_t overflow.
    auto const width  = static_cast<std::size_t>(size.width);
    auto const height = static_cast<std::size_t>(size.height);
    if (height != 0 && width > _cells.max_size() / height) {
        jb::core::log_fatal("ScreenBuffer::clear: dimensions exceed cell storage limit");
        _cells.clear();
        _size = {};
        return;
    }

    // The caller may have borrowed the fill from this very grid.
    auto const fill = validated_fill(fill_cell);
    _cells.assign(width * height, fill);
    _size = size;
}

auto ScreenBuffer::cell_at(Point pos) const -> Cell const&
{
    if (!contains(pos)) {
        jb::core::log_fatal("ScreenBuffer::cell_at: position outside buffer");
        static constexpr Cell blank{};
        return blank;
    }

    return _cells[index(pos)];
}

void ScreenBuffer::set_cell(Point pos, Cell const& cell, Cell const& clear_cell)
{
    if (!contains(pos)) {
        jb::core::log_fatal("ScreenBuffer::set_cell: position outside buffer");
        return;
    }
    if (!is_writable(cell)) {
        jb::core::log_fatal("ScreenBuffer::set_cell: expected a single printable ASCII cell");
        return;
    }

    // Enforce the repair-fill contract even though no neighboring column needs repair yet.
    validated_fill(clear_cell);
    _cells[index(pos)] = cell;
}

auto ScreenBuffer::contains(Point pos) const -> bool
{
    return pos.x >= 0 && pos.x < _size.width && pos.y >= 0 && pos.y < _size.height;
}

auto ScreenBuffer::index(Point pos) const -> std::size_t
{
    // contains() bounds both coordinates and clear() checked the entire grid's extent.
    auto const row = static_cast<std::size_t>(pos.y) * static_cast<std::size_t>(_size.width);
    return row + static_cast<std::size_t>(pos.x);
}

} // namespace jb::tui
