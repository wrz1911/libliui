#pragma once

#include <cmath>
#include <cstdint>
#include <expected>
#include <string_view>

#include "libliui/core/canvas.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"

namespace libliui::ui {

/// 文字在锚点处的对齐方式：锚点 x 是起点、中心或终点。
enum class TextAnchor : std::uint32_t {
    start = 0,
    center = 1,
    end = 2,
};

/*
 * 设计稿/页面坐标到窗口坐标的线性缩放绘制辅助。
 *
 * 页面坐标 (x, y) 映射到窗口坐标 (offset_x + x * scale,
 * offset_y + y * scale)；字号、文字度量与填充区域同步按 scale 缩放，
 * measure_width 仍返回页面坐标宽度。它与 core::Canvas、ui::Theme 一样
 * 是无状态、非拥有的：构造期间引用必须存活，辅助对象不保留绘制状态，
 * 也不改变 Canvas 的变换或主题。
 *
 * 坐标换算规则与直接调用 core::Canvas 相同；不提供自动布局、裁切、
 * 输入、滚动、字体回退或主题切换。C++26 header-only，无新 C ABI 符号。
 */
class ScaledSurface {
public:
    /// 校验参数后构造；scale 须有限且大于 0，offset 须有限。
    [[nodiscard]] static std::expected<ScaledSurface, Error>
    create(const core::Canvas &canvas, const Theme &theme, float offset_x,
           float offset_y, float scale) {
        if (!std::isfinite(offset_x) || !std::isfinite(offset_y) ||
            !std::isfinite(scale) || !(scale > 0.0f)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return ScaledSurface(canvas, theme, offset_x, offset_y, scale);
    }

    [[nodiscard]] float offset_x() const noexcept { return offset_x_; }
    [[nodiscard]] float offset_y() const noexcept { return offset_y_; }
    [[nodiscard]] float scale() const noexcept { return scale_; }

    /// 页面矩形到窗口矩形的纯换算（不含裁剪与取整）。
    [[nodiscard]] core::Rect to_window_rect(float x, float y, float width,
                                            float height) const noexcept {
        return core::Rect{offset_x_ + x * scale_, offset_y_ + y * scale_,
                          width * scale_, height * scale_};
    }

    /// 主题颜色令牌。
    [[nodiscard]] std::expected<core::Color, Error>
    color(ThemeColor token) const {
        return theme_->color(token);
    }

    /// 主题角色与令牌给出文字样式，再按页面字号乘 scale 设置粗体。
    [[nodiscard]] std::expected<core::TextStyle, Error>
    text_style(TextRole role, ThemeColor token, float size,
               bool bold) const {
        if (!std::isfinite(size) || !(size > 0.0f)) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        auto style = ui::text_style(*theme_, role, token);
        if (!style) {
            return std::unexpected(style.error());
        }
        style->size = size * scale_;
        style->bold = bold;
        return *style;
    }

    /// 以页面坐标返回文字宽度（窗口测量值除以 scale）。
    [[nodiscard]] std::expected<float, Error>
    measure_width(std::string_view text,
                  const core::TextStyle &style) const {
        auto width = canvas_->measure_text(text, style);
        if (!width) {
            return std::unexpected(width.error());
        }
        return *width / scale_;
    }

    /// 在页面矩形处填充。
    [[nodiscard]] std::expected<void, Error>
    fill(float x, float y, float width, float height,
         core::Color value) const {
        return canvas_->fill_rect(to_window_rect(x, y, width, height),
                                  value);
    }

    /// 文字顶部对齐：top 是页面坐标的可见文字顶边。
    [[nodiscard]] std::expected<void, Error>
    text_top(float anchor_x, float top, std::string_view text,
             const core::TextStyle &style,
             TextAnchor anchor = TextAnchor::start) const {
        auto metrics = canvas_->text_metrics(style);
        if (!metrics) {
            return std::unexpected(metrics.error());
        }
        return text_baseline(anchor_x, top + metrics->ascent / scale_, text,
                             style, anchor);
    }

    /// 在页面坐标的 [top, top + height] 行内垂直居中文字。
    [[nodiscard]] std::expected<void, Error>
    text_row(float anchor_x, float top, float height,
             std::string_view text, const core::TextStyle &style,
             TextAnchor anchor = TextAnchor::start) const {
        auto metrics = canvas_->text_metrics(style);
        if (!metrics) {
            return std::unexpected(metrics.error());
        }
        const float ascent = metrics->ascent / scale_;
        const float descent = metrics->descent / scale_;
        const float baseline = top + (height + ascent - descent) * 0.5f;
        return text_baseline(anchor_x, baseline, text, style, anchor);
    }

    /// 以页面坐标 baseline 与锚点对齐绘制文字；width 以窗口单位测量。
    [[nodiscard]] std::expected<void, Error>
    text_baseline(float anchor_x, float baseline, std::string_view text,
                  const core::TextStyle &style,
                  TextAnchor anchor = TextAnchor::start) const {
        auto measured = canvas_->measure_text(text, style);
        if (!measured) {
            return std::unexpected(measured.error());
        }
        float x = offset_x_ + anchor_x * scale_;
        if (anchor == TextAnchor::center) {
            x -= *measured * 0.5f;
        } else if (anchor == TextAnchor::end) {
            x -= *measured;
        }
        return canvas_->draw_text(x, offset_y_ + baseline * scale_, text,
                                  style);
    }

private:
    ScaledSurface(const core::Canvas &canvas, const Theme &theme,
                  float offset_x, float offset_y, float scale) noexcept
        : canvas_(&canvas), theme_(&theme), offset_x_(offset_x),
          offset_y_(offset_y), scale_(scale) {}

    const core::Canvas *canvas_;
    const Theme *theme_;
    float offset_x_ = 0.0f;
    float offset_y_ = 0.0f;
    float scale_ = 1.0f;
};

} // namespace libliui::ui
