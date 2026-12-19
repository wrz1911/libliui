// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: optional PNG-only module using libpng's simplified
// memory API; the C ABI, C++ wrapper, ownership rules and error mapping are
// this project's own. See NOTICE.md, docs/PROVENANCE.md and
// licenses/lyren-MIT.txt.

#include "libliui/image/image.h"

#include <png.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <new>
#include <span>
#include <utility>
#include <vector>

#if defined(__AVX2__)
#include <immintrin.h>
#endif

struct libliui_image {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;
};

namespace {

constexpr std::uint32_t max_image_dim = 8192;
constexpr std::uint64_t max_image_pixels = 32ull << 20;

bool valid_dimensions(std::uint32_t width, std::uint32_t height) noexcept {
    return width > 0 && height > 0 && width <= max_image_dim &&
           height <= max_image_dim &&
           static_cast<std::uint64_t>(width) * height <= max_image_pixels;
}

void premultiply_rgba(std::span<std::uint8_t> rgba) noexcept {
    std::size_t index = 0;
#if defined(__AVX2__)
    const __m128i alpha_mask = _mm_setr_epi8(
        3, 3, 3, 3, 7, 7, 7, 7, 11, 11, 11, 11, 15, 15, 15, 15);
    const __m128i alpha_blend = _mm_setr_epi8(
        0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1);
    for (; index + 16 <= rgba.size(); index += 16) {
        __m128i pixels = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(rgba.data() + index));
        const __m128i alphas = _mm_shuffle_epi8(pixels, alpha_mask);
        const __m256i alpha16 = _mm256_cvtepu8_epi16(alphas);
        const __m256i channel16 = _mm256_cvtepu8_epi16(pixels);
        __m256i product = _mm256_add_epi16(
            _mm256_mullo_epi16(channel16, alpha16),
            _mm256_set1_epi16(128));
        product = _mm256_add_epi16(
            product, _mm256_srli_epi16(product, 8));
        product = _mm256_srli_epi16(product, 8);
        const __m128i low = _mm256_castsi256_si128(product);
        const __m128i high = _mm256_extracti128_si256(product, 1);
        __m128i packed = _mm_packus_epi16(low, high);
        packed = _mm_blendv_epi8(packed, pixels, alpha_blend);
        _mm_storeu_si128(
            reinterpret_cast<__m128i *>(rgba.data() + index), packed);
    }
#endif
    for (; index + 3 < rgba.size(); index += 4) {
        const std::uint32_t alpha = rgba[index + 3];
        const std::uint32_t t0 =
            rgba[index + 0] * alpha + 128u;
        const std::uint32_t t1 =
            rgba[index + 1] * alpha + 128u;
        const std::uint32_t t2 =
            rgba[index + 2] * alpha + 128u;
        rgba[index + 0] = static_cast<std::uint8_t>(
            (t0 + (t0 >> 8)) >> 8);
        rgba[index + 1] = static_cast<std::uint8_t>(
            (t1 + (t1 >> 8)) >> 8);
        rgba[index + 2] = static_cast<std::uint8_t>(
            (t2 + (t2 >> 8)) >> 8);
    }
}

void unpremultiply_rgba(std::span<std::uint8_t> rgba) noexcept {
    static constexpr auto recip = [] {
        std::array<std::uint32_t, 256> table{};
        table[0] = 1u << 16;
        table[255] = 1u << 16;
        for (std::uint32_t alpha = 1; alpha < 255; ++alpha) {
            table[alpha] = ((255u << 16) + alpha - 1) / alpha;
        }
        return table;
    }();
    std::size_t index = 0;
#if defined(__AVX2__)
    const __m128i alpha_index_mask = _mm_setr_epi8(
        3, 7, 11, 15, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1);
    const __m128i alpha_blend = _mm_setr_epi8(
        0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1);
    for (; index + 16 <= rgba.size(); index += 16) {
        const __m128i pixels = _mm_loadu_si128(
            reinterpret_cast<const __m128i *>(rgba.data() + index));
        const __m128i alpha_bytes =
            _mm_shuffle_epi8(pixels, alpha_index_mask);
        const __m128i alpha_indices = _mm_cvtepu8_epi32(alpha_bytes);
        const __m128i factors = _mm_i32gather_epi32(
            reinterpret_cast<const int *>(recip.data()),
            alpha_indices, 4);
        const __m128i factors01 =
            _mm_unpacklo_epi32(factors, factors);
        const __m128i factors23 =
            _mm_unpackhi_epi32(factors, factors);
        const __m256i factors0 = _mm256_set_m128i(
            _mm_unpackhi_epi32(factors01, factors01),
            _mm_unpacklo_epi32(factors01, factors01));
        const __m256i factors1 = _mm256_set_m128i(
            _mm_unpackhi_epi32(factors23, factors23),
            _mm_unpacklo_epi32(factors23, factors23));
        const __m256i channels0 = _mm256_cvtepu8_epi32(pixels);
        const __m256i channels1 = _mm256_cvtepu8_epi32(
            _mm_srli_si128(pixels, 8));
        const auto scale = [](__m256i channels, __m256i scale_factors) {
            __m256i product =
                _mm256_mullo_epi32(channels, scale_factors);
            product =
                _mm256_add_epi32(product, _mm256_set1_epi32(0x8000));
            product = _mm256_srli_epi32(product, 16);
            return _mm256_min_epu32(
                product, _mm256_set1_epi32(255));
        };
        const auto pack8 = [](__m256i values) {
            const __m128i low = _mm256_castsi256_si128(values);
            const __m128i high = _mm256_extracti128_si256(values, 1);
            const __m128i packed16 = _mm_packus_epi32(low, high);
            return _mm_packus_epi16(packed16, packed16);
        };
        __m128i result = _mm_unpacklo_epi64(
            pack8(scale(channels0, factors0)),
            pack8(scale(channels1, factors1)));
        result = _mm_blendv_epi8(result, pixels, alpha_blend);
        _mm_storeu_si128(
            reinterpret_cast<__m128i *>(rgba.data() + index), result);
    }
#endif
    for (; index + 3 < rgba.size(); index += 4) {
        const std::uint32_t alpha = rgba[index + 3];
        const std::uint32_t factor = recip[alpha];
        rgba[index + 0] = static_cast<std::uint8_t>(
            std::min<std::uint32_t>(
                255u, (rgba[index + 0] * factor + 0x8000u) >> 16));
        rgba[index + 1] = static_cast<std::uint8_t>(
            std::min<std::uint32_t>(
                255u, (rgba[index + 1] * factor + 0x8000u) >> 16));
        rgba[index + 2] = static_cast<std::uint8_t>(
            std::min<std::uint32_t>(
                255u, (rgba[index + 2] * factor + 0x8000u) >> 16));
    }
}

