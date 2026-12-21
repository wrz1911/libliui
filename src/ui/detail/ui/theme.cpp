// Generic libliui theme layer derived from Lyren's ui/theme API;
// Lyren is Copyright (c) 2026 huxint, MIT (source commit f1760fbb8da774f95e0cb39ff081160d7a2abad6).
// Music-specific fields, TOML loading, six palettes and cover/lyrics theming were removed.

#include "ui/theme.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <ranges>

namespace libliui::ui {

namespace {

constexpr Color rgb(unsigned value) {
    return {
        static_cast<float>((value >> 16) & 0xffu) / 255.0f,
        static_cast<float>((value >> 8) & 0xffu) / 255.0f,
        static_cast<float>(value & 0xffu) / 255.0f,
        1.0f,
    };
}

} // namespace

std::optional<Color> parse_color(std::string_view s) {
    if (s.empty() || s[0] != '#') {
        return std::nullopt;
    }
    s.remove_prefix(1);
    auto hex = [&](std::size_t i, std::size_t n) {
        unsigned value = 0;
        const auto parsed = std::from_chars(s.data() + i, s.data() + i + n, value, 16);
        return parsed.ec == std::errc{} && parsed.ptr == s.data() + i + n ? static_cast<int>(value) : -1;
    };
    std::array components = {0, 0, 0, 255};
    if (s.size() == 3) {
        for (int i = 0; i < 3; ++i) {
            components[static_cast<std::size_t>(i)] = hex(static_cast<std::size_t>(i), 1) * 17;
        }
    } else if (s.size() == 6 || s.size() == 8) {
        for (std::size_t i = 0; i < s.size() / 2; ++i) {
            components[i] = hex(i * 2, 2);
        }
    } else {
        return std::nullopt;
    }
    if (std::ranges::any_of(components, [](int value) {
            return value < 0;
        })) {
        return std::nullopt;
    }
    return Color{
        components[0] / 255.0f,
        components[1] / 255.0f,
        components[2] / 255.0f,
        components[3] / 255.0f,
    };
}

Color hsl(float h, float s, float l) {
    h -= std::floor(h);
    auto f = [&](float n) {
        const float k = std::fmod(n + h * 12.0f, 12.0f);
        return l - s * std::min(l, 1.0f - l) * std::max(-1.0f, std::min({k - 3.0f, 9.0f - k, 1.0f}));
    };
    return {f(0.0f), f(8.0f), f(4.0f), 1.0f};
}

Theme Theme::light() {
    Theme theme;
    theme.dark = false;
    theme.bg = rgb(0xededf2);
    theme.surface = rgb(0xfafafc);
    theme.elevated = rgb(0xffffff);
    theme.border = rgb(0xdfdfe8);
    theme.text = rgb(0x141419);
    theme.text_dim = rgb(0x666674);
    theme.accent = rgb(0xc4323b);
    theme.danger = rgb(0xd1293d);
    theme.shadow = Color{0.08f, 0.08f, 0.14f, 0.16f};
    theme.hover = theme.text.with_alpha(0.05f);
    theme.press = theme.text.with_alpha(0.09f);
    theme.font_size = 14.0f;
    theme.radius = 10.0f;
    theme.motion = 1.0f;
    theme.focus_ring = theme.accent.with_alpha(0.85f);
    theme.wood = rgb(0x2e7d4f);
    theme.fire = rgb(0xb32a20);
    theme.earth = rgb(0x7a4420);
    theme.metal = rgb(0x8a6a00);
    theme.water = rgb(0x245a9c);
    return theme;
}

Theme Theme::dark_theme() {
    Theme theme;
    theme.dark = true;
    theme.bg = rgb(0x08080a);
    theme.surface = rgb(0x111114);
    theme.elevated = rgb(0x1a1a1f);
    theme.border = rgb(0x26262e);
    theme.text = rgb(0xf5f5f7);
    theme.text_dim = rgb(0x8e8e98);
    theme.accent = rgb(0xe4e4ea);
    theme.danger = rgb(0xef5b60);
    theme.shadow = Color{0.0f, 0.0f, 0.0f, 0.58f};
    theme.hover = theme.text.with_alpha(0.07f);
    theme.press = theme.text.with_alpha(0.12f);
    theme.font_size = 14.0f;
    theme.radius = 10.0f;
    theme.motion = 1.0f;
    theme.focus_ring = theme.accent.with_alpha(0.85f);
    theme.wood = rgb(0x6ee7a0);
    theme.fire = rgb(0xfca5a5);
    theme.earth = rgb(0xe8b58e);
    theme.metal = rgb(0xfde047);
    theme.water = rgb(0x93c5fd);
    return theme;
}

Theme high_contrast_theme(Theme theme) {
    if (theme.high_contrast) {
        return theme;
    }
    theme.high_contrast = true;
    theme.contrast_boost = std::max(theme.contrast_boost, 1.75f);
    theme.text_dim = theme.text_dim.mix(theme.text, 0.45f);
    theme.border = theme.border.mix(theme.text, 0.35f);
    theme.hover = theme.text.with_alpha(theme.dark ? 0.12f : 0.08f);
    theme.press = theme.text.with_alpha(theme.dark ? 0.20f : 0.14f);
    theme.focus_ring.a = 1.0f;
    theme.wood = theme.wood.mix(theme.text, 0.18f);
    theme.fire = theme.fire.mix(theme.text, 0.18f);
    theme.earth = theme.earth.mix(theme.text, 0.18f);
    theme.metal = theme.metal.mix(theme.text, 0.18f);
    theme.water = theme.water.mix(theme.text, 0.18f);
    theme.focus_ring_width = std::max(theme.focus_ring_width, 2.5f);
    return theme;
}

Theme Theme::mix(const Theme &other, float k) const {
    if (k <= 0.0f) {
        return *this;
    }
    if (k >= 1.0f) {
        return other;
    }
    Theme theme = *this;
    for (auto member : {&Theme::bg, &Theme::surface, &Theme::elevated, &Theme::border,
                        &Theme::text, &Theme::text_dim, &Theme::accent, &Theme::danger,
                        &Theme::wood, &Theme::fire, &Theme::earth, &Theme::metal,
                        &Theme::water}) {
        theme.*member = (this->*member).mix_oklab(other.*member, k);
    }
    for (auto member : {&Theme::hover, &Theme::press, &Theme::shadow, &Theme::focus_ring}) {
        theme.*member = (this->*member).mix(other.*member, k);
    }
    theme.dark = k < 0.5f ? dark : other.dark;
    theme.high_contrast = k < 0.5f ? high_contrast : other.high_contrast;
    theme.contrast_boost = std::lerp(contrast_boost, other.contrast_boost, k);
    for (const auto &[name, color] : other.custom_colors) {
        if (auto it = theme.custom_colors.find(name);
            it != theme.custom_colors.end()) {
            it->second = it->second.mix(color, k);
        } else {
            theme.custom_colors.emplace(name, color);
        }
    }
    return theme;
}

} // namespace libliui::ui
