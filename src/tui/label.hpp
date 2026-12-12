#pragma once

#include <jb/tui/geometry.hpp>
#include <jb/tui/text.hpp>
#include <jb/tui/widget.hpp>

#include <string_view>

namespace jb::tui {

/// Displays the first line of UTF-8 text using the painter's current style.
/// Effective property changes request a coalesced repaint. Geometry remains manual.
class Label : public Widget {
public:
    /// Copies the original bytes. A parent takes ownership, so parented labels must be heap-allocated.
    explicit Label(std::string_view text = {}, Widget* parent = nullptr);
    ~Label() override;

    /// Borrows the original bytes until a changed set_text() or destruction.
    [[nodiscard]] auto text() const -> std::string_view;

    /// Copies the input, which may be a substring of text(). Only display and measurement
    /// sanitize the text. A change updates the hints without resizing the label.
    void set_text(std::string_view text);

    /// Returns the effective alignment, initially AlignLeft | AlignVCenter.
    [[nodiscard]] auto alignment() const -> Alignment;

    /// Applies Alignment's validation and defaults, including AlignTop for an omitted vertical axis.
    void set_alignment(Alignment alignment);

    /// Returns the overflow policy, initially TextElideMode::ElideRight.
    [[nodiscard]] auto text_elide_mode() const -> TextElideMode;

    /// Invalid modes log a fatal error and fall back to ElideRight if execution continues.
    void set_text_elide_mode(TextElideMode mode);

    /// Suggests one row and the full display width of the first line.
    [[nodiscard]] auto size_hint() const -> Size override;

    /// Suggests one row and one column for any nonempty input, even if it displays nothing.
    /// Empty input needs zero columns.
    [[nodiscard]] auto minimum_size_hint() const -> Size override;

protected:
    /// Aligns and elides within the full local rectangle, leaving clipping to the painter.
    void paint_event(PaintEvent& event) override;
};

} // namespace jb::tui
