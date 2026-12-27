// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: namespace cleanup, generic theme integration, application i18n removed.
// See NOTICE.md, docs/PROVENANCE.md and src/ui/detail/LYREN-EXTRACT.md.

#include "ui/ui.hpp"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cmath>
#include <ranges>
#include <unordered_map>

#include "core/utf8.hpp"
#include "ui/layout.hpp"
#include "ui/text_caret.hpp"

namespace libliui::ui {

    constexpr uint64_t fnv_prime = 0x100000001b3ull;
    constexpr double double_click_interval = 0.4;
    constexpr float double_click_distance = 6.0f;
    constexpr float drag_threshold = 6.0f;

    const char *accessible_role_name(AccessibleRole role) {
        switch (role) {
            case AccessibleRole::generic:
                return "generic";
            case AccessibleRole::window:
                return "window";
            case AccessibleRole::label:
                return "label";
            case AccessibleRole::button:
                return "push button";
            case AccessibleRole::link:
                return "link";
            case AccessibleRole::toggle_button:
                return "toggle button";
            case AccessibleRole::check_box:
                return "check box";
            case AccessibleRole::switch_control:
                return "toggle button";
            case AccessibleRole::slider:
                return "slider";
            case AccessibleRole::text_field:
                return "entry";
            case AccessibleRole::text_area:
                return "text";
            case AccessibleRole::password_text:
                return "password text";
            case AccessibleRole::page_tab_list:
                return "page tab list";
            case AccessibleRole::page_tab:
                return "page tab";
            case AccessibleRole::radio_button:
                return "radio button";
            case AccessibleRole::grouping:
                return "grouping";
            case AccessibleRole::scroll_pane:
                return "scroll pane";
            case AccessibleRole::menu:
                return "menu";
            case AccessibleRole::menu_item:
                return "menu item";
            case AccessibleRole::dialog:
                return "dialog";
            case AccessibleRole::terminal:
                return "terminal";
        }
        return "generic";
    }

    static bool accessible_role_focusable(AccessibleRole role) {
        switch (role) {
            case AccessibleRole::button:
            case AccessibleRole::link:
            case AccessibleRole::toggle_button:
            case AccessibleRole::check_box:
            case AccessibleRole::switch_control:
            case AccessibleRole::slider:
            case AccessibleRole::text_field:
            case AccessibleRole::text_area:
            case AccessibleRole::password_text:
            case AccessibleRole::page_tab:
            case AccessibleRole::radio_button:
            case AccessibleRole::menu_item:
                return true;
            default:
                return false;
        }
    }

    void Ui::accessibility_node(Id id, Rect rect, AccessibleRole role,
                                std::string_view name, std::string_view value,
                                bool checked, bool selected, bool disabled_override) {
        if (!accessibility_enabled_) {
            return;
        }
        AccessibleNode node;
        node.id = id;
        node.parent = accessible_parent_;
        node.role = role;
        node.name.assign(name);
        node.value.assign(value);
        node.rect = rect;
        node.focused = id != 0 && focus == id;
        node.focus_visible = node.focused && focus_visible_;
        node.disabled = disabled || disabled_override;
        node.host_only = accessibility_host_only_;
        node.focusable = accessible_role_focusable(role);
        node.checked = checked;
        node.selected = selected;
        if (role == AccessibleRole::label) {
            node.has_text = true;
        }
        accessible_nodes_.push_back(std::move(node));
    }

    void Ui::accessibility_window(Id id, Rect rect, std::string_view name,
                                  bool active) {
        if (!accessibility_enabled_) {
            return;
        }
        accessible_parent_ = 0;
        accessibility_node(id, rect, AccessibleRole::window, name);
        if (!accessible_nodes_.empty()) {
            accessible_nodes_.back().active = active;
        }
        accessible_parent_ = id;
    }

    void Ui::accessibility_numeric(double current, double minimum, double maximum,
                                   double increment) {
        if (!accessibility_enabled_ || accessible_nodes_.empty()) {
            return;
        }
        AccessibleNode &node = accessible_nodes_.back();
        node.has_numeric = true;
        node.numeric_value = current;
        node.numeric_min = minimum;
        node.numeric_max = maximum;
        node.numeric_increment = increment;
    }

    void Ui::accessibility_description(std::string_view description) {
        if (accessibility_enabled_ && !accessible_nodes_.empty()) {
            accessible_nodes_.back().description.assign(description);
        }
    }

    void Ui::accessibility_help_text(std::string_view help_text) {
        if (accessibility_enabled_ && !accessible_nodes_.empty()) {
            accessible_nodes_.back().help_text.assign(help_text);
        }
    }

    void Ui::accessibility_text(std::size_t caret, std::size_t anchor) {
        if (accessibility_enabled_ && !accessible_nodes_.empty()) {
            AccessibleNode &node = accessible_nodes_.back();
            node.has_text = true;
            node.text_editable = true;
            node.text_caret = caret;
            node.text_anchor = anchor;
        }
    }

    void Ui::apply_text_selection_request(Id id, std::string_view text, TextEdit &edit) {
        const auto it = std::ranges::find_if(
            frame_text_selections_, [&](const TextSelection &request) {
                return request.id == id;
            });
        if (it == frame_text_selections_.end()) {
            return;
        }
        edit.cursor = std::min(it->caret, text.size());
        edit.anchor = std::min(it->anchor, text.size());
        frame_text_selections_.erase(it);
        redraw_ = true;
    }

    void Ui::apply_text_set_request(Id id, std::string &text,
                                    TextEdit &edit, bool multiline) {
        const auto it = std::ranges::find_if(
            frame_text_sets_, [&](const TextSet &request) {
                return request.id == id;
            });
        if (it == frame_text_sets_.end()) {
            return;
        }
        edit.select_all(text);
        edit.insert(text, it->text, multiline);
        edit.clamp(text);
        frame_text_sets_.erase(it);
        redraw_ = true;
    }

    std::optional<TextScroll> Ui::take_text_scroll(Id id) {
        const auto it = std::ranges::find_if(
            frame_text_scrolls_, [&](const TextScroll &request) {
                return request.id == id;
            });
        if (it == frame_text_scrolls_.end()) {
            return std::nullopt;
        }
        TextScroll result = *it;
        frame_text_scrolls_.erase(it);
        return result;
    }

    void Ui::accessibility_text_geometry(
        std::string_view text, const TextStyle &style,
        std::span<const TextGeometryLine> lines,
        std::string_view rendered_text,
        std::span<const std::size_t> rendered_to_node) {
        if (!accessibility_enabled_ || accessible_nodes_.empty()) {
            return;
        }
        AccessibleNode &node = accessible_nodes_.back();
        if (!node.has_text) {
            return;
        }
        const std::string_view rendered =
            rendered_text.empty() ? text : rendered_text;
        std::vector<std::size_t> boundaries;
        for (std::size_t at = 0;;) {
            boundaries.push_back(at);
            if (at >= rendered.size()) {
                break;
            }
            const std::size_t next = utf8::next(rendered, at);
            if (next <= at) {
                break;
            }
            at = next;
        }
        node.text_rects.assign(utf8::count(text), Rect{});
        for (const TextGeometryLine &line : lines) {
            if (line.text.empty() || line.start > rendered.size() ||
                line.text.size() > rendered.size() - line.start ||
                rendered.substr(line.start, line.text.size()) != line.text) {
                continue;
            }
            const auto boundary =
                std::lower_bound(boundaries.begin(), boundaries.end(), line.start);
            if (boundary == boundaries.end() || *boundary != line.start) {
                continue;
            }
            const std::size_t first_cp =
                static_cast<std::size_t>(boundary - boundaries.begin());
            const std::size_t line_cps = utf8::count(line.text);
            if (first_cp + line_cps > boundaries.size() - 1) {
                continue;
            }
            const text::Shaped &shaped = p_->shape(line.text, style);
            const std::vector<float> positions =
                text_caret::x_positions(shaped, line.text, &p_->fonts());
            if (positions.size() != line_cps + 1) {
                continue;
            }
            const float measured = shaped.width * style.size;
            float dots_width = 0.0f;
            bool dots_measured = false;
            auto ellipsis_width = [&]() {
                if (!dots_measured) {
                    TextStyle dots_style = style;
                    dots_style.features &=
                        (text::medium | text::semibold | text::lyrics);
                    dots_width =
                        p_->shape("…", dots_style).width * style.size;
                    dots_measured = true;
                }
                return dots_width;
            };
            const float display_measured =
                measured +
                (line.appended_ellipsis ? ellipsis_width() : 0.0f);
            float base = line.x;
            if (line.align != Align::left &&
                display_measured <= line.max_width) {
                base += line.align == Align::center
                            ? (line.max_width - display_measured) * 0.5f
                            : line.max_width - display_measured;
            }
            std::size_t cutoff = line.text.size();
            if (line.truncate && display_measured > line.max_width) {
                const float limit =
                    (line.max_width - ellipsis_width()) / style.size;
                std::size_t glyph_count = 0;
                while (glyph_count < shaped.glyphs.size()) {
                    const float end =
                        glyph_count + 1 < shaped.glyphs.size()
                            ? shaped.glyphs[glyph_count + 1].x
                            : shaped.width;
                    if (end > limit) {
                        break;
                    }
                    ++glyph_count;
                }
                while (glyph_count > 0 &&
                       glyph_count < shaped.glyphs.size() &&
                       shaped.glyphs[glyph_count].cluster ==
                           shaped.glyphs[glyph_count - 1].cluster) {
                    --glyph_count;
                }
                cutoff = glyph_count < shaped.glyphs.size()
                             ? shaped.glyphs[glyph_count].cluster
                             : line.text.size();
            }
            for (std::size_t i = 0; i < line_cps; ++i) {
                if (boundaries[first_cp + i] - line.start >= cutoff) {
                    continue;
                }
                std::size_t node_cp = first_cp + i;
                if (!rendered_to_node.empty()) {
                    if (node_cp >= rendered_to_node.size()) {
                        continue;
                    }
                    node_cp = rendered_to_node[node_cp];
                }
                if (node_cp >= node.text_rects.size()) {
                    continue;
                }
                const float left = base + positions[i] * style.size;
                const float right = base + positions[i + 1] * style.size;
                node.text_rects[node_cp] =
                    Rect{std::min(left, right), line.y,
                         std::abs(right - left), line.height};
            }
        }
    }

