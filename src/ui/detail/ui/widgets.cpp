// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: namespace cleanup, generic theme integration, application i18n removed.
// See NOTICE.md, docs/PROVENANCE.md and src/ui/detail/LYREN-EXTRACT.md.

#include <algorithm>
#include <array>
#include <cmath>
#include <inplace_vector>
#include <numbers>
#include <ranges>
#include <string>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "ui/layout.hpp"
#include "ui/ui.hpp"

namespace libliui::ui {

    constexpr Color white{1, 1, 1, 1};

    bool Ui::button(Id id, Rect r, std::string_view label, ButtonKind kind, std::string_view icon, std::string_view tip) {
        const Theme &t = *theme_;
        auto it = interact(id, r, true, true);
        accessibility_node(id, r, AccessibleRole::button, label.empty() ? tip : label);
        if (!label.empty() && !tip.empty()) {
            accessibility_description(tip);
        }
        if (it.hovered) {
            cursor = wl::Cursor::pointer;
        }
        const auto [hot, down] = feel(id, it);
        r = r.inset(down * 1.2f);
        Color bg, fg = t.text;
        switch (kind) {
            case ButtonKind::primary:
                bg = t.accent.mix(white, 0.08f * hot).mix({0, 0, 0, 1}, 0.1f * down);
                fg = t.on_accent();
                break;
            case ButtonKind::danger:
                bg = t.danger.mix(white, 0.08f * hot).mix({0, 0, 0, 1}, 0.1f * down);
                fg = white;
                break;
            case ButtonKind::secondary:
            case ButtonKind::tonal: {
                const float on = anim(sub_id(id, 0x5a), kind == ButtonKind::tonal ? 1.f : 0.f, pace::steady);
                bg = t.fill(1.25f + 0.75f * hot + 0.5f * down).mix(t.accent.with_alpha(0.13f + 0.07f * hot + 0.05f * down), on);
                fg = t.text.mix(t.accent, on);
                break;
            }
            case ButtonKind::ghost:
                bg = t.fill(1.15f * hot + 0.6f * down);
                fg = t.text_dim.mix(t.text, hot);
                break;
        }
        p_->rect(r, bg, t.round(r.h));
        const TextStyle st = t.style(type::label, fg, text::medium);
        const auto *sh = label.empty() ? nullptr : &p_->shape(label, st);
        const float tw = sh ? sh->width * st.size : 0.f, iw = icon.empty() ? 0 : label.empty() ? 16 : 22;
        const float x = r.x + (r.w - tw - iw) / 2 - (!icon.empty() && sh ? 2.f : 0.f);
        if (!icon.empty()) {
            p_->icon(icon, {x, r.y + (r.h - 16) / 2, 16, 16}, fg);
        }
        if (sh) {
            p_->text_in_shaped({x + iw, r.y, tw + 1, r.h}, label, *sh, st);
        }
        if (it.hovered && !it.held) {
            tooltip(id, r, tip);
        }
        return it.clicked;
    }

    float Ui::button_width(std::string_view label, bool icon) {
        return measure::button(*p_, *theme_, label, icon).width;
    }

    Size Ui::measure_text(std::string_view text_value, const TextStyle &style) {
        return measure::text(*p_, text_value, style);
    }

    Size Ui::measure_wrapped_text(std::string_view text_value, const TextStyle &style, float max_width,
                                 float line_height) {
        return measure::wrapped_text(*p_, text_value, style, max_width, line_height);
    }

    Size Ui::measure_button(std::string_view label, bool icon, float height) {
        return measure::button(*p_, *theme_, label, icon, height);
    }

    Size Ui::measure_chip(std::string_view label, bool icon, bool lead, float height) {
        return measure::chip(*p_, *theme_, label, icon, lead, height);
    }

    Size Ui::measure_icon_button(float icon_size, float height) {
        return measure::icon_button(icon_size, height);
    }

    Size Ui::measure_toggle(float height) {
        return measure::toggle(height);
    }

    Size Ui::measure_slider(float width, float height) {
        return measure::slider(width, height);
    }

