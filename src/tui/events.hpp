/// @file events.hpp
/// @brief Synchronous widget notifications and input events.
///
/// Events start ignored. Acceptance indicates consumed input and cannot cancel a notification.
#pragma once

#include <jb/core/event.hpp>
#include <jb/core/logging.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/input.hpp>

#include <string>
#include <string_view>
#include <utility>

namespace jb::tui {

class Application;
class Painter;

/// Event type IDs reserved for TUI events in the core user range.
struct EventTypes {
    static constexpr jb::core::Event::Type TuiBase       = jb::core::Event::User + 10'000;
    static constexpr auto                  Move          = TuiBase + 1;
    static constexpr auto                  Resize        = TuiBase + 2;
    static constexpr auto                  Show          = TuiBase + 3;
    static constexpr auto                  Hide          = TuiBase + 4;
    static constexpr auto                  Paint         = TuiBase + 5;
    static constexpr auto                  EnabledChange = TuiBase + 6;
    static constexpr auto                  FocusIn       = TuiBase + 7;
    static constexpr auto                  FocusOut      = TuiBase + 8;
    static constexpr auto                  KeyPress      = TuiBase + 9;
    static constexpr auto                  KeyRelease    = TuiBase + 10;
    static constexpr auto                  MousePress    = TuiBase + 11;
    static constexpr auto                  MouseRelease  = TuiBase + 12;
    static constexpr auto                  MouseMove     = TuiBase + 13;
    // TuiBase + 14 is reserved for a future CloseEvent.
};

/// Reports a change in widget position and owns copies of both positions.
class MoveEvent : public jb::core::Event {
public:

    MoveEvent(Point old_pos, Point new_pos)
        : Event(EventTypes::Move)
        , _old_pos(old_pos)
        , _new_pos(new_pos)
    {}

    [[nodiscard]] auto old_pos() const -> Point { return _old_pos; }

    [[nodiscard]] auto new_pos() const -> Point { return _new_pos; }

private:

    Point _old_pos;
    Point _new_pos;
};

/// Reports a change in widget size and owns copies of both sizes.
class ResizeEvent : public jb::core::Event {
public:

    ResizeEvent(Size old_size, Size new_size)
        : Event(EventTypes::Resize)
        , _old_size(old_size)
        , _new_size(new_size)
    {}

    [[nodiscard]] auto old_size() const -> Size { return _old_size; }

    [[nodiscard]] auto new_size() const -> Size { return _new_size; }

private:

    Size _old_size;
    Size _new_size;
};

/// Reports that a widget became effectively visible.
/// A widget is effectively visible when it and all of its ancestors are visible.
class ShowEvent : public jb::core::Event {
public:

    ShowEvent()
        : Event(EventTypes::Show)
    {}
};

/// Reports that a widget lost effective visibility.
class HideEvent : public jb::core::Event {
public:

    HideEvent()
        : Event(EventTypes::Hide)
    {}
};

/// Requests painting of the visible part of one widget. Deliver synchronously only.
class PaintEvent : public jb::core::Event {
public:

    PaintEvent(Painter& painter, Rect rect)
        : Event(EventTypes::Paint)
        , _painter(&painter)
        , _rect(rect)
    {}

    /// Borrows the frame's painter for the duration of this callback.
    [[nodiscard]] auto painter() const -> Painter& { return *_painter; }

    /// Returns the widget-local intersection of the viewport, ancestor clips and widget bounds.
    [[nodiscard]] auto rect() const -> Rect { return _rect; }

private:

    Painter* _painter;
    Rect     _rect;
};

/// Reports the new effective enabled state, including the effect of widget ancestors.
class EnabledChangeEvent : public jb::core::Event {
public:

    explicit EnabledChangeEvent(bool enabled)
        : Event(EventTypes::EnabledChange)
        , _enabled(enabled)
    {}

    [[nodiscard]] auto enabled() const -> bool { return _enabled; }

private:

