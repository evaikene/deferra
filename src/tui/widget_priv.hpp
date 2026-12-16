#pragma once

#include <jb/tui/geometry.hpp>
#include <jb/tui/input.hpp>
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
struct StateRecipient;

struct WidgetPrivate : TuiObjectPrivate {
    Rect        geometry{};
    bool        visible      = false;
    bool        enabled      = true;
    FocusPolicy focus_policy = FocusPolicy::NoFocus;

    Margins    contents_margins{};
    SizePolicy horizontal_policy = SizePolicy::Preferred;
    SizePolicy vertical_policy   = SizePolicy::Preferred;

    Layout*                                 layout  = nullptr;
    Layout*                                 manager = nullptr;
    std::weak_ptr<LayoutWidgetRegistration> membership;
    bool                                    tearing_down   = false;
    bool                                    geometry_dirty = false;
    std::uint64_t                           requirements   = 0;

    // The dying parent's last effective flags. Ends typed ancestry at this link.
    std::optional<bool> parent_visibility_during_teardown;
    std::optional<bool> parent_enabled_during_teardown;

    // Each property borrows its own synchronous snapshot entry. A reparent
    // can change both properties before either set of callbacks runs.
    StateRecipient* pending_visibility_recipient = nullptr;
    StateRecipient* pending_enabled_recipient    = nullptr;
};

} // namespace priv
} // namespace jb::tui
