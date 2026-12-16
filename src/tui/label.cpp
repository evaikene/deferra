#include "label.hpp"

#include "label_priv.hpp"
#include "layout_geometry_priv.hpp"
#include "text_priv.hpp"

#include <jb/core/scope_exit.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/painter.hpp>
#include <jb/tui/size_policy.hpp>
#include <jb/tui/text.hpp>
#include <jb/tui/widget.hpp>

#include <string>
#include <string_view>

namespace jb::tui {

Label::Label(std::string_view text, Widget* parent)
    : Widget(*new priv::LabelPrivate{text}, parent)
{
    d_ptr<priv::LabelPrivate>()->vertical_policy = SizePolicy::Fixed;
}

Label::~Label() = default;

auto Label::text() const -> std::string_view
{
    return d_ptr<priv::LabelPrivate const>()->text;
}

void Label::set_text(std::string_view text)
{
    auto* data = d_ptr<priv::LabelPrivate>();
    if (data->text == text) {
        return;
    }

    // The view may borrow part of the old string. Copy it before replacing storage.
    auto       replacement = std::string{text};
    auto const preferred   = size_hint();
    auto const minimum     = minimum_size_hint();
    data->text.swap(replacement);

    // A throwing override after the commit must leave the new text paintable.
    jb::core::ScopeExit changed{[&] { update_geometry(); }};
    auto const          new_preferred = size_hint();
    auto const          new_minimum   = minimum_size_hint();
    if (preferred == new_preferred && minimum == new_minimum) {
        changed.release();
        update();
    }
}

auto Label::alignment() const -> Alignment
{
    return d_ptr<priv::LabelPrivate const>()->alignment;
}

void Label::set_alignment(Alignment alignment)
{
    auto*      data      = d_ptr<priv::LabelPrivate>();
    auto const effective = detail::normalize_alignment(alignment);
    if (data->alignment.bits() == effective.bits()) {
        return;
    }

    data->alignment = effective;
    update();
}

auto Label::text_elide_mode() const -> TextElideMode
{
    return d_ptr<priv::LabelPrivate const>()->elide_mode;
}

void Label::set_text_elide_mode(TextElideMode mode)
{
    auto*      data      = d_ptr<priv::LabelPrivate>();
    auto const effective = detail::checked_elide_mode(mode);
    if (data->elide_mode == effective) {
        return;
    }

    data->elide_mode = effective;
    update();
}

auto Label::size_hint() const -> Size
{
    // Match the painter's local tab stops even when the assigned width clips the left margin.
    auto const margins = contents_margins();
    auto const width   = TextMetrics::width(text(), margins.left);
    return priv::add_margins({.width = width, .height = 1}, margins);
}

auto Label::minimum_size_hint() const -> Size
{
    return priv::add_margins({.width = text().empty() ? 0 : 1, .height = 1}, contents_margins());
}

void Label::paint_event(PaintEvent& event)
{
    auto&             painter = event.painter();
    PainterStateGuard guard{painter};
    if (!is_enabled_to_root()) {
        auto style = painter.style();
        style.attributes.set(TextAttribute::Dim);
        painter.set_style(style);
    }

    // The event only describes the visible fragment. Clipping must not shift or shorten the line.
    auto const* data = d_ptr<priv::LabelPrivate const>();
    painter.draw_text(contents_rect(), data->text, data->alignment, data->elide_mode);
}

} // namespace jb::tui