    static bool take_escape(std::vector<wl::KeyEvent> &keys) {
        auto it = std::ranges::find_if(keys, [](const wl::KeyEvent &k) {
            return k.keysym == XKB_KEY_Escape;
        });
        if (it == keys.end()) {
            return false;
        }
        keys.erase(it);
        return true;
    }

    static bool menu_separator(const MenuItem &item) {
        return item.label.empty() && !item.action;
    }

    static bool menu_focusable(const MenuItem &item) {
        return !menu_separator(item) &&
               (item.disabled || item.action != nullptr || !item.children.empty());
    }

    static bool menu_activatable(const MenuItem &item) {
        return !item.disabled &&
               (item.action != nullptr || !item.children.empty());
    }

    static bool ascii_prefix(std::string_view label, std::string_view prefix) {
        if (prefix.empty() || prefix.size() > label.size()) {
            return false;
        }
        for (std::size_t i = 0; i < prefix.size(); ++i) {
            unsigned char a = static_cast<unsigned char>(label[i]);
            unsigned char b = static_cast<unsigned char>(prefix[i]);
            if (a >= 'A' && a <= 'Z') {
                a = static_cast<unsigned char>(a + ('a' - 'A'));
            }
            if (b >= 'A' && b <= 'Z') {
                b = static_cast<unsigned char>(b + ('a' - 'A'));
            }
            if (a != b) {
                return false;
            }
        }
        return true;
    }

    int Ui::menu_active_level() const {
        return menu_levels_.empty() ? -1 : static_cast<int>(menu_levels_.size()) - 1;
    }

    Id Ui::menu_item_id(int level, std::size_t index) const {
        if (level <= 0) {
            return id(0x6d656e75ull + index);
        }
        return sub_id(menu_levels_[level].parent_item, index);
    }

    Id Ui::menu_menu_id(int level) const {
        if (level <= 0) {
            return id("menu");
        }
        return sub_id(menu_levels_[level].parent_item, 0x6d656e75ull);
    }

    Id Ui::menu_scroll_id(int level) const {
        if (level <= 0) {
            return id("menu-scroll");
        }
        return sub_id(menu_levels_[level].parent_item, 0x6d656e76ull);
    }

    void Ui::focus_keys() {
        std::vector<Focusable> scoped_stops;
        const std::vector<Focusable> *stops = &prev_focusables_;
        if (menu_focus_scope_ || popover_focus_scope_ || modal_focus_scope_) {
            scoped_stops.reserve(prev_focusables_.size());
            for (const Focusable &entry : prev_focusables_) {
                bool keep = false;
                if (menu_focus_scope_) {
                    keep = entry.layer == Layer::popup && entry.menu &&
                           entry.menu_level == menu_active_level();
                } else if (popover_focus_scope_) {
                    keep = entry.layer == Layer::popup && !entry.menu;
                } else {
                    keep = entry.layer == Layer::modal;
                }
                if (!keep) {
                    continue;
                }
                scoped_stops.push_back(entry);
            }
            if (scoped_stops.empty()) {
                return;
            }
            stops = &scoped_stops;
        } else {
            scoped_stops.reserve(prev_focusables_.size());
            for (const Focusable &entry : prev_focusables_) {
                if (entry.layer == Layer::base) {
                    scoped_stops.push_back(entry);
                }
            }
            if (scoped_stops.empty()) {
                return;
            }
            stops = &scoped_stops;
        }
        if (stops->empty()) {
            return;
        }
        auto current_index = [&]() -> std::optional<std::size_t> {
            for (std::size_t i = 0; i < stops->size(); ++i) {
                if ((*stops)[i].id == focus) {
                    return i;
                }
            }
            return std::nullopt;
        };
        for (auto k = in_->keys.begin(); k != in_->keys.end();) {
            if (k->mods & (wl::mod_ctrl | wl::mod_alt | wl::mod_super)) {
                ++k;
                continue;
            }
            const bool tab = k->keysym == XKB_KEY_Tab || k->keysym == XKB_KEY_ISO_Left_Tab ||
                             k->keysym == XKB_KEY_KP_Tab;
            if (tab) {
                if (menu_focus_scope_) {
                    ++k;
                    continue;
                }
                const bool backward = (k->mods & wl::mod_shift) != 0 || k->keysym == XKB_KEY_ISO_Left_Tab;
                const auto index = current_index();
                const std::size_t target =
                    index ? (*index + (backward ? stops->size() - 1 : 1)) % stops->size()
                          : (backward ? stops->size() - 1 : 0);
                focus = (*stops)[target].id;
                focus_visible_ = true;
                activate_pending_ = false;
                redraw_ = consumed_ = true;
                k = in_->keys.erase(k);
                continue;
            }
            const bool activation = k->keysym == XKB_KEY_Return || k->keysym == XKB_KEY_KP_Enter ||
                                    k->keysym == XKB_KEY_space;
            if (activation) {
                const auto index = current_index();
                if (index && (*stops)[*index].activatable) {
                    activate_pending_ = true;
                    focus_visible_ = true;
                    redraw_ = consumed_ = true;
                    k = in_->keys.erase(k);
                    continue;
                }
                if (menu_focus_scope_) {
                    redraw_ = consumed_ = true;
                    k = in_->keys.erase(k);
                    continue;
                }
                ++k;
                continue;
            }
            if (menu_focus_scope_ &&
                (k->keysym == XKB_KEY_Home || k->keysym == XKB_KEY_KP_Home ||
                 k->keysym == XKB_KEY_End || k->keysym == XKB_KEY_KP_End)) {
                const bool end = k->keysym == XKB_KEY_End || k->keysym == XKB_KEY_KP_End;
                focus = (*stops)[end ? stops->size() - 1 : 0].id;
                focus_visible_ = true;
                activate_pending_ = false;
                redraw_ = consumed_ = true;
                k = in_->keys.erase(k);
                continue;
            }
            std::optional<layout::FocusMove> direction;
            switch (k->keysym) {
                case XKB_KEY_Left:
                case XKB_KEY_KP_Left:
                    direction = layout::FocusMove::left;
                    break;
                case XKB_KEY_Right:
                case XKB_KEY_KP_Right:
                    direction = layout::FocusMove::right;
                    break;
                case XKB_KEY_Up:
                case XKB_KEY_KP_Up:
                    direction = layout::FocusMove::up;
                    break;
                case XKB_KEY_Down:
                case XKB_KEY_KP_Down:
                    direction = layout::FocusMove::down;
                    break;
                default:
                    break;
            }
            if (direction) {
                const auto index = current_index();
                if (menu_focus_scope_) {
                    if (*direction == layout::FocusMove::left ||
                        *direction == layout::FocusMove::right) {
                        const int level = menu_active_level();
                        if (*direction == layout::FocusMove::right && level >= 0) {
                            const auto &items = *menu_levels_[level].items;
                            bool has_children = false;
                            for (std::size_t i = 0; i < items.size(); ++i) {
                                if (menu_item_id(level, i) == focus) {
                                    has_children =
                                        !items[i].disabled && !items[i].children.empty();
                                    break;
                                }
                            }
                            if (has_children) {
                                activate_pending_ = true;
                                focus_visible_ = true;
                                redraw_ = consumed_ = true;
                                k = in_->keys.erase(k);
                                continue;
                            }
                        } else if (*direction == layout::FocusMove::left && level > 0) {
                            const Id parent = menu_levels_[level].parent_item;
                            menu_levels_.pop_back();
                            focus = parent;
                            focus_visible_ = true;
                            activate_pending_ = false;
                            redraw_ = consumed_ = true;
                            k = in_->keys.erase(k);
                            continue;
                        }
                        ++k;
                        continue;
                    }
                    const bool backward = *direction == layout::FocusMove::up;
                    const std::size_t target =
                        index ? (backward ? (*index == 0 ? stops->size() - 1 : *index - 1)
                                          : (*index + 1) % stops->size())
                              : (backward ? stops->size() - 1 : 0);
                    focus = (*stops)[target].id;
                    focus_visible_ = true;
                    activate_pending_ = false;
                    redraw_ = consumed_ = true;
                    k = in_->keys.erase(k);
                    continue;
                }
                if (!index || !(*stops)[*index].activatable) {
                    ++k;
                    continue;
                }
                std::vector<Rect> rects;
                rects.reserve(stops->size());
                for (const Focusable &focusable : *stops) {
                    rects.push_back(focusable.rect);
                }
                const auto target = layout::focus_move(rects, *index, *direction);
                if (!target) {
                    ++k;
                    continue;
                }
                focus = (*stops)[*target].id;
                focus_visible_ = true;
                activate_pending_ = false;
                redraw_ = consumed_ = true;
                k = in_->keys.erase(k);
                continue;
            }
            if (menu_focus_scope_ && !k->text.empty()) {
                const auto focus_index = current_index();
                const std::size_t total = stops->size();
                const std::size_t start =
                    focus_index ? (*focus_index + 1) % total : 0;
                bool matched = false;
                const int level = menu_active_level();
                if (level >= 0) {
                    const auto &items = *menu_levels_[level].items;
                    for (std::size_t step = 0; step < total && !matched; ++step) {
                        const Id candidate =
                            (*stops)[(start + step) % total].id;
                        for (std::size_t i = 0; i < items.size(); ++i) {
                            if (!menu_focusable(items[i]) ||
                                menu_item_id(level, i) != candidate) {
                                continue;
                            }
                            if (ascii_prefix(items[i].label, k->text)) {
                                focus = candidate;
                                focus_visible_ = true;
                                activate_pending_ = false;
                                redraw_ = consumed_ = true;
                                matched = true;
                            }
                            break;
                        }
                    }
                }
                if (matched) {
                    k = in_->keys.erase(k);
                    continue;
                }
            }
            ++k;
        }
    }

