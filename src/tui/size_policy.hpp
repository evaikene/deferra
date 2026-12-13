#pragma once

#include <cstdint>

namespace jb::tui {

/// How a layout negotiates one axis of a widget's outer size.
/// If even the nominal minima cannot fit, every policy permits compression.
enum class SizePolicy : std::uint8_t {
    Fixed,     ///< Keep the preferred extent and ignore stretch.
    Minimum,   ///< Use the preferred extent as the minimum, but allow growth.
    Preferred, ///< Allow shrinkage to the minimum hint and growth beyond the preferred hint.
    Expanding, ///< Like Preferred, with priority for surplus when no explicit stretch applies.
};

} // namespace jb::tui
