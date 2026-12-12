#include <jb/core/application.hpp>
#include <jb/core/event_loop_types.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/painter.hpp>
#include <jb/tui/screen_buffer.hpp>
#include <jb/tui/text.hpp>
#include <jb/tui/widget.hpp>

namespace {

constexpr auto alignment = jb::tui::AlignRight | jb::tui::AlignVCenter;
static_assert(alignment.test(jb::tui::AlignmentFlag::AlignRight));
static_assert(alignment.test(jb::tui::AlignmentFlag::AlignVCenter));

auto paints_expected_cells() -> bool
{
    jb::tui::ScreenBuffer buffer;
    buffer.clear({.width = 3, .height = 4}, {});

    jb::tui::Painter         painter{buffer};
    jb::tui::CellStyle const style{.attributes = jb::tui::TextAttribute::Bold};
    painter.set_style(style);
    painter.fill_rect({.x = 1, .width = 1, .height = 1}, U'#');
    painter.draw_text(jb::tui::Point{.x = 2}, "e\u0301");

    // Keeping 'A' and the marker leaves only one column, too little for the wide glyph.
    painter.draw_text(jb::tui::Rect{.y = 1, .width = 3, .height = 3},
                      "A界B",
                      alignment,
                      jb::tui::TextElideMode::ElideRight);
    auto const& prefix   = buffer.cell_at({.x = 1, .y = 2});
    auto const& ellipsis = buffer.cell_at({.x = 2, .y = 2});
    if (buffer.cell_at({.y = 2}).text.codepoint != U' ' || prefix.text.codepoint != U'A' ||
        ellipsis.text.codepoint != U'…' || prefix.style != style || ellipsis.style != style) {
        return false;
    }

    auto const& blank  = buffer.cell_at({});
    auto const& mark   = buffer.cell_at({.x = 1});
    auto const& letter = buffer.cell_at({.x = 2});
    return blank.text.codepoint == U' ' && blank.style == jb::tui::CellStyle{} && mark.text.codepoint == U'#' &&
           mark.style == style && letter.style == style && letter.text.kind == jb::tui::CellText::Kind::ClusterRef &&
           buffer.cluster(letter.text.cluster_id) == "e\u0301";
}

auto label_paints_expected_line() -> bool
{
    jb::tui::Label label{"\x1b[32m界abc\x1b[0m\nignored"};
    label.resize({.width = 3, .height = 3});

    jb::tui::Widget const& widget = label;
    if (widget.size_hint() != jb::tui::Size{.width = 5, .height = 1} ||
        widget.minimum_size_hint() != jb::tui::Size{.width = 1, .height = 1}) {
        return false;
    }

    // Synchronous delivery lets us inspect the label's output in our own buffer.
    jb::tui::ScreenBuffer buffer;
    buffer.clear(label.size(), {});
    jb::tui::Painter         painter{buffer};
    jb::tui::CellStyle const style{.attributes = jb::tui::TextAttribute::Bold};
    painter.set_style(style);
    jb::tui::PaintEvent event{painter, label.rect()};
    if (!jb::core::Application::send_event(&label, event)) {
        return false;
    }

    auto const& wide   = buffer.cell_at({.y = 1});
    auto const& marker = buffer.cell_at({.x = 2, .y = 1});
    return wide.text.codepoint == U'界' && wide.width == 2 && wide.style == style &&
           buffer.cell_at({.x = 1, .y = 1}).width == 0 && marker.text.codepoint == U'…' && marker.style == style &&
           buffer.cell_at({}).text.codepoint == U' ' && buffer.cell_at({.y = 2}).text.codepoint == U' ';
}

class ObservedLabel final : public jb::tui::Label {
public:
    using Label::Label;

    jb::core::Signal<> painted;

protected:
    void paint_event(jb::tui::PaintEvent& event) override
    {
        Label::paint_event(event);
        emit(painted);
    }
};

class ChildWidget final : public jb::tui::Widget {
public:

