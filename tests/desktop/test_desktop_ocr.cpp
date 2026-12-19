#include <cctype>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <png.h>

#include "libliui/desktop/desktop.h"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s IMAGE.png\n", argv[0]);
        return 2;
    }
    std::ifstream stream(argv[1], std::ios::binary);
    std::vector<unsigned char> file{
        std::istreambuf_iterator<char>(stream),
        std::istreambuf_iterator<char>()};
    check(!file.empty(), "read OCR fixture PNG");
    if (file.empty()) {
        return 1;
    }

    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    const bool decoded_header = png_image_begin_read_from_memory(
        &image, file.data(), file.size()) != 0;
    check(decoded_header, "decode OCR fixture header");
    std::vector<std::uint8_t> pixels;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    if (decoded_header) {
        image.format = PNG_FORMAT_BGRA;
        pixels.resize(PNG_IMAGE_SIZE(image));
        check(png_image_finish_read(&image, nullptr, pixels.data(), 0,
                                    nullptr) != 0,
              "decode OCR fixture pixels");
        width = image.width;
        height = image.height;
        png_image_free(&image);
    }

    char *text = nullptr;
    check(libliui_desktop_ocr_bgra8(
              pixels.data(), width, height, width * 4u, nullptr,
              &text) == LIBLIUI_RESULT_OK &&
              text != nullptr,
          "OCR returns text for the fixture");
    if (text != nullptr) {
        std::string normalized;
        for (const unsigned char *cursor =
                 reinterpret_cast<const unsigned char *>(text);
             *cursor != 0; ++cursor) {
            if (!std::isspace(*cursor)) {
                normalized.push_back(
                    static_cast<char>(std::toupper(*cursor)));
            }
        }
        check(normalized.find("HELLO") != std::string::npos,
              "OCR recognizes HELLO");
        libliui_desktop_string_free(text);
    }

    char *empty = nullptr;
    std::vector<std::uint8_t> white(32 * 32 * 4, 255);
    check(libliui_desktop_ocr_bgra8(
              white.data(), 32, 32, 32 * 4, "eng", &empty) ==
              LIBLIUI_RESULT_OK &&
              empty != nullptr && empty[0] == '\0',
          "OCR accepts a blank image");
    libliui_desktop_string_free(empty);

    check(libliui_desktop_ocr_bgra8(
              pixels.data(), 0, height, width * 4u, "eng", &text) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "OCR rejects zero width");
    check(libliui_desktop_ocr_bgra8(
              pixels.data(), width, height, width * 3u, "eng",
              &text) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "OCR rejects a short stride");
    check(libliui_desktop_ocr_bgra8(
              pixels.data(), width, height, width * 4u, "eng",
              nullptr) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "OCR rejects a null output pointer");

    if (failures != 0) {
        std::fprintf(stderr, "%d OCR checks failed\n", failures);
        return 1;
    }
    return 0;
}