    Size Ui::measure_tabs(std::span<const std::string_view> labels, float height) {
        return measure::tabs(*p_, *theme_, labels, height);
    }

    Size Ui::measure_segmented(std::span<const std::string_view> labels, float height,
                               bool proportional) {
        return measure::segmented(*p_, *theme_, labels, height, proportional);
    }

    Size Ui::measure_text_box(std::string_view text_value, std::string_view placeholder,
                              std::string_view icon, std::string_view shortcut, bool secret,
                              float height) {
        return measure::text_box(*p_, *theme_, text_value, placeholder, icon, shortcut, secret,
                                 height);
    }

    bool Ui::icon_button(Id id, Rect r, std::string_view icon, float icon_size, bool active, std::string_view tip) {
        const Theme &t = *theme_;
        auto it = interact(id, r, true, true);
        accessibility_node(id, r, AccessibleRole::button, tip.empty() ? icon : tip);
        if (it.hovered) {
            cursor = wl::Cursor::pointer;
        }
        const auto [hot, down] = feel(id, it);
        const float on = anim(sub_id(id, 0x5a), active ? 1.f : 0.f, pace::steady);
        Rect bg = r.inset(down * 1.5f);
        if (hot > 0) {
            p_->rect(bg, t.fill((1.25f + 0.65f * down) * hot), t.round(std::min(bg.w, bg.h)));
        }
        const float zoom = (icon_size - down * 1.2f) / icon_size;
        p_->set_zoom(zoom, r.x + r.w / 2, r.y + r.h / 2);
        p_->icon(icon, center(r, icon_size, icon_size), t.text_dim.mix(t.text, hot).mix(t.accent, on));
        p_->set_zoom(1);
        if (it.hovered && !it.held) {
            tooltip(id, r, tip);
        }
        return it.clicked;
    }

    float Ui::chip_width(std::string_view label, bool icon, bool lead) {
        return measure::chip(*p_, *theme_, label, icon, lead).width;
    }

    bool Ui::chip(Id id, Rect r, std::string_view label, bool selected, std::string_view icon, std::string_view lead) {
        const Theme &t = *theme_;
        auto it = interact(id, r, true, true);
        accessibility_node(id, r, AccessibleRole::toggle_button, label, {}, selected);
        if (it.hovered) {
            cursor = wl::Cursor::pointer;
        }
        const auto [hot, down] = feel(id, it);
        const float on = anim(sub_id(id, 0x5e), selected ? 1 : 0, pace::steady);
        r = r.inset(down * 1.2f);
        p_->rect(r, t.fill(1 + 0.75f * hot).mix(t.accent.with_alpha(0.16f + 0.05f * hot), on), t.round(r.h));
        const Color fg = t.text_dim.mix(t.text, hot).mix(t.accent, on);
        const TextStyle st = t.style(type::label, fg);
        const auto *sh = label.empty() ? nullptr : &p_->shape(label, st);
        const float tw = sh ? sh->width * st.size : 0.f;
        const float lx = lead.empty() ? 0.f : 22.f;
        if (!lead.empty()) {
            p_->icon(lead, {r.x + 12, r.y + (r.h - 16) / 2, 16, 16}, fg);
        }
        if (sh) {
            p_->text_in_shaped({r.x + 14 + lx, r.y, tw + 1, r.h}, label, *sh, st);
        }
        if (!icon.empty()) {
            p_->icon(icon, {r.x + 18 + lx + tw, r.y + (r.h - 14) / 2, 14, 14}, fg);
        }
        return it.clicked;
    }

    bool Ui::link(Id id, Rect r, std::string_view s, const TextStyle &style) {
        const Theme &t = *theme_;
        const auto &sh = p_->shape(s, style);
        r.w = std::min(std::ceil(sh.width * style.size) + 1, r.w);
        auto it = interact(id, r, true, true);
        accessibility_node(id, r, AccessibleRole::link, s);
        const float hot = anim_zero(id, it.hovered ? 1 : 0, pace::quick);
        TextStyle st = style;
        st.color = style.color.mix(t.text, 0.6f * hot);
        const float w = p_->text_in_shaped(r, s, sh, st);
        if (hot > 0) {
            const float a = p_->ascent(st.size), d = p_->descent(st.size);
            p_->rect({r.x, std::round(r.y + (r.h - a - d) / 2 + a + 2), w, 1}, st.color.with_alpha(0.55f * hot));
        }
        if (it.hovered) {
            cursor = wl::Cursor::pointer;
        }
        return it.clicked;
    }

