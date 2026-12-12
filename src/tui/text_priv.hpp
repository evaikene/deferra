#pragma once

#include "text.hpp"

namespace jb::tui::detail {

/// Returns exactly one horizontal and one vertical choice.
[[nodiscard]] auto normalize_alignment(Alignment alignment) -> Alignment;

/// Logs invalid modes and falls back to right elision if logging returns.
[[nodiscard]] auto checked_elide_mode(TextElideMode mode) -> TextElideMode;

} // namespace jb::tui::detail
