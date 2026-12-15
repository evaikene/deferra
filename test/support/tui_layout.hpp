#pragma once

#include <jb/tui/box_layout.hpp>
#include <jb/tui/box_layout_priv.hpp>
#include <jb/tui/geometry.hpp>
#include <jb/tui/layout.hpp>
#include <jb/tui/layout_priv.hpp>
#include <jb/tui/widget.hpp>

#include <algorithm>
#include <functional>
#include <vector>

namespace jb::test {

struct ProbeLayoutPrivate : tui::priv::LayoutPrivate {
    int                   measurements = 0;
    int                   arrangements = 0;
    int*                  destructions = nullptr;
    std::function<void()> before_measure;
    std::function<void()> before_arrange;
    std::function<void()> after_arrange;

    ~ProbeLayoutPrivate() override
    {
        if (destructions) {
            ++*destructions;
        }
    }
};

// A small external-style layout. Give the first item its preferred width
// and the last item the remaining space. This exercises the extension API
// without depending on any particular box allocation algorithm.
class ProbeLayout : public tui::Layout {
public:
    explicit ProbeLayout(tui::Widget* parent = nullptr)
        : Layout(*new ProbeLayoutPrivate, parent)
    {}

    using Layout::apply_widget_geometry;
    using Layout::measure_widget;
    using Layout::register_widget;
    using Layout::registered_widget;
    using Layout::registered_widgets;
    using Layout::unregister_widget;
    using Layout::WidgetMeasureStatus;

    auto probe() const -> ProbeLayoutPrivate& { return *d_ptr<ProbeLayoutPrivate>(); }

protected:
    auto compute_size_hints() const -> tui::LayoutSizeHints override
    {
        auto& state = probe();
        ++state.measurements;
        if (state.before_measure) {
            state.before_measure();
        }

        tui::LayoutSizeHints hints;
        for (auto const& entry : registered_widgets()) {
            auto const item = measure_widget(entry);
            if (item.status == WidgetMeasureStatus::Aborted) {
                // Deliberately return the partial result. The base must reject it.
                break;
            }
            if (item.status == WidgetMeasureStatus::Measured) {
                hints.preferred.width  += item.metrics.preferred.width;
                hints.minimum.width    += item.metrics.minimum.width;
                hints.preferred.height  = std::max(hints.preferred.height, item.metrics.preferred.height);
                hints.minimum.height    = std::max(hints.minimum.height, item.metrics.minimum.height);
            }
        }
        return hints;
    }

    void arrange(tui::Rect rect) override
    {
        auto& state = probe();
        ++state.arrangements;
        if (state.before_arrange) {
            state.before_arrange();
        }

        struct Item {
            WidgetRegistration entry;
            int                width;
        };

        std::vector<Item> items;
        for (auto const& entry : registered_widgets()) {
            auto const item = measure_widget(entry);
            if (item.status == WidgetMeasureStatus::Aborted) {
                return;
            }
            if (item.status == WidgetMeasureStatus::Measured) {
                items.push_back({.entry = entry, .width = item.metrics.preferred.width});
            }
        }

        for (auto const& item : items) {
            auto target = rect;
            if (&item != &items.back()) {
                target.width = std::min(item.width, rect.width);
            }
            if (!apply_widget_geometry(item.entry, target)) {
                return;
            }
            rect.x     += target.width;
            rect.width -= target.width;
        }
        if (state.after_arrange) {
            state.after_arrange();
        }
    }
};

struct CountingBoxPrivate : tui::priv::BoxLayoutPrivate {
    using BoxLayoutPrivate::BoxLayoutPrivate;
    int                   pairs        = 0;
    int                   arrangements = 0;
    std::function<void()> before_measure;
    std::function<void()> before_arrange;
    std::function<void()> after_arrange;
};

// Exercise the same callback boundaries as ProbeLayout while leaving
// measurement, item snapshots and allocation to the production box.
class CountingBox final : public tui::BoxLayout {
public:
    CountingBox(tui::Orientation direction, tui::Widget* parent)
        : BoxLayout(*new CountingBoxPrivate{direction}, parent)
    {}

    auto probe() const -> CountingBoxPrivate& { return *d_ptr<CountingBoxPrivate>(); }

protected:
    auto compute_size_hints() const -> tui::LayoutSizeHints override
    {
        auto& state = probe();
        ++state.pairs;
        if (state.before_measure) {
            state.before_measure();
        }
        return BoxLayout::compute_size_hints();
    }

    void arrange(tui::Rect rect) override
    {
        auto& state = probe();
        ++state.arrangements;
        if (state.before_arrange) {
            state.before_arrange();
        }
        BoxLayout::arrange(rect);
        if (state.after_arrange) {
            state.after_arrange();
        }
    }
};

} // namespace jb::test
