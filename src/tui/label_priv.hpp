#pragma once

#include "widget_priv.hpp"

#include <jb/tui/text.hpp>

#include <string>
#include <string_view>

namespace jb::tui::priv {

struct LabelPrivate : WidgetPrivate {
    explicit LabelPrivate(std::string_view initial_text)
        : text(initial_text)
    {}

    std::string   text;
    Alignment     alignment  = AlignLeft | AlignVCenter;
    TextElideMode elide_mode = TextElideMode::ElideRight;
};

} // namespace jb::tui::priv
