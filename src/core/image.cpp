#include "internal.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>

#include "image_internal.hpp"
#include "libliui/core/image.h"

namespace {
    bool valid_canvas(const libliui_core_canvas *canvas) {
        return canvas != nullptr && canvas->active &&
               canvas->painter != nullptr && canvas->renderer != nullptr;
    }
} // namespace

extern "C" libliui_result
libliui_core_image_create(libliui_core_canvas *canvas, std::uint32_t width,
                          std::uint32_t height, const std::uint8_t *pixels,
                          std::uint32_t pitch,
                          libliui_core_image_filter filter,
                          libliui_core_image **out_image) {
    if (out_image == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_image = nullptr;
    if (!valid_canvas(canvas) || width == 0 || height == 0 ||
        pixels == nullptr ||
        (filter != LIBLIUI_CORE_IMAGE_FILTER_NEAREST &&
         filter != LIBLIUI_CORE_IMAGE_FILTER_LINEAR)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::uint64_t row_bytes = static_cast<std::uint64_t>(width) * 4u;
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
    try {
        image->id = canvas->renderer->create_texture(
            width, height, VK_FORMAT_R8G8B8A8_UNORM,
            filter == LIBLIUI_CORE_IMAGE_FILTER_LINEAR);
        canvas->renderer->upload(image->id, 0, 0, width, height, pixels,
                                 pitch);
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

extern "C" void libliui_core_image_destroy(libliui_core_image *image) {
    if (image == nullptr) {
        return;
    }
    if (image->renderer != nullptr && image->id != 0 &&
        image->generation == image->renderer->generation()) {
        image->renderer->destroy_texture(image->id);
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
