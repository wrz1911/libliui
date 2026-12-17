#include "libliui/core/error.hpp"
#include "libliui/core/text_layout.hpp"

int main() {
    const auto result = libliui::core::to_expected(LIBLIUI_RESULT_OK);
    return result.has_value() ? 0 : 1;
}
