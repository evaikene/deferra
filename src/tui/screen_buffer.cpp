#include "screen_buffer.hpp"

#include "screen_buffer_priv.hpp"
#include "unicode_priv.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/geometry.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace jb::tui {
namespace {

auto validated_fill(Cell const& cell) -> Cell
{
    // clear() discards the entire cluster pool, even when the size is unchanged.
    if (cell.width != 1 || cell.text.kind != CellText::Kind::CodePoint ||
        detail::codepoint_width(cell.text.codepoint) != 1) {
        jb::core::log_fatal("ScreenBuffer: fill must be a single printable codepoint of width 1");
        return {};
    }
    return cell;
}

} // anonymous namespace

ScreenBuffer::ScreenBuffer(ScreenBuffer&& other) noexcept
    : _size{std::exchange(other._size, Size{})}
    , _cells{std::move(other._cells)}
    , _clusters{std::move(other._clusters)}
{}

auto ScreenBuffer::operator=(ScreenBuffer&& other) noexcept -> ScreenBuffer&
{
    if (this != &other) {
        _size     = std::exchange(other._size, Size{});
        _cells    = std::move(other._cells);
        _clusters = std::move(other._clusters);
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

    _clusters.clear();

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
        jb::core::log_fatal("ScreenBuffer::set_cell: invalid text or mismatched cell width");
        return;
    }

    // Snapshot both inputs before repairs can overwrite cells borrowed from this row.
    auto const leader = cell;
    auto       fill   = clear_cell;
    if (fill.width != 1 || !is_writable(fill)) {
        jb::core::log_fatal("ScreenBuffer::set_cell: repair fill must occupy one column");
        fill = {};
    }

    // A clipped wide write must preserve even an old pair ending at this column.
    if (leader.width == 2 && pos.x == _size.width - 1) {
        return;
    }
    auto const start = index(pos);
    repair_pair(start, fill);
    if (leader.width == 2) {
        repair_pair(start + 1, fill);
        _cells[start + 1] = Cell{.text = {.kind = CellText::Kind::Empty}, .style = leader.style, .width = 0};
    }
    _cells[start] = leader;
}

auto ScreenBuffer::is_writable(Cell const& cell) const -> bool
{
    if (cell.width != 1 && cell.width != 2) {
        return false;
    }
    if (cell.text.kind == CellText::Kind::CodePoint) {
        return detail::codepoint_width(cell.text.codepoint) == cell.width;
    }
    auto const id = cell.text.cluster_id;
    return cell.text.kind == CellText::Kind::ClusterRef && id != 0 && id <= _clusters.size() &&
           _clusters[id - 1].width == cell.width;
}

void ScreenBuffer::repair_pair(std::size_t column, Cell const& fill)
{
    // Only set_cell creates continuations, so the partner is always in the same row.
    auto const width = _cells[column].width;
    if (width == 1) {
        return;
    }
    auto const start  = width == 0 ? column - 1 : column;
    _cells[start]     = fill;
    _cells[start + 1] = fill;
}

auto ScreenBuffer::store_cluster(std::string_view utf8) -> std::uint32_t
{
    if (_clusters.size() >= std::numeric_limits<std::uint32_t>::max() || _clusters.size() == _clusters.max_size()) {
        jb::core::log_fatal("ScreenBuffer::store_cluster: cluster pool exhausted");
        return 0;
    }

    auto width = detail::validate_display_cluster(utf8);
    if (width < 0) {
        jb::core::log_fatal("ScreenBuffer::store_cluster: expected one printable UTF-8 cluster");
        utf8  = "�";
        width = 1;
    }

    // Copy before growing the pool, since utf8 may be a view into an existing entry.
    _clusters.push_back(Cluster{.text = std::string{utf8}, .width = static_cast<std::uint8_t>(width)});
    return static_cast<std::uint32_t>(_clusters.size());
}

auto ScreenBuffer::cluster(std::uint32_t id) const -> std::string_view
{
    if (id == 0 || id > _clusters.size()) {
        jb::core::log_fatal("ScreenBuffer::cluster: invalid cluster ID");
        return {};
    }
    return _clusters[id - 1].text;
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

namespace detail {

auto equal_cell_text(ScreenBuffer const& a, Cell const& ac, ScreenBuffer const& b, Cell const& bc) -> bool
{
    auto const& left  = ac.text;
    auto const& right = bc.text;
    if (left.kind == right.kind) {
        switch (left.kind) {
            case CellText::Kind::Empty:
                return true;
            case CellText::Kind::CodePoint:
                return left.codepoint == right.codepoint;
            case CellText::Kind::ClusterRef:
                return a.cluster(left.cluster_id) == b.cluster(right.cluster_id);
        }
    }

    // A one-scalar cluster can also be represented inline. Compare without allocating.
    if (left.kind == CellText::Kind::Empty || right.kind == CellText::Kind::Empty) {
        return false;
    }
    auto const inline_left = left.kind == CellText::Kind::CodePoint;
    auto const text        = inline_left ? b.cluster(right.cluster_id) : a.cluster(left.cluster_id);
    auto const scalar      = decode_one(text);
    return scalar && scalar->bytes == text.size() && scalar->value == (inline_left ? left.codepoint : right.codepoint);
}

auto equal_cells(ScreenBuffer const& a, Cell const& ac, ScreenBuffer const& b, Cell const& bc) -> bool
{
    return ac.width == bc.width && ac.style == bc.style && equal_cell_text(a, ac, b, bc);
}

} // namespace detail
} // namespace jb::tui