    bool Ui::roving_keys(Id group, int &selected, int count, int fallback, bool wrap) {
        if (disabled || count <= 0) {
            return false;
        }
        int current = selected >= 0 && selected < count ? selected : std::clamp(fallback, 0, count - 1);
        if (focus != sub_id(group, 0x100 + static_cast<uint64_t>(current))) {
            return false;
        }
        bool changed = false;
        for (auto k = in_->keys.begin(); k != in_->keys.end();) {
            if (k->mods & (wl::mod_ctrl | wl::mod_alt | wl::mod_super)) {
                ++k;
                continue;
            }
            int next = current;
            bool handled = true;
            switch (k->keysym) {
                case XKB_KEY_Left:
                case XKB_KEY_KP_Left:
                case XKB_KEY_Up:
                case XKB_KEY_KP_Up:
                    next = current > 0 ? current - 1 : (wrap ? count - 1 : current);
                    break;
                case XKB_KEY_Right:
                case XKB_KEY_KP_Right:
                case XKB_KEY_Down:
                case XKB_KEY_KP_Down:
                    next = current + 1 < count ? current + 1 : (wrap ? 0 : current);
                    break;
                case XKB_KEY_Home:
                case XKB_KEY_KP_Home:
                    next = 0;
                    break;
                case XKB_KEY_End:
                case XKB_KEY_KP_End:
                    next = count - 1;
                    break;
                default:
                    handled = false;
                    break;
            }
            if (!handled) {
                ++k;
                continue;
            }
            consumed_ = redraw_ = true;
            if (next != current) {
                current = next;
                selected = next;
                focus = sub_id(group, 0x100 + static_cast<uint64_t>(next));
                focus_visible_ = true;
                changed = true;
            }
            k = in_->keys.erase(k);
        }
        return changed;
    }

    void Ui::choose_wheel_target() {
        wheel_target_ = 0;
        if (!in_->inside || disabled || (in_->scroll_y == 0.0f && !in_->scroll_stop)) {
            return;
        }
        Id deepest = 0;
        int deepest_depth = -1;
        for (const auto &[id, scroll] : scrolls_) {
            if (scroll.frame + 1 != frame_ || scroll.layer != pointer_layer_) {
                continue;
            }
            if (!scroll.view.contains(in_->x, in_->y) || scroll.depth <= deepest_depth) {
                continue;
            }
            deepest = id;
            deepest_depth = scroll.depth;
        }
        if (deepest == 0) {
            return;
        }
        Id target = deepest;
        if (in_->scroll_y != 0.0f) {
            Id current = deepest;
            while (current != 0) {
                const auto it = scrolls_.find(current);
                if (it == scrolls_.end() || it->second.frame + 1 != frame_) {
                    break;
                }
                const Scroll &scroll = it->second;
                const double max = max_offset(scroll);
                const bool room = scroll.content > scroll.view.h &&
                                  (in_->scroll_y > 0.0f ? scroll.target < max - 0.5
                                                        : scroll.target > 0.5);
                target = current;
                if (room) {
                    break;
                }
                const Id parent = scroll.parent;
                if (parent == 0) {
                    break;
                }
                const auto parent_it = scrolls_.find(parent);
                if (parent_it == scrolls_.end() || parent_it->second.frame + 1 != frame_) {
                    break;
                }
                current = parent;
            }
        }
        wheel_target_ = target;
    }

    void Ui::set_popover(Rect anchor, Size desired,
                         std::move_only_function<void(Ui &, Rect)> body,
                         bool interactive, float gap, bool focus_trap) {
        const Rect bounds{8.0f, 8.0f, std::max(0.0f, width - 16.0f),
                          std::max(0.0f, height - 16.0f)};
        set_popover(layout::place_floating(anchor, desired, bounds, gap, true),
                    std::move(body), interactive, focus_trap);
    }

    void Ui::draw_focus_ring(Layer layer) {
        if (!focus_visible_ || focus == 0) {
            return;
        }
        if (layer == Layer::modal) {
            if (!modal_open() || menu_open()) {
                return;
            }
        } else if (modal_open() || menu_open()) {
            return;
        }
        for (const Focusable &entry : focusables_) {
            if (entry.id != focus || entry.layer != layer) {
                continue;
            }
            if (!entry.ring) {
                return;
            }
            if (theme_->focus_ring_width <= 0.0f) {
                return;
            }
            const float offset = std::max(0.0f, theme_->focus_ring_offset);
            const float radius = theme_->round(entry.rect.h) + offset;
            p_->push_clip(entry.clip);
            p_->rect(entry.rect.inset(-offset), Color{}, radius, theme_->focus_ring, theme_->focus_ring_width);
            p_->pop_clip();
            return;
        }
    }

    void Ui::focus_scroll_into_view() {
        if (focus == 0) {
            return;
        }
        for (const Focusable &entry : prev_focusables_) {
            if (entry.id != focus || entry.scrolls.empty()) {
                continue;
            }
            double top = entry.rect.y;
            const double height = entry.rect.h;
            for (auto id = entry.scrolls.rbegin(); id != entry.scrolls.rend(); ++id) {
                auto it = scrolls_.find(*id);
                if (it == scrolls_.end()) {
                    return;
                }
                Scroll &scroll = it->second;
                if (scroll.content <= scroll.view.h) {
                    continue;
                }
                double target = scroll.motion.value;
                if (top < scroll.view.y) {
                    target += top - scroll.view.y;
                } else if (top + height > scroll.view.bottom()) {
                    target += top + height - scroll.view.bottom();
                } else {
                    continue;
                }
                target = std::clamp(target, 0.0, static_cast<double>(max_offset(scroll)));
                const double delta = target - scroll.motion.value;
                if (delta == 0.0) {
                    continue;
                }
                scroll.target = target;
                scroll.motion.value = target;
                scroll.motion.velocity = 0;
                scroll.smooth = false;
                scroll.coasting = false;
                scroll.last_frame = now;
                scroll.last_move = now;
                top -= delta;
                redraw_ = true;
            }
            return;
        }
    }

    Id Ui::id(std::string_view s) const {
        Id h = ids_.back();
        for (unsigned char c : s) {
            h = (h ^ c) * fnv_prime;
        }
        return h;
    }

    Id Ui::id(uint64_t n) const {
        return sub_id(ids_.back(), n);
    }

    void Ui::begin(Painter &painter, const Theme &theme, float w, float h, double now_s, FrameInput &input) {
        p_ = &painter, theme_ = &theme, in_ = &input;
        // Apps may forward the raw press/release stream; UI actions happen on
        // press only. Keeping releases would make arrows/Enter/Backspace act
        // twice (for example a text caret moving once on press and again on
        // release).
        std::erase_if(input.keys, [](const wl::KeyEvent &key) {
            return !key.pressed;
        });
        width = w, height = h, now = now_s;
        ++frame_;
        ids_.resize(1);
        accessible_nodes_.clear();
        accessible_parent_ = 0;
        accessible_scroll_parents_.clear();
        clips_.assign(1, {0, 0, w, h});
        prev_layer_rects_.swap(layer_rects_);
        layer_rects_.clear();
        layer_ = Layer::base;
        cursor = wl::Cursor::arrow;
        text_input.enabled = false;
        text_input.x = text_input.y = text_input.w = text_input.h = text_input.cursor = text_input.anchor = 0;
        text_input.content_hint = 0;
        text_input.content_purpose = 0;
        text_input.change_cause = 0;
        text_input.available_actions = 0;
        text_input.field_id = 0;
        text_input.surrounding.clear();
        text_input_external_ = !in_->keys.empty() || in_->paste.has_value() ||
                               !in_->actions.empty();
        animating_ = redraw_ = consumed_ = wheel_taken_ = false;
        wheel_target_ = 0;
        wake_ = std::numeric_limits<double>::infinity();
        prev_focus_ = focus;
        prev_focusables_ = std::move(focusables_);
        focusables_.clear();
        activate_pending_ = false;
        activate_by_id_ = 0;
        frame_activations_ = std::move(requested_activations_);
        requested_activations_.clear();
        frame_values_ = std::move(requested_values_);
        requested_values_.clear();
        frame_text_selections_ = std::move(requested_text_selections_);
        requested_text_selections_.clear();
        frame_text_sets_ = std::move(requested_text_sets_);
        requested_text_sets_.clear();
        frame_text_scrolls_ = std::move(requested_text_scrolls_);
        requested_text_scrolls_.clear();
        pressed_id_ = 0;
        had_press_ = std::ranges::any_of(in_->actions, [](const PointerAction &a) {
            return a.press && a.button == BTN_LEFT;
        });
        if (active_ != 0 && in_->left_down && in_->inside) {
            const float dx = in_->x - press_x_;
            const float dy = in_->y - press_y_;
            press_dragged_ |= dx * dx + dy * dy > drag_threshold * drag_threshold;
        }
        if (had_press_) {
            focus_visible_ = false;
        }
        // A platform/app may supply double_click; otherwise derive the common
        // left-button gesture from frame time and press positions.
        for (PointerAction &action : in_->actions) {
            if (!action.press || action.button != BTN_LEFT) {
                continue;
            }
            const float dx = action.x - last_click_x_;
            const float dy = action.y - last_click_y_;
            const bool near = dx * dx + dy * dy <= double_click_distance * double_click_distance;
            const bool in_time = now >= last_click_time_ && now - last_click_time_ <= double_click_interval;
            uint32_t count = 1;
            if (near && in_time) {
                count = std::min(4u, last_click_count_ + 1);
            }
            if (action.click_count != 0) {
                count = action.click_count;
            } else if (action.double_click) {
                count = std::max(count, 2u);
            }
            if (count >= 2) {
                action.double_click = true;
            }
            action.click_count = count;
            last_click_count_ = count;
            last_click_time_ = now;
            last_click_x_ = action.x;
            last_click_y_ = action.y;
        }
        // A press says the widget needs no explaining: its tip stays away until the pointer has left and come back.
        tip_asked_ = false;
        if (tip_.id && std::ranges::any_of(in_->actions, &PointerAction::press)) {
            tip_.since = std::numeric_limits<double>::infinity();
        }
        scroll_stack_.clear();
        popover_ = nullptr;
        popover_focus_trap_ = false;
        popover_focus_drawing_ = false;

        // A press outside an open menu closes it; a left press stops there, a right press may open the next menu.
        if (menu_open()) {
            bool close = take_escape(in_->keys);
            for (auto &a : in_->actions) {
                if (a.press && !close && layer_at(a.x, a.y) != Layer::popup) {
                    close = true;
                    a.consumed = a.button == BTN_LEFT;
                }
            }
            if (close) {
                close_menu();
                consumed_ = true;
            } else {
                for (const auto &k : in_->keys) {
                    const bool tab = k.keysym == XKB_KEY_Tab ||
                                     k.keysym == XKB_KEY_ISO_Left_Tab ||
                                     k.keysym == XKB_KEY_KP_Tab;
                    if (tab && (k.mods & (wl::mod_ctrl | wl::mod_alt | wl::mod_super)) == 0) {
                        close_menu();
                        break;
                    }
                }
            }
        }
        if (!disabled && layer_ == Layer::base && menu_open() && menu_focus_scope_) {
            focus_keys();
            focus_scroll_into_view();
        }
        if (!disabled && layer_ == Layer::base && !menu_open() && modal_open() &&
            (modal_focus_scope_ || popover_focus_scope_)) {
            focus_keys();
            focus_scroll_into_view();
        }
        if (!disabled && layer_ == Layer::base && !modal_open() && !menu_open()) {
            focus_keys();
            focus_scroll_into_view();
            for (auto k = in_->keys.begin(); k != in_->keys.end();) {
                if (k->mods & (wl::mod_ctrl | wl::mod_alt | wl::mod_super)) {
                    ++k;
                    continue;
                }
                const bool enter = k->keysym == XKB_KEY_Return || k->keysym == XKB_KEY_KP_Enter;
                const bool escape = k->keysym == XKB_KEY_Escape;
                Id target = 0;
                if (enter && default_button != 0 && !edits_.contains(focus) &&
                    !popover_focus_scope_) {
                    target = default_button;
                } else if (escape && cancel_button != 0 && !popover_focus_scope_) {
                    target = cancel_button;
                }
                if (target != 0) {
                    activate_by_id_ = target;
                    consumed_ = redraw_ = true;
                    k = in_->keys.erase(k);
                    continue;
                }
                ++k;
            }
        }
        pointer_layer_ = layer_at(in_->x, in_->y);
        choose_wheel_target();
    }

