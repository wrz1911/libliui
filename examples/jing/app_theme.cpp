#include "app_theme.hpp"

#include "jing_app_state.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <utility>

#include <libliui/ui/theme_file.hpp>

namespace jing::app {
namespace {

libliui::core::Color hex_color(std::uint32_t rgb, float alpha = 1.0f) {
    const float r = static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(rgb & 0xFFu) / 255.0f;
    return libliui::core::Color{r, g, b, alpha};
}

libliui::ui::Theme put_color(libliui::ui::Theme t,
                             libliui::ui::ThemeColor token,
                             libliui::core::Color c) {
    auto next = t.with_color(token, c);
    return next ? std::move(*next) : std::move(t);
}

libliui::ui::Theme put_custom(libliui::ui::Theme t, std::string_view name,
                              libliui::core::Color c) {
    auto next = t.with_custom_color(name, c);
    return next ? std::move(*next) : std::move(t);
}

libliui::ui::Theme put_metric(libliui::ui::Theme t,
                              libliui::ui::ThemeMetric token, float v) {
    auto next = t.with_metric(token, v);
    return next ? std::move(*next) : std::move(t);
}

libliui::ui::Theme build_jing_theme(bool dark) {
    using libliui::ui::Theme;
    using libliui::ui::ThemeColor;
    using libliui::ui::ThemeMetric;
    using libliui::ui::ThemeKind;
    auto base = Theme::create(dark ? ThemeKind::dark : ThemeKind::light);
    if (!base) base = Theme::create(ThemeKind::light);
    Theme t = std::move(*base);
    if (dark) {
        // 「墨渊 · 青瓷」深色：低饱和冷青墨底 + 清润青瓷 accent，壳层安静退后。
        t = put_color(std::move(t), ThemeColor::bg, hex_color(0x10151A));
        t = put_color(std::move(t), ThemeColor::surface, hex_color(0x161C22));
        t = put_color(std::move(t), ThemeColor::elevated, hex_color(0x1D252D));
        t = put_color(std::move(t), ThemeColor::fill, hex_color(0x232D36));
        t = put_color(std::move(t), ThemeColor::border, hex_color(0x2D3944));
        t = put_color(std::move(t), ThemeColor::line, hex_color(0x222C35));
        t = put_color(std::move(t), ThemeColor::surface_edge, hex_color(0x2A3641));
        t = put_color(std::move(t), ThemeColor::text, hex_color(0xE3E9EE));
        t = put_color(std::move(t), ThemeColor::text_dim, hex_color(0x9CA9B6));
        t = put_color(std::move(t), ThemeColor::faint, hex_color(0x6E7C89));
        t = put_color(std::move(t), ThemeColor::accent, hex_color(0x53BFB3));
        t = put_color(std::move(t), ThemeColor::press, hex_color(0x3FA398));
        t = put_color(std::move(t), ThemeColor::hover, hex_color(0x232F39));
        t = put_color(std::move(t), ThemeColor::on_accent, hex_color(0x0B1F1D));
        t = put_color(std::move(t), ThemeColor::focus_ring, hex_color(0x6FD1C5));
        t = put_color(std::move(t), ThemeColor::danger, hex_color(0xEC756F));
        t = put_color(std::move(t), ThemeColor::water, hex_color(0x5CB6CE));
        t = put_color(std::move(t), ThemeColor::shadow, hex_color(0x000000, 0.40f));
    } else {
        // 「清纸 · 青瓷」浅色：清透冷纸面 + 青碧主色，替代原暖黄底与临时朱橙。
        t = put_color(std::move(t), ThemeColor::bg, hex_color(0xF1F4F6));
        t = put_color(std::move(t), ThemeColor::surface, hex_color(0xF8FAFB));
        t = put_color(std::move(t), ThemeColor::elevated, hex_color(0xFFFFFF));
        t = put_color(std::move(t), ThemeColor::fill, hex_color(0xEDF2F5));
        t = put_color(std::move(t), ThemeColor::border, hex_color(0xDDE5EA));
        t = put_color(std::move(t), ThemeColor::line, hex_color(0xE5ECEF));
        t = put_color(std::move(t), ThemeColor::surface_edge, hex_color(0xE3EAEF));
        t = put_color(std::move(t), ThemeColor::text, hex_color(0x1C252D));
        t = put_color(std::move(t), ThemeColor::text_dim, hex_color(0x5B6975));
        t = put_color(std::move(t), ThemeColor::faint, hex_color(0x7C8995));
        t = put_color(std::move(t), ThemeColor::accent, hex_color(0x0D7A72));
        t = put_color(std::move(t), ThemeColor::press, hex_color(0x09635D));
        t = put_color(std::move(t), ThemeColor::on_accent, hex_color(0xFFFFFF));
        t = put_color(std::move(t), ThemeColor::hover, hex_color(0xE2EBEF));
        t = put_color(std::move(t), ThemeColor::focus_ring, hex_color(0x0D7A72));
        t = put_color(std::move(t), ThemeColor::danger, hex_color(0xC22F2B));
        t = put_color(std::move(t), ThemeColor::water, hex_color(0x2C8FA8));
        t = put_color(std::move(t), ThemeColor::shadow, hex_color(0x132830, 0.12f));
    }
    // 统一微圆角半径，按钮与搜索框均取 radius 本身（8px），告别药丸形。
    t = put_metric(std::move(t), ThemeMetric::radius, 8.0f);
    t = put_custom(std::move(t), "brand",
                   dark ? hex_color(0x53BFB3) : hex_color(0x0D7A72));
    t = put_custom(std::move(t), "accent_soft",
                   dark ? hex_color(0x193633) : hex_color(0xE3F4F2));
    t = put_custom(std::move(t), "danger_soft",
                   dark ? hex_color(0x382526) : hex_color(0xF9E8E7));
    t = put_custom(std::move(t), "inline_code_bg",
                   dark ? hex_color(0x2E3C48) : hex_color(0xD8E4EA));
    t = put_custom(std::move(t), "quote_bar",
                   dark ? hex_color(0x467A74) : hex_color(0x8BBDB7));
    t = put_custom(std::move(t), "rule_line",
                   dark ? hex_color(0x2C3843) : hex_color(0xD8E2E8));
    t = put_custom(std::move(t), "toggle_knob_off",
                   dark ? hex_color(0xBCC8D2) : hex_color(0xFFFFFF));
    t = put_custom(std::move(t), "toggle_track_off",
                   dark ? hex_color(0x161D24) : hex_color(0xE4EBEF));
    t = put_custom(std::move(t), "toggle_track_edge_off",
                   dark ? hex_color(0x657985) : hex_color(0x8396A1));
    t = put_custom(std::move(t), "code_bg",
                   dark ? hex_color(0x131B22) : hex_color(0xF0F4F6));
    // 权限放权态警示琥珀色（区别于普通菜单选中 accent 青）：浅底暖奶油琥珀、深底暖琥珀暗色，
    // 文字色对比度双主题均 > 5.5:1（超 WCAG AA 4.5:1）。
    t = put_custom(std::move(t), "warn_soft",
                   dark ? hex_color(0x3B2E1B) : hex_color(0xFBF1DE));
    t = put_custom(std::move(t), "warn_hover",
                   dark ? hex_color(0x4A3922) : hex_color(0xF6E5C5));
    t = put_custom(std::move(t), "warn_fg",
                   dark ? hex_color(0xF2B861) : hex_color(0x8F5408));
    t = put_custom(std::move(t), "warn_edge",
                   dark ? hex_color(0x73552C) : hex_color(0xE5C089));
    return t;
}

std::int64_t file_mtime_ns(const std::string &path) {
    std::error_code ec;
    const auto ft = std::filesystem::last_write_time(path, ec);
    if (ec) return -1;
    return static_cast<std::int64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            ft.time_since_epoch()).count());
}

} // namespace