    bool Ui::slider(Id id, Rect r, float &value, bool accent) {
        const Theme &t = *theme_;
        auto it = interact(id, r, true, false);
        if (it.hovered || it.held) {
            cursor = wl::Cursor::pointer;
        }
        bool changed = false;
        if ((it.pressed || it.held || it.released) && r.w > 0) {
            const float v = std::clamp((it.drag_x - r.x) / r.w, 0.f, 1.f);
            changed = v != value;
            value = v;
        }
        if (!disabled && focus == id) {
            for (auto k = in_->keys.begin(); k != in_->keys.end();) {
                if (k->mods & (wl::mod_ctrl | wl::mod_alt | wl::mod_super)) {
                    ++k;
                    continue;
                }
                const float before = value;
                const float step = (k->mods & wl::mod_shift) ? 0.01f : 0.05f;
                bool handled = true;
                switch (k->keysym) {
                    case XKB_KEY_Left:
                    case XKB_KEY_KP_Left:
                    case XKB_KEY_Down:
                    case XKB_KEY_KP_Down:
                        value = std::clamp(value - step, 0.f, 1.f);
                        break;
                    case XKB_KEY_Right:
                    case XKB_KEY_KP_Right:
                    case XKB_KEY_Up:
                    case XKB_KEY_KP_Up:
                        value = std::clamp(value + step, 0.f, 1.f);
                        break;
                    case XKB_KEY_Home:
                    case XKB_KEY_KP_Home:
                        value = 0.f;
                        break;
                    case XKB_KEY_End:
                    case XKB_KEY_KP_End:
                        value = 1.f;
                        break;
                    default:
                        handled = false;
                        break;
                }
                if (!handled) {
                    ++k;
                    continue;
                }
                changed |= value != before;
                focus_visible_ = true;
                redraw_ = consumed_ = true;
                k = in_->keys.erase(k);
            }
        }
        if (!disabled) {
            const auto requested = std::ranges::find_if(
                frame_values_, [&](const auto &entry) { return entry.first == id; });
            if (requested != frame_values_.end()) {
                const float requested_value =
                    std::clamp(static_cast<float>(requested->second), 0.0f, 1.0f);
                changed |= requested_value != value;
                value = requested_value;
                frame_values_.erase(requested);
                redraw_ = true;
            }
        }
        const float hot = spring_zero(sub_id(id, 0x51), it.hovered || it.held ? 1.f : 0.f, 180, 0.25f);
        const float press = spring_zero(sub_id(id, 0x52), it.held ? 1.f : 0.f, 160, 0.34f);
        const float hot_clamped = std::clamp(hot, 0.f, 1.f);
        const float th = 2.6f + 1.4f * hot_clamped;
        const float cy = r.y + r.h / 2;
        const bool dragging = !it.pressed && (it.held || it.released);
        const float shown = std::clamp(spring(sub_id(id, 0x53), value, dragging ? 0.f : 180.f), 0.f, 1.f);
        const float filled = std::clamp(r.w * shown, 0.f, r.w);
        const Color fill = accent ? t.accent : t.text_dim.mix(t.text, hot_clamped);
        p_->wave({r.x, cy - th / 2, r.w, th}, filled, 0, 26, 0, fill, t.text.with_alpha(0.14f));
        const float knob = 10.5f * hot + 1.8f * press;
        if (knob > 0.5f) {
            const Rect k{r.x + filled - knob / 2, cy - knob / 2, knob, knob};
            p_->shadow(k, knob / 2, 8, t.shadow.with_alpha(hot_clamped));
            p_->rect(k, white, knob / 2, t.dark ? Color{} : t.line(1.2f), t.dark ? 0.f : 1.f);
        }
        accessibility_node(
            id, r, AccessibleRole::slider, {},
            std::to_string(static_cast<int>(std::lround(value * 100.0f))) + "%");
        accessibility_numeric(value * 100.0, 0.0, 100.0, 1.0);
        return changed;
    }

