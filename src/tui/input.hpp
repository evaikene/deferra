#pragma once

#include <jb/core/enum_bitmask.hpp>

#include <cstdint>

namespace jb::tui {

/// Logical keys independent of terminal encodings. Character carries text in KeyEvent.
enum class Key : std::uint16_t { // NOLINT(performance-enum-size) Reserve 16 bits for future keys in the public API.
    Unknown,
    Character,
    Tab,
    Enter,
    Escape,
    Backspace,
    Delete,
    Insert,
    Home,
    End,
    PageUp,
    PageDown,
    ArrowUp,
    ArrowDown,
    ArrowLeft,
    ArrowRight,
    Space,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
};

/// Modifier keys held during a keyboard or mouse event.
enum class KeyModifier : std::uint8_t {
    Shift = 1U << 0,
    Ctrl  = 1U << 1,
    Alt   = 1U << 2,
    Meta  = 1U << 3,
};
using KeyModifiers = jb::core::enum_bitmask<KeyModifier>;

/// The button that changed, or None for motion. MouseButtons records all held buttons.
enum class MouseButton : std::uint8_t {
    None   = 0,
    Left   = 1U << 0,
    Middle = 1U << 1,
    Right  = 1U << 2,
};
using MouseButtons = jb::core::enum_bitmask<MouseButton>;

/// Ways a widget can acquire focus. Every policy except NoFocus permits programmatic focus.
enum class FocusPolicy : std::uint8_t {
    NoFocus,
    TabFocus,    ///< Keyboard traversal.
    ClickFocus,  ///< Primary mouse press.
    StrongFocus, ///< Both keyboard traversal and primary mouse press.
};

/// The cause of a focus transition.
enum class FocusReason : std::uint8_t {
    Programmatic,
    Tab,
    Backtab,
    Mouse,
    Hidden,
    Disabled,
    PolicyChanged,
    Reparented,
    MainWidgetChanged,
    Destruction,
};

} // namespace jb::tui
