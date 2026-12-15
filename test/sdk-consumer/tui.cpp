#include <jb/core/application.hpp>
#include <jb/core/event_loop_types.hpp>
#include <jb/core/signal.hpp>
#include <jb/tui/application.hpp>
#include <jb/tui/box_layout.hpp>
#include <jb/tui/box_layout_priv.hpp>
#include <jb/tui/cell.hpp>
#include <jb/tui/events.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/label.hpp>
#include <jb/tui/layout.hpp>
#include <jb/tui/layout_priv.hpp>
#include <jb/tui/painter.hpp>
#include <jb/tui/screen_buffer.hpp>
#include <jb/tui/text.hpp>
#include <jb/tui/widget.hpp>

#include <algorithm>
#include <memory>
#include <vector>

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

auto check_nested_boxes(jb::tui::Application& app) -> int
{
    jb::tui::Widget root;
    root.resize({.width = 20, .height = 7});
    root.set_contents_margins(1, 1, 1, 1);

    auto* title = new jb::tui::Label{"Status", &root};
    auto* row   = new jb::tui::Widget{&root};
    auto* left  = new jb::tui::Label{"alpha", row};
    auto* right = new jb::tui::Label{"bravo", row};

    auto* horizontal = new jb::tui::HBoxLayout{row};
    if (!horizontal->add_widget(left, 1)) {
        return 15;
    }
    horizontal->add_spacing(1);
    if (!horizontal->add_widget(right, 1) || !row->set_layout(horizontal)) {
        return 16;
    }

    auto* vertical = new jb::tui::VBoxLayout{&root};
    if (!vertical->add_widget(title)) {
        return 17;
    }
    vertical->add_spacing(1);
    if (!vertical->add_widget(row, 1) || !root.set_layout(vertical)) {
        return 18;
    }
    if (!title->show() || !left->show() || !right->show() || !row->show() || !root.show()) {
        return 19;
    }

    auto drain = [&app] {
        return app.process_events(jb::core::EventFlag::Tasks) != jb::core::ProcessEventsResult::Failed;
    };

    // The title and row use root coordinates. Both label positions are local to the row.
    using jb::tui::Rect;
    if (!drain() || root.contents_rect() != Rect{.x = 1, .y = 1, .width = 18, .height = 5} ||
        title->geometry() != Rect{.x = 1, .y = 1, .width = 18, .height = 1} ||
        row->geometry() != Rect{.x = 1, .y = 3, .width = 18, .height = 3} ||
        left->geometry() != Rect{.width = 9, .height = 1} ||
        right->geometry() != Rect{.x = 10, .width = 8, .height = 1}) {
        return 20;
    }

    auto matches_small_layout = [&](Rect expected_left, Rect expected_right) {
        return root.contents_rect() == Rect{.x = 1, .y = 1, .width = 8, .height = 3} &&
               title->geometry() == Rect{.x = 1, .y = 1, .width = 8, .height = 1} &&
               row->geometry() == Rect{.x = 1, .y = 3, .width = 8, .height = 1} && left->geometry() == expected_left &&
               right->geometry() == expected_right;
    };

    // Both layouts finish synchronously. A changed hint waits for the next frame.
    root.resize({.width = 10, .height = 5});
    Rect const resized_left{.width = 4, .height = 1};
    Rect const resized_right{.x = 5, .width = 3, .height = 1};
    if (!matches_small_layout(resized_left, resized_right)) {
        return 21;
    }
    right->set_text("ready!");
    if (!matches_small_layout(resized_left, resized_right)) {
        return 22;
    }

    auto negotiated = [&] {
        return matches_small_layout({.width = 3, .height = 1}, {.x = 4, .width = 4, .height = 1});
    };
    if (!drain() || !negotiated()) {
        return 23;
    }
    right->set_text("busy!!");
    return drain() && negotiated() ? 0 : 24;
}

struct OverlayPrivate final : jb::tui::priv::LayoutPrivate {
    explicit OverlayPrivate(int& destroyed)
        : destructions(destroyed)
    {}

    ~OverlayPrivate() override { ++destructions; }

    int& destructions;
    int  measurements = 0;
};

// Each shown child fills the same rectangle. The largest requirement on each
// axis determines the overlay's hints, regardless of how many items overlap.
class Overlay final : public jb::tui::Layout {
public:
    Overlay(int& destroyed, jb::tui::Widget* parent)
        : Layout(*new OverlayPrivate{destroyed}, parent)
    {}

    auto add(jb::tui::Widget* item) -> bool { return register_widget(item) != nullptr; }

    auto measurements() const -> int { return d_ptr<OverlayPrivate>()->measurements; }

