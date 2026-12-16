#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>
#include <vector>

#include "libliui/icons/svg.h"

namespace libliui::icons {

struct Error {
    libliui_result code;
    std::string_view message;
};

[[nodiscard]] inline Error make_error(libliui_result code) noexcept {
    return Error{code, std::string_view{libliui_icons_result_message(code)}};
}

struct Raster {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;
};

inline std::expected<Raster, Error>
rasterize_svg(std::string_view svg, std::uint32_t width,
              std::uint32_t height) {
    if (svg.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_icons_raster raster{};
    raster.struct_size = sizeof(raster);
    const libliui_result result = libliui_icons_rasterize_svg(
        svg.empty() ? nullptr : svg.data(),
        static_cast<std::uint32_t>(svg.size()), width, height, &raster);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    Raster output;
    output.width = raster.width;
    output.height = raster.height;
    if (raster.pixels != nullptr && raster.pixel_length != 0) {
        const auto *bytes = static_cast<const std::uint8_t *>(raster.pixels);
        output.pixels.assign(bytes, bytes + raster.pixel_length);
    }
    libliui_icons_raster_destroy(&raster);
    return output;
}

} // namespace libliui::icons
