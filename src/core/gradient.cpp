#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <new>
#include <vector>

#include "gfx/color.hpp"
#include "gradient_internal.hpp"
#include "libliui/core/gradient.h"

namespace {
    // Must match the row selection in shaders/ui.frag. Row 0 stores
    // working-space premultiplied colors for k_working_linear; row 1 stores
    // premultiplied sRGB colors for the non-working compatibility path.
    constexpr uint32_t kLutWidth = 2049;
    constexpr uint32_t kLutRows = 2;

    struct Sample {
        float offset = 0.0f;
        std::array<float, 4> srgb{};
        std::array<float, 4> working{};
    };

    bool valid_canvas(const libliui_core_canvas *canvas) {
        return canvas != nullptr && canvas->active &&
               canvas->painter != nullptr && canvas->renderer != nullptr;
    }

    bool valid_color(libliui_color color) {
        return std::isfinite(color.r) && std::isfinite(color.g) &&
               std::isfinite(color.b) && std::isfinite(color.a);
    }

    std::array<float, 4> lerp_color(const std::array<float, 4> &a,
                                    const std::array<float, 4> &b,
                                    float t) {
        return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t,
                a[2] + (b[2] - a[2]) * t, a[3] + (b[3] - a[3]) * t};
    }

    Sample make_sample(const libliui_core_gradient_stop &stop) {
        const float alpha = stop.color.a;
        Sample sample;
        sample.offset = stop.offset;
        sample.srgb = {stop.color.r * alpha, stop.color.g * alpha,
                       stop.color.b * alpha, alpha};
        const auto working =
            libliui::gfx::working_from_srgb(
                {stop.color.r, stop.color.g, stop.color.b});
        if (std::abs(alpha) > 1.0e-5f) {
            sample.working = {working[0] * alpha, working[1] * alpha,
                              working[2] * alpha, alpha};
        } else {
            sample.working = {0.0f, 0.0f, 0.0f, alpha};
        }
        return sample;
    }

    std::array<float, 4> evaluate(const std::vector<Sample> &samples,
                                  float t, bool working) {
        if (t <= samples.front().offset) {
            return working ? samples.front().working : samples.front().srgb;
        }
        if (t >= samples.back().offset) {
            return working ? samples.back().working : samples.back().srgb;
        }
        for (std::size_t i = 0; i + 1 < samples.size(); ++i) {
            const Sample &a = samples[i];
            const Sample &b = samples[i + 1];
            if (t > b.offset) {
                continue;
            }
            if (!(b.offset > a.offset)) {
                return working ? b.working : b.srgb;
            }
            const float f =
                std::clamp((t - a.offset) / (b.offset - a.offset), 0.0f, 1.0f);
            return lerp_color(working ? a.working : a.srgb,
                              working ? b.working : b.srgb, f);
        }
        return working ? samples.back().working : samples.back().srgb;
    }

    std::vector<std::uint16_t> make_lut(const std::vector<Sample> &samples) {
        std::vector<std::uint16_t> pixels(
            static_cast<std::size_t>(kLutWidth) * kLutRows * 4u);
        for (uint32_t i = 0; i < kLutWidth; ++i) {
            const float t =
                static_cast<float>(i) / static_cast<float>(kLutWidth - 1u);
            const auto working = evaluate(samples, t, true);
            const auto srgb = evaluate(samples, t, false);
            const std::size_t base = static_cast<std::size_t>(i) * 4u;
            for (std::size_t c = 0; c < 4; ++c) {
                pixels[base + c] =
                    libliui::gfx::float_to_half(working[c]);
                pixels[base + static_cast<std::size_t>(kLutWidth) * 4u + c] =
                    libliui::gfx::float_to_half(srgb[c]);
            }
        }
        return pixels;
    }
} // namespace

extern "C" libliui_result
libliui_core_gradient_create(libliui_core_canvas *canvas,
                             const libliui_core_gradient_desc *desc,
                             libliui_core_gradient **out_gradient) {
    if (out_gradient == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_gradient = nullptr;
    if (!valid_canvas(canvas) || desc == nullptr ||
        desc->struct_size < sizeof(libliui_core_gradient_desc) ||
        desc->stops == nullptr || desc->stop_count < 2) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (uint32_t i = 0; i < desc->stop_count; ++i) {
        const auto &stop = desc->stops[i];
        if (!std::isfinite(stop.offset) || stop.offset < 0.0f ||
            stop.offset > 1.0f || !valid_color(stop.color)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    try {
        std::vector<Sample> samples;
        samples.reserve(desc->stop_count);
        for (uint32_t i = 0; i < desc->stop_count; ++i) {
            samples.push_back(make_sample(desc->stops[i]));
        }
        std::stable_sort(samples.begin(), samples.end(),
                         [](const Sample &a, const Sample &b) {
                             return a.offset < b.offset;
                         });
        const auto lut = make_lut(samples);
        auto gradient = std::make_unique<libliui_core_gradient>();
        gradient->renderer = canvas->renderer;
        gradient->generation = canvas->renderer->generation();
        gradient->texture = canvas->renderer->create_texture(
            kLutWidth, kLutRows, VK_FORMAT_R16G16B16A16_SFLOAT, true);
        gradient->texture_ready = true;
        try {
            canvas->renderer->upload(gradient->texture, 0, 0, kLutWidth,
                                     kLutRows, lut.data(), kLutWidth * 8u);
        } catch (...) {
            canvas->renderer->destroy_texture(gradient->texture);
            throw;
        }
        *out_gradient = gradient.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_core_gradient_destroy(libliui_core_gradient *gradient) {
    if (gradient == nullptr) {
        return;
    }
    if (gradient->renderer != nullptr && gradient->texture_ready &&
        gradient->generation == gradient->renderer->generation()) {
        // The frame callback may drop a gradient before the renderer submits
        // the draw that uses its LUT. Keep the texture alive through that
        // submission; destroy_texture already handles in-flight frames.
        gradient->renderer->defer_destroy_texture(gradient->texture);
    }
    delete gradient;
}