    auto remove(jb::tui::Widget* item) -> bool
    {
        for (auto const& entry : registered_widgets()) {
            if (registered_widget(entry) == item) {
                unregister_widget(entry);
                return true;
            }
        }
        return false;
    }

protected:
    auto compute_size_hints() const -> jb::tui::LayoutSizeHints override
    {
        ++d_ptr<OverlayPrivate>()->measurements;
        jb::tui::LayoutSizeHints hints;
        for (auto const& entry : registered_widgets()) {
            auto const measurement = measure_widget(entry);
            if (measurement.status == WidgetMeasureStatus::Aborted) {
                return {};
            }
            if (measurement.status == WidgetMeasureStatus::Excluded) {
                continue;
            }

            auto const& metrics    = measurement.metrics;
            hints.preferred.width  = std::max(hints.preferred.width, metrics.preferred.width);
            hints.preferred.height = std::max(hints.preferred.height, metrics.preferred.height);
            hints.minimum.width    = std::max(hints.minimum.width, metrics.minimum.width);
            hints.minimum.height   = std::max(hints.minimum.height, metrics.minimum.height);
        }
        return hints;
    }

    void arrange(jb::tui::Rect target) override
    {
        // Finish measurement before any assignment can invoke a geometry callback.
        std::vector<WidgetRegistration> participants;
        for (auto const& entry : registered_widgets()) {
            auto const measurement = measure_widget(entry);
            if (measurement.status == WidgetMeasureStatus::Aborted) {
                return;
            }
            if (measurement.status == WidgetMeasureStatus::Measured) {
                participants.push_back(entry);
            }
        }

        for (auto const& entry : participants) {
            if (!apply_widget_geometry(entry, target)) {
                return;
            }
        }
    }
};

struct ColumnPrivate final : jb::tui::priv::BoxLayoutPrivate {
    explicit ColumnPrivate(int& destroyed)
        : BoxLayoutPrivate(jb::tui::Orientation::Vertical)
        , destructions(destroyed)
    {}

    ~ColumnPrivate() override { ++destructions; }

    int& destructions;
};

class Column final : public jb::tui::BoxLayout {
public:
    Column(int& destroyed, jb::tui::Widget* parent)
        : BoxLayout(*new ColumnPrivate{destroyed}, parent)
    {}
};

auto reinstall(jb::tui::Widget& host, jb::tui::Layout* layout) -> bool
{
    // The caller owns the detached layout until installation succeeds.
    std::unique_ptr<jb::tui::Layout> taken{host.take_layout()};
    if (!taken || taken.get() != layout || host.layout() || taken->widget() || taken->parent_widget()) {
        return false;
    }
    if (!host.set_layout(taken.get())) {
        return false;
    }
    auto* installed = taken.release();
    return host.layout() == installed && installed->widget() == &host;
}

auto check_overlay() -> bool
{
    int destructions = 0;
    {
        jb::tui::Widget host;
        auto*           hidden  = new jb::tui::Label{"excluded", &host};
        auto*           label   = new jb::tui::Label{"ready", &host};
        auto*           overlay = new Overlay{destructions, &host};
        if (overlay->widget() || !overlay->add(hidden) || !overlay->add(label) || !label->show() ||
            !host.set_layout(overlay)) {
            return false;
        }

        if (overlay->size_hint() != jb::tui::Size{.width = 5, .height = 1} ||
            overlay->minimum_size_hint() != jb::tui::Size{.width = 1, .height = 1} || overlay->measurements() != 1) {
            return false;
        }

        host.resize({.width = 9, .height = 2});
        if (label->geometry() != host.rect() || hidden->geometry() != jb::tui::Rect{} || !reinstall(host, overlay)) {
            return false;
        }
        overlay->set_geometry({.x = 1, .width = 6, .height = 1});
        if (label->geometry() != jb::tui::Rect{.x = 1, .width = 6, .height = 1} || !overlay->remove(label) ||
            overlay->size_hint() != jb::tui::Size{} || label->parent_widget() != &host) {
            return false;
        }
    }
    return destructions == 1;
}

auto check_column() -> bool
{
    int destructions = 0;
    {
        jb::tui::Widget host;
        auto*           top    = new jb::tui::Label{"top", &host};
        auto*           bottom = new jb::tui::Label{"last", &host};
        auto*           column = new Column{destructions, &host};
        if (!top->show() || !bottom->show() || !column->add_widget(top) || !column->add_widget(bottom) ||
            !host.set_layout(column)) {
            return false;
        }

        if (column->orientation() != jb::tui::Orientation::Vertical ||
            column->size_hint() != jb::tui::Size{.width = 4, .height = 2} ||
            column->minimum_size_hint() != jb::tui::Size{.width = 1, .height = 2} || !reinstall(host, column)) {
            return false;
        }

        host.resize({.width = 7, .height = 3});
        if (top->geometry() != jb::tui::Rect{.width = 7, .height = 1} ||
            bottom->geometry() != jb::tui::Rect{.y = 1, .width = 7, .height = 1} || !column->remove_widget(top)) {
            return false;
        }
        column->set_geometry(host.contents_rect());
        if (column->count() != 1 || bottom->geometry() != jb::tui::Rect{.width = 7, .height = 1} ||
            top->parent_widget() != &host) {
            return false;
        }
    }
    return destructions == 1;
}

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
    if (!child_destroyed || !label_destroyed || app.main_widget() != nullptr) {
        return 4;
    }

    if (int const result = check_nested_boxes(app); result != 0) {
        return result;
    }
    if (app.main_widget() != nullptr) {
        return 25;
    }
    if (!check_overlay()) {
        return 26;
    }
    return check_column() ? 0 : 27;
}
