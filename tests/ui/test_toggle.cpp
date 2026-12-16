#include <cstdio>

#include "libliui/ui/toggle.hpp"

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

    auto default_size = measure_toggle(ToggleDesc{});
    check(default_size && default_size->width == 49.0f &&
              default_size->height == 28.0f,
          "toggle default measure");
    auto large = measure_toggle(
        ToggleDesc{.on = true, .height = 40.0f});
    check(large && large->width == 70.0f && large->height == 40.0f,
          "toggle custom height measure");
    auto focused = measure_toggle(
        ToggleDesc{.state = ToggleState::hovered | ToggleState::focused});
    check(focused.has_value(), "toggle combined state measure");
    auto invalid = measure_toggle(ToggleDesc{.height = -1.0f});
    check(!invalid &&
              invalid.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "toggle rejects negative height");
    return failures == 0 ? 0 : 1;
}
