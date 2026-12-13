#pragma once

#include <jb/tui/box_layout.hpp>
#include <jb/tui/layout_priv.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace jb::tui::priv {

enum class BoxItemKind : std::uint8_t {
    Widget,
    Spacing,
    Stretch
};

struct BoxItem {
    BoxItemKind                               kind;
    std::shared_ptr<LayoutWidgetRegistration> registration;
    int                                       value; // Widget stretch, fixed cells or spacer weight.
};

/// Support block for stateful BoxLayout subclasses. Set the initial orientation
/// before passing the block to BoxLayout. Use the public API for subsequent changes.
struct BoxLayoutPrivate : LayoutPrivate {
    explicit BoxLayoutPrivate(Orientation initial = Orientation::Horizontal)
        : orientation(initial)
    {}

    Orientation          orientation;
    std::vector<BoxItem> items;
};

} // namespace jb::tui::priv
