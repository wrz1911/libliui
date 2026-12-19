// Color-space helpers shared by the renderer and screenshot conversion.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace libliui::gfx {

    enum class OutputColorSpace : std::uint32_t {
        srgb = 0,
        scrgb_linear = 1,
        bt2100_pq = 2,
        display_p3 = 3,
        linear_working = 4, // internal intermediate pass: no output encoding
    };

    enum class SourceColorSpace : std::uint32_t {
        srgb = 0,
        scrgb_linear = 1,
        bt2100_pq = 2,
        display_p3 = 3,
        linear_bt2020 = 4,
    };

    inline constexpr float sdr_reference_white_nits = 203.0f;
    inline constexpr float scrgb_reference_divisor = 80.0f;
    inline constexpr float scrgb_sdr_white = sdr_reference_white_nits /
                                             scrgb_reference_divisor;

    inline float finite_or_zero(float value) noexcept {
        return std::isfinite(value) ? value : 0.0f;
    }

    inline float half_to_float(std::uint16_t value) noexcept {
        const std::uint32_t sign =
            (static_cast<std::uint32_t>(value) & 0x8000u) << 16;
        int exponent =
            static_cast<int>((value >> 10) & 0x1Fu);
        std::uint32_t mantissa = value & 0x3FFu;
        std::uint32_t bits = 0;
        if (exponent == 0) {
            if (mantissa == 0) {
                bits = sign;
            } else {
                exponent = 1;
                while ((mantissa & 0x400u) == 0) {
                    mantissa <<= 1;
                    --exponent;
                }
                mantissa &= 0x3FFu;
                bits = sign |
                       (static_cast<std::uint32_t>(exponent + 127 - 15)
                        << 23) |
                       (mantissa << 13);
            }
        } else if (exponent == 31) {
            bits = sign | 0x7F800000u | (mantissa << 13);
        } else {
            bits = sign |
                   (static_cast<std::uint32_t>(exponent + 127 - 15)
                    << 23) |
                   (mantissa << 13);
        }
        float result = 0.0f;
        std::memcpy(&result, &bits, sizeof(result));
        return result;
    }

    inline std::uint16_t float_to_half(float value) noexcept {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        const std::uint16_t sign =
            static_cast<std::uint16_t>((bits >> 16) & 0x8000u);
        const std::uint32_t exponent = (bits >> 23) & 0xFFu;
        std::uint32_t mantissa = bits & 0x7FFFFFu;
        if (exponent == 0xFFu) {
            return static_cast<std::uint16_t>(
                sign | 0x7C00u | (mantissa != 0 ? 0x0200u : 0u));
        }
        int half_exponent = static_cast<int>(exponent) - 127 + 15;
        if (half_exponent >= 31) {
            return static_cast<std::uint16_t>(sign | 0x7C00u);
        }
        if (half_exponent <= 0) {
            if (half_exponent < -10) {
                return sign;
            }
            mantissa |= 0x800000u;
            const std::uint32_t shift =
                static_cast<std::uint32_t>(14 - half_exponent);
            const std::uint32_t half_mantissa =
                (mantissa + (1u << (shift - 1u))) >> shift;
            return static_cast<std::uint16_t>(sign | half_mantissa);
        }
        std::uint32_t rounded = mantissa + 0x1000u;
        if ((rounded & 0x800000u) != 0u) {
            rounded = 0;
            ++half_exponent;
            if (half_exponent >= 31) {
                return static_cast<std::uint16_t>(sign | 0x7C00u);
            }
        }
        return static_cast<std::uint16_t>(
            sign | (static_cast<std::uint32_t>(half_exponent) << 10) |
            (rounded >> 13));
    }

    inline float srgb_decode_component(float component) noexcept {
        component = std::clamp(finite_or_zero(component), 0.0f, 1.0f);
        return component <= 0.04045f
                   ? component / 12.92f
                   : std::pow((component + 0.055f) / 1.055f, 2.4f);
    }

    inline float srgb_encode_component(float linear) noexcept {
        linear = std::clamp(finite_or_zero(linear), 0.0f, 1.0f);
        return linear <= 0.0031308f
                   ? linear * 12.92f
                   : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
    }

    inline std::array<float, 3> srgb_to_linear(
        const std::array<float, 3> &rgb) noexcept {
        return {srgb_decode_component(rgb[0]),
                srgb_decode_component(rgb[1]),
                srgb_decode_component(rgb[2])};
    }

    inline std::array<float, 3> linear_to_srgb(
        const std::array<float, 3> &rgb) noexcept {
        return {srgb_encode_component(rgb[0]),
                srgb_encode_component(rgb[1]),
                srgb_encode_component(rgb[2])};
    }

    inline std::array<float, 3> linear_srgb_to_bt2020(
        const std::array<float, 3> &rgb) noexcept {
        return {
            0.6274039f * rgb[0] + 0.3292830f * rgb[1] +
                0.0433131f * rgb[2],
            0.0690973f * rgb[0] + 0.9195404f * rgb[1] +
                0.0113623f * rgb[2],
            0.0163914f * rgb[0] + 0.0880133f * rgb[1] +
                0.8955953f * rgb[2],
        };
    }

    inline std::array<float, 3> linear_bt2020_to_srgb(
        const std::array<float, 3> &rgb) noexcept {
        return {
            1.6604910f * rgb[0] - 0.5876411f * rgb[1] -
                0.0728499f * rgb[2],
            -0.1245505f * rgb[0] + 1.1328999f * rgb[1] -
                0.0083494f * rgb[2],
            -0.0181508f * rgb[0] - 0.1005789f * rgb[1] +
                1.1187297f * rgb[2],
        };
    }

    inline std::array<float, 3> linear_srgb_to_display_p3(
        const std::array<float, 3> &rgb) noexcept {
        return {
            0.8224620f * rgb[0] + 0.1775380f * rgb[1],
            0.0331942f * rgb[0] + 0.9668058f * rgb[1],
            0.0170826f * rgb[0] + 0.0723974f * rgb[1] +
                0.9105199f * rgb[2],
        };
    }

    inline std::array<float, 3> linear_display_p3_to_srgb(
        const std::array<float, 3> &rgb) noexcept {
        return {
            1.2249402f * rgb[0] - 0.2249402f * rgb[1],
            -0.0420569f * rgb[0] + 1.0420570f * rgb[1],
            -0.0196376f * rgb[0] - 0.0786360f * rgb[1] +
                1.0982736f * rgb[2],
        };
    }

    inline std::array<float, 3> linear_bt2020_to_display_p3(
        const std::array<float, 3> &rgb) noexcept {
        return {
            1.3435783f * rgb[0] - 0.2821797f * rgb[1] -
                0.0613986f * rgb[2],
            -0.0652975f * rgb[0] + 1.0757879f * rgb[1] -
                0.0104905f * rgb[2],
            0.0028218f * rgb[0] - 0.0195985f * rgb[1] +
                1.0167767f * rgb[2],
        };
    }

    inline float pq_encode_component(float linear) noexcept {
        linear = std::max(finite_or_zero(linear), 0.0f);
        constexpr float m1 = 0.1593017578125f;
        constexpr float m2 = 78.84375f;
        constexpr float c1 = 0.8359375f;
        constexpr float c2 = 18.8515625f;
        constexpr float c3 = 18.6875f;
        const float powered = std::pow(linear, m1);
        return std::pow((c1 + c2 * powered) / (1.0f + c3 * powered),
                        m2);
    }

    inline float pq_decode_component(float encoded) noexcept {
        encoded = std::clamp(finite_or_zero(encoded), 0.0f, 1.0f);
        constexpr float m1 = 0.1593017578125f;
        constexpr float m2 = 78.84375f;
        constexpr float c1 = 0.8359375f;
        constexpr float c2 = 18.8515625f;
        constexpr float c3 = 18.6875f;
        const float powered = std::pow(encoded, 1.0f / m2);
        if (powered <= c1) {
            return 0.0f;
        }
        const float numerator = powered - c1;
        const float denominator = c2 - c3 * powered;
        if (denominator <= 0.0f) {
            return 0.0f;
        }
        return std::pow(numerator / denominator, 1.0f / m1);
    }

    inline std::array<float, 3> encode_output_color(
        const std::array<float, 3> &straight_srgb,
        OutputColorSpace color_space) noexcept {
        if (color_space == OutputColorSpace::srgb) {
            return straight_srgb;
        }
        const std::array<float, 3> linear = srgb_to_linear(straight_srgb);
        switch (color_space) {
        case OutputColorSpace::scrgb_linear:
            return {linear[0] * scrgb_sdr_white,
                    linear[1] * scrgb_sdr_white,
                    linear[2] * scrgb_sdr_white};
        case OutputColorSpace::bt2100_pq: {
            const std::array<float, 3> bt2020 =
                linear_srgb_to_bt2020(linear);
            const float scale =
                sdr_reference_white_nits / 10000.0f;
            return {pq_encode_component(bt2020[0] * scale),
                    pq_encode_component(bt2020[1] * scale),
                    pq_encode_component(bt2020[2] * scale)};
        }
        case OutputColorSpace::display_p3: {
            const std::array<float, 3> p3 =
                linear_srgb_to_display_p3(linear);
            return {std::pow(std::max(p3[0], 0.0f), 1.0f / 2.2f),
                    std::pow(std::max(p3[1], 0.0f), 1.0f / 2.2f),
                    std::pow(std::max(p3[2], 0.0f), 1.0f / 2.2f)};
        }
        case OutputColorSpace::srgb:
            break;
        case OutputColorSpace::linear_working:
            return straight_srgb;
        }
        return straight_srgb;
    }

    inline std::array<float, 3> decode_output_color(
        const std::array<float, 3> &encoded,
        OutputColorSpace color_space) noexcept {
        if (color_space == OutputColorSpace::srgb) {
            return encoded;
        }
        if (color_space == OutputColorSpace::linear_working) {
            return linear_to_srgb(
                linear_bt2020_to_srgb(encoded));
        }
        std::array<float, 3> linear{};
        switch (color_space) {
        case OutputColorSpace::scrgb_linear:
            linear = {encoded[0] / scrgb_sdr_white,
                      encoded[1] / scrgb_sdr_white,
                      encoded[2] / scrgb_sdr_white};
            break;
        case OutputColorSpace::bt2100_pq: {
            const float scale = 10000.0f /
                                sdr_reference_white_nits;
            const std::array<float, 3> bt2020{
                pq_decode_component(encoded[0]) * scale,
                pq_decode_component(encoded[1]) * scale,
                pq_decode_component(encoded[2]) * scale};
            linear = linear_bt2020_to_srgb(bt2020);
            break;
        }
        case OutputColorSpace::display_p3: {
            const std::array<float, 3> p3{
                std::pow(std::max(finite_or_zero(encoded[0]), 0.0f),
                         2.2f),
                std::pow(std::max(finite_or_zero(encoded[1]), 0.0f),
                         2.2f),
                std::pow(std::max(finite_or_zero(encoded[2]), 0.0f),
                         2.2f)};
            linear = linear_display_p3_to_srgb(p3);
            break;
        }
        case OutputColorSpace::srgb:
            break;
        case OutputColorSpace::linear_working:
            return linear_to_srgb(
                linear_bt2020_to_srgb(encoded));
        }
        return linear_to_srgb(linear);
    }

    inline std::array<float, 3> working_from_srgb(
        const std::array<float, 3> &srgb) noexcept {
        return linear_srgb_to_bt2020(srgb_to_linear(srgb));
    }

    inline std::array<float, 3> encode_linear_working_color(
        const std::array<float, 3> &linear_bt2020,
        OutputColorSpace color_space) noexcept {
        switch (color_space) {
        case OutputColorSpace::srgb:
            return linear_to_srgb(
                linear_bt2020_to_srgb(linear_bt2020));
        case OutputColorSpace::scrgb_linear: {
            const std::array<float, 3> linear_srgb =
                linear_bt2020_to_srgb(linear_bt2020);
            return {linear_srgb[0] * scrgb_sdr_white,
                    linear_srgb[1] * scrgb_sdr_white,
                    linear_srgb[2] * scrgb_sdr_white};
        }
        case OutputColorSpace::bt2100_pq: {
            const float scale =
                sdr_reference_white_nits / 10000.0f;
            return {pq_encode_component(linear_bt2020[0] * scale),
                    pq_encode_component(linear_bt2020[1] * scale),
                    pq_encode_component(linear_bt2020[2] * scale)};
        }
        case OutputColorSpace::display_p3: {
            const std::array<float, 3> p3 =
                linear_bt2020_to_display_p3(linear_bt2020);
            return {std::pow(std::max(p3[0], 0.0f), 1.0f / 2.2f),
                    std::pow(std::max(p3[1], 0.0f), 1.0f / 2.2f),
                    std::pow(std::max(p3[2], 0.0f), 1.0f / 2.2f)};
        }
        case OutputColorSpace::linear_working:
            return linear_bt2020;
        }
        return linear_bt2020;
    }

    inline float output_luminance_nits(
        const std::array<float, 3> &encoded,
        OutputColorSpace color_space) noexcept {
        switch (color_space) {
        case OutputColorSpace::srgb: {
            const std::array<float, 3> linear = srgb_to_linear(encoded);
            return (0.2126390f * linear[0] + 0.7151687f * linear[1] +
                    0.0721923f * linear[2]) *
                   sdr_reference_white_nits;
        }
        case OutputColorSpace::scrgb_linear:
            return (0.2126390f * encoded[0] + 0.7151687f * encoded[1] +
                    0.0721923f * encoded[2]) *
                   scrgb_reference_divisor;
        case OutputColorSpace::bt2100_pq: {
            const std::array<float, 3> linear{
                pq_decode_component(encoded[0]) * 10000.0f,
                pq_decode_component(encoded[1]) * 10000.0f,
                pq_decode_component(encoded[2]) * 10000.0f};
            return 0.2627002f * linear[0] + 0.6779981f * linear[1] +
                   0.0593017f * linear[2];
        }
        case OutputColorSpace::display_p3: {
            const std::array<float, 3> linear{
                std::pow(std::max(finite_or_zero(encoded[0]), 0.0f),
                         2.2f),
                std::pow(std::max(finite_or_zero(encoded[1]), 0.0f),
                         2.2f),
                std::pow(std::max(finite_or_zero(encoded[2]), 0.0f),
                         2.2f)};
            return (0.2289746f * linear[0] + 0.6917385f * linear[1] +
                    0.0792869f * linear[2]) *
                   sdr_reference_white_nits;
        }
        case OutputColorSpace::linear_working:
            return (0.2627002f * encoded[0] +
                    0.6779981f * encoded[1] +
                    0.0593017f * encoded[2]) *
                   sdr_reference_white_nits;
        }
        return 0.0f;
    }

} // namespace libliui::gfx