    bool Ui::tabs(Id id, Rect r, std::span<const std::string_view> labels, int &selected) {
        if (labels.empty() || r.w <= 0) {
            return false;
        }
        bool changed = false;
        if (tabs_picked_id_ == id) {
            tabs_picked_id_ = 0;
            if (tabs_picked_idx_ >= 0 && tabs_picked_idx_ < static_cast<int>(labels.size()) && selected != tabs_picked_idx_) {
                selected = tabs_picked_idx_;
                changed = true;
            }
        }
        const Theme &t = *theme_;
        const TextStyle st = t.style(type::lead, t.text, text::medium);
        constexpr float max_gap = 28.f, min_gap = 14.f, more_w = 28.f, more_gap = 10.f;

        const size_t n = std::min(labels.size(), size_t{16});
        changed |= roving_keys(id, selected, static_cast<int>(n), 0, true);
        std::array<const text::Shaped *, 16> shaped{};
        std::array<float, 16> widths{};
        float sum_w = 0;
        for (size_t i = 0; i < n; ++i) {
            const auto &sh = p_->shape(labels[i], st);
            shaped[i] = &sh;
            widths[i] = sh.width * st.size;
            sum_w += widths[i];
        }

        const int sel = std::clamp(selected, 0, static_cast<int>(n) - 1);
        const int registered_sel = sel;
        std::inplace_vector<int, 16> shown;
        float gap = max_gap;
        const bool overflow = n > 1 && sum_w + static_cast<float>(n - 1) * min_gap > r.w;
        float avail = r.w;
        if (!overflow) {
            gap = n > 1 ? std::clamp((r.w - sum_w) / static_cast<float>(n - 1), min_gap, max_gap) : max_gap;
            for (size_t i = 0; i < n; ++i) {
                shown.push_back(static_cast<int>(i));
            }
        } else {
            gap = min_gap;
            avail = std::max(0.f, r.w - more_w - more_gap);
            float used = 0;
            for (size_t i = 0; i < n; ++i) {
                const float w = widths[i];
                const float add = shown.empty() ? w : gap + w;
                if (!shown.empty() && used + add > avail) {
                    break;
                }
                shown.push_back(static_cast<int>(i));
                used += add;
            }
            if (!std::ranges::contains(shown, sel)) {
                const float sw = widths[static_cast<size_t>(sel)];
                while (!shown.empty() && used + gap + sw > avail) {
                    const float last_w = widths[static_cast<size_t>(shown.back())];
                    used -= shown.size() > 1 ? gap + last_w : last_w;
                    shown.pop_back();
                }
                used += shown.empty() ? sw : gap + sw;
                shown.push_back(sel);
            }
        }

        float sel_x = 0, sel_w = 0, cur_x = 0;
        for (size_t k = 0; k < shown.size(); ++k) {
            const size_t idx = static_cast<size_t>(shown[k]);
            const float w = shown.size() == 1 ? std::min(widths[idx], avail) : widths[idx];
            if (shown[k] == sel) {
                sel_x = cur_x;
                sel_w = w;
            }
            cur_x += w + gap;
        }
        const bool has_more = overflow && shown.size() < n;
        const float more_x = has_more ? std::max(r.x, std::min(r.x + std::max(0.f, cur_x - gap) + more_gap, r.right() - more_w)) : r.right();
        const float tabs_right = has_more ? more_x : r.right();
        const Rect hit_bounds{r.x, r.y, std::max(0.f, tabs_right - r.x), r.h};
        accessibility_node(id, r, AccessibleRole::page_tab_list, {});
        const Id previous_accessible_parent = accessible_parent_;
        accessible_parent_ = id;

        // The indicator springs within the bar, so it stays under its tab while the bar itself moves. Its leading edge
        // sets off first and the trailing one follows, so it stretches towards the new tab and contracts as it lands.
        const float to0 = sel_x, to1 = sel_x + sel_w;
        const bool rightwards = to0 > spring_value(sub_id(id, 1), to0);
        const float x0 = spring(sub_id(id, 1), to0, rightwards ? 380 : 220), x1 = spring(sub_id(id, 2), to1, rightwards ? 220 : 380);
        const float max_x = std::max(0.f, tabs_right - r.x);
        const float c0 = std::clamp(x0, 0.f, max_x), c1 = std::clamp(x1, c0, max_x);
        Id clicked_focus = 0;
        Rect clicked_rect;
        float x = r.x;
        for (size_t k = 0; k < shown.size(); ++k) {
            const size_t idx = static_cast<size_t>(shown[k]);
            const float raw_w = widths[idx];
            const float w = shown.size() == 1 ? std::min(raw_w, avail) : raw_w;
            const Rect c{x, r.y, w, r.h};
            const bool is_selected = static_cast<int>(idx) == sel;
            auto it = interact(sub_id(id, 0x100 + idx), intersect(c.inset(-gap / 2, 0), hit_bounds),
                               is_selected, false);
            accessibility_node(sub_id(id, 0x100 + idx), c, AccessibleRole::page_tab,
                              labels[idx], {}, false, is_selected);
            if (it.hovered) {
                cursor = wl::Cursor::pointer;
            }
            if (it.clicked && selected != static_cast<int>(idx)) {
                selected = static_cast<int>(idx), changed = true;
                if (clicked_focus == 0) {
                    clicked_focus = sub_id(id, 0x100 + idx);
                    clicked_rect = c;
                }
            }
            const float hot = anim_zero(sub_id(id, 0x100 + idx), it.hovered ? 1 : 0, 120);
            const float on = anim(sub_id(id, 0x200 + idx), static_cast<int>(idx) == selected ? 1.f : 0.f, pace::quick);
            const Color fg = t.text_dim.mix(t.text, std::max(on, hot * 0.6f));
            const TextStyle fg_st{.size = st.size, .color = fg, .features = st.features};
            if (w + 0.5f < raw_w) {
                p_->text_in(c, labels[idx], fg_st);
            } else {
                p_->text_in_shaped(c, labels[idx], *shaped[idx], fg_st);
            }
            x += w + gap;
        }
        if (clicked_focus != 0) {
            const Id old_focus = sub_id(id, 0x100 + static_cast<uint64_t>(registered_sel));
            for (auto &entry : focusables_) {
                if (entry.id == old_focus) {
                    entry.id = clicked_focus;
                    entry.rect = clicked_rect;
                    break;
                }
            }
            focus = clicked_focus;
            focus_visible_ = false;
        }
        if (c1 > c0) {
            p_->rect({r.x + c0, r.bottom() - 2, c1 - c0, 2}, t.accent, 1);
        }

        if (has_more) {
            const Rect more_r{more_x, r.y + (r.h - more_w) / 2, more_w, more_w};
            if (icon_button(sub_id(id, 0x300), more_r, "ellipsis", 16, false, translate("More"))) {
                std::vector<MenuItem> items;
                items.reserve(n - shown.size());
                for (size_t i = 0; i < n; ++i) {
                    if (std::ranges::contains(shown, static_cast<int>(i))) {
                        continue;
                    }
                    items.push_back({
                        .label = std::string(labels[i]),
                        .action =
                            [this, id, idx = static_cast<int>(i)] {
                                tabs_picked_id_ = id;
                                tabs_picked_idx_ = idx;
                                redraw_ = true;
                            },
                    });
                }
                open_menu(more_r.x, more_r.bottom() + 4, std::move(items));
            }
        }
        accessible_parent_ = previous_accessible_parent;
        return changed;
    }