    void Ui::end() {
        draw_focus_ring();
        draw_modal();
        if (modal_open() && take_escape(in_->keys)) {
            close_modal();
        }
        const bool had_popover = bool(popover_);
        if (had_popover) {
            layer_ = Layer::popup;
            if (popover_interactive_) {
                layer_rects_.push_back({Layer::popup, popover_rect_});
            }
            auto body = std::move(popover_);
            popover_focus_drawing_ = popover_focus_trap_ && popover_interactive_;
            {
                Enabled live(*this, popover_interactive_, 1.f);
                body(*this, popover_rect_);
            }
            popover_focus_drawing_ = false;
            Id first_popup = 0;
            bool focus_is_popup = false;
            for (const Focusable &entry : focusables_) {
                if (entry.layer != Layer::popup) {
                    continue;
                }
                if (first_popup == 0) {
                    first_popup = entry.id;
                }
                if (entry.id == focus) {
                    focus_is_popup = true;
                }
            }
            const bool wants_scope =
                popover_focus_trap_ && popover_interactive_ && first_popup != 0;
            if (wants_scope) {
                if (!popover_focus_scope_) {
                    focus_before_popover_ = focus;
                    focus_visible_before_popover_ = focus_visible_;
                }
                if (!focus_is_popup) {
                    focus = first_popup;
                    redraw_ = true;
                }
                popover_focus_scope_ = true;
            } else {
                if (popover_focus_scope_ && focus_in_popover_) {
                    focus = focus_before_popover_;
                    focus_visible_ = focus_visible_before_popover_ && focus != 0;
                    redraw_ = true;
                }
                popover_focus_scope_ = false;
                focus_before_popover_ = 0;
            }
            focus_in_popover_ = wants_scope;
            popover_was_open_ = wants_scope;
            if (popover_focus_scope_) {
                draw_focus_ring(Layer::popup);
            }
            layer_ = Layer::base;
        } else {
            if (popover_was_open_ && popover_focus_scope_ && focus_in_popover_) {
                focus = focus_before_popover_;
                focus_visible_ = focus_visible_before_popover_ && focus != 0;
                redraw_ = true;
            }
            popover_focus_scope_ = false;
            focus_in_popover_ = false;
            popover_was_open_ = false;
            focus_before_popover_ = 0;
        }
        tabs_picked_id_ = 0;
        draw_menu();
        draw_toasts();
        draw_tip();
        if (focus != 0 && !modal_open() && !menu_open() &&
            !std::ranges::any_of(focusables_, [&](const Focusable &entry) {
                return entry.id == focus;
            })) {
            // The focused control was not drawn this frame: its focus stop no
            // longer exists, so do not leave focus pointing at a stale id.
            focus = 0;
            focus_visible_ = false;
            activate_pending_ = false;
            redraw_ = true;
        }
        if (had_press_ && focus != 0 && focus == prev_focus_ && pressed_id_ != focus) {
            focus = 0;
            focus_visible_ = false;
        }
        if (!in_->left_down && active_ != 0) {
            active_ = 0;
            redraw_ = true;
        }
        if (consumed_) {
            redraw_ = true;
        }
        std::erase_if(anims_, [this](const auto &kv) {
            return kv.second.frame + 2 < frame_;
        });
        std::erase_if(springs_, [this](const auto &kv) {
            return kv.second.frame + 2 < frame_;
        });
        // Views of pages long gone need not be remembered.
        if (frame_ % 1024 == 0) {
            std::erase_if(scrolls_, [this](const auto &kv) {
                return now - kv.second.seen > 1800;
            });
            std::erase_if(edits_, [this](const auto &kv) {
                return kv.first != focus && kv.second.seen + 1024 < frame_;
            });
        }
        if (accessibility_observer_) {
            const PublicAccessibility snapshot =
                export_public_accessibility(accessible_nodes_);
            accessibility_observer_(
                snapshot.nodes.empty() ? nullptr : snapshot.nodes.data(),
                static_cast<std::uint32_t>(snapshot.nodes.size()));
        }
    }

    Layer Ui::layer_at(float x, float y) const {
        Layer best = Layer::base;
        for (auto &[l, r] : prev_layer_rects_) {
            if (l > best && r.contains(x, y)) {
                best = l;
            }
        }
        return best;
    }

    void Ui::push_clip(Rect r) {
        clips_.push_back(intersect(r, clip()));
        p_->push_clip(r);
    }

    void Ui::pop_clip() {
        clips_.pop_back();
        p_->pop_clip();
    }

    bool Ui::hovering(Rect r) const {
        return !disabled && active_ == 0 && pointing(r);
    }

    bool Ui::pointing(Rect r) const {
        return in_->inside && layer_ == pointer_layer_ && intersect(r, clip()).contains(in_->x, in_->y);
    }

    Interaction Ui::interact(Id id, Rect r, bool focusable, bool activatable, bool ring) {
        Interaction it;
        if (disabled) {
            return it;
        }
        Rect hit = intersect(r, clip());
        const bool in_scroll = !scroll_stack_.empty();
        const bool focusable_visible = (hit.w > 0.0f && hit.h > 0.0f) || in_scroll;
        const bool base_focusable =
            focusable && layer_ == Layer::base && focusable_visible;
        const bool popup_focusable =
            focusable && layer_ == Layer::popup &&
            (popover_focus_drawing_ || menu_focus_drawing_) && focusable_visible;
        const bool modal_focusable =
            focusable && layer_ == Layer::modal && modal_focus_drawing_ &&
            focusable_visible;
        const bool focus_stop = base_focusable || popup_focusable || modal_focusable;
        if (focus_stop) {
            focusables_.push_back(Focusable{id, r, activatable, ring, menu_focus_drawing_,
                                            scroll_stack_, clip(), layer_,
                                            menu_drawing_level_});
        }
        it.hovered = in_->inside && layer_ == pointer_layer_ && (active_ == 0 || active_ == id) && hit.contains(in_->x, in_->y);
        it.px = it.drag_x = in_->x, it.py = it.drag_y = in_->y;
        for (auto &a : in_->actions) {
            if (a.consumed) {
                continue;
            }
            bool over = hit.contains(a.x, a.y) && layer_at(a.x, a.y) == layer_;
            if (a.press) {
                if (!over || (a.button != BTN_LEFT && a.button != BTN_RIGHT)) {
                    continue;
                }
                a.consumed = consumed_ = true;
                it.mods = a.mods;
                it.px = a.x, it.py = a.y;
                if (a.button == BTN_LEFT) {
                    it.pressed = true;
                    it.double_clicked |= a.double_click;
                    it.click_count = std::max(it.click_count, a.click_count > 0 ? a.click_count : 1u);
                    active_ = pressed_id_ = id;
                    press_x_ = a.x;
                    press_y_ = a.y;
                    press_dragged_ = false;
                } else if (a.button == BTN_RIGHT) {
                    it.right_clicked = true;
                }
            } else if (a.button == BTN_LEFT && active_ == id) {
                a.consumed = consumed_ = true;
                it.released = true;
                it.drag_x = a.x, it.drag_y = a.y;
                const float dx = a.x - press_x_;
                const float dy = a.y - press_y_;
                press_dragged_ |= dx * dx + dy * dy > drag_threshold * drag_threshold;
                it.dragged = press_dragged_;
                it.clicked |= over && !press_dragged_;
                if (press_dragged_) {
                    last_click_count_ = 0;
                }
                active_ = 0;
                press_dragged_ = false;
            }
        }
        it.held = active_ == id && in_->left_down;
        if (active_ == id) {
            it.dragged |= press_dragged_;
        }
        if (focus_stop && it.pressed) {
            focus = id;
            focus_visible_ = false;
        }
        const bool default_activate = activate_by_id_ == id;
        const auto requested_it =
            std::find(frame_activations_.begin(), frame_activations_.end(), id);
        const bool requested_activate = requested_it != frame_activations_.end();
        if (focus_stop && activatable &&
            ((activate_pending_ && focus == id) || default_activate || requested_activate)) {
            it.pressed = true;
            it.released = true;
            it.clicked = true;
            it.click_count = 1;
            activate_pending_ = false;
            activate_by_id_ = 0;
            if (requested_activate) {
                frame_activations_.erase(requested_it);
            }
            consumed_ = redraw_ = true;
        }
        return it;
    }

