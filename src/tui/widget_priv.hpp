#pragma once

#include <jb/tui/geometry.hpp>
#include <jb/tui/size_policy.hpp>
#include <jb/tui/tui_object_priv.hpp>

#include <cstdint>
#include <memory>
#include <optional>

namespace jb::tui {

class Widget;
class Layout;

namespace priv {

struct LayoutWidgetRegistration;

struct VisibilityRecipient {
    Widget* widget;

    // The first entry identifies the snapshot even after it has been consumed.
    VisibilityRecipient const* snapshot_begin = nullptr;
};

struct WidgetPrivate : TuiObjectPrivate {
    Rect geometry{};
    bool visible = false;

    Margins    contents_margins{};
    SizePolicy horizontal_policy = SizePolicy::Preferred;
    SizePolicy vertical_policy   = SizePolicy::Preferred;

    Layout*                                 layout  = nullptr;
    Layout*                                 manager = nullptr;
    std::weak_ptr<LayoutWidgetRegistration> membership;
    bool                                    tearing_down   = false;
    bool                                    geometry_dirty = false;
    std::uint64_t                           requirements   = 0;

    // The dying parent's last effective visibility. Ends typed ancestry at this link.
    std::optional<bool> parent_visibility_during_teardown;

    // Borrows an entry in a synchronous visibility notification snapshot.
    VisibilityRecipient* pending_visibility_recipient = nullptr;
};

} // namespace priv
} // namespace jb::tui
