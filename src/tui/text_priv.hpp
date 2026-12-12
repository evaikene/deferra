#pragma once

#include "text.hpp"

namespace jb::tui::detail {

/// Returns exactly one horizontal and one vertical choice.
[[nodiscard]] auto normalize_alignment(Alignment alignment) -> Alignment;

} // namespace jb::tui::detail