    bool Ui::context_click(Rect r, float *px, float *py) {
        if (disabled) {
            return false;
        }
        const Rect hit = intersect(r, clip());
        for (auto &a : in_->actions) {
            if (!a.consumed && a.press && a.button == BTN_RIGHT && hit.contains(a.x, a.y) && layer_at(a.x, a.y) == layer_) {
                a.consumed = consumed_ = true;
                if (px) {
                    *px = a.x;
                }
                if (py) {
                    *py = a.y;
                }
                return true;
            }
        }
        return false;
    }

    float Ui::animate(Id id, float target, float ms, Bezier curve, bool zero) {
        auto it = anims_.find(id);
        if (it == anims_.end()) {
            if (zero && (target == 0 || theme_->motion == 0)) {
                return target;
            }
            const float initial = zero ? 0.f : target;
            it = anims_.emplace(id, Anim{initial, initial, now, 0, curve, frame_}).first;
        }
        Anim &a = it->second;
        a.frame = frame_;
        float value = a.to;
        if (a.ms > 0) {
            const float t = static_cast<float>((now - a.start) * 1000 / a.ms);
            if (t < 1) {
                value = std::lerp(a.from, a.to, a.curve(t));
            } else {
                a.ms = 0;
            }
        }
        if (ms <= 0 || theme_->motion == 0) {
            value = target;
            a.to = target, a.ms = 0;
        } else if (target != a.to) {
            a = {value, target, now, ms * theme_->motion, curve, frame_};
        }
        if (value != target) {
            animating_ = true;
        } else if (zero && value == 0) {
            anims_.erase(it);
        }
        return value;
    }

    double Ui::follow(Id id, double initial, double target, float response_ms, float bounce, bool zero, bool tap) {
        const double response = static_cast<double>(response_ms) * theme_->motion / 1000;
        auto it = springs_.find(id);
        if (it == springs_.end()) {
            if (zero && ((target == 0 && !tap) || response <= 0)) {
                return target;
            }
            it = springs_.emplace(id, Following{{initial}, target, now, frame_}).first;
        }
        Following &s = it->second;
        s.motion.advance(s.target, now - s.time, response, bounce);
        s.target = target, s.time = now, s.frame = frame_;
        // A press and release can arrive in one frame. Give a short tap enough momentum to register,
        // without restarting a held button's return or depending on the monitor's refresh rate.
        if (tap && response > 0 && s.motion.value < 0.5) {
            s.motion.velocity = std::max(s.motion.velocity, (0.5 - s.motion.value) * 20 / response);
        }
        const double eps = std::max(0.005, std::abs(target) * 1e-9);
        if (response <= 0 || (std::abs(s.motion.value - target) < eps && std::abs(s.motion.velocity) < eps * 10)) {
            if (zero && target == 0) {
                springs_.erase(it);
                return 0;
            }
            s.motion = {target};
        } else {
            animating_ = true;
        }
        return s.motion.value;
    }

    float Ui::progress(double since, float ms, Bezier curve) {
        ms *= theme_->motion;
        if (ms <= 0) {
            return 1;
        }
        if (now < since) {
            wake(since);
            return 0;
        }
        const float t = static_cast<float>((now - since) * 1000 / ms);
        if (t >= 1) {
            return 1;
        }
        animating_ = true;
        return curve(t);
    }

    float Ui::overlay_progress(double opened, double closed, float enter_ms, float exit_ms) {
        if (closed < 0) {
            return progress(opened, enter_ms);
        }
        if (theme_->motion == 0) {
            return 0;
        }
        // Interrupted entrances must fade from the opacity at dismissal, without continuing to brighten.
        const float at_close = ease::emphasized(static_cast<float>((closed - opened) * 1000 / (enter_ms * theme_->motion)));
        return at_close * (1.f - progress(closed, exit_ms, ease::exit));
    }

    // Scrolling.

    constexpr float bar_hit = 10;

    static Rect thumb_rect(Rect view, float offset, float content, float max) {
        const float ratio = content > 0.f && view.h > 0.f ? view.h * view.h / content : view.h;
        float h = std::min(std::max(0.f, view.h), std::max(28.f, ratio));
        return {view.right() - bar_hit, view.y + (view.h - h) * (max > 0 ? offset / max : 0), bar_hit, h};
    }

    float Ui::begin_scroll(Id id, Rect view, float content) {
        Scroll &s = scrolls_[id];
        s.view = view, s.content = content, s.seen = now;
        s.layer = layer_;
        s.parent = scroll_stack_.empty() ? 0 : scroll_stack_.back();
        s.depth = static_cast<int>(scroll_stack_.size());
        s.frame = frame_;
        scroll_stack_.push_back(id);
        const Id previous_accessible_parent = accessible_parent_;
        accessibility_node(id, view, AccessibleRole::scroll_pane, {});
        accessible_scroll_parents_.push_back(previous_accessible_parent);
        accessible_parent_ = id;
        const double max = max_offset(s);

        bool input = in_->scroll_y != 0 || in_->scroll_stop;
        if (input && !wheel_taken_ &&
            (wheel_target_ == id || (wheel_target_ == 0 && hovering(view)))) {
            wheel_taken_ = consumed_ = true;
            if (in_->wheel) {
                if (s.smooth) {
                    // Time since the last frame belongs to the old target, including after a frame stall.
                    step_scroll(s);
                    if ((s.target - s.motion.value) * in_->scroll_y < 0) {
                        s.target = s.motion.value;
                    }
                } else {
                    s.target = s.motion.value, s.motion.velocity = 0, s.last_frame = now - 1 / 120.0;
                }
                s.target = std::clamp(s.target + in_->scroll_y, 0., max);
                s.smooth = true, s.coasting = false;
            } else if (in_->scroll_y != 0) {
                // Follow the fingers. A reversal starts a fresh velocity estimate instead of flinging the old way.
                const double dt = now - s.last_input;
                const double v = in_->scroll_y / std::clamp(dt, 1 / 240.0, 1 / 30.0);
                s.motion.velocity = !s.smooth && !s.coasting && dt < 0.1 && v * s.motion.velocity > 0 ? std::lerp(s.motion.velocity, v, 1 - std::exp(-dt / 0.018)) : v;
                s.motion.value = s.target = std::clamp(s.motion.value + in_->scroll_y, 0., max);
                s.smooth = s.coasting = false;
                s.last_input = now;
            }
            if (in_->scroll_stop && !in_->wheel && !s.smooth) {
                s.coasting = now - s.last_input < 0.1 && std::abs(s.motion.velocity) > 60;
                s.last_frame = now;
            }
            s.last_move = now;
        }
        step_scroll(s);

        if (content > view.h) {
            Id bar = sub_id(id, 0x5c);
            Interaction it = interact(bar, {view.right() - bar_hit, view.y, bar_hit, view.h});
            if (it.pressed) {
                Rect thumb = thumb_rect(view, s.motion.value, content, max);
                s.grab = thumb.contains(it.px, it.py) ? it.py - thumb.y : thumb.h / 2;
            }
            if ((it.pressed || it.held || it.released) && s.grab >= 0) {
                float travel = std::max(0.f, view.h - thumb_rect(view, 0, content, max).h);
                float y = std::clamp(it.drag_y - s.grab - view.y, 0.f, travel);
                s.motion.value = s.target = travel > 0 ? y / travel * max : 0;
                s.motion.velocity = 0;
                s.smooth = s.coasting = false;
                s.last_move = now;
            }
            if (!it.held) {
                s.grab = -1;
            }
        }
        push_clip(view);
        return s.motion.value;
    }

    void Ui::step_scroll(Scroll &s) {
        const double max = max_offset(s);
        const double dt = now - std::exchange(s.last_frame, now);
        auto &[offset, velocity] = s.motion;
        s.target = std::clamp(s.target, 0., max);
        if (s.smooth) {
            s.motion.advance(s.target, dt, 0.15 * theme_->motion);
            if (std::abs(s.target - offset) < 0.25 && std::abs(velocity) < 5) {
                s.motion = {s.target};
                s.smooth = false;
            }
            s.last_move = now;
        } else if (s.coasting && theme_->motion > 0) {
            const double decay = std::exp(-dt / 0.35);
            offset += velocity * 0.35 * (1 - decay);
            velocity *= decay;
            s.coasting = offset > 0 && offset < max && std::abs(velocity) > 15;
            s.last_move = now;
        } else {
            s.coasting = false;
        }
        offset = std::clamp(offset, 0., max);
        if ((offset <= 0 && velocity < 0) || (offset >= max && velocity > 0)) {
            velocity = 0;
        }
        animating_ |= s.smooth || s.coasting;
    }

