#include "label.hpp"

#include "label_priv.hpp"
#include "text_priv.hpp"

#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/painter.hpp>
#include <jb/tui/text.hpp>
#include <jb/tui/widget.hpp>

#include <string>
#include <string_view>

namespace jb::tui {

Label::Label(std::string_view text, Widget* parent)
    : Widget(*new priv::LabelPrivate{text}, parent)
{}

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
    data->text = std::string{text};
    update();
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
    return {.width = TextMetrics::width(text()), .height = 1};
}

auto Label::minimum_size_hint() const -> Size
{
    return {.width = text().empty() ? 0 : 1, .height = 1};
}

void Label::paint_event(PaintEvent& event)
{
    // The event only describes the visible fragment. Clipping must not shift or shorten the line.
    auto const* data = d_ptr<priv::LabelPrivate const>();
    event.painter().draw_text(rect(), data->text, data->alignment, data->elide_mode);
}

} // namespace jb::tui