    bool Ui::toggle(Id id, Rect r, bool &on) {
        const Theme &t = *theme_;
        auto it = interact(id, r, true, true);
        if (it.hovered) {
            cursor = wl::Cursor::pointer;
        }
        if (it.clicked) {
            on = !on;
        }
        accessibility_node(id, r, AccessibleRole::switch_control, {}, {}, on);
        const float k = std::clamp(spring(id, on ? 1 : 0, 220, 0.12f), 0.f, 1.f);
        const auto [hot, down] = feel(sub_id(id, 1), it);
        p_->rect(r, t.text.with_alpha(0.16f + 0.06f * hot).mix(t.accent, k), t.round(r.h));
        // The knob stretches while pressed; flip ink cleanly on bright accents (e.g. dark neutral mode).
        float d = r.h - 6, stretch = 4 * down;
        p_->rect({r.x + 3 + (r.w - 6 - d - stretch) * k, r.y + 3, d + stretch, d}, white.mix(t.on_accent(), k), t.round(d));
        return it.clicked;
    }

    bool Ui::segmented(Id id, Rect r, std::span<const std::string_view> labels, int &selected, bool proportional) {
        if (labels.empty()) {
            return false;
        }
        const Theme &t = *theme_;
        const size_t n = labels.size();
        bool changed = roving_keys(id, selected, static_cast<int>(n), 0, true);
        for (std::size_t i = 0; i < n; ++i) {
            const Id candidate = sub_id(id, 0x100 + i);
            const auto activation = std::ranges::find(
                frame_activations_, candidate);
            if (activation != frame_activations_.end()) {
                frame_activations_.erase(activation);
                if (selected != static_cast<int>(i)) {
                    selected = static_cast<int>(i);
                    changed = true;
                }
                break;
            }
        }
        p_->rect(r, t.text.with_alpha(t.dark ? 0.07f : 0.055f), t.round(r.h));
        accessibility_node(id, r, AccessibleRole::grouping, {});
        const Id previous_accessible_parent = accessible_parent_;
        accessible_parent_ = id;
        const float shown = anim(sub_id(id, 2), selected >= 0 ? 1 : 0, 150);

        std::array<float, 16> widths{};
        std::array<float, 16> offsets{};
        const float eq_w = r.w / static_cast<float>(n);
        const bool use_prop = proportional && n <= widths.size();
        if (use_prop) {
            const TextStyle measure_st = t.style(type::label, {}, text::medium);
            float sum = 0.f;
            for (size_t i = 0; i < n; ++i) {
                widths[i] = std::ceil(p_->measure(labels[i], measure_st)) + 24.f;
                sum += widths[i];
            }
            const float scale = sum > 0.f ? r.w / sum : 1.f;
            float cx = 0.f;
            for (size_t i = 0; i < n; ++i) {
                offsets[i] = cx;
                widths[i] = i + 1 == n ? std::max(0.f, r.w - cx) : widths[i] * scale;
                cx += widths[i];
            }
        }
        auto seg_x = [&](size_t i) {
            return use_prop ? offsets[i] : eq_w * static_cast<float>(i);
        };
        auto seg_w = [&](size_t i) {
            return use_prop ? widths[i] : eq_w;
        };

        if (shown > 0) {
            const size_t cur = static_cast<size_t>(std::clamp(selected, 0, static_cast<int>(n) - 1));
            float tx = 0.f, tw = eq_w;
            if (use_prop) {
                tx = r.x + spring(sub_id(id, 1), seg_x(cur), 260);
                tw = spring(sub_id(id, 3), seg_w(cur), 260);
            } else {
                tx = r.x + eq_w * spring(sub_id(id, 1), static_cast<float>(cur), 260);
            }
            const Rect thumb = Rect{tx, r.y, tw, r.h}.inset(3);
            p_->rect(thumb, (t.dark ? t.elevated.mix(t.text, 0.1f) : t.surface).with_alpha(shown), t.round(thumb.h));
        }
        const int registered_sel = std::clamp(selected, 0, static_cast<int>(n) - 1);
        Id clicked_focus = 0;
        Rect clicked_rect;
        for (size_t i = 0; i < n; ++i) {
            const Rect cell{r.x + seg_x(i), r.y, seg_w(i), r.h};
            const Id cid = sub_id(id, 0x100 + i);
            const bool is_selected = static_cast<int>(i) == registered_sel;
            auto it = interact(cid, cell, is_selected, false);
            accessibility_node(cid, cell, AccessibleRole::radio_button, labels[i], {},
                              false, is_selected);
            if (it.hovered) {
                cursor = wl::Cursor::pointer;
            }
            if (it.clicked && selected != static_cast<int>(i)) {
                selected = static_cast<int>(i), changed = true;
                if (clicked_focus == 0) {
                    clicked_focus = cid;
                    clicked_rect = cell;
                }
            }
            const float hot = anim_zero(cid, it.hovered ? 1 : 0, 120);
            const bool on = selected == static_cast<int>(i);
            const float on_k = anim(sub_id(id, 0x200 + i), on ? 1.f : 0.f, pace::quick);
            p_->text_in(cell, labels[i],
                        t.style(type::label,
                                t.text_dim.mix(t.text, std::max(on_k, 0.5f * hot)),
                                on ? text::medium : 0),
                        Align::center);
        }
        if (clicked_focus != 0) {
            const Id old_focus = sub_id(id, 0x100 + static_cast<uint64_t>(registered_sel));
            for (auto &entry : focusables_) {
                if (entry.id == old_focus) {
                    entry.id = clicked_focus;
                    entry.rect = clicked_rect;
                    break;
                }
            }
            focus = clicked_focus;
            focus_visible_ = false;
        }
        accessible_parent_ = previous_accessible_parent;
        return changed;
    }