bool is_png(std::span<const std::uint8_t> data) noexcept {
    static constexpr std::array<std::uint8_t, 8> signature{
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    return data.size() >= signature.size() &&
           std::equal(signature.begin(), signature.end(), data.begin());
}

} // namespace

extern "C" const char *
libliui_image_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported image format";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal image error";
    }
    return "unknown image error";
}

extern "C" libliui_result
libliui_image_decode_png(const void *data,
                         uint32_t length,
                         libliui_image **out_image) {
    if (out_image == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_image = nullptr;
    if (data == nullptr || length == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::span<const std::uint8_t> bytes(
        static_cast<const std::uint8_t *>(data), length);
    if (!is_png(bytes)) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }

    png_image image{};
    image.opaque = nullptr;
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&image, bytes.data(), bytes.size())) {
        png_image_free(&image);
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!valid_dimensions(image.width, image.height)) {
        png_image_free(&image);
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::uint32_t width = image.width;
    const std::uint32_t height = image.height;
    image.format = PNG_FORMAT_RGBA;
    const std::size_t byte_count = PNG_IMAGE_SIZE(image);
    std::vector<std::uint8_t> pixels;
    try {
        pixels.resize(byte_count);
    } catch (const std::bad_alloc &) {
        png_image_free(&image);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    if (!png_image_finish_read(&image, nullptr, pixels.data(), 0, nullptr)) {
        png_image_free(&image);
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    png_image_free(&image);
    premultiply_rgba(pixels);

    auto *result = new (std::nothrow) libliui_image{};
    if (result == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    result->width = width;
    result->height = height;
    result->pixels = std::move(pixels);
    *out_image = result;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_image_create(uint32_t width,
                     uint32_t height,
                     const uint8_t *premultiplied_rgba,
                     uint32_t length,
                     libliui_image **out_image) {
    if (out_image == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_image = nullptr;
    if (!valid_dimensions(width, height) || premultiplied_rgba == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::uint64_t expected =
        static_cast<std::uint64_t>(width) * height * 4ull;
    if (length != expected) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    auto *result = new (std::nothrow) libliui_image{};
    if (result == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    result->width = width;
    result->height = height;
    try {
        result->pixels.assign(premultiplied_rgba,
                              premultiplied_rgba + length);
    } catch (const std::bad_alloc &) {
        delete result;
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    *out_image = result;
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_image_destroy(libliui_image *image) {
    delete image;
}

extern "C" uint32_t
libliui_image_width(const libliui_image *image) {
    return image != nullptr ? image->width : 0;
}

extern "C" uint32_t
libliui_image_height(const libliui_image *image) {
    return image != nullptr ? image->height : 0;
}

extern "C" const uint8_t *
libliui_image_pixels(const libliui_image *image) {
    return image != nullptr ? image->pixels.data() : nullptr;
}

extern "C" libliui_result
libliui_image_encode_png(const libliui_image *image,
                         libliui_image_buffer *out_buffer) {
    if (image == nullptr || out_buffer == nullptr ||
        out_buffer->struct_size < sizeof(*out_buffer)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (out_buffer->data != nullptr || out_buffer->length != 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!valid_dimensions(image->width, image->height)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::vector<std::uint8_t> straight = image->pixels;
    unpremultiply_rgba(straight);

    png_image png{};
    png.opaque = nullptr;
    png.version = PNG_IMAGE_VERSION;
    png.width = image->width;
    png.height = image->height;
    png.format = PNG_FORMAT_RGBA;
    png_alloc_size_t byte_count = 0;
    if (!png_image_write_to_memory(&png, nullptr, &byte_count, 0,
                                   straight.data(), 0, nullptr)) {
        png_image_free(&png);
        return LIBLIUI_RESULT_INTERNAL;
    }
    if (byte_count == 0 ||
        byte_count > std::numeric_limits<std::uint32_t>::max()) {
        png_image_free(&png);
        return LIBLIUI_RESULT_INTERNAL;
    }
    void *encoded = std::malloc(static_cast<std::size_t>(byte_count));
    if (encoded == nullptr) {
        png_image_free(&png);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    png_alloc_size_t written = byte_count;
    if (!png_image_write_to_memory(&png, encoded, &written, 0,
                                   straight.data(), 0, nullptr)) {
        std::free(encoded);
        png_image_free(&png);
        return LIBLIUI_RESULT_INTERNAL;
    }
    png_image_free(&png);
    out_buffer->data = encoded;
    out_buffer->length = static_cast<std::uint32_t>(written);
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_image_buffer_destroy(libliui_image_buffer *buffer) {
    if (buffer == nullptr) {
        return;
    }
    std::free(buffer->data);
    buffer->data = nullptr;
    buffer->length = 0;
}
