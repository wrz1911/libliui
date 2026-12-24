#include "libliui/ui/layout.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL public measured layout: %s\n", message);
    }
}

bool near(float value, float expected) {
    return std::fabs(value - expected) < 0.001f;
}

libliui_ui_size c_measure(void *userdata, uint32_t,
                          libliui_ui_layout_measure_context context) {
    auto *calls = static_cast<int *>(userdata);
    ++*calls;
    return libliui_ui_size{100.0f, context.max_width < 100.0f ? 40.0f : 20.0f};
}

libliui_ui_size invalid_measure(void *, uint32_t,
                                libliui_ui_layout_measure_context) {
    return libliui_ui_size{-1.0f, 0.0f};
}

} // namespace

int main() {
    {
        std::vector<libliui::ui::MeasuredLayoutItem> items(2);
        int callbacks = 0;
        for (auto &item : items) {
            item.item.shrink = 1.0f;
            item.item.min_width = 40.0f;
            item.measure = [&](libliui::ui::LayoutMeasureContext context) {
                ++callbacks;
                return libliui::ui::LayoutSize{
                    100.0f, context.max_width < 100.0f ? 40.0f : 20.0f};
            };
        }
        libliui::ui::LayoutFlowOptions options;
        options.wrap = false;
        options.gap = 0.0f;
        options.cross_gap = 0.0f;
        auto result = libliui::ui::flow_measured_layout(
            libliui::core::Rect{0.0f, 0.0f, 150.0f, 100.0f}, items,
            options);
        check(result.has_value(), "C++ measured flow succeeds");
        if (result) {
            check(result->rects.size() == 2 &&
                      near(result->rects[0].width, 75.0f) &&
                      near(result->rects[1].width, 75.0f) &&
                      near(result->rects[0].height, 40.0f) &&
                      near(result->rects[1].height, 40.0f),
                  "flow remeasures height after final width allocation");
        }
        check(callbacks >= 4, "flow callbacks run for both measurement passes");
    }

    {
        std::vector<libliui::ui::MeasuredLayoutItem> items(2);
        for (std::size_t i = 0; i < items.size(); ++i) {
            items[i].measure = [i](libliui::ui::LayoutMeasureContext) {
                return libliui::ui::LayoutSize{10.0f,
                                               i == 0 ? 20.0f : 30.0f};
            };
        }
        libliui::ui::LayoutGridOptions options;
        options.columns = 2;
        options.gap = 0.0f;
        options.row_gap = 0.0f;
        auto result = libliui::ui::grid_measured_layout(
            libliui::core::Rect{0.0f, 0.0f, 100.0f, 100.0f}, items,
            options);
        check(result.has_value(), "C++ measured grid succeeds");
        if (result) {
            check(result->rects.size() == 2 &&
                      near(result->rects[0].width, 50.0f) &&
                      near(result->rects[1].width, 50.0f) &&
                      near(result->rects[0].height, 30.0f) &&
                      near(result->rects[1].height, 30.0f),
                  "grid keeps equal cell widths and measured row height");
        }
    }

    {
        std::vector<libliui::ui::MeasuredLayoutItem> items(1);
        items[0].item.hit_target = 28.0f;
        items[0].measure = [](libliui::ui::LayoutMeasureContext) {
            return libliui::ui::LayoutSize{1.0f, 1.0f};
        };
        libliui::ui::LayoutGridOptions options;
        options.columns = 1;
        options.gap = 0.0f;
        options.row_gap = 0.0f;
        auto result = libliui::ui::grid_measured_layout(
            libliui::core::Rect{0.0f, 0.0f, 40.0f, 100.0f}, items,
            options);
        check(result && result->rects.size() == 1 &&
                  result->rects[0].height >= 28.0f,
              "measured grid preserves automatic minimum hit target");
    }

    {
        libliui_ui_layout_measured_item items[2];
        int callbacks = 0;
        for (auto &item : items) {
            libliui_ui_layout_measured_item_init(&item);
            item.item.shrink = 1.0f;
            item.item.min_width = 40.0f;
            item.measure = &c_measure;
            item.userdata = &callbacks;
        }
        libliui_ui_layout_flow_options options;
        libliui_ui_layout_flow_options_init(&options);
        options.wrap = false;
        options.gap = 0.0f;
        options.cross_gap = 0.0f;
        libliui_rect rects[2]{};
        libliui_ui_layout_result result{};
        result.struct_size = sizeof(result);
        check(libliui_ui_layout_flow_measured(
                  libliui_rect{0.0f, 0.0f, 150.0f, 100.0f}, items, 2,
                  &options, rects, 2, &result) == LIBLIUI_RESULT_OK &&
                  result.count == 2 && near(rects[0].width, 75.0f) &&
                  near(rects[0].height, 40.0f) && callbacks >= 4,
              "C measured flow callback and result ABI works");
    }

    {
        libliui_ui_layout_measured_item item;
        libliui_ui_layout_measured_item_init(&item);
        item.measure = &invalid_measure;
        libliui_rect rect{};
        libliui_ui_layout_result result{};
        result.struct_size = sizeof(result);
        check(libliui_ui_layout_flow_measured(
                  libliui_rect{0.0f, 0.0f, 100.0f, 100.0f}, &item, 1,
                  nullptr, &rect, 1, &result) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "C API rejects negative callback sizes");
    }

    {
        std::vector<libliui::ui::MeasuredLayoutItem> items(1);
        items[0].measure = [](libliui::ui::LayoutMeasureContext)
            -> libliui::ui::LayoutSize {
            throw std::runtime_error("measure failure");
        };
        auto result = libliui::ui::flow_measured_layout(
            libliui::core::Rect{0.0f, 0.0f, 100.0f, 100.0f}, items);
        check(!result.has_value(),
              "C++ callback exceptions cross the C boundary as errors");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d public measured layout checks failed\n",
                     failures);
        return 1;
    }
    std::printf("public measured layout tests passed\n");
    return 0;
}