    void Ui::spinner(Rect r, Color color, float thickness) {
        const Rect vis = intersect(r, clip());
        if (vis.w <= 0.f || vis.h <= 0.f || color.a * p_->alpha() <= 1.f / 512.f) {
            return;
        }
        constexpr float tau = 2 * std::numbers::pi_v<float>;
        const double time = theme_->motion > 0 ? now : 0;
        float start = static_cast<float>(std::fmod(time * 1.3, 1.0)) * tau;
        float sweep = tau * (0.18f + 0.16f * static_cast<float>(std::sin(time * 2.4)));
        p_->arc(r, thickness, start, sweep + 0.6f, color);
        animating_ |= theme_->motion > 0;
    }

    void Ui::skeleton(Rect r, float radius) {
        const Rect vis = intersect(r, clip());
        if (vis.w <= 0.f || vis.h <= 0.f || p_->alpha() <= 1.f / 512.f) {
            return;
        }
        const Theme &t = *theme_;
        if (t.motion <= 0.f) {
            p_->rect(r, t.text.with_alpha(t.dark ? 0.075f : 0.06f), radius);
            return;
        }
        constexpr float dx = 0.9396926f, dy = 0.3420201f; // ~20° sheen sweeping across the window
        constexpr double cycle = 1.6;
        constexpr float sweep = 0.78f;
        const float span = std::max(1.f, width * dx + height * dy);
        const float half_w = std::clamp(span * 0.18f, 120.f, 280.f);
        const double period = cycle * static_cast<double>(t.motion);
        double phase = std::fmod(now, period) / period;
        if (phase < 0.0) {
            phase += 1.0;
        }
        const float at = -half_w + (span + 2.f * half_w) * std::min(1.f, static_cast<float>(phase) / sweep);
        const Color base = t.text.with_alpha(t.dark ? 0.055f : 0.07f);
        const Color peak = t.text.with_alpha(t.dark ? 0.115f : 0.02f);
        p_->shimmer(r, base, peak, radius, {dx, dy, at, half_w});
        animating_ = true;
    }

