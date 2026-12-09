#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/widget.hpp>

namespace {

class ChildWidget final : public jb::tui::Widget {
public:

    using Widget::Widget;

    jb::core::Signal<> shown;

protected:

    auto show_event(jb::tui::ShowEvent& /* event */) -> void override { emit(shown); }
};

} // namespace

int main()
{
    auto const rect = jb::tui::Rect{.x = -2, .y = 3, .width = 5, .height = 4};
    if (rect.right() != 3 || rect.bottom() != 7) {
        return 1;
    }

    jb::tui::Application app{0, nullptr};
    int                  shows           = 0;
    bool                 child_destroyed = false;
    {
        jb::tui::Widget root;
        root.set_geometry({.x = 4, .y = 1, .width = 30, .height = 10});

        auto* child = new ChildWidget{&root};
        child->shown.connect(&app, [&shows]() -> void { ++shows; });
        child->destroyed.connect(&app, [&child_destroyed]() -> void { child_destroyed = true; });
        child->set_geometry(rect);

        if (!child->show() || !root.show() || app.main_widget() != &root) {
            return 2;
        }

        auto const expected = jb::tui::Rect{.x = 2, .y = 4, .width = 5, .height = 4};
        if (shows != 1 || !child->is_visible_to_root() || child->screen_rect() != expected) {
            return 3;
        }
    }

    // The root owns the child. The application only borrows the root.
    return child_destroyed && app.main_widget() == nullptr ? 0 : 4;
}
