#pragma once

#include <jb/core/object_priv.hpp>

namespace jb::tui {

class Application;
class Widget;
class Layout;

namespace priv {

/// Shared base of the Widget and Layout private blocks. The binding
/// tracks application lifetime independently of Core parent ownership.
struct TuiObjectPrivate : jb::core::priv::ObjectPrivate {
    ~TuiObjectPrivate() override;

private:
    friend class jb::tui::Widget;
    friend class jb::tui::Layout;

    auto bind_application(Widget const* object_parent) -> TuiObjectPrivate&;
    void check_application_thread() const;

    Application* _application = nullptr;
};

} // namespace priv
} // namespace jb::tui
