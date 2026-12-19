#include <cmath>
#include <cstdio>
#include <cstdint>
#include <string_view>

#include "libliui/core/text.h"
#include "libliui/core/text.hpp"

namespace {
    int failures = 0;

    void check(bool condition, const char *message) {
        if (!condition) {
            ++failures;
            std::fprintf(stderr, "FAIL: %s\n", message);
        }
    }

    libliui_core_text_run make_run(std::string_view text) {
        libliui_core_text_run run{};
        run.struct_size = sizeof(run);
        run.utf8 = text.empty() ? nullptr : text.data();
        run.utf8_length = static_cast<std::uint32_t>(text.size());
        run.style.struct_size = sizeof(run.style);
        run.style.size = 16.0f;
        run.style.color = libliui_color{1.0f, 1.0f, 1.0f, 1.0f};
        run.tag = 7;
        return run;
    }
} // namespace

int main() {
    const auto run = make_run("Hello");
    libliui_core_text *text = nullptr;
    check(libliui_core_text_create(&run, 1, 120.0f, &text) ==
                  LIBLIUI_RESULT_OK &&
              text != nullptr,
          "Text creation succeeds without a Canvas");
    if (text != nullptr) {
        float max_width = 0.0f;
        check(libliui_core_text_get_max_width(text, &max_width) ==
                      LIBLIUI_RESULT_OK &&
                  std::fabs(max_width - 120.0f) < 1e-4f,
              "Text keeps max_width");
        check(libliui_core_text_get_max_width(text, nullptr) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "Text getter validates its output");
        const char *utf8 = nullptr;
        std::uint32_t utf8_length = 0;
        check(libliui_core_text_get_utf8(text, &utf8, &utf8_length) ==
                      LIBLIUI_RESULT_OK &&
                  utf8 != nullptr && utf8_length == 5 &&
                  std::string_view(utf8, utf8_length) == "Hello",
              "Text exposes concatenated UTF-8 content");
        libliui_core_text_destroy(text);
    }

    libliui_core_text *invalid = nullptr;
    check(libliui_core_text_create(nullptr, 1, 120.0f, &invalid) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "Text rejects missing runs");
    check(libliui_core_text_create(&run, 0, 120.0f, &invalid) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "Text rejects empty run lists");
    check(libliui_core_text_create(&run, 1, 0.0f, &invalid) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "Text rejects non-positive max_width");
    auto bad_run = run;
    bad_run.utf8 = nullptr;
    bad_run.utf8_length = 1;
    check(libliui_core_text_create(&bad_run, 1, 120.0f, &invalid) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "Text rejects a null string with a non-zero length");
    auto bad_style = run;
    bad_style.style.flags = 0x80000000u;
    check(libliui_core_text_create(&bad_style, 1, 120.0f, &invalid) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "Text rejects unknown style flags");
    auto decorated_run = run;
    decorated_run.style.flags = LIBLIUI_TEXT_STYLE_STRIKETHROUGH |
                                LIBLIUI_TEXT_STYLE_OVERLINE;
    libliui_core_text *decorated_text = nullptr;
    check(libliui_core_text_create(&decorated_run, 1, 120.0f,
                                   &decorated_text) == LIBLIUI_RESULT_OK &&
              decorated_text != nullptr,
          "Text accepts strikethrough and overline style flags");
    if (decorated_text != nullptr) {
        libliui_core_text_destroy(decorated_text);
    }

    auto cpp_text =
        libliui::core::Text::create(std::string_view("Hello"),
                                    libliui::core::TextStyle{}, 120.0f, 3);
    check(cpp_text.has_value(), "C++ Text wrapper creation succeeds");
    if (cpp_text) {
        const auto width = cpp_text->max_width();
        check(width.has_value() &&
                  std::fabs(*width - 120.0f) < 1e-4f,
              "C++ Text wrapper exposes max_width");
        check(cpp_text->utf8() == "Hello",
              "C++ Text wrapper exposes UTF-8 content");
    }
    libliui::core::TextStyle decorated_style{};
    decorated_style.size = 16.0f;
    decorated_style.strikethrough = true;
    decorated_style.overline = true;
    auto cpp_decorated = libliui::core::Text::create(
        std::string_view("Hello"), decorated_style, 120.0f);
    check(cpp_decorated.has_value(),
          "C++ Text wrapper maps decoration style bits");
    if (failures != 0) {
        return 1;
    }
    std::printf("Text object API test passed\n");
    return 0;
}
