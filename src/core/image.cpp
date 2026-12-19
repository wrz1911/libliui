#include "internal.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <cstddef>
#include <cmath>
#include <cstring>
#include <vector>
#include <array>
#include <memory>
#include <new>

#include "gfx/color.hpp"
#include "image_internal.hpp"
#include "libliui/core/image.h"

namespace {
    bool valid_canvas(const libliui_core_canvas *canvas) {
        return canvas != nullptr && canvas->active &&
               canvas->painter != nullptr && canvas->renderer != nullptr;
    }

    bool valid_image_format(std::uint32_t color_space,
                            std::uint32_t pixel_format,
                            std::uint32_t &bytes_per_pixel,
                            VkFormat &format) {
        if (color_space > LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020) {
            return false;
        }
        if (pixel_format == LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM) {
            bytes_per_pixel = 4;
            format = VK_FORMAT_R8G8B8A8_UNORM;
            return true;
        }
        if (pixel_format == LIBLIUI_CORE_PIXEL_FORMAT_RGBA16_SFLOAT) {
            bytes_per_pixel = 8;
            format = VK_FORMAT_R16G16B16A16_SFLOAT;
            return true;
        }
        return false;
    }

    std::vector<std::array<float, 4>> load_rgba_pixels(
        const void *pixels, std::uint32_t width, std::uint32_t height,
        std::uint32_t pitch, std::uint32_t pixel_format) {
        const auto *bytes = static_cast<const std::uint8_t *>(pixels);
        std::vector<std::array<float, 4>> out(
            static_cast<std::size_t>(width) * height);
        const std::uint32_t bpp =
            pixel_format == LIBLIUI_CORE_PIXEL_FORMAT_RGBA16_SFLOAT ? 8u : 4u;
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint8_t *row =
                bytes + static_cast<std::size_t>(y) * pitch;
            for (std::uint32_t x = 0; x < width; ++x) {
                auto &pixel = out[static_cast<std::size_t>(y) * width + x];
                if (bpp == 8u) {
                    for (int c = 0; c < 4; ++c) {
                        std::uint16_t half = 0;
                        std::memcpy(&half, row + x * 8u + c * 2u, 2u);
                        pixel[c] = libliui::gfx::half_to_float(half);
                    }
                } else {
                    for (int c = 0; c < 4; ++c) {
                        pixel[c] = static_cast<float>(row[x * 4u + c]) / 255.0f;
                    }
                }
            }
        }
        return out;
    }

    void encode_rgba_pixels(
        const std::vector<std::array<float, 4>> &pixels,
        std::uint32_t width, std::uint32_t height,
        std::uint32_t pixel_format, std::vector<std::uint8_t> &out) {
        const std::uint32_t bpp =
            pixel_format == LIBLIUI_CORE_PIXEL_FORMAT_RGBA16_SFLOAT ? 8u : 4u;
        out.resize(static_cast<std::size_t>(width) * height * bpp);
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            for (int c = 0; c < 4; ++c) {
                const float value = std::clamp(pixels[i][c], 0.0f, 1.0f);
                if (bpp == 8u) {
                    const std::uint16_t half =
                        libliui::gfx::float_to_half(value);
                    std::memcpy(out.data() + i * 8u + c * 2u, &half, 2u);
                } else {
                    out[i * 4u + static_cast<std::size_t>(c)] =
                        static_cast<std::uint8_t>(
                            std::lround(value * 255.0f));
                }
            }
        }
    }

    void upload_mipmap_chain(libliui::gfx::Renderer *renderer,
                             libliui::gfx::TextureId texture,
                             const void *pixels, std::uint32_t width,
                             std::uint32_t height, std::uint32_t pitch,
                             std::uint32_t pixel_format) {
        const std::uint32_t bpp =
            pixel_format == LIBLIUI_CORE_PIXEL_FORMAT_RGBA16_SFLOAT ? 8u : 4u;
        std::vector<std::array<float, 4>> current =
            load_rgba_pixels(pixels, width, height, pitch, pixel_format);
        std::uint32_t level = 0;
        std::uint32_t level_width = width;
        std::uint32_t level_height = height;
        std::vector<std::uint8_t> encoded;
        while (true) {
            encode_rgba_pixels(current, level_width, level_height,
                               pixel_format, encoded);
            renderer->upload_level(texture, level, 0, 0, level_width,
                                   level_height, encoded.data(),
                                   level_width * bpp);
            if (level_width == 1 && level_height == 1) {
                break;
            }
            const std::uint32_t next_width = std::max(1u, level_width / 2u);
            const std::uint32_t next_height =
                std::max(1u, level_height / 2u);
            std::vector<std::array<float, 4>> next(
                static_cast<std::size_t>(next_width) * next_height);
            for (std::uint32_t y = 0; y < next_height; ++y) {
                for (std::uint32_t x = 0; x < next_width; ++x) {
                    std::array<float, 4> sum{};
                    for (std::uint32_t sy = 0; sy < 2; ++sy) {
                        const std::uint32_t fy = std::min(
                            y * 2u + sy, level_height - 1u);
                        for (std::uint32_t sx = 0; sx < 2; ++sx) {
                            const std::uint32_t fx = std::min(
                                x * 2u + sx, level_width - 1u);
                            const auto &src =
                                current[static_cast<std::size_t>(fy) *
                                            level_width +
                                        fx];
                            for (int c = 0; c < 4; ++c) {
                                sum[c] += src[c] * 0.25f;
                            }
                        }
                    }
                    next[static_cast<std::size_t>(y) * next_width + x] =
                        sum;
                }
            }
            current = std::move(next);
            level_width = next_width;
            level_height = next_height;
            ++level;
        }
    }

    libliui_result create_image_impl(
        libliui_core_canvas *canvas, std::uint32_t width,
        std::uint32_t height, const void *pixels, std::uint32_t pitch,
        libliui_core_image_filter filter, std::uint32_t color_space,
        std::uint32_t pixel_format, std::uint32_t wrap,
        std::uint32_t mipmap, libliui_core_image **out_image) {
        if (out_image == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        *out_image = nullptr;
        if (!valid_canvas(canvas) || width == 0 || height == 0 ||
            pixels == nullptr ||
            (filter != LIBLIUI_CORE_IMAGE_FILTER_NEAREST &&
             filter != LIBLIUI_CORE_IMAGE_FILTER_LINEAR) ||
            wrap > LIBLIUI_CORE_IMAGE_WRAP_MIRROR_REPEAT ||
            mipmap > 1u) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        std::uint32_t bytes_per_pixel = 0;
        VkFormat format = VK_FORMAT_UNDEFINED;
        if (!valid_image_format(color_space, pixel_format,
                                bytes_per_pixel, format)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::uint64_t row_bytes =
            static_cast<std::uint64_t>(width) * bytes_per_pixel;
        if (row_bytes > std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (pitch == 0) {
            pitch = static_cast<std::uint32_t>(row_bytes);
        }
        if (pitch < row_bytes) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        auto image = std::make_unique<libliui_core_image>();
        image->renderer = canvas->renderer;
        image->generation = canvas->renderer->generation();
        image->width = width;
        image->height = height;
        image->color_space = color_space;
        try {
            image->id = canvas->renderer->create_texture_ex(
                width, height, format,
                filter == LIBLIUI_CORE_IMAGE_FILTER_LINEAR,
                static_cast<libliui::gfx::WrapMode>(wrap), mipmap != 0);
            if (mipmap != 0) {
                upload_mipmap_chain(canvas->renderer, image->id, pixels,
                                    width, height, pitch, pixel_format);
            } else {
                canvas->renderer->upload(image->id, 0, 0, width, height,
                                         pixels, pitch);
            }
            *out_image = image.release();
            return LIBLIUI_RESULT_OK;
        } catch (const std::bad_alloc &) {
            if (image->id != 0) {
                canvas->renderer->destroy_texture(image->id);
            }
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        } catch (...) {
            if (image->id != 0) {
                canvas->renderer->destroy_texture(image->id);
            }
            return LIBLIUI_RESULT_INTERNAL;
        }
    }
} // namespace

extern "C" libliui_result
libliui_core_image_create(libliui_core_canvas *canvas, std::uint32_t width,
                          std::uint32_t height, const std::uint8_t *pixels,
                          std::uint32_t pitch,
                          libliui_core_image_filter filter,
                          libliui_core_image **out_image) {
    return create_image_impl(
        canvas, width, height, pixels, pitch, filter,
        LIBLIUI_CORE_COLOR_SPACE_SRGB,
        LIBLIUI_CORE_PIXEL_FORMAT_RGBA8_UNORM,
        LIBLIUI_CORE_IMAGE_WRAP_CLAMP_TO_EDGE, 0, out_image);
}

extern "C" libliui_result
libliui_core_image_create_ex(libliui_core_canvas *canvas,
                             const libliui_core_image_desc *desc,
                             libliui_core_image **out_image) {
    constexpr std::size_t kDescBaseSize =
        offsetof(libliui_core_image_desc, wrap);
    constexpr std::size_t kDescWrapSize = kDescBaseSize + sizeof(desc->wrap);
    if (desc == nullptr || out_image == nullptr ||
        desc->struct_size < kDescBaseSize) {
        if (out_image != nullptr) {
            *out_image = nullptr;
        }
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::uint32_t wrap =
        desc->struct_size >= kDescWrapSize
            ? desc->wrap
            : LIBLIUI_CORE_IMAGE_WRAP_CLAMP_TO_EDGE;
    const std::uint32_t mipmap =
        desc->struct_size >= sizeof(*desc) ? desc->mipmap : 0u;
    return create_image_impl(
        canvas, desc->width, desc->height, desc->pixels, desc->pitch,
        static_cast<libliui_core_image_filter>(desc->filter),
        desc->color_space, desc->pixel_format, wrap, mipmap,
        out_image);
}

extern "C" void libliui_core_image_destroy(libliui_core_image *image) {
    if (image == nullptr) {
        return;
    }
    if (image->renderer != nullptr && image->id != 0 &&
        image->generation == image->renderer->generation()) {
        // The frame callback may drop an image before the renderer submits the
        // draw that references its texture.
        image->renderer->defer_destroy_texture(image->id);
    }
    delete image;
}

extern "C" libliui_result
libliui_core_image_get_size(const libliui_core_image *image,
                            std::uint32_t *out_width,
                            std::uint32_t *out_height) {
    if (image == nullptr || out_width == nullptr || out_height == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_width = image->width;
    *out_height = image->height;
    return LIBLIUI_RESULT_OK;
}