    void Ui::end_scroll() {
        pop_clip();
        Id id = scroll_stack_.back();
        scroll_stack_.pop_back();
        if (!accessible_scroll_parents_.empty()) {
            accessible_parent_ = accessible_scroll_parents_.back();
            accessible_scroll_parents_.pop_back();
        }
        Scroll &s = scrolls_[id];
        if (s.content <= s.view.h) {
            return;
        }
        const Theme &t = *theme_;
        Rect track{s.view.right() - bar_hit, s.view.y, bar_hit, s.view.h};
        bool dragging = is_active(sub_id(id, 0x5c));
        bool hot = hovering(track) || dragging;
        bool recent = now - s.last_move < 1.0;
        if (recent) {
            wake(s.last_move + 1.0);
        }
        float shown = anim_zero(sub_id(id, 0x5d), hot || recent ? 1 : 0, hot || recent ? 100 : 400);
        if (shown <= 0.01f) {
            return;
        }
        float wide = anim_zero(sub_id(id, 0x5e), hot ? 1 : 0, 120);
        float w = 4 + 3 * wide;
        Rect thumb = thumb_rect(s.view, s.motion.value, s.content, max_offset(s));
        p_->rect({thumb.right() - w - 2, thumb.y + 2, w, thumb.h - 4}, t.text.with_alpha((0.25f + 0.2f * wide) * shown), w / 2);
    }

    void Ui::debug_scroll() {
        constexpr Color view_fill{0.25f, 0.75f, 1.0f, 0.08f};
        constexpr Color view_edge{0.25f, 0.75f, 1.0f, 0.85f};
        constexpr Color target_edge{1.0f, 0.75f, 0.25f, 0.9f};
        constexpr Color current_edge{0.30f, 0.95f, 0.55f, 0.9f};
        for (const auto &[id, s] : scrolls_) {
            if (s.frame != frame_ || s.view.w <= 0.0f || s.view.h <= 0.0f) {
                continue;
            }
            p_->rect(s.view, view_fill, 0);
            p_->rect(s.view, {}, 0, id == wheel_target_ ? target_edge : view_edge, 1.0f);
            const float max = max_offset(s);
            if (s.content <= s.view.h || max <= 0.0f) {
                continue;
            }
            const float current =
                std::clamp(static_cast<float>(s.motion.value) / max, 0.0f, 1.0f);
            const float target = std::clamp(static_cast<float>(s.target) / max, 0.0f, 1.0f);
            p_->hairline({s.view.x, s.view.y + (s.view.h - 1.0f) * current, s.view.w, 1.0f},
                         current_edge);
            p_->hairline({s.view.x, s.view.y + (s.view.h - 1.0f) * target, s.view.w, 1.0f},
                         target_edge);
        }
    }

    void Ui::scroll_to(Id id, float offset, bool smooth) {
        Scroll &s = scrolls_[id];
        s.seen = now;
        const bool laid_out = s.content > 0.f || s.view.h > 0.f;
        s.target = laid_out ? std::clamp(offset, 0.f, max_offset(s)) : std::max(0.f, offset);
        const bool glide = smooth && theme_->motion > 0;
        if (!glide) {
            s.motion = {s.target};
        } else if (!s.smooth) {
            s.motion.velocity = 0;
            s.last_frame = now;
        }
        s.smooth = glide, s.coasting = false;
        redraw_ = true;
    }

    std::optional<float> Ui::drag_y() const {
        if (disabled || !active_ || modal_open() || menu_open()) {
            return {};
        }
        for (const auto &a : in_->actions) {
            if (a.button == BTN_LEFT && !a.press && !a.consumed) {
                return a.y;
            }
        }
        return in_->left_down ? std::optional{in_->y} : std::nullopt;
    }

    float Ui::drag_scroll(Id id, float y, float top, float bottom, float dt) {
        Scroll &s = scrolls_[id];
        s.smooth = s.coasting = false;
        s.motion.velocity = 0;
        if (in_->left_down) {
            cursor = wl::Cursor::grabbing;
            constexpr float edge = 44;
            const float k = std::clamp((std::max(top - y, y - bottom) + edge) / edge, 0.f, 1.f);
            if (k > 0) {
                const double delta = (160 + 560 * k * k) * dt * (y < (top + bottom) / 2 ? -1 : 1);
                const double next = std::clamp(s.motion.value + delta, 0., static_cast<double>(max_offset(s)));
                if (next != s.motion.value) {
                    s.motion.value = s.target = next;
                    s.last_move = now;
                    keep_animating();
                }
            }
        }
        return s.motion.value;
    }

    // Menu, modal and toasts.

    void Ui::open_menu(float x, float y, std::vector<MenuItem> items) {
        cancel_pointer_press();
        if (!menu_open()) {
            focus_before_menu_ = focus;
            focus_visible_before_menu_ = focus_visible_;
        }
        menu_ = std::move(items);
        menu_levels_.clear();
        menu_levels_.push_back(MenuLevel{&menu_, 0});
        menu_drawing_level_ = 0;
        menu_x_ = x, menu_y_ = y, menu_time_ = now, menu_closed_ = -1;
        menu_focus_scope_ = menu_focus_drawing_ = false;
        scroll_to(id("menu-scroll"), 0, false);
        redraw_ = true;
    }

    void Ui::close_menu() {
        if (!menu_.empty() && menu_closed_ < 0) {
            cancel_pointer_press();
            menu_closed_ = now;
            menu_focus_scope_ = menu_focus_drawing_ = false;
            focus = focus_before_menu_;
            focus_visible_ = focus_visible_before_menu_ && focus != 0;
            focus_before_menu_ = 0;
            focus_visible_before_menu_ = false;
            if (!menu_levels_.empty()) {
                menu_levels_.resize(1);
            }
            std::erase_if(prev_layer_rects_, [](auto &lr) {
                return lr.first == Layer::popup;
            });
            redraw_ = true;
        }
    }

