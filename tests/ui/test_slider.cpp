#include <cstdio>

#include "libliui/ui/slider.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    using namespace libliui::ui;

    auto normal = measure_slider(SliderDesc{.value = 0.65f});
    check(normal && normal->width == 160.0f &&
              normal->height == 28.0f,
          "slider default measure");
    auto large = measure_slider(
        SliderDesc{.width = 220.0f, .height = 40.0f});
    check(large && large->width == 220.0f && large->height == 40.0f,
          "slider custom measure");
    auto focused = measure_slider(
        SliderDesc{.state = SliderState::hovered | SliderState::focused});
    check(focused.has_value(), "slider combined state measure");
    auto invalid = measure_slider(SliderDesc{.height = -1.0f});
    check(!invalid &&
              invalid.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "slider rejects negative height");
    return failures == 0 ? 0 : 1;
}
