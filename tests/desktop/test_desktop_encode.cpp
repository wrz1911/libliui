#include <cstdint>
#include <cstdio>
#include <vector>

#include <png.h>
#include <turbojpeg.h>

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

int main() {
    constexpr std::uint32_t width = 4;
    constexpr std::uint32_t height = 4;
    constexpr std::uint32_t stride = width * 4u;
    std::vector<std::uint8_t> pixels(stride * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const bool red = x < width / 2 && y < height / 2;
            std::uint8_t *pixel =
                pixels.data() + y * stride + x * 4u;
            pixel[0] = red ? 0 : 255;
            pixel[1] = 0;
            pixel[2] = red ? 255 : 0;
            pixel[3] = 255;
        }
    }

    libliui_desktop_encode_options options{};
    options.struct_size = sizeof(options);
    options.encoding = LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG;
    options.max_width = 2;
    options.max_height = 2;
    libliui_desktop_encoded_image png{};
    png.struct_size = sizeof(png);
    check(libliui_desktop_encode_bgra8(pixels.data(), width, height,
                                       stride, &options, &png) ==
              LIBLIUI_RESULT_OK &&
              png.width == 2 && png.height == 2 &&
              png.encoding == LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG &&
              png.data != nullptr && png.size > 8,
          "encode PNG preview");
    if (png.data != nullptr && png.size > 8) {
        png_image image{};
        image.version = PNG_IMAGE_VERSION;
        check(png_image_begin_read_from_memory(
                  &image, png.data,
                  static_cast<std::size_t>(png.size)) != 0,
              "PNG preview header is readable");
        image.format = PNG_FORMAT_RGBA;
        std::vector<std::uint8_t> decoded(
            PNG_IMAGE_SIZE(image));
        check(png_image_finish_read(&image, nullptr, decoded.data(), 0,
                                    nullptr) != 0 &&
                  image.width == 2 && image.height == 2,
              "PNG preview decodes to scaled dimensions");
        if (decoded.size() >= 4) {
            check(decoded[0] > 100 && decoded[2] < 100,
                  "PNG preview downscales the red quadrant");
        }
        png_image_free(&image);
    }
    libliui_desktop_encoded_image_free(&png);
    check(png.data == nullptr && png.size == 0,
          "encoded image free clears ownership");

    libliui_desktop_encode_options jpeg_options{};
    jpeg_options.struct_size = sizeof(jpeg_options);
    jpeg_options.encoding = LIBLIUI_DESKTOP_IMAGE_ENCODING_JPEG;
    jpeg_options.quality = 80;
    libliui_desktop_encoded_image jpeg{};
    jpeg.struct_size = sizeof(jpeg);
    check(libliui_desktop_encode_bgra8(pixels.data(), width, height,
                                       stride, &jpeg_options, &jpeg) ==
              LIBLIUI_RESULT_OK &&
              jpeg.width == width && jpeg.height == height &&
              jpeg.encoding == LIBLIUI_DESKTOP_IMAGE_ENCODING_JPEG &&
              jpeg.data != nullptr && jpeg.size > 2 &&
              jpeg.data[0] == 0xff && jpeg.data[1] == 0xd8,
          "encode JPEG native size");
    if (jpeg.data != nullptr) {
        tjhandle decoder = tjInitDecompress();
        int decoded_width = 0;
        int decoded_height = 0;
        int subsampling = 0;
        int colorspace = 0;
        check(decoder != nullptr &&
                  tjDecompressHeader3(
                      decoder, jpeg.data,
                      static_cast<unsigned long>(jpeg.size),
                      &decoded_width, &decoded_height, &subsampling,
                      &colorspace) == 0 &&
                  decoded_width == static_cast<int>(width) &&
                  decoded_height == static_cast<int>(height),
              "JPEG preview headers decode");
        if (decoder != nullptr) {
            tjDestroy(decoder);
        }
    }
    libliui_desktop_encoded_image_free(&jpeg);

    libliui_desktop_encoded_image invalid{};
    invalid.struct_size = sizeof(invalid);
    check(libliui_desktop_encode_bgra8(pixels.data(), width, height,
                                       stride, &options, &invalid) ==
              LIBLIUI_RESULT_OK,
          "second encode reuses a fresh encoded image");
    libliui_desktop_encoded_image_free(&invalid);

    check(libliui_desktop_encode_bgra8(
              pixels.data(), width, height, width * 3u, &options,
              &invalid) == LIBLIUI_RESULT_INVALID_ARGUMENT,
          "rejects a short BGRA stride");

    if (failures != 0) {
        std::fprintf(stderr, "%d encode checks failed\n", failures);
        return 1;
    }
    return 0;
}
