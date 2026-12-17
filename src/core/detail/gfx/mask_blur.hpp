// Shared CPU blur for pre-blurred shadow masks. The result includes symmetric
// padding so callers can place it with a simple offset.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace libliui::gfx {

    struct BlurredMask {
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t pad = 0;
        std::vector<uint8_t> pixels;
    };

    inline BlurredMask blur_alpha_mask(const uint8_t *pixels, int width,
                                       int height, int pitch,
                                       int alpha_offset, int alpha_stride,
                                       float radius) {
        BlurredMask result;
        if (pixels == nullptr || width <= 0 || height <= 0 || pitch <= 0) {
            return result;
        }
        const int kernel_radius =
            std::max(1, static_cast<int>(std::ceil(radius)));
        const int pad = kernel_radius + 2;
        const int padded_width = width + pad * 2;
        const int padded_height = height + pad * 2;
        std::vector<uint8_t> source(
            static_cast<std::size_t>(padded_width) *
                static_cast<std::size_t>(padded_height),
            0);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                source[static_cast<std::size_t>(y + pad) * padded_width +
                       static_cast<std::size_t>(x + pad)] =
                    pixels[static_cast<std::ptrdiff_t>(y) * pitch +
                           x * alpha_stride + alpha_offset];
            }
        }
        const float sigma = std::max(radius * 0.5f, 0.5f);
        std::vector<float> kernel(static_cast<std::size_t>(kernel_radius * 2 + 1));
        float total = 0.0f;
        for (int i = -kernel_radius; i <= kernel_radius; ++i) {
            const float value =
                std::exp(-0.5f * static_cast<float>(i * i) /
                         (sigma * sigma));
            kernel[static_cast<std::size_t>(i + kernel_radius)] = value;
            total += value;
        }
        for (float &value : kernel) {
            value /= total;
        }
        const std::size_t count =
            static_cast<std::size_t>(padded_width) *
            static_cast<std::size_t>(padded_height);
        std::vector<float> horizontal(count, 0.0f);
        for (int y = 0; y < padded_height; ++y) {
            for (int x = 0; x < padded_width; ++x) {
                float value = 0.0f;
                for (int i = -kernel_radius; i <= kernel_radius; ++i) {
                    const int sx = x + i;
                    if (sx < 0 || sx >= padded_width) {
                        continue;
                    }
                    value +=
                        static_cast<float>(
                            source[static_cast<std::size_t>(y) *
                                       padded_width +
                                   static_cast<std::size_t>(sx)]) *
                        kernel[static_cast<std::size_t>(i + kernel_radius)];
                }
                horizontal[static_cast<std::size_t>(y) * padded_width +
                           static_cast<std::size_t>(x)] = value;
            }
        }
        result.width = static_cast<uint32_t>(padded_width);
        result.height = static_cast<uint32_t>(padded_height);
        result.pad = static_cast<uint32_t>(pad);
        result.pixels.resize(count, 0);
        for (int y = 0; y < padded_height; ++y) {
            for (int x = 0; x < padded_width; ++x) {
                float value = 0.0f;
                for (int i = -kernel_radius; i <= kernel_radius; ++i) {
                    const int sy = y + i;
                    if (sy < 0 || sy >= padded_height) {
                        continue;
                    }
                    value +=
                        horizontal[static_cast<std::size_t>(sy) *
                                       padded_width +
                                   static_cast<std::size_t>(x)] *
                        kernel[static_cast<std::size_t>(i + kernel_radius)];
                }
                result.pixels[static_cast<std::size_t>(y) * padded_width +
                              static_cast<std::size_t>(x)] =
                    static_cast<uint8_t>(
                        std::clamp(std::lround(value), 0L, 255L));
            }
        }
        return result;
    }

} // namespace libliui::gfx