    bool _enabled;
};

/// Common payload for focus notifications. Sending one directly does not change focus.
class FocusEvent : public jb::core::Event {
public:

    [[nodiscard]] auto reason() const -> FocusReason { return _reason; }

protected:

    FocusEvent(Type type, FocusReason reason)
        : Event(type)
        , _reason(reason)
    {}

private:

    FocusReason _reason;
};

/// Reports why a widget gained keyboard focus.
class FocusInEvent final : public FocusEvent {
public:

    explicit FocusInEvent(FocusReason reason)
        : FocusEvent(EventTypes::FocusIn, reason)
    {}
};

/// Reports why a widget lost keyboard focus.
class FocusOutEvent final : public FocusEvent {
public:

    explicit FocusOutEvent(FocusReason reason)
        : FocusEvent(EventTypes::FocusOut, reason)
    {}
};

/// A key press or release with optional owned UTF-8 text.
class KeyEvent final : public jb::core::Event {
public:

    /// Only KeyPress and KeyRelease are valid. Other types log a fatal error
    /// and produce an inert Event::None if logging returns.
    KeyEvent(Type type, Key key, KeyModifiers modifiers = {}, std::string text = {}, bool auto_repeat = false)
        : Event(checked_type(type))
        , _key(key)
        , _modifiers(modifiers)
        , _text(std::move(text))
        , _auto_repeat(auto_repeat)
    {}

    [[nodiscard]] auto key() const -> Key { return _key; }

    [[nodiscard]] auto modifiers() const -> KeyModifiers { return _modifiers; }

    /// Borrows the event's original bytes, without validation or display sanitization.
    [[nodiscard]] auto text() const -> std::string_view { return _text; }

    [[nodiscard]] auto auto_repeat() const -> bool { return _auto_repeat; }

private:

    static auto checked_type(Type type) -> Type
    {
        if (type == EventTypes::KeyPress || type == EventTypes::KeyRelease) {
            return type;
        }

        jb::core::log_fatal("KeyEvent: invalid event type {}", type);
        return None;
    }

    Key          _key;
    KeyModifiers _modifiers;
    std::string  _text;
    bool         _auto_repeat;
};

/// A mouse press, release or move in terminal-cell coordinates.
class MouseEvent final : public jb::core::Event {
public:

    /// Only MousePress, MouseRelease and MouseMove are valid. Other types log
    /// a fatal error and produce an inert Event::None if logging returns.
    MouseEvent(Type         type,
               Point        screen_pos,
               MouseButton  button    = MouseButton::None,
               MouseButtons buttons   = {},
               KeyModifiers modifiers = {})
        : Event(checked_type(type))
        , _screen_pos(screen_pos)
        , _button(button)
        , _buttons(buttons)
        , _modifiers(modifiers)
    {}

    /// The original screen position, independent of the receiver.
    [[nodiscard]] auto screen_pos() const -> Point { return _screen_pos; }

    /// Valid only during a callback routed by the TUI Application.
    /// Direct Core delivery does not translate screen coordinates.
    [[nodiscard]] auto local_pos() const -> Point { return _local_pos; }

    /// The button that changed, or None for a move.
    [[nodiscard]] auto button() const -> MouseButton { return _button; }

    /// All buttons held at the time of the event.
    [[nodiscard]] auto buttons() const -> MouseButtons { return _buttons; }

    [[nodiscard]] auto modifiers() const -> KeyModifiers { return _modifiers; }

private:

    friend class Application;

    static auto checked_type(Type type) -> Type
    {
        if (type == EventTypes::MousePress || type == EventTypes::MouseRelease || type == EventTypes::MouseMove) {
            return type;
        }

        jb::core::log_fatal("MouseEvent: invalid event type {}", type);
        return None;
    }

    void set_local_pos(Point pos) { _local_pos = pos; }

    Point        _screen_pos;
    Point        _local_pos{};
    MouseButton  _button;
    MouseButtons _buttons;
    KeyModifiers _modifiers;
};

} // namespace jb::tui