    void Ui::draw_menu() {
        if (menu_.empty() || menu_levels_.empty()) {
            menu_focus_scope_ = menu_focus_drawing_ = false;
            return;
        }
        const float shown = overlay_progress(menu_time_, menu_closed_, pace::steady, 120);
        if (menu_closed_ >= 0 && shown <= 0) {
            menu_.clear();
            menu_levels_.clear();
            menu_closed_ = -1;
            menu_focus_scope_ = menu_focus_drawing_ = false;
            redraw_ = true;
            return;
        }
        const Theme &t = *theme_;
        const TextStyle st = t.style(type::label, t.text);
        constexpr float item_h = 34, sep_h = 9, pad = 6;
        struct Metrics {
            float w = 0;
            float h = 0;
            float box_h = 0;
            bool scrollable = false;
            bool has_icons = false;
        };
        auto measure_menu = [&](const std::vector<MenuItem> &items) {
            Metrics m;
            for (const MenuItem &item : items) {
                m.has_icons = m.has_icons || !item.icon.empty();
                m.w = std::max(m.w, p_->measure(item.label, st) +
                                       ((item.checked || item.submenu || !item.children.empty())
                                            ? 18.f
                                            : 0.f));
                m.h += menu_separator(item) ? sep_h : item_h;
            }
            m.h += pad * 2;
            const float max_h = std::max(item_h + pad * 2, height - 8.f);
            m.scrollable = m.h > max_h;
            m.box_h = std::min(m.h, max_h);
            m.w = std::clamp(
                m.w + (m.has_icons ? 64.f : 40.f) + (m.scrollable ? 8.f : 0.f),
                m.has_icons ? 176.f : 136.f, 320.f);
            return m;
        };
        const bool open = menu_closed_ < 0;
        const bool previous_menu_drawing = menu_focus_drawing_;
        menu_focus_drawing_ = open;
        layer_ = Layer::popup;
        p_->set_alpha(shown);
        std::move_only_function<void()> chosen;
        std::unordered_map<Id, Rect> rows;

        auto open_submenu = [&](std::size_t level, std::size_t index,
                                MenuItem &item) {
            if (item.disabled || item.children.empty()) {
                return;
            }
            const Id item_id = menu_item_id(static_cast<int>(level), index);
            if (menu_levels_.size() > level + 1 &&
                menu_levels_[level + 1].parent_item == item_id) {
                if (menu_levels_.size() > level + 2) {
                    menu_levels_.resize(level + 2);
                    redraw_ = true;
                }
                return;
            }
            menu_levels_.resize(level + 1);
            menu_levels_.push_back(MenuLevel{&item.children, item_id, item.label});
            scroll_to(menu_scroll_id(static_cast<int>(menu_levels_.size()) - 1), 0,
                      false);
            redraw_ = true;
        };

        auto draw_level = [&](std::size_t level, std::vector<MenuItem> &items,
                              const Metrics &metrics, Rect r, Id menu_id,
                              Id scroll_id, Id menu_parent, bool add_layer_rect,
                              std::string_view accessible_name) {
            const Id previous_accessible_parent = accessible_parent_;
            const int previous_drawing_level = menu_drawing_level_;
            menu_drawing_level_ = static_cast<int>(level);
            if (open) {
                if (add_layer_rect) {
                    layer_rects_.push_back({Layer::popup, r});
                }
                accessible_parent_ = menu_parent;
                accessibility_node(menu_id, r, AccessibleRole::menu, accessible_name);
                accessible_parent_ = menu_id;
            }
            p_->shadow({r.x, r.y + 6, r.w, r.h}, t.radius + 2, 24,
                       t.shadow.with_alpha(0.8f));
            p_->shadow({r.x, r.y + 1.5f, r.w, r.h}, t.radius + 2, 4,
                       t.shadow.with_alpha(0.42f));
            p_->rect(r, t.elevated, t.radius + 2, t.surface_edge(1.3f), 1);
            const Rect view{r.x, r.y + pad, r.w, std::max(0.f, r.h - pad * 2)};
            const bool scrollable = metrics.scrollable;
            const float off =
                scrollable ? begin_scroll(scroll_id, view, metrics.h - pad * 2) : 0.f;
            const bool kb_enabled = open && focus_visible_;
            const float right_inset = pad + (scrollable ? 6.f : 0.f);
            const float text_x = metrics.has_icons ? 36.f : 12.f;
            float iy = view.y - off;
            for (std::size_t i = 0; i < items.size(); ++i) {
                auto &m = items[i];
                if (menu_separator(m)) {
                    p_->hairline({r.x + 10, iy + 4, r.w - 20 - (scrollable ? 6.f : 0.f), 1},
                                 t.line());
                    iy += sep_h;
                    continue;
                }
                Rect row{r.x + pad, iy, r.w - pad - right_inset, item_h};
                const Id item_id = menu_item_id(static_cast<int>(level), i);
                const bool has_children = !m.children.empty();
                const bool focusable = open && menu_focusable(m);
                const bool actionable = open && menu_activatable(m);
                auto it = interact(item_id, row, focusable, actionable, false);
                if (open) {
                    if (focusable) {
                        accessibility_node(item_id, row, AccessibleRole::menu_item, m.label,
                                          {}, m.checked, false, m.disabled);
                    } else {
                        accessibility_node(item_id, row, AccessibleRole::label, m.label);
                    }
                }
                if (it.hovered && actionable) {
                    cursor = wl::Cursor::pointer;
                }
                const bool kb_sel = kb_enabled && focus == item_id;
                const float hot =
                    (kb_sel || m.disabled)
                        ? 0.f
                        : anim_zero(item_id, it.hovered ? 1.f : 0.f, pace::snap);
                if (kb_sel || hot > 0) {
                    p_->rect(row, (m.danger ? t.danger.with_alpha(0.12f) : t.fill(1.35f))
                                       .with_alpha(kb_sel ? 1.f : hot),
                             t.radius_s());
                }
                Color fg = m.danger ? t.danger : m.disabled ? t.faint() : t.text;
                if (!m.icon.empty()) {
                    p_->icon(m.icon, {row.x + 10, row.y + (row.h - 16) / 2, 16, 16},
                             m.disabled ? t.faint() : m.danger ? t.danger : t.text_dim);
                }
                const float trail = (m.submenu || has_children || m.checked) ? 26.f : 12.f;
                p_->text_in({row.x + text_x, row.y,
                             std::max(0.f, row.w - text_x - trail), row.h},
                            m.label, {.size = st.size, .color = fg});
                if (m.submenu || has_children) {
                    p_->icon("chevron-right",
                             {row.right() - 22, row.y + (row.h - 14) / 2, 14, 14},
                             t.faint());
                } else if (m.checked) {
                    p_->icon("check",
                             {row.right() - 24, row.y + (row.h - 16) / 2, 16, 16},
                             t.accent);
                }
                rows[item_id] = row;
                if (open && it.hovered && actionable && has_children) {
                    open_submenu(level, i, m);
                }
                if (it.clicked && actionable) {
                    if (has_children) {
                        open_submenu(level, i, m);
                    } else if (m.action) {
                        chosen = std::move(m.action);
                    }
                }
                iy += item_h;
            }
            if (scrollable) {
                end_scroll();
            }
            if (open) {
                interact(menu_id, r);
            }
            accessible_parent_ = previous_accessible_parent;
            menu_drawing_level_ = previous_drawing_level;
        };

        const Metrics root_metrics = measure_menu(menu_);
        float x = std::clamp(menu_x_, 4.f, std::max(4.f, width - root_metrics.w - 4));
        float y = menu_y_ + root_metrics.box_h > height - 4
                      ? std::max(4.f, menu_y_ - root_metrics.box_h)
                      : menu_y_;
        y = std::clamp(y, 4.f, std::max(4.f, height - root_metrics.box_h - 4));
        const Rect root_rect{x, y, root_metrics.w, root_metrics.box_h};
        if (open) {
            layer_rects_.push_back({Layer::popup, root_rect});
        }
        Rect draw_root = root_rect;
        draw_root.y += (menu_y_ > y ? 6 : -6) * (1 - shown);
        draw_level(0, menu_, root_metrics, draw_root, menu_menu_id(0),
                   menu_scroll_id(0), accessible_parent_, false, {});

        for (std::size_t level = 1; level < menu_levels_.size(); ++level) {
            std::vector<MenuItem> *items_ptr = menu_levels_[level].items;
            const Id parent_item = menu_levels_[level].parent_item;
            if (items_ptr == nullptr) {
                continue;
            }
            const Metrics metrics = measure_menu(*items_ptr);
            auto row_it = rows.find(parent_item);
            const Rect parent_row =
                row_it != rows.end() ? row_it->second
                                     : Rect{x + root_metrics.w, y, 0, item_h};
            float child_x = parent_row.right() + 2.f;
            if (child_x + metrics.w > width - 4.f) {
                child_x = parent_row.x - metrics.w - 2.f;
            }
            child_x = std::clamp(child_x, 4.f,
                                 std::max(4.f, width - metrics.w - 4.f));
            const float child_y =
                std::clamp(parent_row.y, 4.f,
                           std::max(4.f, height - metrics.box_h - 4.f));
            const Rect child_rect{child_x, child_y, metrics.w, metrics.box_h};
            const std::string menu_name = menu_levels_[level].name;
            draw_level(level, *items_ptr, metrics, child_rect,
                       menu_menu_id(static_cast<int>(level)),
                       menu_scroll_id(static_cast<int>(level)), parent_item, true,
                       menu_name);
        }

        const int active_level = menu_active_level();
        bool focus_in_active = false;
        Id first_active = 0;
        for (const Focusable &entry : focusables_) {
            if (entry.menu && entry.menu_level == active_level) {
                if (first_active == 0) {
                    first_active = entry.id;
                }
                if (entry.id == focus) {
                    focus_in_active = true;
                }
            }
        }
        if (open && first_active != 0) {
            if (!focus_in_active) {
                focus = first_active;
                redraw_ = true;
            }
            menu_focus_scope_ = true;
        } else {
            menu_focus_scope_ = false;
        }
        menu_focus_drawing_ = previous_menu_drawing;
        p_->set_alpha(1);
        layer_ = Layer::base;
        menu_drawing_level_ = 0;
        if (chosen) {
            close_menu();
            chosen();
            redraw_ = true;
        }
    }

    void Ui::open_modal(float w, float h, std::move_only_function<void(Ui &, Rect)> body,
                        bool bare, std::string_view accessible_name) {
        cancel_pointer_press();
        if (!modal_open()) {
            focus_before_modal_ = focus;
            focus_visible_before_modal_ = focus_visible_;
        }
        if (auto cb = std::exchange(modal_on_close_, nullptr)) {
            cb();
        }
        modal_ = std::move(body);
        modal_bare_ = bare;
        modal_accessible_name_.assign(accessible_name);
        modal_w_ = w, modal_h_ = h, modal_time_ = now;
        modal_closed_ = -1;
        modal_focus_scope_ = false;
        focus = prev_focus_ = 0;
        redraw_ = true;
    }

    void Ui::draw_modal() {
        if (!modal_) {
            modal_focus_scope_ = modal_focus_drawing_ = false;
            return;
        }
        const Theme &t = *theme_;
        Rect all{0, 0, width, height};
        const float shown = overlay_progress(modal_time_, modal_closed_, 280, 160);
        if (modal_closed_ >= 0 && shown <= 0) {
            modal_ = nullptr;
            modal_closed_ = -1;
            modal_focus_scope_ = modal_focus_drawing_ = false;
            redraw_ = true;
            return;
        }
        layer_ = Layer::modal;
        layer_rects_.push_back({Layer::modal, all});
        p_->set_alpha(shown);
        p_->rect(all, {0, 0, 0, t.dark ? 0.56f : 0.32f}, window_radius);
        const float max_w = std::max(280.f, width - 32.f), max_h = std::max(180.f, height - 32.f);
        const float pw = std::min(spring(id("modal-w"), std::min(modal_w_, max_w), 300), max_w);
        const float ph = std::min(spring(id("modal-h"), std::min(modal_h_, max_h), 300), max_h);
        Rect panel = center(all, pw, ph);
        panel = panel.inset((1 - shown) * 8);
        panel.y += (1 - shown) * 10;
        const Id dialog_id = id("modal");
        accessibility_node(dialog_id, panel, AccessibleRole::dialog,
                           modal_accessible_name_);
        const Id previous_accessible_parent = accessible_parent_;
        accessible_parent_ = dialog_id;
        auto body = std::move(modal_); // the body may replace the modal while it runs
        modal_running_ = true;
        const bool previous_modal_drawing = modal_focus_drawing_;
        modal_focus_drawing_ = modal_open();
        std::size_t body_start = focusables_.size();
        {
            Enabled live(*this, modal_closed_ < 0, 1.f);
            if (modal_bare_) {
                body_start = focusables_.size();
                body(*this, panel);
            } else {
                const Rect inner = panel.inset(28, 24);
                p_->shadow({panel.x, panel.y + 12, panel.w, panel.h}, t.radius_l() + 4, 56, t.shadow);
                p_->shadow({panel.x, panel.y + 2, panel.w, panel.h}, t.radius_l() + 4, 4, t.shadow.with_alpha(0.45f));
                p_->rect(panel, t.elevated, t.radius_l() + 4, t.surface_edge(1.3f), 1);
                if (icon_button(id("modal-close"), {inner.right() - 30, inner.y, 30, 30}, "x", 16, false, translate("Close"))) {
                    close_modal();
                }
                body_start = focusables_.size();
                body(*this, inner);
            }
        }
        accessible_parent_ = previous_accessible_parent;
        modal_focus_drawing_ = previous_modal_drawing;
        modal_running_ = false;
        if (!modal_) {
            modal_ = std::move(body);
        }
        if (modal_closed_ < 0) {
            interact(id("modal-panel"), panel);
            if (interact(id("modal-backdrop"), all).clicked) {
                close_modal();
            }
        }
        Id first_modal = 0;
        Id first_body = 0;
        bool focus_is_modal = false;
        std::size_t index = 0;
        for (const Focusable &entry : focusables_) {
            if (entry.layer == Layer::modal) {
                if (first_modal == 0) {
                    first_modal = entry.id;
                }
                if (index >= body_start && first_body == 0) {
                    first_body = entry.id;
                }
                if (entry.id == focus) {
                    focus_is_modal = true;
                }
            }
            ++index;
        }
        if (modal_open() && first_modal != 0) {
            const bool overlay_holds_focus = menu_open() || popover_focus_scope_;
            if (!focus_is_modal && !overlay_holds_focus) {
                focus = first_body != 0 ? first_body : first_modal;
                redraw_ = true;
            }
            modal_focus_scope_ = true;
            if (focus_visible_) {
                draw_focus_ring(Layer::modal);
            }
        } else {
            modal_focus_scope_ = false;
        }
        p_->set_alpha(1);
        layer_ = Layer::base;
    }

