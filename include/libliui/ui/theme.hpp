#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/theme.h"

namespace libliui::ui {

enum class ThemeKind : std::uint32_t {
    light = LIBLIUI_UI_THEME_LIGHT,
    dark = LIBLIUI_UI_THEME_DARK,
};

enum class ThemeColor : std::uint32_t {
    bg = LIBLIUI_UI_THEME_COLOR_BG,
    surface = LIBLIUI_UI_THEME_COLOR_SURFACE,
    elevated = LIBLIUI_UI_THEME_COLOR_ELEVATED,
    border = LIBLIUI_UI_THEME_COLOR_BORDER,
    text = LIBLIUI_UI_THEME_COLOR_TEXT,
    text_dim = LIBLIUI_UI_THEME_COLOR_TEXT_DIM,
    accent = LIBLIUI_UI_THEME_COLOR_ACCENT,
    danger = LIBLIUI_UI_THEME_COLOR_DANGER,
    hover = LIBLIUI_UI_THEME_COLOR_HOVER,
    press = LIBLIUI_UI_THEME_COLOR_PRESS,
    shadow = LIBLIUI_UI_THEME_COLOR_SHADOW,
    focus_ring = LIBLIUI_UI_THEME_COLOR_FOCUS_RING,
    on_accent = LIBLIUI_UI_THEME_COLOR_ON_ACCENT,
    faint = LIBLIUI_UI_THEME_COLOR_FAINT,
    line = LIBLIUI_UI_THEME_COLOR_LINE,
    surface_edge = LIBLIUI_UI_THEME_COLOR_SURFACE_EDGE,
    fill = LIBLIUI_UI_THEME_COLOR_FILL,
    wood = LIBLIUI_UI_THEME_COLOR_WOOD,
    fire = LIBLIUI_UI_THEME_COLOR_FIRE,
    earth = LIBLIUI_UI_THEME_COLOR_EARTH,
    metal = LIBLIUI_UI_THEME_COLOR_METAL,
    water = LIBLIUI_UI_THEME_COLOR_WATER,
};

enum class ThemeMetric : std::uint32_t {
    font_size = LIBLIUI_UI_THEME_METRIC_FONT_SIZE,
    radius = LIBLIUI_UI_THEME_METRIC_RADIUS,
    motion = LIBLIUI_UI_THEME_METRIC_MOTION,
    focus_ring_width = LIBLIUI_UI_THEME_METRIC_FOCUS_RING_WIDTH,
    focus_ring_offset = LIBLIUI_UI_THEME_METRIC_FOCUS_RING_OFFSET,
    contrast_boost = LIBLIUI_UI_THEME_METRIC_CONTRAST_BOOST,
    field_line_ratio = LIBLIUI_UI_THEME_METRIC_FIELD_LINE_RATIO,
    area_line_ratio = LIBLIUI_UI_THEME_METRIC_AREA_LINE_RATIO,
    field_pad_x = LIBLIUI_UI_THEME_METRIC_FIELD_PAD_X,
    area_pad = LIBLIUI_UI_THEME_METRIC_AREA_PAD,
};

class Theme {
public:
    Theme(Theme &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    Theme &operator=(Theme &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_ui_theme_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    Theme(const Theme &) = delete;
    Theme &operator=(const Theme &) = delete;

    ~Theme() {
        if (handle_ != nullptr) {
            libliui_ui_theme_destroy(handle_);
        }
    }

    static std::expected<Theme, Error> create(ThemeKind kind) {
        libliui_ui_theme *handle = nullptr;
        const libliui_result result = libliui_ui_theme_create(
            static_cast<libliui_ui_theme_kind>(kind), &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return Theme(handle);
    }

    std::expected<Theme, Error> high_contrast() const {
        libliui_ui_theme *handle = nullptr;
        const libliui_result result =
            libliui_ui_theme_high_contrast(handle_, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return Theme(handle);
    }

    std::expected<Theme, Error> clone() const {
        libliui_ui_theme *handle = nullptr;
        const libliui_result result =
            libliui_ui_theme_clone(handle_, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return Theme(handle);
    }

    std::expected<Theme, Error> with_color(ThemeColor token,
                                            core::Color color) const {
        libliui_ui_theme *handle = nullptr;
        const libliui_color value{color.r, color.g, color.b, color.a};
        const libliui_result result = libliui_ui_theme_with_color(
            handle_, static_cast<libliui_ui_theme_color_token>(token), value,
            &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return Theme(handle);
    }

    std::expected<Theme, Error> with_metric(ThemeMetric token,
                                             float value) const {
        libliui_ui_theme *handle = nullptr;
        const libliui_result result = libliui_ui_theme_with_metric(
            handle_, static_cast<libliui_ui_theme_metric_token>(token),
            value, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return Theme(handle);
    }

    bool is_dark() const noexcept {
        return libliui_ui_theme_is_dark(handle_);
    }

    bool is_high_contrast() const noexcept {
        return libliui_ui_theme_is_high_contrast(handle_);
    }

    std::expected<core::Color, Error> color(ThemeColor token) const {
        libliui_color color{};
        const libliui_result result = libliui_ui_theme_color(
            handle_, static_cast<libliui_ui_theme_color_token>(token),
            &color);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return core::Color{color.r, color.g, color.b, color.a};
    }

    std::expected<float, Error> metric(ThemeMetric token) const {
        float value = 0.0f;
        const libliui_result result = libliui_ui_theme_metric(
            handle_, static_cast<libliui_ui_theme_metric_token>(token),
            &value);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return value;
    }

    std::expected<Theme, Error>
    with_custom_color(std::string_view name, core::Color color) const {
        if (name.empty() ||
            name.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        libliui_ui_theme *handle = nullptr;
        const libliui_color value{color.r, color.g, color.b, color.a};
        const libliui_result result = libliui_ui_theme_with_custom_color(
            handle_, name.data(), static_cast<std::uint32_t>(name.size()),
            value, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return Theme(handle);
    }

    [[nodiscard]] std::optional<core::Color>
    custom_color(std::string_view name) const {
        if (name.empty() ||
            name.size() > std::numeric_limits<std::uint32_t>::max()) {
            return std::nullopt;
        }
        libliui_color color{};
        if (libliui_ui_theme_custom_color(
                handle_, name.data(),
                static_cast<std::uint32_t>(name.size()),
                &color) != LIBLIUI_RESULT_OK) {
            return std::nullopt;
        }
        return core::Color{color.r, color.g, color.b, color.a};
    }

    [[nodiscard]] std::vector<std::string> custom_color_names() const {
        std::vector<std::string> names;
        const std::uint32_t count =
            libliui_ui_theme_custom_color_count(handle_);
        names.reserve(count);
        for (std::uint32_t index = 0; index < count; ++index) {
            const char *name = nullptr;
            std::uint32_t length = 0;
            if (libliui_ui_theme_custom_color_name(
                    handle_, index, &name, &length) == LIBLIUI_RESULT_OK &&
                name != nullptr) {
                names.emplace_back(name, length);
            }
        }
        return names;
    }

    libliui_ui_theme *native_handle() const noexcept {
        return handle_;
    }

private:
    explicit Theme(libliui_ui_theme *handle) noexcept
    : handle_(handle) {}

    libliui_ui_theme *handle_ = nullptr;
};

/*
 * Caller-owned set of named themes. Names are opaque non-empty strings and
 * order is lexical; no global registry. ThemeSet is move-only because Theme
 * owns a native handle.
 */
class ThemeSet {
public:
    ThemeSet() = default;
    ThemeSet(ThemeSet &&) noexcept = default;
    ThemeSet &operator=(ThemeSet &&) noexcept = default;
    ThemeSet(const ThemeSet &) = delete;
    ThemeSet &operator=(const ThemeSet &) = delete;
    ~ThemeSet() = default;

    std::expected<void, Error> set(std::string name, Theme theme) {
        if (name.empty()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        themes_.insert_or_assign(std::move(name), std::move(theme));
        return {};
    }

    bool remove(std::string_view name) {
        return themes_.erase(std::string(name)) != 0;
    }

    const Theme *find(std::string_view name) const noexcept {
        const auto found = themes_.find(std::string(name));
        return found == themes_.end() ? nullptr : &found->second;
    }

    Theme *find(std::string_view name) noexcept {
        const auto found = themes_.find(std::string(name));
        return found == themes_.end() ? nullptr : &found->second;
    }

    std::expected<Theme, Error> clone(std::string_view name) const {
        const Theme *theme = find(name);
        if (theme == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return theme->clone();
    }

    std::vector<std::string> names() const {
        std::vector<std::string> result;
        result.reserve(themes_.size());
        for (const auto &entry : themes_) {
            result.push_back(entry.first);
        }
        return result;
    }

    std::size_t size() const noexcept { return themes_.size(); }
    bool empty() const noexcept { return themes_.empty(); }
    void clear() noexcept { themes_.clear(); }

    static std::expected<ThemeSet, Error> standard() {
        ThemeSet set;
        auto light = Theme::create(ThemeKind::light);
        if (!light) {
            return std::unexpected(light.error());
        }
        auto dark = Theme::create(ThemeKind::dark);
        if (!dark) {
            return std::unexpected(dark.error());
        }
        auto contrast = dark->high_contrast();
        if (!contrast) {
            return std::unexpected(contrast.error());
        }
        if (auto result = set.set("light", std::move(*light)); !result) {
            return std::unexpected(result.error());
        }
        if (auto result = set.set("dark", std::move(*dark)); !result) {
            return std::unexpected(result.error());
        }
        if (auto result = set.set("contrast", std::move(*contrast));
            !result) {
            return std::unexpected(result.error());
        }
        return set;
    }

private:
    std::map<std::string, Theme> themes_;
};

} // namespace libliui::ui