    using Widget::Widget;

    jb::core::Signal<> shown;
    jb::core::Signal<> painted;

protected:

    auto show_event(jb::tui::ShowEvent& /* event */) -> void override { emit(shown); }

    void paint_event(jb::tui::PaintEvent& event) override
    {
        event.painter().fill_rect(event.rect(), U'*');
        emit(painted);
    }
};

} // namespace

int main()
{
    if (jb::tui::TextSanitizer::sanitize_for_display("\x1b[32mready\x1b[0m\r\n\tok") != "ready\n\tok") {
        return 9;
    }

    if (jb::tui::TextMetrics::width("a\tb") != 9 || jb::tui::TextMetrics::width("\tb", 5) != 4 ||
        jb::tui::TextMetrics::codepoint_width(U'界') != 2) {
        return 10;
    }

    if (jb::tui::TextMetrics::elided_text("ready", 4) != "rea…" ||
        jb::tui::TextMetrics::elided_text("\tready", 5, 6, jb::tui::TextElideMode::ElideLeft, "~") != "~ready") {
        return 11;
    }

    if (!paints_expected_cells()) {
        return 5;
    }

    auto const rect = jb::tui::Rect{.x = -2, .y = 3, .width = 5, .height = 4};
    if (rect.right() != 3 || rect.bottom() != 7) {
        return 1;
    }

    jb::tui::Application app{0, nullptr};
    if (!label_paints_expected_line()) {
        return 12;
    }

    int  shows           = 0;
    int  paints          = 0;
    int  label_paints    = 0;
    bool child_destroyed = false;
    bool label_destroyed = false;
    {
        jb::tui::Widget root;
        root.set_geometry({.x = 4, .y = 1, .width = 30, .height = 10});

        auto* child = new ChildWidget{&root};
        child->shown.connect(&app, [&shows]() -> void { ++shows; });
        child->painted.connect(&app, [&paints]() -> void { ++paints; });
        child->destroyed.connect(&app, [&child_destroyed]() -> void { child_destroyed = true; });
        child->set_geometry(rect);

        auto const label_rect = jb::tui::Rect{.x = 5, .y = 1, .width = 12, .height = 1};
        auto*      label      = new ObservedLabel{"ready", &root};
        label->painted.connect(&app, [&label_paints] { ++label_paints; });
        label->destroyed.connect(&app, [&label_destroyed] { label_destroyed = true; });
        label->set_geometry(label_rect);

        if (!child->show() || !label->show() || !root.show() || app.main_widget() != &root) {
            return 2;
        }

        auto const expected = jb::tui::Rect{.x = 2, .y = 4, .width = 5, .height = 4};
        if (shows != 1 || !child->is_visible_to_root() || child->screen_rect() != expected) {
            return 3;
        }

        // Consume the frame requested by show() before testing an explicit repaint.
        if (app.process_events(jb::core::EventFlag::Tasks) == jb::core::ProcessEventsResult::Failed || paints != 1 ||
            label_paints != 1) {
            return 6;
        }

        child->update();
        if (paints != 1) {
            return 7;
        }
        if (app.process_events(jb::core::EventFlag::Tasks) == jb::core::ProcessEventsResult::Failed || paints != 2) {
            return 8;
        }

        // With the child's update drained, only the text changes can schedule this frame.
        auto const before = label_paints;
        label->set_text("starting");
        label->set_text("running");
        if (label_paints != before || label->geometry() != label_rect || label->text() != "running") {
            return 13;
        }
        if (app.process_events(jb::core::EventFlag::Tasks) == jb::core::ProcessEventsResult::Failed ||
            label_paints != before + 1) {
            return 14;
        }
    }

    // The root owns both children. The application only borrows the root.
    return child_destroyed && label_destroyed && app.main_widget() == nullptr ? 0 : 4;
}