ThemePreference theme_preference_from_key(std::string_view key) {
    if (key == "light") return ThemePreference::light;
    if (key == "dark") return ThemePreference::dark;
    return ThemePreference::system;
}

std::string_view theme_preference_key(ThemePreference pref) {
    switch (pref) {
        case ThemePreference::light: return "light";
        case ThemePreference::dark: return "dark";
        default: return "system";
    }
}

JingThemeManager::JingThemeManager() {
    auto light = build_jing_theme(false);
    auto dark = build_jing_theme(true);
    (void)themes_.set("jing-light", std::move(light));
    (void)themes_.set("jing-dark", std::move(dark));
}

void JingThemeManager::set_preference(ThemePreference pref) {
    pref_ = pref;
}

void JingThemeManager::set_system_dark(bool dark) noexcept {
    system_dark_ = dark;
}

std::string JingThemeManager::theme_file_path() {
    if (const char *env = std::getenv("JING_THEME_FILE"); env && *env) {
        return std::string(env);
    }
    const std::string state_ini = session_root() + "/theme.ini";
    if (std::filesystem::exists(state_ini)) return state_ini;
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    const char *home = std::getenv("HOME");
    std::string base = (xdg && *xdg) ? std::string(xdg)
                       : (home && *home) ? std::string(home) + "/.config"
                                         : std::string();
    if (!base.empty()) {
        const std::string cfg_ini =
            base + "/libliui/jing/theme.ini";
        if (std::filesystem::exists(cfg_ini)) return cfg_ini;
    }
    return state_ini;
}

const libliui::ui::Theme *JingThemeManager::resolve_active() {
    const bool want_dark =
        pref_ == ThemePreference::dark ||
        (pref_ == ThemePreference::system && system_dark_);
    active_name_ = want_dark ? "jing-dark" : "jing-light";
    const libliui::ui::Theme *base = themes_.find(active_name_);
    if (!base) return nullptr;

    const std::string path = theme_file_path();
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec) && !ec;
    if (!exists) {
        cached_file_theme_.reset();
        cached_file_key_.clear();
        cached_mtime_ns_ = -1;
        last_file_error_.clear();
        return base;
    }
    const std::int64_t mtime = file_mtime_ns(path);
    const std::string key = active_name_ + "|" + path;
    if (cached_file_theme_.has_value() && cached_file_key_ == key &&
        cached_mtime_ns_ == mtime) {
        return &*cached_file_theme_;
    }
    auto overlaid = libliui::ui::load_theme_file(*base, path);
    if (!overlaid) {
        last_file_error_ = "theme.ini 第 " +
                           std::to_string(overlaid.error().line) + " 行: " +
                           overlaid.error().message;
        cached_file_theme_.reset();
        cached_file_key_.clear();
        cached_mtime_ns_ = mtime;
        return base;
    }
    last_file_error_.clear();
    cached_file_theme_ = std::move(*overlaid);
    cached_file_key_ = key;
    cached_mtime_ns_ = mtime;
    return &*cached_file_theme_;
}

} // namespace jing::app
