#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#include "libliui/image/image.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

std::vector<std::uint8_t> read_file(const char *path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
}

} // namespace

int main() {
    using namespace libliui::image;

    const auto encoded_input = read_file(LIBLIUI_IMAGE_TEST_PNG);
    check(encoded_input.size() > 8, "test PNG is readable");
    auto decoded = Image::decode_png(encoded_input);
    check(decoded.has_value() && decoded->width() == 2 &&
              decoded->height() == 2 && decoded->pixels().size() == 16,
          "C++ decode");
    if (decoded) {
        const std::uint8_t expected[16] = {
            255, 0, 0, 255,
            0, 128, 0, 128,
            0, 0, 64, 64,
            0, 0, 0, 0,
        };
        check(decoded->pixels().size() == sizeof(expected) &&
                  std::memcmp(decoded->pixels().data(), expected,
                              sizeof(expected)) == 0,
              "C++ decoded premultiplied pixels");
        auto png = decoded->encode_png();
        check(png.has_value() && png->size() > 8 &&
                  std::memcmp(png->data(), "\x89PNG\r\n\x1a\n", 8) == 0,
              "C++ encode");
        if (png) {
            auto roundtrip = Image::decode_png(*png);
            check(roundtrip.has_value() &&
                      roundtrip->pixels().size() == 16 &&
                      std::memcmp(roundtrip->pixels().data(), expected,
                                  sizeof(expected)) == 0,
                  "C++ roundtrip");
        }
        auto moved = std::move(*decoded);
        check(!*decoded && moved.width() == 2,
              "C++ image is move-only and movable");
    }
    const std::uint8_t pixels[16] = {
        255, 0, 0, 255,
        0, 128, 0, 128,
        0, 0, 64, 64,
        0, 0, 0, 0,
    };
    auto created = Image::create(2, 2, pixels);
    check(created.has_value() && created->width() == 2,
          "C++ create");
    check(!Image::create(2, 2, std::span<const std::uint8_t>(pixels, 15)),
          "C++ create rejects wrong length");
    check(!Image::decode_png(
              std::span<const std::uint8_t>(
                  reinterpret_cast<const std::uint8_t *>("not a png"), 9)),
          "C++ decode rejects unsupported format");
    return failures == 0 ? 0 : 1;
}
