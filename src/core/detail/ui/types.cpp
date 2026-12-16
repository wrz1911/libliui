// libliui canvas colour/text-style types split from Lyren's ui/theme API (MIT, Copyright (c) 2026 huxint).

#include "ui/types.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace libliui::ui {

namespace {

struct Lab {
    float l, a, b;
};

float linear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float gamma(float c) {
    return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f;
}

Lab oklab(Color c) {
    const float r = linear(c.r), g = linear(c.g), b = linear(c.b);
    const float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
    const float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
    const float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
    return {
        0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s,
        1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
        0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s,
    };
}

std::array<float, 3> linear_rgb(Lab c) {
    float l = c.l + 0.3963377774f * c.a + 0.2158037573f * c.b;
    float m = c.l - 0.1055613458f * c.a - 0.0638541728f * c.b;
    float s = c.l - 0.0894841775f * c.a - 1.2914855480f * c.b;
    l = l * l * l;
    m = m * m * m;
    s = s * s * s;
    return {
        4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s,
        -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s,
        -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s,
    };
}

} // namespace

Color Color::mix_oklab(Color other, float t) const {
    if (t <= 0.0f) {
        return *this;
    }
    if (t >= 1.0f) {
        return other;
    }
    const float out_a = std::lerp(a, other.a, t);
    const float u = out_a > 1e-6f ? (other.a * t) / out_a : t;
    const Lab x = oklab(*this), y = oklab(other);
    const auto rgb_lin = linear_rgb({
        std::lerp(x.l, y.l, u),
        std::lerp(x.a, y.a, u),
        std::lerp(x.b, y.b, u),
    });
    return {gamma(std::clamp(rgb_lin[0], 0.0f, 1.0f)),
            gamma(std::clamp(rgb_lin[1], 0.0f, 1.0f)),
            gamma(std::clamp(rgb_lin[2], 0.0f, 1.0f)),
            out_a};
}

float Color::luminance() const {
    return 0.2126f * linear(r) + 0.7152f * linear(g) + 0.0722f * linear(b);
}

} // namespace libliui::ui
