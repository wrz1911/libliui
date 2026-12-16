#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <string_view>

#include "libliui/icons/svg.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool red_pixel(const libliui::icons::Raster &raster, std::uint32_t x,
               std::uint32_t y) {
    const std::size_t offset =
        (static_cast<std::size_t>(y) * raster.width + x) * 4u;
    return offset + 3 < raster.pixels.size() &&
           raster.pixels[offset + 0] == 255 &&
           raster.pixels[offset + 1] == 0 &&
           raster.pixels[offset + 2] == 0 &&
           raster.pixels[offset + 3] == 255;
}

} // namespace

int main() {
    constexpr std::string_view svg =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" "
        "height=\"10\"><rect width=\"10\" height=\"10\" fill=\"#ff0000\"/>"
        "</svg>";
    auto raster = libliui::icons::rasterize_svg(svg, 8, 4);
    check(raster.has_value(), "SVG rasterization succeeds");
    if (raster) {
        check(raster->width == 8 && raster->height == 4,
              "requested raster dimensions");
        check(raster->pixels.size() == 8u * 4u * 4u,
              "premultiplied RGBA8 buffer size");
        check(red_pixel(*raster, 4, 2), "center of fitted SVG is opaque red");
        check(!red_pixel(*raster, 0, 0), "letterbox corner is empty");
    }
    check(!libliui::icons::rasterize_svg(svg, 0, 4).has_value(),
          "zero width is rejected");
    check(!libliui::icons::rasterize_svg("<svg", 4, 4).has_value(),
          "malformed SVG is rejected");

    libliui_icons_raster public_raster{};
    public_raster.struct_size = sizeof(public_raster);
    const libliui_result result = libliui_icons_rasterize_svg(
        svg.data(), static_cast<std::uint32_t>(svg.size()), 4, 4,
        &public_raster);
    check(result == LIBLIUI_RESULT_OK && public_raster.width == 4 &&
              public_raster.height == 4 &&
              public_raster.pixel_length == 4u * 4u * 4u &&
              public_raster.pixels != nullptr,
          "C ABI rasterization");
    libliui_icons_raster_destroy(&public_raster);
    check(public_raster.pixels == nullptr &&
              public_raster.pixel_length == 0,
          "C ABI raster destroy");
    check(libliui_icons_result_message(LIBLIUI_RESULT_OK) != nullptr,
          "icons result message");
    return failures == 0 ? 0 : 1;
}