    void Ui::label(Rect r, std::string_view s, const TextStyle &style, Align align) {
        accessibility_node(0, r, AccessibleRole::label, s);
        const std::array<TextGeometryLine, 1> geometry{
            TextGeometryLine{.text = s, .start = 0, .x = r.x, .y = r.y,
                             .height = r.h, .max_width = r.w, .align = align,
                             .truncate = true}};
        accessibility_text_geometry(s, style, geometry);
        p_->text_in(r, s, style, align);
    }

    TextBlockResult Ui::label_block(Rect r, std::string_view s, const TextStyle &style,
                                    TextBlockOptions options) {
        TextBlockResult result;
        if (s.empty() || r.w <= 0.0f || r.h <= 0.0f) {
            return result;
        }
        const float line_height =
            options.line_height > 0.0f ? options.line_height : measure::line_box(*p_, style);
        if (line_height <= 0.0f) {
            return result;
        }
        const int height_lines =
            std::max(0, static_cast<int>(std::floor((r.h + 0.01f) / line_height)));
        if (height_lines <= 0) {
            return result;
        }
        const int limit =
            options.max_lines > 0 ? std::min(options.max_lines, height_lines) : height_lines;
        if (limit <= 0) {
            return result;
        }
        std::vector<std::string_view> lines;
        p_->wrap_lines_into(lines, s, style, r.w, options.balanced);
        result.lines = std::min(static_cast<int>(lines.size()), limit);
        result.truncated = static_cast<int>(lines.size()) > result.lines;
        std::string last_line;
        for (int i = 0; i < result.lines; ++i) {
            std::string_view text = lines[static_cast<std::size_t>(i)];
            if (result.truncated && i + 1 == result.lines) {
                last_line.assign(text);
                last_line += "\xE2\x80\xA6";
                text = last_line;
            }
            p_->text_in({r.x, r.y + static_cast<float>(i) * line_height, r.w, line_height}, text,
                        style, options.align);
        }
        accessibility_node(0, r, AccessibleRole::label, s);
        std::vector<TextGeometryLine> geometry;
        geometry.reserve(static_cast<std::size_t>(result.lines));
        for (int i = 0; i < result.lines; ++i) {
            const std::string_view line = lines[static_cast<std::size_t>(i)];
            const std::size_t start =
                line.empty() ? 0
                             : static_cast<std::size_t>(line.data() - s.data());
            geometry.push_back(TextGeometryLine{
                .text = line,
                .start = start,
                .x = r.x,
                .y = r.y + static_cast<float>(i) * line_height,
                .height = line_height,
                .max_width = r.w,
                .align = options.align,
                .truncate = true,
                .appended_ellipsis = result.truncated &&
                                     i + 1 == result.lines,
            });
        }
        accessibility_text_geometry(s, style, geometry);
        return result;
    }