    void Ui::confirm(std::string title, std::string detail, std::string action, std::string icon, std::move_only_function<void()> on_confirm) {
        const std::string accessible_title = title;
        open_modal(400, 220,
                   [title = std::move(title), detail = std::move(detail), action = std::move(action), icon = std::move(icon), on_confirm = std::move(on_confirm),
                    initial = true](Ui &u, Rect r) mutable {
                       const Theme &t = u.theme();
                       if (initial) {
                           initial = false;
                           u.focus = u.id("confirm-ok");
                           u.focus_visible_ = false;
                       }
                       u.label({r.x, r.y, r.w - 40, 30}, title, t.style(type::title, t.text, text::semibold));
                       const TextStyle body = t.style(type::label, t.text_dim);
                       const TextBlockResult block =
                           u.label_block({r.x, r.y + 44, r.w, 3.0f * 22},
                                         detail, body,
                                         {.max_lines = 3, .line_height = 22.0f, .balanced = true});
                       const size_t shown = static_cast<size_t>(std::max(block.lines, 1));
                       u.resize_modal(400, 48 + 44 + static_cast<float>(shown) * 22 + 28 + control::large);
                       const std::string cancel_label = u.translate("Cancel");
                       const float ok_w = std::max(96.f, u.button_width(action, !icon.empty())), cancel_w = std::max(84.f, u.button_width(cancel_label));
                       const Rect ok{r.right() - ok_w, r.bottom() - control::large, ok_w, control::large};
                       const Rect cancel{ok.x - cancel_w - 8, ok.y, cancel_w, ok.h};
                       const bool cancel_clicked = u.button(u.id("confirm-cancel"), cancel, cancel_label, ButtonKind::ghost);
                       const bool ok_clicked = u.button(u.id("confirm-ok"), ok, action, ButtonKind::danger, icon);
                       if (cancel_clicked) {
                           u.close_modal();
                       } else if (ok_clicked) {
                           u.close_modal();
                           if (auto fn = std::exchange(on_confirm, nullptr)) {
                               fn();
                           }
                       }
                   },
                   false, accessible_title);
    }

    void Ui::toast(std::string text, std::string icon, bool error, std::string action_label, std::move_only_function<void()> on_action, std::string key) {
        auto it = std::ranges::find_if(toasts_, [&](const Toast &ts) {
            if (ts.dismissing) {
                return false;
            }
            if (!key.empty()) {
                return ts.key == key;
            }
            return ts.key.empty() && ts.text == text && ts.icon == icon && ts.error == error && ts.action_label.empty() && action_label.empty();
        });
        if (it != toasts_.end()) {
            it->text = std::move(text);
            it->icon = std::move(icon);
            it->error = error;
            it->action_label = std::move(action_label);
            it->on_action = std::move(on_action);
            it->reset_timer = true;
        } else {
            toasts_.push_back({++toast_serial_, std::move(key), std::move(text), std::move(icon), error, std::move(action_label), std::move(on_action)});
            if (toasts_.size() > 3) {
                toasts_.erase(toasts_.begin());
            }
        }
        redraw_ = true;
    }

    void Ui::draw_toasts() {
        std::erase_if(toasts_, [this](const Toast &t) {
            return t.start >= 0 && now >= t.until;
        });
        const Theme &t = *theme_;
        const TextStyle st = t.style(type::label, t.text);
        float y = height - toast_bottom;
        std::move_only_function<void()> chosen_action;
        uint64_t dismissed_serial = 0;
        const double fade = 0.22 * t.motion;
        for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
            Toast &ts = *it;
            const bool has_action = !ts.action_label.empty() && (bool(ts.on_action) || ts.dismissing);
            const double dur = ts.error ? 6 : has_action ? 5 : 3;
            if (ts.start < 0) {
                ts.start = now;
                ts.until = now + dur;
                ts.reset_timer = false;
            } else if (ts.reset_timer) {
                ts.until = now + dur;
                ts.reset_timer = false;
            }
            float in = progress(ts.start, 320);
            float out = 1;
            if (now < ts.until - fade) {
                wake(ts.until - fade);
            } else {
                out = 1 - progress(ts.until - fade, 220, ease::exit);
            }
            const float action_w = has_action ? std::max(52.f, button_width(ts.action_label)) : 0.f;
            const float extra = has_action ? action_w + 4.f : 0.f;
            const float max_tw = std::max(80.f, width - 160 - extra);
            const float tw = std::min(p_->measure(ts.text, st), max_tw);
            const float target_w = tw + 56 + extra;
            const float total_w = spring(sub_id(id("toast-w"), ts.serial), target_w, 180.f);
            Rect r{(width - total_w) / 2, y - 40 + (1 - in) * 16, total_w, 40};
            p_->set_alpha(in * out);
            p_->shadow({r.x, r.y + 6, r.w, r.h}, t.round(r.h), 24, t.shadow.with_alpha(0.8f));
            p_->shadow({r.x, r.y + 1.5f, r.w, r.h}, t.round(r.h), 4, t.shadow.with_alpha(0.42f));
            p_->rect(r, t.elevated, t.round(r.h), t.surface_edge(1.3f), 1);
            p_->icon(ts.icon, {r.x + 16, r.y + 12, 16, 16}, ts.error ? t.danger : t.accent);
            const float text_w = std::max(0.f, total_w - 56 - extra);
            p_->text_in({r.x + 40, r.y, text_w + 1, r.h}, ts.text, st);
            if (has_action) {
                layer_ = Layer::toast;
                if (!ts.dismissing) {
                    layer_rects_.push_back({Layer::toast, r});
                }
                const Rect btn{r.right() - action_w - 6, r.y + 6, action_w, 28};
                {
                    Enabled live(*this, !ts.dismissing, 1.f);
                    if (button(sub_id(id("toast-action"), ts.serial), btn, ts.action_label, ButtonKind::tonal)) {
                        chosen_action = std::move(ts.on_action);
                        dismissed_serial = ts.serial;
                    }
                    if (!ts.dismissing) {
                        interact(sub_id(id("toast-box"), ts.serial), r);
                    }
                }
                layer_ = Layer::base;
            }
            y -= 48 * in * out;
        }
        p_->set_alpha(1);
        if (dismissed_serial) {
            for (auto &ts : toasts_) {
                if (ts.serial == dismissed_serial) {
                    ts.dismissing = true;
                    ts.until = std::min(ts.until, now + fade);
                    break;
                }
            }
            redraw_ = true;
        }
        if (chosen_action) {
            chosen_action();
            redraw_ = true;
        }
    }

    void Ui::tooltip(Id id, Rect anchor, std::string_view text, bool immediate) {
        if (text.empty()) {
            return;
        }
        tip_asked_ = true;
        if (tip_.id != id) {
            tip_ = {id, anchor, std::string(text), immediate ? now - 10.0 : now};
        } else {
            tip_.anchor = anchor;
            if (tip_.text != text) {
                tip_.text.assign(text);
            }
            if (immediate) {
                tip_.since = now - 10.0;
            }
        }
    }

    void Ui::draw_tip() {
        if (!tip_asked_) {
            tip_ = {};
        }
        // Moving along a row of buttons, the next tip comes at once.
        const double wait = now - tip_seen_ < 0.4 ? 0.05 : 0.6;
        const bool due = tip_.id && now - tip_.since >= wait;
        if (tip_.id && !due && std::isfinite(tip_.since)) {
            wake(tip_.since + wait);
        }
        if (due) {
            if (tip_shown_.id != tip_.id) {
                tip_shown_ = tip_;
            } else {
                tip_shown_.anchor = tip_.anchor;
                if (tip_shown_.text != tip_.text) {
                    tip_shown_.text = tip_.text;
                }
            }
        }
        const float shown = anim_zero(id("tooltip"), due ? 1 : 0, due ? 140 : 100);
        if (shown <= 0 || !tip_shown_.id) {
            tip_shown_ = {};
            tip_was_shown_ = false;
            return;
        }
        tip_seen_ = now;
        const Theme &t = *theme_;
        const TextStyle st = t.style(type::caption, t.text);
        const float desired_w = std::ceil(p_->measure(tip_shown_.text, st)) + 20;
        const Rect &a = tip_shown_.anchor;
        const Rect safe{8.0f, 8.0f, std::max(0.0f, width - 16.0f),
                        std::max(0.0f, height - 16.0f)};
        const Rect placed =
            layout::place_floating(a, Size{desired_w, 28.0f}, safe, 8.0f, true);
        const bool below = placed.y >= a.bottom();
        const float glide_ms = tip_was_shown_ ? 140.f : 0.f;
        const float w = spring(id("tip-w"), placed.w, glide_ms);
        const float x = std::clamp(spring(id("tip-x"), placed.x, glide_ms), 8.f,
                                   std::max(8.f, width - 8 - w));
        const float y = std::clamp(spring(id("tip-y"), placed.y, glide_ms) +
                                       (below ? -4.f : 4.f) * (1 - shown),
                                   8.f, std::max(8.f, height - 8 - placed.h));
        tip_was_shown_ = true;
        const Rect r{std::round(x), std::round(y), std::round(w), placed.h};
        p_->set_alpha(shown);
        p_->shadow({r.x, r.y + 3, r.w, r.h}, t.radius_s(), 12, t.shadow.with_alpha(0.6f));
        p_->shadow({r.x, r.y + 1, r.w, r.h}, t.radius_s(), 4, t.shadow.with_alpha(0.35f));
        Color paper = t.elevated;
        paper.a = 1;
        p_->rect(r, paper, t.radius_s(), t.surface_edge(1.3f), 1);
        label(r, tip_shown_.text, st, Align::center);
        p_->set_alpha(1);
    }

} // namespace libliui::ui
