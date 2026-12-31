#pragma once

// FE-02 景主题管理器：ThemeSet 双主题（浅色/深色）+ 自定义语义色 token +
// 跟随系统 color-scheme + 可选 theme.ini 覆盖（应用层内部模块，零公共 ABI）。

#include <optional>
#include <string>
#include <string_view>

#include <libliui/ui/theme.hpp>

namespace jing::app {

enum class ThemePreference { system, light, dark };

[[nodiscard]] ThemePreference theme_preference_from_key(std::string_view key);
[[nodiscard]] std::string_view theme_preference_key(ThemePreference pref);

class JingThemeManager {
public:
    JingThemeManager();

    void set_preference(ThemePreference pref);
    [[nodiscard]] ThemePreference preference() const noexcept { return pref_; }
    void set_system_dark(bool dark) noexcept;

    // Resolve active Theme (built-in jing-light / jing-dark plus optional theme.ini overlay).
    // Pointer remains valid until next call on this manager; App::set_active_theme resets caches.
    [[nodiscard]] const libliui::ui::Theme *resolve_active();

    [[nodiscard]] std::string active_name() const { return active_name_; }
    [[nodiscard]] std::string last_file_error() const { return last_file_error_; }

    // Candidate theme.ini path (JING_THEME_FILE -> <state>/theme.ini -> XDG config path).
    [[nodiscard]] static std::string theme_file_path();

private:
    libliui::ui::ThemeSet themes_;
    ThemePreference pref_ = ThemePreference::system;
    bool system_dark_ = false;
    std::string active_name_ = "jing-light";
    std::string last_file_error_;
    std::string cached_file_key_;
    std::int64_t cached_mtime_ns_ = -1;
    std::optional<libliui::ui::Theme> cached_file_theme_;
};

} // namespace jing::app