    void Ui::debug_layout(Rect bounds, std::span<const Rect> rects, bool overflow) {
        constexpr Color item_fill{0.25f, 0.85f, 0.45f, 0.10f};
        constexpr Color item_edge{0.25f, 0.85f, 0.45f, 0.85f};
        constexpr Color overlap_fill{1.0f, 0.25f, 0.25f, 0.25f};
        constexpr Color overlap_edge{1.0f, 0.25f, 0.25f, 0.9f};
        constexpr Color clip_edge{1.0f, 0.78f, 0.20f, 0.8f};
        const Rect viewport = clip();
        const auto same_rect = [](Rect a, Rect b) {
            return std::abs(a.x - b.x) < 0.01f && std::abs(a.y - b.y) < 0.01f &&
                   std::abs(a.w - b.w) < 0.01f && std::abs(a.h - b.h) < 0.01f;
        };
        const auto outside_bounds = [&](Rect r) {
            return r.x < bounds.x - 0.01f || r.y < bounds.y - 0.01f ||
                   r.right() > bounds.right() + 0.01f ||
                   r.bottom() > bounds.bottom() + 0.01f;
        };

        p_->rect(bounds, {}, 0, overflow ? overlap_edge : item_edge, overflow ? 2.0f : 1.0f);
        for (const Rect &rect : rects) {
            const Rect visible = intersect(rect, viewport);
            if (visible.w > 0.0f && visible.h > 0.0f) {
                p_->rect(visible, item_fill, 0);
            }
            const bool clipped = !same_rect(visible, rect);
            const Color edge = outside_bounds(rect) ? overlap_edge : clipped ? clip_edge : item_edge;
            p_->rect(rect, {}, 0, edge, 1.0f);
        }
        for (std::size_t i = 0; i < rects.size(); ++i) {
            for (std::size_t j = i + 1; j < rects.size(); ++j) {
                if (!layout::overlaps(rects[i], rects[j])) {
                    continue;
                }
                const Rect overlap = intersect(rects[i], rects[j]);
                p_->rect(overlap, overlap_fill, 0);
                p_->rect(overlap, {}, 0, overlap_edge, 1.0f);
            }
        }
        p_->rect(viewport, {}, 0, clip_edge, 1.0f);
    }

} // namespace libliui::ui
