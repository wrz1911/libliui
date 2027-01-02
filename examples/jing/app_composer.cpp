#include "app_window.hpp"
#include <libliui/ui/menu.hpp>
#include <libliui/ui/layout.hpp>
#include "rpc_messages.hpp"
#include "app_common.hpp"
#include "app_model_bridge.hpp"
#include "app_remote_client.hpp"
#include "app_rpc_server.hpp"
#include "jing_app_state.hpp"
#include <libliui/core/base64.hpp>
#include <libliui/unix/unix.hpp>
#include <libliui/desktop/desktop.h>
#include <libliui/tray/tray.h>
#include <libliui/ui/markdown.hpp>
#include <libliui/ui/markdown_edit.hpp>

namespace jing::app {

void App::notify_window_focus(bool focused) {
        window_active_.store(focused && !window_minimized_.load());
        if (focused) {
            const bool was_minimized = window_minimized_.exchange(false);
            agent_hidden_window_.store(false);
            if (was_minimized) {
                update_tray_menu();
            }
        }
        request_frame();
    }

void App::set_input_text(std::string text) {
        input_clear_state();
        if (input_edit_) {
            (void)input_edit_->set_text(text);
        }
        request_frame();
    }


void App::apply_welcome_starter(int index) {
        if (index < 0 || index >= 3) return;
        const auto prompts = welcome_starter_prompts();
        std::string base(input_text());
        if (!base.empty() && base.back() != ' ' && base.back() != '\n') {
            base.push_back(' ');
        }
        base += prompts[static_cast<std::size_t>(index)];
        set_input_text(std::move(base));
        if (input_edit_) {
            const std::size_t end = input_edit_->text().size();
            (void)input_edit_->set_selection(end, end);
        }
        if (!input_focused_) set_input_focus(true);
        request_frame();
    }

void App::draw_welcome_starter_overlay(libliui::ui::Canvas &canvas) {
        // 与 draw_entries_view 内部 no_entries（cache.entry_count()==0）调用 draw_empty_state 的条件逐帧同源。
        welcome_starter_visible_frame_ = false;
        welcome_starter_rects_frame_ = {Rect{0, 0, 0, 0}, Rect{0, 0, 0, 0}, Rect{0, 0, 0, 0}};
        if (center_tab_ == CenterTab::trajectory || conversation_view_cache_.entry_count() != 0) {
            return;
        }
        bool roomy = false;
        const auto rects = welcome_starter_card_rects(conversation_viewport_rect(), &roomy);
        if (!roomy) return;
        welcome_starter_visible_frame_ = true;
        welcome_starter_rects_frame_ = rects;
        auto *cc = canvas.base().native_handle();
        libliui_color focus_c{};
        const bool has_focus_c = (libliui_ui_theme_color(theme_->native_handle(),
                                                           LIBLIUI_UI_THEME_COLOR_FOCUS_RING, &focus_c) ==
                                  LIBLIUI_RESULT_OK);
        for (int i = 0; i < 3; ++i) {
            const Rect &r = rects[static_cast<std::size_t>(i)];
            const std::string node_id = "jing.welcome.starter." + std::to_string(i);
            button_bridge_frame_.push_back(ButtonBridgeItem{node_id, node_id, r, false});
            const bool hov = view_state_.pointer_inside && contains(r, view_state_.pointer_x, view_state_.pointer_y);
            if (hov) {
                libliui_color accent{};
                if (libliui_ui_theme_color(theme_->native_handle(), LIBLIUI_UI_THEME_COLOR_ACCENT, &accent) == LIBLIUI_RESULT_OK) {
                    (void)libliui_core_canvas_fill_rect(cc, libliui_rect{r.x, r.y, r.width, r.height},
                                                        libliui_color{accent.r, accent.g, accent.b, 0.09f}, 8.0f);
                }
                (void)canvas.stroke(r, 8.0f, 1.0f, ThemeColor::accent);
            }
            if (view_state_.focused_control_id == node_id && has_focus_c) {
                (void)libliui_core_canvas_stroke_rect(cc, libliui_rect{r.x - 2.0f, r.y - 2.0f,
                                                                    r.width + 4.0f, r.height + 4.0f},
                                                      focus_c, 10.0f, 2.0f);
            }
        }
    }

void App::input_clear_state() {
        if (input_edit_) {
            (void)input_edit_->set_text(std::string_view{});
        }
        input_scroll_line_ = 0;
        input_max_scroll_line_ = 0;
        input_scroll_x_ = 0.0f;
        input_dragging_ = false;
        input_wheel_detached_ = false;
        input_scrollbar_dragging_ = false;
    }

std::pair<std::size_t, std::size_t> App::search_selection() const {
        if (!search_edit_) {
            return {0, 0};
        }
        return std::minmax(search_edit_->anchor(),
                           search_edit_->cursor());
    }

void App::search_set_cursor(std::size_t target, bool extend) {
        if (!search_edit_) {
            return;
        }
        target = std::min(target, search_edit_->text().size());
        (void)search_edit_->set_selection(
            extend ? search_edit_->anchor() : target, target);
    }

void App::search_insert_text(std::string_view text) {
        if (!search_edit_ || text.empty()) {
            return;
        }
        (void)search_edit_->insert_text(text);
        search_refresh();
    }

void App::toggle_right_panel_collapsed() {
        view_state_.right_panel_collapsed =
            !view_state_.right_panel_collapsed;
        if (view_state_.right_panel_collapsed) {
            view_state_.terminal_focus_job_id.clear();
        }
        // 立即同步全局布局开关（后续 finish() 会立即 sync_world，不能等下一帧 prepare_frame_data）。
        set_right_panel_collapsed(view_state_.right_panel_collapsed);
        if (session_store) {
            (void)session_store->set_app_setting(
                "right_collapsed",
                view_state_.right_panel_collapsed ? "1" : "0");
        }
        world_dirty_ = true;
        request_frame();
    }

void App::set_terminal_input_focus(const std::string &key) {
        if (!terminal_edit_) {
            if (auto created = TextEdit::create(false)) {
                terminal_edit_.emplace(std::move(*created));
            }
        }
        if (view_state_.terminal_focus_job_id == key) {
            return;
        }
        if (!view_state_.terminal_focus_job_id.empty() && terminal_edit_) {
            view_state_.terminal_drafts[view_state_.terminal_focus_job_id] =
                std::string(terminal_edit_->text());
        }
        view_state_.terminal_focus_job_id = key;
        if (key.empty()) {
            if (terminal_edit_) {
                (void)terminal_edit_->clear_preedit();
                (void)terminal_edit_->set_text(std::string());
            }
            return;
        }
        if (terminal_edit_) {
            (void)terminal_edit_->clear_preedit();
            const auto it = view_state_.terminal_drafts.find(key);
            const std::string draft =
                it != view_state_.terminal_drafts.end() ? it->second
                                                       : std::string();
            (void)terminal_edit_->set_text(draft);
            const std::size_t end = terminal_edit_->text().size();
            (void)terminal_edit_->set_selection(end, end);
        }
        if (input_focused_) {
            set_input_focus(false);
        }
        if (search_focused_) {
            set_search_focus(false);
        }
    }

void App::submit_terminal_input() {
        if (view_state_.terminal_focus_job_id.empty() || !terminal_edit_) {
            return;
        }
        std::string key = view_state_.terminal_focus_job_id;
        std::string text(terminal_edit_->text());
        std::string job_id = key;
        // key 可能是 "job:<job_id>" 形式或直接 job_id
        if (job_id.starts_with("job:")) {
            job_id = job_id.substr(4);
        } else {
            // 非 job id 的组：若对应 TerminalGroup 已解析出 job_id 则投递给它
            for (const auto &g : build_terminal_groups()) {
                if (g.key == key && !g.job_id.empty()) {
                    job_id = g.job_id;
                    break;
                }
            }
        }
        if (agent && !job_id.empty() && !text.empty()) {
            try {
                const std::string res =
                    agent->write_shell_input(job_id, text + "\n");
                status = "已发送到 " + job_id + " 终端";
                (void)res;
            } catch (...) {
                status = "终端输入发送失败";
            }
            (void)terminal_edit_->clear_preedit();
            (void)terminal_edit_->set_text(std::string());
            view_state_.terminal_drafts[key].clear();
        } else {
            status = "当前分组没有可写入的运行中 shell 作业";
        }
        refresh_jobs_snapshot();
        request_frame();
    }

bool App::handle_terminal_input_key(const KeyEvent &event) {
        if (view_state_.terminal_focus_job_id.empty() || !terminal_edit_) {
            return false;
        }
        const bool ctrl = (event.mods & key_mod_ctrl) != 0;
        if (event.keysym == XKB_KEY_Escape) {
            set_terminal_input_focus("");
            request_frame();
            return true;
        }
        if (event.keysym == XKB_KEY_Return || event.keysym == XKB_KEY_KP_Enter) {
            submit_terminal_input();
            return true;
        }
        const std::string_view text = terminal_edit_->text();
        if (event.keysym == XKB_KEY_Left || event.keysym == XKB_KEY_Right ||
            event.keysym == XKB_KEY_Home || event.keysym == XKB_KEY_End) {
            std::size_t target = terminal_edit_->cursor();
            const std::size_t cur = target;
            if (event.keysym == XKB_KEY_Home) {
                target = 0;
            } else if (event.keysym == XKB_KEY_End) {
                target = text.size();
            } else if (event.keysym == XKB_KEY_Left) {
                target = cur > 0 ? cur - 1 : 0;
                // UTF-8 continuation bytes backtrack
                while (target > 0 &&
                       (static_cast<unsigned char>(text[target]) & 0xC0u) == 0x80u) {
                    --target;
                }
            } else {
                target = std::min(text.size(), cur + 1);
                while (target < text.size() &&
                       (static_cast<unsigned char>(text[target]) & 0xC0u) == 0x80u) {
                    ++target;
                }
            }
            (void)terminal_edit_->set_selection(target, target);
            request_frame();
            return true;
        }
        if (ctrl && (event.keysym == XKB_KEY_a || event.keysym == XKB_KEY_A)) {
            (void)terminal_edit_->select_all();
            request_frame();
            return true;
        }
        if (ctrl && (event.keysym == XKB_KEY_c || event.keysym == XKB_KEY_C)) {
            if (window) {
                (void)window->copy_text(terminal_edit_->selection());
            }
            return true;
        }
        if (event.keysym == XKB_KEY_BackSpace) {
            (void)terminal_edit_->delete_backward(ctrl);
            request_frame();
            return true;
        }
        if (event.keysym == XKB_KEY_Delete) {
            (void)terminal_edit_->delete_forward(ctrl);
            request_frame();
            return true;
        }
        const bool alt = (event.mods & key_mod_alt) != 0;
        const bool super = (event.mods & key_mod_super) != 0;
        if (!ctrl && !alt && !super && !event.text.empty()) {
            (void)terminal_edit_->insert_key_text(event.text);
            request_frame();
            return true;
        }
        return true;
    }

std::vector<TerminalGroup> App::build_terminal_groups() const {
        std::vector<TerminalGroup> groups;
        if (!session_store) {
            return groups;
        }
        const auto entries = session_store->entries_snapshot();
        if (!entries) {
            return groups;
        }
        for (const Entry &e : *entries) {
            if (e.channel != Entry::Channel::system) {
                continue;
            }
            if (e.title == "shell" || e.title == "shell · 命令") {
                TerminalGroup g;
                g.command = e.text;
                try {
                    if (!e.text.empty() && e.text.front() == '{') {
                        const auto j = nlohmann::json::parse(e.text);
                        if (j.is_object() && j.contains("command") &&
                            j["command"].is_string()) {
                            g.command = j["command"].get<std::string>();
                        }
                    }
                } catch (...) {
                }
                if (g.command.empty()) {
                    g.command = "shell";
                }
                groups.push_back(std::move(g));
            } else if (is_shell_stream_entry(e)) {
                if (groups.empty()) {
                    TerminalGroup g;
                    g.command = "shell 实时输出";
                    groups.push_back(std::move(g));
                }
                std::string &buf = groups.back().output;
                std::string chunk = e.text;
                while (!chunk.empty() && chunk.back() == '\n') {
                    chunk.pop_back();
                }
                if (chunk.empty()) {
                    continue;
                }
                if (!buf.empty() && buf.back() != '\n') {
                    buf.push_back('\n');
                }
                buf += chunk;
                constexpr std::size_t kMaxBuf = 24u * 1024u;
                if (buf.size() > kMaxBuf) {
                    buf = buf.substr(buf.size() - (kMaxBuf - 4096u));
                }
            } else if (e.title.starts_with("shell") &&
                       e.title.find("结果") != std::string::npos) {
                if (groups.empty()) {
                    TerminalGroup g;
                    g.command = e.title;
                    groups.push_back(std::move(g));
                }
                if (const auto sh = parse_shell_display(e)) {
                    if (groups.back().job_id.empty() && !sh->job_id.empty()) {
                        groups.back().job_id = sh->job_id;
                    }
                    if (sh->cancelled) {
                        groups.back().cancelled = true;
                        groups.back().finished = true;
                        groups.back().stop_requested = true;
                    }
                    if (!sh->exit_code.empty()) {
                        groups.back().finished = true;
                        groups.back().has_exit = true;
                        try {
                            groups.back().exit_code =
                                std::stoi(sh->exit_code);
                        } catch (...) {
                        }
                    }
                    if (sh->cancelled || sh->timed_out) {
                        groups.back().finished = true;
                    }
                    // 终端卡证据链：stderr 承载编译报错/堆栈，不能只显示「无标准输出」。
                    if (groups.back().output.empty()) {
                        std::string merged = sh->stdout_text;
                        if (!sh->stderr_text.empty()) {
                            if (!merged.empty() && merged.back() != '\n') {
                                merged.push_back('\n');
                            }
                            merged += sh->stderr_text;
                        }
                        groups.back().output = merged;
                    } else if (!sh->stderr_text.empty()) {
                        // 实时流可能只拼了 stdout：若末尾未包含本次 stderr 则追加。
                        std::string err_tail = sh->stderr_text;
                        while (!err_tail.empty() && err_tail.back() == '\n') {
                            err_tail.pop_back();
                        }
                        if (!err_tail.empty() &&
                            groups.back().output.find(err_tail) == std::string::npos) {
                            if (groups.back().output.back() != '\n') {
                                groups.back().output.push_back('\n');
                            }
                            groups.back().output += err_tail;
                        }
                    }
                }
            }
        }
        // Cross-check running/finished status with jobs_snapshot_ (ShellJobInfo)
        for (auto &g : groups) {
            for (const auto &j : jobs_snapshot_) {
                if (!g.job_id.empty() && j.id == g.job_id) {
                    g.finished = j.finished;
                    if (j.has_exit_code) {
                        g.has_exit = true;
                        g.exit_code = j.exit_code;
                    }
                    if (g.command == "shell" && !j.command.empty()) {
                        g.command = j.command;
                    }
                    if (j.stop_requested) {
                        g.stop_requested = true;
                    }
                }
            }
        }
        // If jobs_snapshot_ has background jobs not present in groups, append them
        for (const auto &j : jobs_snapshot_) {
            bool found = false;
            for (const auto &g : groups) {
                if (g.job_id == j.id) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                TerminalGroup g;
                g.job_id = j.id;
                g.command = j.command;
                g.finished = j.finished;
                g.has_exit = j.has_exit_code;
                g.exit_code = j.exit_code;
                groups.push_back(std::move(g));
            }
        }
        // Reverse so the most recent job group appears first in the pane.
        std::reverse(groups.begin(), groups.end());
        for (std::size_t i = 0; i < groups.size(); ++i) {
            groups[i].group_index = i;
            groups[i].key = groups[i].job_id.empty()
                                ? ("g" + std::to_string(i))
                                : ("job:" + groups[i].job_id);
        }
        return groups;
    }

namespace {
// 用实测 mono 字宽逐字符折行估算行数（与 draw_terminal_cards_view 的 wrap_mono_line 同一累加阈值算法，
// 仅读纯数值成员不触碰帧内 canvas 句柄；未实测前用保守宽保证首帧不裁字，实测后立即精确贴合）。
std::size_t estimate_terminal_visual_lines(std::string_view clean_text, float max_w,
                                           float ascii_w, float cjk_w) {
    const bool measured = ascii_w > 0.0f && cjk_w > 0.0f;
    if (max_w < 8.0f) max_w = 8.0f;
    std::size_t visual_total = 0;
    std::size_t pos = 0;
    while (pos <= clean_text.size()) {
        const std::size_t nl = clean_text.find('\n', pos);
        const std::string_view line = nl == std::string_view::npos
            ? clean_text.substr(pos) : clean_text.substr(pos, nl - pos);
        if (!line.empty()) {
            float cur_w = 0.0f;
            std::size_t row_lines = 1;
            std::size_t i = 0;
            while (i < line.size()) {
                const unsigned char ch = static_cast<unsigned char>(line[i]);
                std::size_t step = ch < 0x80u ? 1u
                    : (ch < 0xE0u ? 2u : (ch < 0xF0u ? 3u : 4u));
                if (i + step > line.size()) step = line.size() - i;
                const float cw = measured ? (ch < 0x80u ? ascii_w : cjk_w) : (ch < 0x80u ? 10.5f : 21.0f);
                if (cur_w > 0.0f && cur_w + cw > max_w) {
                    ++row_lines;
                    cur_w = 0.0f;
                }
                cur_w += cw;
                i += step;
            }
            visual_total += row_lines;
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    return visual_total;
}

float terminal_card_height_for(const TerminalGroup &g, bool expanded,
                               float out_width, float ascii_w, float cjk_w,
                               float mono_lh, float *out_box_h,
                               bool *out_can_expand) {
    const bool has_io = !g.job_id.empty() && !g.finished;
    const std::size_t est_v = estimate_terminal_visual_lines(
        display_clean_text(g.output), std::max(24.0f, out_width - 16.0f),
        ascii_w, cjk_w);
    const float out_h = expanded
        ? std::max(68.0f, static_cast<float>(est_v) * mono_lh + 20.0f)
        : 68.0f;
    if (out_box_h) *out_box_h = out_h;
    if (out_can_expand) *out_can_expand = expanded || (est_v > 3);
    // 折叠时 out_h=68 -> card_h=156/116 与旧几何逐像素一致；展开后按 out_h 向下延展。
    return out_h + (has_io ? 88.0f : 48.0f);
}
} // namespace

void App::toggle_terminal_expanded(const std::string &key) {
        if (key.empty()) return;
        auto it = view_state_.terminal_expanded.find(key);
        const bool cur = it != view_state_.terminal_expanded.end() && it->second;
        view_state_.terminal_expanded[key] = !cur;
        request_frame();
    }

float App::terminal_cards_total_height(
    const std::vector<TerminalGroup> &groups) const {
        const Rect view = system_rect();
        const float out_w = std::max(1.0f, view.width - 24.0f);
        float total = 0.0f;
        for (const auto &g : groups) {
            const bool expanded = view_state_.terminal_expanded.count(g.key) > 0 &&
                                  view_state_.terminal_expanded.at(g.key);
            total += terminal_card_height_for(g, expanded, out_w, term_mono_ascii_w_, term_mono_cjk_w_, term_mono_lh_, nullptr, nullptr) + 10.0f;
        }
        return total;
    }

std::vector<TerminalCardLayout> App::compute_terminal_card_layouts(
    const std::vector<TerminalGroup> &groups) const {
        std::vector<TerminalCardLayout> out;
        const Rect view = system_rect();
        float y = view.y - view_state_.terminal_scroll;
        for (std::size_t i = 0; i < groups.size(); ++i) {
            const auto &g = groups[i];
            const bool has_io = !g.job_id.empty() && !g.finished;
            const auto exp_it = view_state_.terminal_expanded.find(g.key);
            const bool expanded = exp_it != view_state_.terminal_expanded.end() && exp_it->second;
            float out_h = 68.0f;
            bool can_expand = false;
            const float h = terminal_card_height_for(g, expanded, view.width - 24.0f, term_mono_ascii_w_, term_mono_cjk_w_, term_mono_lh_, &out_h, &can_expand);
            if (y + h >= view.y - 20.0f && y <= view.y + view.height + 20.0f) {
                TerminalCardLayout l;
                l.group_pos = i;
                l.has_io = has_io;
                l.expanded = expanded;
                l.show_expand = can_expand;
                l.card = Rect{view.x, y, std::max(1.0f, view.width), h};
                l.output = Rect{l.card.x + 12.0f, l.card.y + 36.0f,
                                std::max(1.0f, l.card.width - 24.0f), out_h};
                l.expand_hint = Rect{l.output.x + 2.0f, l.output.y + 2.0f,
                                    std::max(40.0f, l.output.width - 32.0f), 22.0f};
                l.stop = Rect{l.card.x + l.card.width - 10.0f - 50.0f,
                              l.card.y + 7.0f, 50.0f, 26.0f};
                l.expand = has_io
                    ? Rect{l.stop.x - 6.0f - 48.0f, l.card.y + 8.0f, 48.0f, 24.0f}
                    : Rect{l.card.x + l.card.width - 10.0f - 48.0f, l.card.y + 8.0f, 48.0f, 24.0f};
                if (has_io) {
                    l.input = Rect{l.card.x + 12.0f, l.output.y + out_h + 8.0f,
                                   std::max(1.0f, l.card.width - 24.0f),
                                   32.0f};
                }
                out.push_back(l);
            }
            y += h + 10.0f;
        }
        return out;
    }

void App::draw_terminal_cards_view(libliui::ui::Canvas &canvas) {
        const Rect view = system_rect();
        if (view.width <= 1.0f || view.height <= 1.0f) {
            return;
        }
        const std::vector<TerminalGroup> groups = build_terminal_groups();
        const float total_h = terminal_cards_total_height(groups);
        view_state_.terminal_scroll = std::clamp(
            view_state_.terminal_scroll, 0.0f,
            std::max(0.0f, total_h - view.height + 8.0f));

        // 等宽字体样式：与文档代码块/审批命令框同一 libliui::text::mono 渲染路径，保证列对齐。
        libliui_text_style mono_style{};
        mono_style.struct_size = sizeof(mono_style);
        bool has_mono_style = false;
        if (const auto st = canvas.text_style(TextRole::caption, ThemeColor::text)) {
            mono_style = libliui::core::detail::public_text_style(*st);
            mono_style.flags |= LIBLIUI_TEXT_STYLE_MONO;
            has_mono_style = true;
        }
        auto *core_canvas = canvas.base().native_handle();
        float mono_ascent = 10.0f;
        float mono_lh = 18.0f;
        if (has_mono_style) {
            libliui_core_text_metrics mt{};
            mt.struct_size = sizeof(mt);
            if (libliui_core_canvas_text_metrics(core_canvas, &mono_style, &mt) ==
                LIBLIUI_RESULT_OK) {
                if (mt.ascent > 0.0f) {
                    mono_ascent = mt.ascent;
                }
                if (mt.line_height > 0.0f) {
                    mono_lh = std::min(20.0f, std::max(16.0f, mt.line_height));
                }
            }
        }
        const auto measure_mono =
            [&](std::string_view sv) -> float {
            float w = 0.0f;
            if (!has_mono_style || sv.empty()) {
                return 0.0f;
            }
            if (libliui_core_canvas_measure_text(
                    core_canvas, sv.data(),
                    static_cast<std::uint32_t>(sv.size()), &mono_style, &w) ==
                LIBLIUI_RESULT_OK) {
                return w;
            }
            return 0.0f;
        };
        const auto draw_mono =
            [&](float x, float baseline, std::string_view sv) {
            if (!has_mono_style || sv.empty()) {
                return;
            }
            (void)libliui_core_canvas_draw_text(
                core_canvas, x, baseline, sv.data(),
                static_cast<std::uint32_t>(sv.size()), &mono_style);
        };
        // 实测 mono ASCII/CJK 字宽供非 draw 期布局精确计算展开高度（只缓存数值，不缓存句柄）。
        if (has_mono_style) {
            const float real_aw = measure_mono("0");
            const float real_cw = measure_mono("中");
            const float real_lh = mono_lh;
            if (real_aw > 1.0f &&
                (term_mono_ascii_w_ == 0.0f ||
                 std::abs(real_aw - term_mono_ascii_w_) > 0.05f ||
                 std::abs(real_cw - term_mono_cjk_w_) > 0.05f ||
                 std::abs(real_lh - term_mono_lh_) > 0.05f)) {
                term_mono_ascii_w_ = real_aw;
                term_mono_cjk_w_ = real_cw;
                term_mono_lh_ = real_lh;
                request_frame();
            }
        }
        (void)canvas.base().push_clip(view);
        if (groups.empty()) {
            const auto draw_centered = [&](float baseline, std::string_view s,
                                           TextRole role, ThemeColor color) {
                const auto tw = canvas.measure_text(s, role, color);
                const float tx = view.x + (view.width - (tw ? *tw : 120.0f)) * 0.5f;
                (void)canvas.draw_text(tx, baseline, s, role, color);
            };
            const float cx = view.x + view.width * 0.5f;
            const float badge_top = view.y + std::max(56.0f, view.height * 0.22f);
            const Rect badge{cx - 22.0f, badge_top, 44.0f, 44.0f};
            (void)canvas.fill(badge, 12.0f, ThemeColor::fill);
            (void)canvas.draw_icon("keyboard",
                                   {cx - 10.0f, badge_top + 12.0f, 20.0f, 20.0f},
                                   ThemeColor::accent);
            const float cy = badge_top + 44.0f + 28.0f;
            draw_centered(cy, "暂无终端作业", TextRole::label, ThemeColor::text);
            draw_centered(cy + 25.0f, "运行 shell 命令后会按作业生成分组卡片",
                          TextRole::caption, ThemeColor::text_dim);
            draw_centered(cy + 47.0f, "也可切换到上方「实时流」查看原始事件",
                          TextRole::caption, ThemeColor::faint);
            (void)canvas.base().pop_clip();
            return;
        }
        const auto layouts = compute_terminal_card_layouts(groups);
        for (const auto &l : layouts) {
            const TerminalGroup &g = groups[l.group_pos];
            const bool running = !g.finished;
            (void)canvas.fill(l.card, 10.0f, ThemeColor::elevated);
            (void)canvas.stroke(l.card, 10.0f, 1.0f, ThemeColor::line);
            if (running) {
                (void)canvas.fill(
                    Rect{l.card.x, l.card.y + 12.0f, 3.0f, l.card.height - 24.0f},
                    1.5f, ThemeColor::accent);
            }

            const float header_center_y = l.card.y + 20.0f;
            std::string exit_label;
            libliui::ui::BadgeDesc bd;
            if (running) {
                bd.label = g.stop_requested ? "停止中" : "运行中";
                bd.tone = g.stop_requested ? libliui::ui::BadgeTone::neutral
                                           : libliui::ui::BadgeTone::accent;
            } else if (g.cancelled || g.stop_requested) {
                // 用户主动停止的任务不标红 exit -1：用中性「已停止」与执行失败区分。
                bd.label = "已停止";
                bd.tone = libliui::ui::BadgeTone::neutral;
            } else if (g.has_exit) {
                exit_label = "exit " + std::to_string(g.exit_code);
                bd.label = exit_label;
                bd.tone = (g.exit_code == 0) ? libliui::ui::BadgeTone::neutral
                                             : libliui::ui::BadgeTone::danger;
            } else {
                bd.label = "完成";
                bd.tone = libliui::ui::BadgeTone::neutral;
            }
            float right_cluster_left = l.card.x + l.card.width - 10.0f;
            if (l.has_io) {
                right_cluster_left = l.stop.x;
            }
            if (l.show_expand) {
                right_cluster_left = l.expand.x;
            }
            if (const auto bs = libliui::ui::measure_badge(canvas, bd)) {
                const float bx = l.show_expand
                    ? (l.expand.x - bs->width - 6.0f)
                    : (l.has_io ? l.stop.x - bs->width - 8.0f
                                : l.card.x + l.card.width - bs->width - 10.0f);
                const float by = header_center_y - bs->height * 0.5f;
                (void)libliui::ui::draw_badge(
                    canvas, {bx, by, bs->width, bs->height}, bd);
                right_cluster_left = std::min(right_cluster_left, bx);
            }

            // 命令单行化（把真换行与字面 \n 折叠为空格），按真实剩余像素截断。
            std::string cmd_clean;
            cmd_clean.reserve(g.command.size());
            bool space_pending = false;
            for (std::size_t ci = 0; ci < g.command.size(); ++ci) {
                const char ch = g.command[ci];
                bool is_ws = (ch == '\n' || ch == '\r' || ch == '\t' || ch == ' ');
                if (ch == '\\' && ci + 1 < g.command.size() &&
                    (g.command[ci + 1] == 'n' || g.command[ci + 1] == 't')) {
                    is_ws = true;
                    ++ci;
                }
                if (is_ws) {
                    space_pending = !cmd_clean.empty();
                    continue;
                }
                if (space_pending) {
                    cmd_clean.push_back(' ');
                    space_pending = false;
                }
                cmd_clean.push_back(ch);
            }
            // 左侧青瓷 ❯ 提示符强化终端命令识别锚点，命令文本右移 14px 并从可用宽度中扣除。
            (void)canvas.draw_text(l.card.x + 12.0f, header_center_y + 4.5f,
                                   "❯", TextRole::label, ThemeColor::accent);
            const float title_max_w = std::max(
                24.0f, right_cluster_left - 12.0f - (l.card.x + 26.0f));
            const std::string cmd_shown = fit_text_to_width(
                canvas, cmd_clean.empty() ? std::string("shell") : cmd_clean,
                title_max_w, TextRole::label);
            (void)canvas.draw_text(l.card.x + 26.0f, header_center_y + 4.5f,
                                   cmd_shown, TextRole::label, ThemeColor::text);

            const auto code_bg_c =
                theme_ ? jing_theme_custom_color(
                             *theme_, "code_bg",
                             libliui::core::Color{0.94f, 0.96f, 0.97f, 1.0f})
                       : libliui::core::Color{0.94f, 0.96f, 0.97f, 1.0f};
            (void)canvas.base().fill_rect(l.output, code_bg_c, 7.0f);
            (void)canvas.stroke(l.output, 7.0f, 1.0f, ThemeColor::line);
            (void)canvas.base().push_clip(
                Rect{l.output.x + 2.0f, l.output.y + 2.0f,
                     l.output.width - 4.0f, l.output.height - 4.0f});
            std::string out_clean = display_clean_text(g.output);
            std::vector<std::string> lines;
            std::size_t st = 0;
            while (st <= out_clean.size()) {
                const std::size_t en = out_clean.find('\n', st);
                std::string line = en == std::string::npos
                                       ? out_clean.substr(st)
                                       : out_clean.substr(st, en - st);
                if (!line.empty()) {
                    lines.push_back(std::move(line));
                }
                if (en == std::string::npos) {
                    break;
                }
                st = en + 1;
            }
            // 按实际像素宽度把逻辑行折成视觉行（UTF-8 边界安全），替代原先「单行中段省略」把主语拦腰截断的做法：
            // 短输出在 68px 框内可折行完整展示，长行折行后仍保留末尾关键状态（PASSED / error 描述）。
            const auto wrap_mono_line = [&](const std::string &line) -> std::vector<std::string> {
                std::vector<std::string> wrapped;
                const float max_w = std::max(24.0f, l.output.width - 16.0f);
                if (line.empty() || measure_mono(line) <= max_w) {
                    wrapped.push_back(line);
                    return wrapped;
                }
                std::size_t pos = 0;
                std::string cur;
                float cur_w = 0.0f;
                while (pos < line.size()) {
                    std::size_t step = 1;
                    const unsigned char ch = static_cast<unsigned char>(line[pos]);
                    if (ch >= 0x80u) {
                        step = (ch < 0xE0u) ? 2u : (ch < 0xF0u ? 3u : 4u);
                    }
                    step = std::min(step, line.size() - pos);
                    const std::string_view ch_sv(line.data() + pos, step);
                    const float cw = measure_mono(ch_sv);
                    if (!cur.empty() && cur_w + cw > max_w) {
                        wrapped.push_back(std::move(cur));
                        cur.clear();
                        cur_w = 0.0f;
                    }
                    cur.append(line.data() + pos, step);
                    cur_w += cw;
                    pos += step;
                }
                if (!cur.empty() || wrapped.empty()) {
                    wrapped.push_back(std::move(cur));
                }
                return wrapped;
            };
            std::vector<std::string> vlines;
            for (const auto &ln : lines) {
                const auto wv = wrap_mono_line(ln);
                for (const auto &seg : wv) {
                    vlines.push_back(seg);
                }
            }
            const std::string placeholder = [&]() -> std::string {
                if (running) return g.stop_requested ? "正在停止任务…" : "等待输出…";
                return (g.cancelled || g.stop_requested) ? "（任务已手动停止）" : "(无标准输出)";
            }();
            if (out_clean.empty() || vlines.empty()) {
                // 空输出占位：精确垂直居中（修正原先占位行位置偏移问题）。
                const float baseline = l.output.y + l.output.height * 0.5f + mono_ascent * 0.35f;
                draw_mono(l.output.x + 8.0f, baseline, placeholder);
            } else {
                // 可视容量：68px 高内无省略提示时完整放 3 行 mono；有省略行时顶部独占一行提示、下面放 2 行完整宽度 mono。
                const std::size_t total_v = vlines.size();
                const bool full_view = l.expanded;
                std::size_t body_rows = full_view ? total_v : ((total_v > 3) ? 2 : total_v);
                std::size_t start_v = full_view ? 0 : ((total_v > body_rows) ? (total_v - body_rows) : 0);
                bool has_omitted = !full_view && (start_v > 0);

                const float body_block_h = mono_ascent + static_cast<float>(body_rows - 1) * mono_lh;
                const float hint_h = has_omitted ? 18.0f : 0.0f;
                const float total_block_h = body_block_h + hint_h;
                float ty = full_view
                    ? (l.output.y + 8.0f + mono_ascent)
                    : (l.output.y + std::max(2.0f, (l.output.height - total_block_h) * 0.5f) + mono_ascent);

                if (has_omitted) {
                    const std::string hint = "… 上方省略 " + std::to_string(start_v) + " 行";
                    if (const auto st = canvas.text_style(TextRole::caption, ThemeColor::accent)) {
                        libliui_text_style hint_style = libliui::core::detail::public_text_style(*st);
                        (void)libliui_core_canvas_draw_text(
                            core_canvas, l.output.x + 8.0f, ty - 2.0f,
                            hint.data(), static_cast<std::uint32_t>(hint.size()), &hint_style);
                    }
                    ty += hint_h;
                }
                for (std::size_t vi = start_v; vi < start_v + body_rows && vi < vlines.size(); ++vi) {
                    draw_mono(l.output.x + 8.0f, ty, vlines[vi]);
                    ty += mono_lh;
                }
            }
            (void)canvas.base().pop_clip();

            if (l.show_expand) {
                libliui::ui::ButtonDesc eb;
                eb.label = l.expanded ? "收起" : "展开";
                eb.kind = libliui::ui::ButtonKind::secondary;
                eb.height = l.expand.height;
                (void)draw_tracked_button(canvas, l.expand, eb,
                                          ("jing.terminal.expand." + g.key).c_str());
            }

            if (l.has_io) {
                const std::string stop_node =
                    "jing.terminal.stop." + g.job_id;
                libliui::ui::ButtonDesc sb;
                sb.label = g.stop_requested ? "停止中" : "停止";
                sb.kind = libliui::ui::ButtonKind::secondary;
                if (g.stop_requested) {
                    sb.state = libliui::ui::ButtonState::disabled;
                }
                sb.height = l.stop.height;
                (void)draw_tracked_button(canvas, l.stop, sb,
                                          stop_node.c_str());

                const bool focused =
                    view_state_.terminal_focus_job_id == g.key;
                std::string draft;
                if (focused && terminal_edit_) {
                    draft = std::string(terminal_edit_->text());
                } else {
                    const auto it = view_state_.terminal_drafts.find(g.key);
                    if (it != view_state_.terminal_drafts.end()) {
                        draft = it->second;
                    }
                }
                libliui::ui::TextFieldDesc tf;
                tf.value = draft;
                tf.placeholder = "输入命令回车发送…";
                tf.state = focused ? libliui::ui::TextFieldState::focused
                                   : libliui::ui::TextFieldState::none;
                tf.height = l.input.height;
                (void)libliui::ui::draw_text_field(canvas, l.input, tf);
                if (focused && terminal_edit_) {
                    float field_pad = 14.0f;
                    if (theme_ != nullptr) {
                        if (const auto m = theme_->metric(
                                libliui::ui::ThemeMetric::field_pad_x)) {
                            field_pad = *m;
                        }
                    }
                    const std::size_t cur = std::min(terminal_edit_->cursor(),
                                                     draft.size());
                    const auto cw = canvas.measure_text(
                        draft.substr(0, cur), TextRole::label, ThemeColor::text);
                    const float cx = std::min(
                        l.input.x + field_pad + (cw ? *cw : 0.0f),
                        l.input.x + l.input.width - 6.0f);
                    (void)canvas.fill({cx, l.input.y + 8.0f, 2.0f,
                                       l.input.height - 16.0f},
                                      0.0f, ThemeColor::accent);
                }
            }
        }
        (void)canvas.base().pop_clip();

        if (total_h > view.height + 8.0f) {
            const float track_h = view.height;
            const float thumb_h = std::max(28.0f, track_h * (track_h / total_h));
            const float max_s = std::max(1.0f, total_h - track_h);
            const float thumb_y =
                view.y + (track_h - thumb_h) *
                             std::clamp(view_state_.terminal_scroll / max_s,
                                        0.0f, 1.0f);
            (void)canvas.fill(
                {view.x + view.width - 5.0f, thumb_y, 3.0f, thumb_h},
                1.5f, ThemeColor::line);
        }
    }

void App::search_refresh() {
        search_hits_.clear();
        if (!session_store) {
            request_frame();
            return;
        }
        const std::string query = trim_copy(search_text());
        if (query.empty()) {
            request_frame();
            return;
        }
        std::optional<std::string_view> scope;
        if (search_current_only_ && session_store->has_current()) {
            scope = session_store->current_id();
        }
        search_hits_ = session_store->search(query, scope, 50);
        if (search_active()) {
            sidebar_scroll_ = 0.0f;
            sidebar_scroll_target_ = 0.0f;
        }
        request_frame();
    }

[[nodiscard]] std::pair<std::size_t, std::size_t>
    App::input_selection() const {
        if (!input_edit_) {
            return {0, 0};
        }
        return std::minmax(input_edit_->anchor(), input_edit_->cursor());
    }

void App::input_undo() {
        if (input_edit_) {
            input_wheel_detached_ = false;
            (void)input_edit_->undo();
        }
    }

void App::input_redo() {
        if (input_edit_) {
            input_wheel_detached_ = false;
            (void)input_edit_->redo();
        }
    }

void App::input_set_cursor(std::size_t position, bool extend) {
        input_wheel_detached_ = false;
        if (!input_edit_) {
            return;
        }
        position = std::min(position, input_edit_->text().size());
        (void)input_edit_->set_selection(
            extend ? input_edit_->anchor() : position, position);
    }

void App::input_insert_text(std::string_view text) {
        input_wheel_detached_ = false;
        if (!input_edit_) {
            return;
        }
        (void)input_edit_->insert_text(text);
    }

void App::input_insert_key_text(std::string_view text) {
        input_wheel_detached_ = false;
        if (!input_edit_) {
            return;
        }
        (void)input_edit_->insert_key_text(text);
    }

void App::input_discard_key_fallback(std::string_view composition) {
        if (input_edit_) {
            (void)input_edit_->discard_key_fallback(composition);
        }
    }

bool App::input_erase_selection() {
        input_wheel_detached_ = false;
        if (!input_edit_) {
            return false;
        }
        const auto erased = input_edit_->erase_selection();
        return erased && *erased;
    }

void App::input_delete_backward() {
        input_wheel_detached_ = false;
        if (input_edit_) {
            (void)input_edit_->delete_backward();
        }
    }

void App::input_delete_forward() {
        input_wheel_detached_ = false;
        if (input_edit_) {
            (void)input_edit_->delete_forward();
        }
    }

void App::input_select_all() {
        input_wheel_detached_ = false;
        if (input_edit_) {
            (void)input_edit_->select_all();
        }
    }

libliui::ui::TextLayout *App::input_text_layout() const {
        if (theme_ == nullptr) {
            return nullptr;
        }
        if (!input_text_layout_engine_ ||
            input_text_layout_theme_ != theme_) {
            input_text_layout_engine_.reset();
            input_text_layout_theme_ = nullptr;
            auto created = libliui::ui::TextLayout::create(*theme_);
            if (!created) {
                return nullptr;
            }
            input_text_layout_engine_.emplace(std::move(*created));
            input_text_layout_theme_ = theme_;
        }
        return &*input_text_layout_engine_;
    }

std::pair<std::size_t, std::size_t>
    App::input_line_bounds(std::size_t offset) {
        auto *layout = input_text_layout();
        if (!layout || !input_edit_) {
            return {offset, offset};
        }
        offset = std::min(offset, input_text().size());
        if (input_edit_->cursor() != offset) {
            (void)input_edit_->set_selection(offset, offset);
        }
        const float width = input_layout_width();
        const auto caret =
            layout->caret_rect(*input_edit_, TextRole::label, width);
        if (!caret) {
            return {offset, offset};
        }
        const auto metrics =
            layout->measure(*input_edit_, TextRole::label, width);
        const float end_x =
            std::max(width, metrics ? metrics->width : 0.0f) + 1.0f;
        const float y = caret->y + caret->height * 0.5f;
        const auto start_position = layout->position_at(
            *input_edit_, TextRole::label, width, 0.0f, y);
        const auto end_position = layout->position_at(
            *input_edit_, TextRole::label, width, end_x, y);
        const std::size_t start =
            start_position && start_position->hit
                ? start_position->byte_offset
                : offset;
        const std::size_t end =
            end_position && end_position->hit
                ? end_position->byte_offset
                : offset;
        return {std::min(start, end), std::max(start, end)};
    }

std::size_t App::input_offset_from_point(float x, float y) const {
        auto *layout = input_text_layout();
        if (!layout || !input_edit_ || input_text().empty()) {
            return 0;
        }
        const float width = input_layout_width();
        const auto metrics =
            layout->measure(*input_edit_, TextRole::label, width);
        if (!metrics) {
            return 0;
        }
        const Rect field = input_field_rect();
        const float top = field.y + 10.0f;
        const float line_height =
            input_line_height_ > 0.0f ? input_line_height_ : 22.0f;
        float local_x = x - (field.x + 14.0f) + input_scroll_x_;
        float local_y = y - top +
                        static_cast<float>(input_scroll_line_) *
                            line_height;
        const float content_width =
            std::max(width, metrics->width);
        local_x = std::clamp(local_x, 0.0f,
                             std::max(0.0f, content_width - 0.01f));
        local_y = std::clamp(
            local_y, 0.0f,
            std::max(0.0f, metrics->height - 0.01f));
        const auto position = layout->position_at(
            *input_edit_, TextRole::label, width, local_x, local_y);
        if (position && position->hit) {
            return position->byte_offset;
        }
        return local_y > 0.0f ? input_text().size() : 0;
    }

std::size_t App::question_offset_from_point(float x, float y) const {
        (void)y;
        if (!pending_question_ || !question_edit_) {
            return 0;
        }
        auto *layout = input_text_layout();
        if (layout == nullptr) {
            return question_edit_->text().size();
        }
        const Rect field = question_text_rect(*pending_question_);
        float pad = 14.0f;
        if (theme_ != nullptr) {
            if (const auto m = theme_->metric(libliui::ui::ThemeMetric::field_pad_x)) {
                pad = *m;
            }
        }
        const float inner_w = std::max(1.0f, field.width - 2.0f * pad);
        const float local_x = std::clamp(x - (field.x + pad), 0.0f, inner_w - 0.01f);
        const float local_y = std::max(1.0f, field.height * 0.5f - 10.0f);
        const auto pos = layout->position_at(
            *question_edit_, TextRole::label, inner_w, local_x, local_y);
        if (pos && pos->hit) {
            return std::min(static_cast<std::size_t>(pos->byte_offset), question_edit_->text().size());
        }
        return 0;
    }

void App::input_move_vertical(int delta, bool extend) {
        auto *layout = input_text_layout();
        if (!layout || !input_edit_) {
            return;
        }
        const float width = input_layout_width();
        const auto caret =
            layout->caret_rect(*input_edit_, TextRole::label, width);
        if (!caret) {
            return;
        }
        const float line_height =
            input_line_height_ > 0.0f ? input_line_height_ : caret->height;
        const float y = caret->y +
                        (delta < 0 ? -line_height : line_height) +
                        caret->height * 0.5f;
        const auto position = layout->position_at(
            *input_edit_, TextRole::label, width, caret->x, y);
        if (position && position->hit) {
            input_set_cursor(position->byte_offset, extend);
        } else if (delta < 0) {
            input_set_cursor(0, extend);
        } else {
            input_set_cursor(input_text().size(), extend);
        }
    }

void App::input_delete_word_backward() {
        if (input_edit_) {
            (void)input_edit_->delete_backward(true);
        }
    }

void App::input_delete_word_forward() {
        if (input_edit_) {
            (void)input_edit_->delete_forward(true);
        }
    }

void App::input_select_word_at(std::size_t offset) {
        input_wheel_detached_ = false;
        if (input_edit_) {
            (void)input_edit_->select_word(offset);
        }
    }

void App::input_select_line_at(std::size_t offset) {
        input_wheel_detached_ = false;
        if (!input_edit_) {
            return;
        }
        const auto [start, end] = input_line_bounds(offset);
        (void)input_edit_->set_selection(start, end);
    }

float App::conversation_max_scroll() const {
        return std::max(
            0.0f, conversation_view_cache_.last_content_height -
                      conversation_viewport_rect().height);
    }

float App::system_max_scroll() const {
        return std::max(
            0.0f, system_view_cache_.last_content_height -
                      system_rect().height);
    }

float App::trajectory_max_scroll() const {
        return std::max(
            0.0f, trajectory_view_cache_.last_content_height -
                      conversation_viewport_rect().height);
    }

float App::sidebar_max_scroll() const {
        if (search_active()) {
            const float content =
                static_cast<float>(search_hits_.size()) *
                search_result_height;
            return std::max(
                0.0f, content -
                          sidebar_session_viewport().height + 8.0f);
        }
        if (!session_store) {
            return 0.0f;
        }
        const auto sessions = session_store->sessions_snapshot();
        const auto &items = cached_sidebar_session_items(sessions);
        float content = 0.0f;
        for (const SidebarSessionItem &item : items) {
            content += item.height;
        }
        return std::max(
            0.0f, content - sidebar_session_viewport().height + 8.0f);
    }

void App::settle_scroll_animation() {
        conversation_scroll_target_ = conversation_scroll_;
        system_scroll_target_ = system_scroll_;
        sidebar_scroll_target_ = sidebar_scroll_;
        trajectory_scroll_target_ = trajectory_scroll_;
        scroll_animation_active_.store(false);
    }

void App::start_scroll_animation() {
        if (scroll_animation_active_.load()) {
            return;
        }
        if (application == nullptr) {
            return;
        }
        scroll_animation_active_.store(true);
        scroll_animation_last_seconds_ = animation_time_seconds();
        auto t = application->add_timer(
            std::chrono::milliseconds(16), std::chrono::milliseconds(16),
            [this] { on_scroll_timer_tick(); });
        if (t.has_value()) {
            scroll_timer_source_ = std::move(*t);
        } else {
            scroll_animation_active_.store(false);
        }
    }

void App::on_scroll_timer_tick() {
        if (shutting_down_.load() || !scroll_animation_active_.load()) {
            (void)scroll_timer_source_.cancel();
            return;
        }
        if (advance_scroll_animation()) {
            request_frame();
        } else {
            (void)scroll_timer_source_.cancel();
            scroll_animation_active_.store(false);
        }
    }

void LIBLIUI_CALL App::scroll_tick_task(void *userdata) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || app->shutting_down_.load()) {
            return;
        }
        if (app->advance_scroll_animation()) {
            app->request_frame();
        }
    }

bool App::advance_scroll_animation() {
        if (!scroll_animation_active_.load()) {
            return false;
        }
        conversation_scroll_target_ =
            std::clamp(conversation_scroll_target_, 0.0f,
                       conversation_max_scroll());
        system_scroll_target_ =
            std::clamp(system_scroll_target_, 0.0f,
                       system_max_scroll());
        sidebar_scroll_target_ =
            std::clamp(sidebar_scroll_target_, 0.0f,
                       sidebar_max_scroll());
        trajectory_scroll_target_ =
            std::clamp(trajectory_scroll_target_, 0.0f,
                       trajectory_max_scroll());
        conversation_scroll_ =
            std::clamp(conversation_scroll_, 0.0f,
                       conversation_max_scroll());
        system_scroll_ =
            std::clamp(system_scroll_, 0.0f, system_max_scroll());
        sidebar_scroll_ =
            std::clamp(sidebar_scroll_, 0.0f, sidebar_max_scroll());
        trajectory_scroll_ =
            std::clamp(trajectory_scroll_, 0.0f,
                       trajectory_max_scroll());
        const double now = animation_time_seconds();
        const double elapsed = now - scroll_animation_last_seconds_;
        const float dt =
            static_cast<float>(std::clamp(elapsed, 0.0, 0.05));
        scroll_animation_last_seconds_ = now;
        if (dt <= 0.0f) {
            return false;
        }
        const float factor = 1.0f - std::exp(-dt * 18.0f);
        const auto approach = [&](float &current, float target,
                                  float epsilon) {
            if (std::abs(target - current) <= epsilon) {
                current = target;
                return;
            }
            current += (target - current) * factor;
        };
        approach(conversation_scroll_, conversation_scroll_target_,
                 0.35f);
        approach(system_scroll_, system_scroll_target_, 0.35f);
        approach(sidebar_scroll_, sidebar_scroll_target_, 0.35f);
        approach(trajectory_scroll_, trajectory_scroll_target_,
                 0.35f);
        const bool settled =
            std::abs(conversation_scroll_ -
                     conversation_scroll_target_) <= 0.35f &&
            std::abs(system_scroll_ - system_scroll_target_) <= 0.35f &&
            std::abs(sidebar_scroll_ - sidebar_scroll_target_) <= 0.35f &&
            std::abs(trajectory_scroll_ -
                     trajectory_scroll_target_) <= 0.35f;
        if (settled) {
            conversation_scroll_ = conversation_scroll_target_;
            system_scroll_ = system_scroll_target_;
            sidebar_scroll_ = sidebar_scroll_target_;
            trajectory_scroll_ = trajectory_scroll_target_;
            scroll_animation_active_.store(false);
        }
        return true;
    }

bool App::begin_scroll_drag(float x, float y) {
        const auto attempt = [&](Rect viewport, float content_height,
                                 float &scroll, bool &scroll_to_bottom,
                                 ScrollDragTarget target) -> bool {
            if (content_height <= viewport.height) {
                return false;
            }
            const ScrollDragGeometry geometry =
                vertical_scroll_drag_geometry(viewport, content_height,
                                              scroll);
            const auto hit = libliui::ui::hit_scrollbar(
                geometry.scrollbar, geometry.track, x, y);
            if (!hit || hit->part == ScrollbarPart::none) {
                return false;
            }
            scroll_drag_grab_ = hit->grab;
            if (hit->part == ScrollbarPart::track) {
                scroll = hit->value * geometry.max_scroll;
            }
            scroll_drag_target_ = target;
            if (target == ScrollDragTarget::conversation) {
                conversation_scroll_target_ = conversation_scroll_;
                conversation_follow_live_ =
                    conversation_scroll_target_ >=
                    conversation_max_scroll() - 1.0f;
            } else if (target == ScrollDragTarget::system) {
                system_scroll_target_ = system_scroll_;
            } else if (target == ScrollDragTarget::trajectory) {
                trajectory_scroll_target_ = trajectory_scroll_;
            }
            scroll_to_bottom = false;
            request_frame();
            return true;
        };
        if (center_tab_ == CenterTab::trajectory) {
            if (attempt(conversation_viewport_rect(),
                        trajectory_view_cache_.last_content_height,
                        trajectory_scroll_,
                        trajectory_scroll_to_bottom_,
                        ScrollDragTarget::trajectory)) {
                return true;
            }
        } else {
            if (attempt(conversation_viewport_rect(),
                        conversation_view_cache_.last_content_height,
                        conversation_scroll_,
                        conversation_scroll_to_bottom_,
                        ScrollDragTarget::conversation)) {
                return true;
            }
        }
        return attempt(system_rect(),
                       system_view_cache_.last_content_height,
                       system_scroll_, system_scroll_to_bottom_,
                       ScrollDragTarget::system);
    }

void App::update_scroll_drag(float y) {
        Rect viewport;
        float content_height = 0.0f;
        float *scroll = nullptr;
        bool *scroll_to_bottom = nullptr;
        if (scroll_drag_target_ == ScrollDragTarget::conversation) {
            viewport = conversation_viewport_rect();
            content_height =
                conversation_view_cache_.last_content_height;
            scroll = &conversation_scroll_;
            scroll_to_bottom = &conversation_scroll_to_bottom_;
        } else if (scroll_drag_target_ ==
                   ScrollDragTarget::trajectory) {
            viewport = conversation_viewport_rect();
            content_height =
                trajectory_view_cache_.last_content_height;
            scroll = &trajectory_scroll_;
            scroll_to_bottom = &trajectory_scroll_to_bottom_;
        } else if (scroll_drag_target_ == ScrollDragTarget::system) {
            viewport = system_rect();
            content_height = system_view_cache_.last_content_height;
            scroll = &system_scroll_;
            scroll_to_bottom = &system_scroll_to_bottom_;
        } else {
            return;
        }
        if (scroll == nullptr || content_height <= viewport.height) {
            scroll_drag_target_ = ScrollDragTarget::none;
            return;
        }
        const ScrollDragGeometry geometry =
            vertical_scroll_drag_geometry(viewport, content_height,
                                          *scroll);
        const auto value = libliui::ui::scrollbar_drag_value(
            geometry.scrollbar, geometry.track, scroll_drag_grab_,
            geometry.track.x, y);
        if (!value) {
            return;
        }
        *scroll = *value * geometry.max_scroll;
        if (scroll_drag_target_ == ScrollDragTarget::conversation) {
            conversation_scroll_target_ = conversation_scroll_;
            conversation_follow_live_ =
                conversation_scroll_target_ >=
                conversation_max_scroll() - 1.0f;
        } else if (scroll_drag_target_ ==
                   ScrollDragTarget::system) {
            system_scroll_target_ = system_scroll_;
        } else if (scroll_drag_target_ ==
                   ScrollDragTarget::trajectory) {
            trajectory_scroll_target_ = trajectory_scroll_;
        }
        *scroll_to_bottom = false;
        request_frame();
    }

bool App::submit_wish(std::string_view text) {
        if (!agent) {
            return false;
        }
        std::string wish = trim_copy(text);
        if (wish.empty()) {
            return false;
        }
        set_input_text(std::move(wish));
        send_wish();
        return true;
    }

bool App::open_search_hit(std::size_t index) {
        if (!session_store || index >= search_hits_.size()) {
            return false;
        }
        const jing::SessionSearchHit hit = search_hits_[index];
        if (hit.session_id != session_store->current_id()) {
            if (!open_conversation(hit.session_id)) {
                return false;
            }
        } else {
            join_view_worker_if_done();
            if (search_focused_) {
                set_search_focus(false);
                set_input_focus(true);
            }
        }
        while (!entry_loaded(hit.seq) &&
               session_store->has_older_entries()) {
            if (!load_older_conversation()) {
                break;
            }
        }
        if (!entry_loaded(hit.seq)) {
            status = "搜索命中不在已加载的会话记录中";
            request_frame();
            return false;
        }
        clear_text_selection();
        search_jump_seq_ = hit.seq;
        search_jump_channel_ =
            hit.channel == "system" ? Entry::Channel::system
                                    : Entry::Channel::conversation;
        status = "正在定位搜索命中…";
        request_frame();
        return true;
    }

void App::resolve_search_jump(libliui::ui::Canvas &canvas, const std::shared_ptr<const std::vector<Entry>> &entries_snapshot) {
        if (search_jump_seq_ == 0 || !entries_snapshot) {
            return;
        }
        const std::vector<Entry> &entries = *entries_snapshot;
        const bool system =
            search_jump_channel_ == Entry::Channel::system;
        EntryViewCache &cache =
            system ? system_view_cache_ : conversation_view_cache_;
        cache.ensure_all(canvas, entries_snapshot);
        for (std::size_t index = 0; index < cache.indices.size();
             ++index) {
            const std::size_t entry_index = cache.indices[index];
            if (entry_index >= entries.size() ||
                entries[entry_index].id != search_jump_seq_) {
                continue;
            }
            float offset = 0.0f;
            float height = 0.0f;
            if (!cache.entry_metrics(index, offset, height)) {
                continue;
            }
            const float target = std::max(0.0f, offset - 16.0f);
            if (system) {
                system_scroll_ = target;
                system_scroll_target_ = target;
                system_scroll_to_bottom_ = false;
            } else {
                conversation_scroll_ = target;
                conversation_scroll_target_ = target;
                conversation_scroll_to_bottom_ = false;
                conversation_follow_live_ = false;
            }
            settle_scroll_animation();
            search_jump_seq_ = 0;
            status = "已定位到搜索结果";
            request_frame();
            return;
        }
    }

void App::sync_composer_metrics() {
        // 在帧首 compute_layout_snapshot 之前同步模型/权限 label 实测像素宽（供工具行紧凑宽度纯函数读取）。
        if (frame_core_canvas_ != nullptr && theme_ != nullptr) {
            const std::string m_full =
                (agent ? agent->model() : default_model) + " · " +
                reasoning_label(agent ? agent->reasoning_effort()
                                      : default_reasoning_effort);
            const auto pm = agent ? agent->permission_mode()
                                  : jing::PermissionMode::workspace_write;
            const std::string p_full = permission_label(pm);
            const auto measure_label_px = [&](const std::string &s) -> float {
                const auto st = libliui::ui::text_style(
                    *theme_, TextRole::label, ThemeColor::text);
                if (!st) {
                    return 0.0f;
                }
                libliui_text_style cs =
                    libliui::core::detail::public_text_style(*st);
                float w = 0.0f;
                if (libliui_core_canvas_measure_text(
                        frame_core_canvas_, s.data(),
                        static_cast<std::uint32_t>(s.size()), &cs, &w) !=
                    LIBLIUI_RESULT_OK) {
                    return 0.0f;
                }
                return w;
            };
            const float mw = measure_label_px(m_full);
            const float pw = measure_label_px(p_full);
            if (mw > 1.0f) {
                view_state_.composer_model_label_px = mw;
            }
            if (pw > 1.0f) {
                view_state_.composer_perm_label_px = pw;
            }
        }
        auto *layout = input_text_layout();
        if (!layout || !input_edit_) {
            view_state_.composer_line_count = 1;
            set_composer_metrics(view_state_.composer_line_count,
                                 view_state_.composer_line_height);
            return;
        }
        // 文本布局宽度只依赖面板宽度（不依赖高度），与 draw_input_editor / input_layout_width 同源。
        const Rect field =
            input_field_rect_for_metrics(window_width, window_height, 1, 22.0f);
        const float inner_w = std::max(1.0f, field.width - 28.0f);
        const auto metrics =
            layout->measure(*input_edit_, TextRole::label, inner_w);
        const int lines =
            (metrics && metrics->line_count > 0)
                ? static_cast<int>(metrics->line_count)
                : 1;
        // 行高必须与 draw_input_editor / caret 计算使用的 input_line_height_（字体 line_height）严格同源，
        // 不能用 metrics->height/line_count（行框高度口径不同会导致可见行数与滚动错位切半行）。
        float lh = input_line_height_ > 8.0f ? input_line_height_
                   : (view_state_.composer_line_height > 8.0f
                          ? view_state_.composer_line_height : 22.0f);
        view_state_.composer_line_count = lines;
        view_state_.composer_line_height = lh;
        set_composer_metrics(lines, lh);
    }

void App::draw_input_editor(libliui::ui::Canvas &canvas, const Theme &theme, const Rect &field) {
        // FE-05 输入编辑器透明融入外层圆角卡片，聚焦描边由外层卡片整体承载。
        auto *layout = input_text_layout();
        if (!layout || !input_edit_) {
            return;
        }
        const std::string_view preedit = input_edit_->preedit();
        const std::size_t cursor = input_edit_->cursor();
        const auto text_style = canvas.text_style(
            TextRole::label, ThemeColor::text);
        if (!text_style) {
            return;
        }
        const auto font_metrics =
            canvas.base().text_metrics(*text_style);
        const float line_height =
            font_metrics && font_metrics->line_height > 0.0f
                ? font_metrics->line_height
                : 22.0f;
        const float ascent =
            font_metrics ? font_metrics->ascent : 0.0f;
        input_line_height_ = line_height;
        view_state_.composer_line_height = line_height;
        input_visible_lines_ = std::max<std::size_t>(
            1, static_cast<std::size_t>(
                   std::max(1.0f, field.height - 20.0f) /
                   line_height));
        const float inner_left = field.x + 14.0f;
        const float inner_width =
            std::max(1.0f, field.width - 28.0f);
        const float text_top = field.y + 10.0f;
        const auto layout_metrics =
            layout->measure(*input_edit_, TextRole::label, inner_width);
        const std::size_t line_count =
            layout_metrics ? layout_metrics->line_count : 0;
        const auto caret =
            layout->caret_rect(*input_edit_, TextRole::label, inner_width);
        std::size_t caret_line = 0;
        if (caret && line_count > 0) {
            caret_line = std::min(
                line_count - 1,
                static_cast<std::size_t>(
                    std::max(0.0f, caret->y) / line_height + 0.5f));
        }
        const std::size_t max_scroll =
            line_count > input_visible_lines_
                ? line_count - input_visible_lines_
                : 0;
        // 滚轮翻阅时挂起 caret 强制跟随（编辑或移动光标会重置 input_wheel_detached_），避免视野被拉回。
        if (input_focused_ && !input_wheel_detached_) {
            if (caret_line < input_scroll_line_) {
                input_scroll_line_ = caret_line;
            } else if (caret_line >=
                       input_scroll_line_ + input_visible_lines_) {
                input_scroll_line_ =
                    caret_line - input_visible_lines_ + 1;
            }
        }
        input_scroll_line_ =
            std::min(input_scroll_line_, max_scroll);
        input_max_scroll_line_ = max_scroll;
        const float content_width =
            layout_metrics ? layout_metrics->width : 0.0f;
        const float max_scroll_x =
            std::max(0.0f, content_width - inner_width);
        if (input_focused_ && caret) {
            if (caret->x < input_scroll_x_) {
                input_scroll_x_ = caret->x;
            } else if (caret->x + 2.0f >
                       input_scroll_x_ + inner_width) {
                input_scroll_x_ =
                    caret->x + 2.0f - inner_width;
            }
        }
        input_scroll_x_ =
            std::clamp(input_scroll_x_, 0.0f, max_scroll_x);
        const float scroll_x = input_scroll_x_;
        const float scroll_y =
            static_cast<float>(input_scroll_line_) * line_height;
        // 裁剪严格对齐文本行框区（text_top 至 field 底内边距），避免滚动时露出窗口外上一行的下半截。
        (void)canvas.base().push_clip(
            Rect{field.x + 1.0f, text_top, field.width - 2.0f,
                 std::max(1.0f, field.height - 20.0f)});
        if (input_text().empty() && preedit.empty()) {
            const auto placeholder_style = canvas.text_style(
                TextRole::label, ThemeColor::faint);
            if (placeholder_style) {
                (void)canvas.base().draw_text(
                    inner_left, text_top + ascent, "说出你的愿望…",
                    *placeholder_style);
            }
        }
        if (input_focused_ && input_edit_->has_selection()) {
            const auto rects = layout->selection_rects(
                *input_edit_, TextRole::label, inner_width);
            if (rects) {
                const auto accent = theme.color(ThemeColor::accent);
                if (accent) {
                    libliui::core::Color selection = *accent;
                    selection.a = 0.25f;
                    for (const libliui::core::Rect &rect : *rects) {
                        (void)canvas.base().fill_rect(
                            Rect{inner_left - scroll_x + rect.x,
                                 text_top - scroll_y + rect.y,
                                 rect.width, rect.height},
                            selection, 0.0f);
                    }
                }
            }
        }
        std::string display(input_text());
        if (!preedit.empty()) {
            display.insert(cursor, preedit);
        }
        if (!display.empty()) {
            std::vector<libliui::core::TextRun> runs;
            const auto add_run = [&](std::size_t begin,
                                     std::size_t end,
                                     bool underline) {
                if (begin >= end) {
                    return;
                }
                libliui::core::TextRun run;
                run.text = std::string_view(display).substr(
                    begin, end - begin);
                run.style = *text_style;
                run.style.underline = underline;
                runs.push_back(run);
            };
            std::vector<std::pair<std::size_t, std::size_t>>
                hints;
            if (!preedit.empty()) {
                const std::size_t preedit_begin = cursor;
                const std::size_t preedit_size = preedit.size();
                for (const auto &hint :
                     input_edit_->preedit_hints()) {
                    const std::size_t start = preedit_begin +
                        std::min<std::size_t>(hint.start,
                                              preedit_size);
                    const std::size_t end = preedit_begin +
                        std::min<std::size_t>(hint.end,
                                              preedit_size);
                    if (start < end) {
                        hints.emplace_back(start, end);
                    }
                }
                const std::int32_t cursor_begin =
                    input_edit_->preedit_cursor();
                const std::int32_t cursor_end =
                    input_edit_->preedit_cursor_end();
                if (cursor_begin >= 0 &&
                    cursor_end > cursor_begin) {
                    const std::size_t start =
                        preedit_begin +
                        std::min<std::size_t>(
                            static_cast<std::size_t>(cursor_begin),
                            preedit_size);
                    const std::size_t end =
                        preedit_begin +
                        std::min<std::size_t>(
                            static_cast<std::size_t>(cursor_end),
                            preedit_size);
                    if (start < end) {
                        hints.emplace_back(start, end);
                    }
                }
            }
            std::sort(hints.begin(), hints.end());
            std::size_t position = 0;
            for (const auto &[start, end] : hints) {
                if (start > position) {
                    add_run(position, start, false);
                }
                add_run(std::max(position, start), end, true);
                position = std::max(position, end);
            }
            add_run(position, display.size(), false);
            const std::span<const libliui::core::TextRun> run_span(
                runs.data(), runs.size());
            (void)libliui::core::draw_text_runs(
                canvas.base(), inner_left - scroll_x,
                text_top - scroll_y,
                run_span, inner_width);
        }
        if (input_focused_ && caret) {
            const float caret_x =
                inner_left - scroll_x + caret->x;
            const float caret_y = text_top - scroll_y + caret->y;
            input_caret_rect_ =
                Rect{caret_x, caret_y, 2.0f,
                     std::max(1.0f, caret->height)};
            (void)canvas.fill(
                Rect{caret_x, caret_y + 2.0f, 2.0f,
                     std::max(1.0f, caret->height - 4.0f)},
                1.0f, ThemeColor::accent);
        }
        (void)canvas.base().pop_clip();

        // 多行超出可见行数时绘制纵向细滚动条滑块（4px 圆角、CPU 预混不透明色防离屏叠色，位于文字右侧 3px 外）。
        if (line_count > input_visible_lines_ && max_scroll > 0) {
            const Rect track = input_scrollbar_track_rect(field);
            const float vis_ratio =
                static_cast<float>(input_visible_lines_) /
                static_cast<float>(std::max<std::size_t>(1, line_count));
            const float thumb_h =
                std::max(24.0f, track.height * vis_ratio);
            const float ratio = std::clamp(
                static_cast<float>(input_scroll_line_) /
                    static_cast<float>(std::max<std::size_t>(1, max_scroll)),
                0.0f, 1.0f);
            const float thumb_y =
                track.y + (track.height - thumb_h) * ratio;
            const auto bg_c = theme.color(ThemeColor::elevated);
            const auto fg_c = theme.color(ThemeColor::text_dim);
            if (bg_c && fg_c) {
                const float mix =
                    (input_scrollbar_dragging_ || input_wheel_detached_)
                        ? 0.48f : 0.30f;
                const libliui::core::Color bar{
                    bg_c->r + (fg_c->r - bg_c->r) * mix,
                    bg_c->g + (fg_c->g - bg_c->g) * mix,
                    bg_c->b + (fg_c->b - bg_c->b) * mix, 1.0f};
                (void)canvas.base().fill_rect(
                    Rect{track.x, thumb_y, track.width, thumb_h}, bar,
                    track.width * 0.5f);
            }
        }
    }

std::vector<JingMenuEntry> App::build_menu_entries(std::string_view kind) const {
        std::vector<JingMenuEntry> entries;
        if (kind == "model") {
            const std::vector<std::string> models = available_models();
            const std::string current_model =
                agent ? agent->model() : default_model;
            const std::string current_effort =
                agent ? agent->reasoning_effort() : default_reasoning_effort;
            entries.reserve(models.size() + 1 + kReasoningEfforts.size());
            for (const std::string &m : models) {
                using MF = libliui::ui::MenuItemFlag;
                JingMenuEntry e;
                e.label = m;
                e.icon = model_supports_image_hint(m) ? "image"
                                                     : "message-square";
                e.flags = current_model == m ? MF::checked : MF::none;
                e.node_id = "jing.model_option." + m;
                entries.push_back(std::move(e));
            }
            {
                JingMenuEntry sep;
                sep.flags = libliui::ui::MenuItemFlag::separator;
                entries.push_back(std::move(sep));
            }
            for (std::size_t i = 0; i < kReasoningEfforts.size(); ++i) {
                using MF = libliui::ui::MenuItemFlag;
                JingMenuEntry e;
                e.label = std::string(kReasoningLabels[i]) + " (" +
                          std::string(kReasoningEfforts[i]) + ")";
                e.icon = "sparkles";
                e.flags = current_effort == kReasoningEfforts[i] ? MF::checked
                                                                 : MF::none;
                e.node_id = "jing.effort_option." +
                            std::string(kReasoningEfforts[i]);
                entries.push_back(std::move(e));
            }
        } else if (kind == "permission") {
            const jing::PermissionMode current =
                agent ? agent->permission_mode()
                      : jing::PermissionMode::workspace_write;
            const std::string cur_key(jing::permission_mode_key(current));
            const char *icons[3] = {"lock", "lock-open", "circle-alert"};
            entries.reserve(kPermissionKeys.size());
            for (std::size_t i = 0; i < kPermissionKeys.size(); ++i) {
                using MF = libliui::ui::MenuItemFlag;
                JingMenuEntry e;
                e.label = std::string(kPermissionLabels[i]);
                e.icon = icons[i];
                e.flags = (cur_key == kPermissionKeys[i]) ? MF::checked
                                                         : MF::none;
                e.node_id = "jing.permission." +
                            std::string(kPermissionKeys[i]);
                entries.push_back(std::move(e));
            }
        } else if (kind == "session") {
            using MF = libliui::ui::MenuItemFlag;
            entries.push_back(JingMenuEntry{
                "重命名", "pencil", MF::none, "jing.session_menu.rename"});
            entries.push_back(JingMenuEntry{
                "分支此会话", "corner-down-right", MF::none, "jing.session_menu.fork"});
            entries.push_back(JingMenuEntry{
                "", "", MF::separator, ""});
            entries.push_back(JingMenuEntry{
                "导出此会话", "download", MF::none, "jing.session_menu.export"});
            entries.push_back(JingMenuEntry{
                session_context_menu_archived_ ? "取消归档" : "归档", "folder",
                MF::none, "jing.session_menu.toggle"});
            if (session_context_menu_archived_) {
                entries.push_back(JingMenuEntry{
                    "", "", MF::separator, ""});
                entries.push_back(JingMenuEntry{
                    "删除", "trash", MF::danger, "jing.session_menu.delete"});
            }
        }
        return entries;
    }

std::string App::active_overlay_menu_kind() const {
        // 与 draw() 中菜单绘制可见性条件一致，键盘控制的菜单即屏幕上绘制的菜单。
        if (permission_menu_open_ && !account_panel_open_ &&
            !pending_question_) {
            return "permission";
        }
        if (model_menu_open_ && !account_panel_open_ &&
            !permission_menu_open_ && !pending_question_) {
            return "model";
        }
        if (session_context_menu_open_ && !approval_command_ &&
            !account_panel_open_ && !pending_question_) {
            return "session";
        }
        return std::string();
    }

void App::draw_component_menu(libliui::ui::Canvas &canvas,
                              std::string_view kind) {
        std::vector<JingMenuEntry> entries = build_menu_entries(kind);
        if (entries.empty()) {
            return;
        }
        std::vector<libliui::ui::MenuItem> ui_items;
        ui_items.reserve(entries.size());
        for (const JingMenuEntry &e : entries) {
            ui_items.push_back(libliui::ui::MenuItem{e.label, e.icon, e.flags});
        }
        libliui::ui::MenuDesc desc;
        desc.items = ui_items;
        desc.hovered = -1;
        desc.focused = -1;
        const auto msize = libliui::ui::measure_menu(canvas, desc);
        if (!msize) {
            return;
        }
        float w = msize->width;
        const float h = msize->height;
        if (kind == "permission") {
            w = std::max(w, 196.0f);
        } else if (kind == "session") {
            w = std::max(w, 168.0f);
        }
        const Rect bounds{8.0f, 8.0f,
                          std::max(16.0f, window_width - 16.0f),
                          std::max(16.0f, window_height - 16.0f)};
        Rect menu;
        if (kind == "model" || kind == "permission") {
            const Rect anchor = kind == "model"
                                    ? model_settings_button_rect()
                                    : permission_settings_button_rect();
            const auto p = libliui::ui::place_floating(
                anchor, libliui::ui::LayoutSize{w, h}, bounds, 8.0f, false);
            if (p) {
                menu = Rect{p->x, p->y, p->width, p->height};
            } else {
                menu = Rect{anchor.x, std::max(8.0f, anchor.y - h - 8.0f), w, h};
            }
            set_cached_overlay_menu_rect(kind, menu);
        } else {
            // 会话菜单外框尺寸/位置统一由 session_context_menu_rect() 单一纯函数给出（绘制/点击/World 同源）。
            menu = session_context_menu_rect();
            set_cached_overlay_menu_rect("session", menu);
        }

        const bool is_active_kind = (active_overlay_menu_kind() == kind);
        int hovered = -1;
        if (view_state_.pointer_inside &&
            contains(menu, view_state_.pointer_x, view_state_.pointer_y) &&
            (!view_state_.menu_key_nav || !is_active_kind)) {
            const auto hit = libliui::ui::hit_menu(
                desc, menu, view_state_.pointer_x, view_state_.pointer_y);
            if (hit && hit->hit) {
                hovered = hit->index;
            }
        }
        int focused = -1;
        if (is_active_kind && view_state_.menu_key_nav &&
            view_state_.overlay_menu_focus >= 0 &&
            view_state_.overlay_menu_focus <
                static_cast<int>(entries.size())) {
            focused = view_state_.overlay_menu_focus;
        }
        desc.hovered = hovered;
        desc.focused = focused;
        (void)libliui::ui::draw_menu(canvas, menu, desc);
    }

void App::draw_model_menu(libliui::ui::Canvas &canvas) {
        draw_component_menu(canvas, "model");
    }

void App::draw_permission_menu(libliui::ui::Canvas &canvas) {
        draw_component_menu(canvas, "permission");
    }

int App::session_context_menu_count() const {
        return static_cast<int>(build_menu_entries("session").size());
    }

Rect App::session_context_menu_rect() const {
        const auto entries = build_menu_entries("session");
        float height = 12.0f;
        for (const JingMenuEntry &e : entries) {
            const bool sep = (static_cast<std::uint32_t>(e.flags) &
                static_cast<std::uint32_t>(libliui::ui::MenuItemFlag::separator)) != 0;
            height += sep ? 9.0f : 34.0f;
        }
        const float width = 196.0f;
        const float cx = std::clamp(session_context_menu_x_, 8.0f,
                                    std::max(8.0f, window_width - width - 8.0f));
        const float cy = std::clamp(session_context_menu_y_, 8.0f,
                                    std::max(8.0f, window_height - 2.0f));
        const libliui::core::Rect anchor{cx, cy - 1.0f, width, 1.0f};
        const libliui::ui::LayoutSize size{width, height};
        const Rect bounds{8.0f, 8.0f,
                          std::max(16.0f, window_width - 16.0f),
                          std::max(16.0f, window_height - 16.0f)};
        const auto placed = libliui::ui::place_floating(anchor, size, bounds,
                                                        4.0f, true);
        if (placed) {
            return Rect{placed->x, placed->y, placed->width, placed->height};
        }
        return Rect{cx, cy, width, height};
    }

Rect App::session_context_menu_item_rect(int slot) const {
        const Rect menu = session_context_menu_rect();
        const auto entries = build_menu_entries("session");
        float y = menu.y + 6.0f;
        for (int k = 0; k < slot && k < static_cast<int>(entries.size()); ++k) {
            const bool sep = (static_cast<std::uint32_t>(entries[k].flags) &
                static_cast<std::uint32_t>(libliui::ui::MenuItemFlag::separator)) != 0;
            y += sep ? 9.0f : 34.0f;
        }
        const bool self_sep = slot >= 0 && slot < static_cast<int>(entries.size()) &&
            (static_cast<std::uint32_t>(entries[slot].flags) &
             static_cast<std::uint32_t>(libliui::ui::MenuItemFlag::separator)) != 0;
        return Rect{menu.x + 6.0f, y,
                    std::max(0.0f, menu.width - 18.0f),
                    self_sep ? 9.0f : 34.0f};
    }

std::string App::session_context_menu_label(int slot) const {
        const auto entries = build_menu_entries("session");
        if (slot >= 0 && slot < static_cast<int>(entries.size())) {
            return entries[static_cast<std::size_t>(slot)].label;
        }
        return {};
    }

void App::draw_session_context_menu(libliui::ui::Canvas &canvas) {
        if (!session_context_menu_open_) {
            return;
        }
        draw_component_menu(canvas, "session");
    }

void App::reset_overlay_menu_keyboard_state() {
        view_state_.overlay_menu_focus = -1;
        view_state_.menu_key_nav = false;
    }

bool App::handle_overlay_menu_key(const KeyEvent &event,
                                  const std::string &kind) {
        if (kind.empty()) {
            return false;
        }
        if (event.keysym == XKB_KEY_Escape) {
            if (kind == "model") {
                model_menu_open_ = false;
            } else if (kind == "permission") {
                permission_menu_open_ = false;
            } else if (kind == "session") {
                session_context_menu_open_ = false;
            }
            view_state_.overlay_menu_focus = -1;
            view_state_.menu_key_nav = false;
            request_frame();
            return true;
        }
        const std::vector<JingMenuEntry> entries = build_menu_entries(kind);
        std::vector<int> selectable;
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto f = entries[i].flags;
            using MF = libliui::ui::MenuItemFlag;
            const bool is_sep =
                (static_cast<std::uint32_t>(f) &
                 static_cast<std::uint32_t>(MF::separator)) != 0;
            const bool is_dis =
                (static_cast<std::uint32_t>(f) &
                 static_cast<std::uint32_t>(MF::disabled)) != 0;
            if (!is_sep && !is_dis) {
                selectable.push_back(static_cast<int>(i));
            }
        }
        if (selectable.empty()) {
            return true;
        }
        const auto in_selectable = [&](int v) {
            return std::find(selectable.begin(), selectable.end(), v) !=
                   selectable.end();
        };
        const bool is_return =
            event.keysym == XKB_KEY_Return || event.keysym == XKB_KEY_KP_Enter;
        if (is_return || event.keysym == XKB_KEY_space) {
            if (!in_selectable(view_state_.overlay_menu_focus)) {
                return true;
            }
            const std::string node_id =
                entries[static_cast<std::size_t>(
                    view_state_.overlay_menu_focus)].node_id;
            view_state_.menu_key_nav = false;
            view_state_.overlay_menu_focus = -1;
            if (!node_id.empty()) {
                (void)world_action(this, node_id.c_str(), "invoke", nullptr);
            }
            request_frame();
            return true;
        }
        const bool tab_key = (event.keysym == XKB_KEY_Tab);
        const bool menu_down = (event.keysym == XKB_KEY_Down) ||
                               (tab_key && (event.mods & key_mod_shift) == 0);
        const bool menu_up = (event.keysym == XKB_KEY_Up) ||
                             (tab_key && (event.mods & key_mod_shift) != 0);
        if (menu_up || menu_down || event.keysym == XKB_KEY_Home ||
            event.keysym == XKB_KEY_End) {
            const int n = static_cast<int>(selectable.size());
            int next_pos = 0;
            if (!in_selectable(view_state_.overlay_menu_focus)) {
                int cur_pos = -1;
                for (int i = 0; i < n; ++i) {
                    const auto f =
                        entries[static_cast<std::size_t>(selectable[i])].flags;
                    if ((static_cast<std::uint32_t>(f) &
                         static_cast<std::uint32_t>(
                             libliui::ui::MenuItemFlag::checked)) != 0) {
                        cur_pos = i;
                        break;
                    }
                }
                // 菜单刚打开尚无键盘焦点项时：若存在当前选中（checked）项，首次 ↑/↓ 先聚焦该项本身，
                // 让用户先看清当前位置再按一次移动（避免权限菜单第一次按 ↓ 直接跳到「完全权限」误按 Enter 放权）；
                // 无选中项（如会话右键菜单）时 ↓ 落首项、↑ 落末项；Home/End 始终直达首/末项。
                if (event.keysym == XKB_KEY_Home) {
                    next_pos = 0;
                } else if (event.keysym == XKB_KEY_End) {
                    next_pos = n - 1;
                } else if (cur_pos >= 0) {
                    next_pos = cur_pos;
                } else if (menu_down) {
                    next_pos = 0;
                } else {
                    next_pos = n - 1;
                }
            } else {
                const int cur_pos = static_cast<int>(
                    std::find(selectable.begin(), selectable.end(),
                              view_state_.overlay_menu_focus) -
                    selectable.begin());
                if (menu_down) {
                    next_pos = (cur_pos + 1) % n;
                } else if (menu_up) {
                    next_pos = (cur_pos - 1 + n) % n;
                } else if (event.keysym == XKB_KEY_Home) {
                    next_pos = 0;
                } else {
                    next_pos = n - 1;
                }
            }
            view_state_.overlay_menu_focus = selectable[next_pos];
            view_state_.menu_key_nav = true;
            request_frame();
            return true;
        }
        return true;
    }

std::string App::selected_text_for_target(TextContextMenuTarget target) const {
        if (!session_store || !text_selection_.active) {
            return {};
        }
        bool matches = false;
        if (target == TextContextMenuTarget::trajectory) {
            matches = text_selection_.all_channels;
        } else if (target ==
                   TextContextMenuTarget::conversation) {
            matches = !text_selection_.all_channels &&
                      text_selection_.channel ==
                          Entry::Channel::conversation;
        } else if (target == TextContextMenuTarget::system) {
            matches = !text_selection_.all_channels &&
                      text_selection_.channel ==
                          Entry::Channel::system;
        }
        if (!matches) {
            return {};
        }
        const auto entries = session_store->entries_snapshot();
        return selected_text_for(text_selection_, *entries,
                                 &entry_render_context_);
    }

bool App::text_position_at(Entry::Channel channel, float x, float y, TextPoint &point,  bool trajectory) {
        if (!session_store) {
            return false;
        }
        const Rect viewport =
            trajectory ||
                    channel == Entry::Channel::conversation
                ? conversation_viewport_rect()
                : system_rect();
        if (!contains(viewport, x, y)) {
            return false;
        }
        EntryViewCache &cache =
            trajectory ? trajectory_view_cache_
                       : (channel == Entry::Channel::conversation
                              ? conversation_view_cache_
                              : system_view_cache_);
        const float scroll =
            trajectory ? trajectory_scroll_
                       : (channel == Entry::Channel::conversation
                              ? conversation_scroll_
                              : system_scroll_);
        const auto entries = session_store->entries_snapshot();
        return cache.position_at(entries, x - viewport.x,
                                 y - viewport.y, scroll, viewport.height,
                                 point);
    }

bool App::handle_text_selection_press(const PointerEvent &event) {
        const bool in_conversation =
            contains(conversation_viewport_rect(), event.x, event.y);
        const bool in_system =
            !in_conversation &&
            contains(system_rect(), event.x, event.y);
        if (!in_conversation && !in_system) {
            return false;
        }
        const Entry::Channel channel =
            in_conversation ? Entry::Channel::conversation
                            : Entry::Channel::system;
        const bool all_channels =
            in_conversation &&
            center_tab_ == CenterTab::trajectory;
        TextPoint point;
        // 三击选中当前文本块整段（优先于双击判断，避免 click_count>=2 吞掉三击）：
        if (event.click_count >= 3) {
            if (text_position_at(channel, event.x, event.y, point, all_channels)) {
                EntryViewCache &cache =
                    all_channels ? trajectory_view_cache_
                                 : (channel == Entry::Channel::conversation
                                        ? conversation_view_cache_
                                        : system_view_cache_);
                const auto entries = session_store ? session_store->entries_snapshot() : nullptr;
                std::uint32_t wb = 0, we = 0;
                if (cache.paragraph_range_at_point(entries, point, wb, we)) {
                    text_selection_ = TextSelection{};
                    text_selection_.active = true;
                    text_selection_.all_channels = all_channels;
                    text_selection_.channel = channel;
                    text_selection_.anchor = TextPoint{point.entry, point.block, wb};
                    text_selection_.cursor = TextPoint{point.entry, point.block, we};
                    text_selection_dragging_ = false;
                    if (input_focused_) {
                        set_input_focus(false);
                    }
                    request_frame();
                    return true;
                }
            }
        }
        // 双击选中单词（ASCII 标识符/数字/连续中文词组）：不进入拖拽态，选中后可直接 Ctrl+C。
        if (event.click_count == 2 || (event.click_count < 3 && event.double_click)) {
            if (text_position_at(channel, event.x, event.y, point, all_channels)) {
                EntryViewCache &cache =
                    all_channels ? trajectory_view_cache_
                                 : (channel == Entry::Channel::conversation
                                        ? conversation_view_cache_
                                        : system_view_cache_);
                const auto entries = session_store ? session_store->entries_snapshot() : nullptr;
                std::uint32_t wb = 0, we = 0;
                if (cache.word_range_at_point(entries, point, wb, we)) {
                    text_selection_ = TextSelection{};
                    text_selection_.active = true;
                    text_selection_.all_channels = all_channels;
                    text_selection_.channel = channel;
                    text_selection_.anchor = TextPoint{point.entry, point.block, wb};
                    text_selection_.cursor = TextPoint{point.entry, point.block, we};
                    text_selection_dragging_ = false;
                    if (input_focused_) {
                        set_input_focus(false);
                    }
                    request_frame();
                    return true;
                }
            }
        }
        const bool shift_extend =
            (event.mods & key_mod_shift) != 0 && text_selection_.active &&
            (text_selection_.all_channels == all_channels) &&
            (all_channels || text_selection_.channel == channel);
        if (shift_extend) {
            // Shift+点击扩选：保留原 anchor 不变，只把 cursor 移到点击位置（跨屏长文快速选中）。
            if (text_position_at(channel, event.x, event.y, point, all_channels)) {
                text_selection_.cursor = point;
            }
            text_selection_dragging_ = false;
            if (input_focused_) {
                set_input_focus(false);
            }
            request_frame();
            return true;
        }
        text_selection_ = TextSelection{};
        text_selection_dragging_ = false;
        if (text_position_at(channel, event.x, event.y, point,
                             all_channels)) {
            text_selection_.active = true;
            text_selection_.all_channels = all_channels;
            text_selection_.channel = channel;
            text_selection_.anchor = point;
            text_selection_.cursor = point;
            text_selection_dragging_ = true;
            if (input_focused_) {
                set_input_focus(false);
            }
        }
        request_frame();
        return true;
    }

bool App::handle_text_selection_drag(const PointerEvent &event) {
        if (!text_selection_dragging_) {
            return false;
        }
        if (event.type == PointerEventType::move) {
            TextPoint point;
            if (text_position_at(text_selection_.channel, event.x,
                                 event.y, point,
                                 text_selection_.all_channels)) {
                text_selection_.cursor = point;
            }
            request_frame();
            return true;
        }
        if (event.type == PointerEventType::release) {
            text_selection_dragging_ = false;
            request_frame();
            return true;
        }
        return false;
    }

void App::clear_text_selection() {
        text_selection_ = TextSelection{};
        text_selection_dragging_ = false;
    }

int App::text_context_copy_entry_index() const {
        return 1 +
               (text_context_menu_branch_entry_ != 0 ? 2 : 0);
    }

int App::text_context_export_index() const {
        return text_context_menu_entry_id_ != 0
                   ? text_context_copy_entry_index() + 1
                   : -1;
    }

int App::text_context_menu_count() const {
        if (text_context_menu_target_ ==
            TextContextMenuTarget::input) {
            return 6;
        }
        if (text_context_menu_target_ ==
            TextContextMenuTarget::none) {
            return 0;
        }
        int count = 1;
        if (text_context_menu_branch_entry_ != 0) {
            count += 2; // branch + edit/resend
        }
        if (text_context_menu_entry_id_ != 0) {
            count += 2; // copy entry + export entry
        }
        return count;
    }

std::string App::text_context_menu_label(int index) const {
        if (text_context_menu_target_ !=
            TextContextMenuTarget::input) {
            if (index == 1 &&
                text_context_menu_branch_entry_ != 0) {
                return "从此消息分支";
            }
            if (index == text_context_edit_index()) {
                return "编辑并重发";
            }
            if (text_context_menu_entry_id_ != 0 &&
                index == text_context_copy_entry_index()) {
                return "复制此条";
            }
            if (text_context_menu_entry_id_ != 0 &&
                index == text_context_export_index()) {
                return "导出此条";
            }
            return "复制";
        }
        static constexpr std::array<std::string_view, 6> labels{
            "撤销", "重做", "剪切", "复制", "粘贴", "全选"};
        if (index < 0 ||
            index >= static_cast<int>(labels.size())) {
            return {};
        }
        return std::string(labels[static_cast<std::size_t>(index)]);
    }

bool App::text_context_menu_enabled(int index) const {
        if (text_context_menu_target_ !=
            TextContextMenuTarget::input) {
            if (index == 1 &&
                text_context_menu_branch_entry_ != 0) {
                return !busy_ && session_store &&
                       session_store->user_checkpoint(
                           text_context_menu_branch_entry_)
                           .has_value();
            }
            if (index == text_context_edit_index()) {
                return !busy_ && session_store &&
                       session_store->user_checkpoint(
                           text_context_menu_branch_entry_)
                           .has_value();
            }
            if (text_context_menu_entry_id_ != 0 &&
                (index == text_context_copy_entry_index() ||
                 index == text_context_export_index())) {
                return true;
            }
            return !selected_text_for_target(
                        text_context_menu_target_)
                .empty();
        }
        switch (index) {
            case 0:
                return input_edit_ && input_edit_->can_undo();
            case 1:
                return input_edit_ && input_edit_->can_redo();
            case 2:
            case 3:
                return input_has_selection();
            case 4:
                return window != nullptr;
            case 5:
                return !input_text().empty();
            default:
                return false;
        }
    }

std::vector<int> App::text_context_menu_slots() const {
        std::vector<int> slots;
        const int acount = text_context_menu_count();
        if (acount == 0) {
            return slots;
        }
        for (int a = 0; a < acount; ++a) {
            if (text_context_menu_target_ == TextContextMenuTarget::input) {
                // 编辑历史（撤销/重做） | 剪贴板（剪切/复制/粘贴） | 选择（全选）
                if (a == 2 || a == 5) {
                    slots.push_back(-1);
                }
            } else {
                // 复制选区 | 分支/编辑重发 | 条目复制/导出
                if (a == 1) {
                    slots.push_back(-1);
                }
                if (text_context_menu_entry_id_ != 0 &&
                    a == text_context_copy_entry_index() && a > 1) {
                    slots.push_back(-1);
                }
            }
            slots.push_back(a);
        }
        return slots;
}

Rect App::text_context_menu_rect() const {
        // 直接由 ui::Menu 同规格参数计算高度（上下各 6 内边距、普通行 34、分隔线 9），位置由 place_floating 避让屏幕边缘。
        const auto slots = text_context_menu_slots();
        float height = 12.0f;
        for (const int s : slots) {
            height += s < 0 ? 9.0f : 34.0f;
        }
        const float width = 188.0f;
        const Rect bounds{8.0f, 8.0f, std::max(16.0f, window_width - 16.0f),
                          std::max(16.0f, window_height - 16.0f)};
        const libliui::core::Rect anchor{text_context_menu_x_ - 2.0f,
                                         text_context_menu_y_ - 2.0f,
                                         2.0f, 4.0f};
        const auto p = libliui::ui::place_floating(
            anchor, libliui::ui::LayoutSize{width, height}, bounds, 2.0f, true);
        if (p) {
            return Rect{p->x, p->y, width, height};
        }
        return Rect{std::clamp(text_context_menu_x_, 8.0f,
                               std::max(8.0f, window_width - width - 8.0f)),
                    std::clamp(text_context_menu_y_, 8.0f,
                               std::max(8.0f, window_height - height - 8.0f)),
                    width, height};
    }

Rect App::text_context_menu_item_rect(int slot) const {
        // 与公共 ui::Menu item_band 逐像素一致：x=menu.x+6、w=menu.width-18、行高 34、分隔线 9。
        const Rect menu = text_context_menu_rect();
        const auto slots = text_context_menu_slots();
        float y = menu.y + 6.0f;
        for (int i = 0; i < slot && i < static_cast<int>(slots.size()); ++i) {
            y += slots[i] < 0 ? 9.0f : 34.0f;
        }
        const bool sep = slot >= 0 && slot < static_cast<int>(slots.size()) &&
                         slots[slot] < 0;
        return Rect{menu.x + 6.0f, y,
                    std::max(0.0f, menu.width - 18.0f),
                    sep ? 9.0f : 34.0f};
}

std::string App::text_context_menu_icon(int index) const {
        if (index < 0 || index >= text_context_menu_count()) {
            return {};
        }
        // 仅使用内置图标表中真实存在的图标；无贴切图标的项留空（文字仍按 x+36 对齐）。
        const std::string label = text_context_menu_label(index);
        if (label == "撤销") return "rotate-ccw";
        if (label == "重做") return "refresh-cw";
        if (label == "复制" || label == "复制此条") return "copy";
        if (label == "全选") return "square-check";
        if (label == "从此消息分支") return "corner-down-right";
        if (label == "编辑并重发") return "square-pen";
        if (label == "导出此条") return "download";
        return {};
    }

void App::draw_text_context_menu(libliui::ui::Canvas &canvas) {
        if (text_context_menu_target_ ==
            TextContextMenuTarget::none) {
            return;
        }
        const Rect menu = text_context_menu_rect();
        const auto slots = text_context_menu_slots();

        // One Menu：直接使用公共 ui::Menu 组件绘制（与模型/权限/会话菜单同一绘制、同一焦点环与主题规格）。
        std::vector<JingMenuEntry> entries;
        entries.reserve(slots.size());
        for (const int a : slots) {
            JingMenuEntry e;
            if (a < 0) {
                e.flags = libliui::ui::MenuItemFlag::separator;
            } else {
                e.label = text_context_menu_label(a);
                e.icon = text_context_menu_icon(a);
                e.flags = text_context_menu_enabled(a)
                              ? libliui::ui::MenuItemFlag::none
                              : libliui::ui::MenuItemFlag::disabled;
            }
            entries.push_back(std::move(e));
        }
        if (entries.empty()) {
            return;
        }
        std::vector<libliui::ui::MenuItem> ui_items;
        ui_items.reserve(entries.size());
        for (const JingMenuEntry &e : entries) {
            ui_items.push_back(libliui::ui::MenuItem{e.label, e.icon, e.flags});
        }

        int hovered = -1;
        if (view_state_.pointer_inside &&
            contains(menu, view_state_.pointer_x, view_state_.pointer_y)) {
            for (int slot = 0; slot < static_cast<int>(slots.size()); ++slot) {
                if (slots[slot] < 0 || !text_context_menu_enabled(slots[slot])) {
                    continue;
                }
                if (contains(text_context_menu_item_rect(slot),
                             view_state_.pointer_x, view_state_.pointer_y)) {
                    hovered = slot;
                    break;
                }
            }
        }
        int focused = -1;
        if (text_context_menu_focus_ >= 0 &&
            text_context_menu_focus_ < static_cast<int>(slots.size()) &&
            slots[text_context_menu_focus_] >= 0) {
            focused = text_context_menu_focus_;
        }
        libliui::ui::MenuDesc desc;
        desc.items = ui_items;
        desc.hovered = hovered;
        desc.focused = focused;
        (void)libliui::ui::draw_menu(canvas, menu, desc);

        // 在公共菜单之上叠加右对齐快捷键提示（弱灰 caption）：提升 Ctrl+C 等快捷键可发现性，
        // 不修改菜单 label 文本与 item_rect 矩形（World 标签和命中几何完全不变），快捷键均对应真实键位绑定。
        {
            const bool input_menu = (text_context_menu_target_ == TextContextMenuTarget::input);
            const auto shortcut_for = [&](int a) -> std::string_view {
                if (input_menu) {
                    switch (a) {
                        case 0: return "Ctrl+Z";
                        case 1: return "Ctrl+Y";
                        case 2: return "Ctrl+X";
                        case 3: return "Ctrl+C";
                        case 4: return "Ctrl+V";
                        case 5: return "Ctrl+A";
                        default: return {};
                    }
                }
                if (a == 0) return "Ctrl+C";
                return {};
            };
            float lh = 15.0f, asc = 11.0f;
            if (const auto st = canvas.text_style(TextRole::caption, ThemeColor::faint)) {
                if (const auto m = canvas.base().text_metrics(*st)) {
                    if (m->line_height > 0.0f) lh = m->line_height;
                    if (m->ascent > 0.0f) asc = m->ascent;
                }
            }
            for (int slot = 0; slot < static_cast<int>(slots.size()); ++slot) {
                const int a = slots[slot];
                if (a < 0) continue;
                const std::string_view sc = shortcut_for(a);
                if (sc.empty()) continue;
                const Rect band = text_context_menu_item_rect(slot);
                if (const auto tw = canvas.measure_text(sc, TextRole::caption, ThemeColor::faint)) {
                    const float tx = (band.x + band.width) - 10.0f - *tw;
                    const float baseline = std::round(band.y + (band.height - lh) * 0.5f + asc);
                    (void)canvas.draw_text(tx, baseline, sc, TextRole::caption, ThemeColor::faint);
                }
            }
        }
    }

void App::text_context_menu_action(int index) {
        if (text_context_menu_target_ ==
            TextContextMenuTarget::input) {
            switch (index) {
                case 0:
                    input_undo();
                    break;
                case 1:
                    input_redo();
                    break;
                case 2:
                case 3:
                    if (input_has_selection()) {
                        const auto [begin, end] = input_selection();
                        if (window != nullptr) {
                            (void)window->copy_text(
                                input_text().substr(
                                    begin, end - begin));
                        }
                        if (index == 2) {
                            (void)input_erase_selection();
                        }
                        status = index == 2 ? "已剪切" : "已复制";
                    }
                    break;
                case 4:
                    if (window != nullptr) {
                        (void)window->request_paste_text();
                    }
                    break;
                case 5:
                    input_select_all();
                    break;
                default:
                    break;
            }
        } else if (index == 1 &&
                   text_context_menu_branch_entry_ != 0) {
            std::string prefill;
            (void)fork_conversation_from_entry(
                text_context_menu_branch_entry_, prefill);
        } else if (index == text_context_edit_index()) {
            (void)begin_edit_resend(
                text_context_menu_branch_entry_);
        } else if (text_context_menu_entry_id_ != 0 &&
                   index == text_context_copy_entry_index()) {
            (void)copy_context_entry();
        } else if (text_context_menu_entry_id_ != 0 &&
                   index == text_context_export_index()) {
            (void)export_entry_by_id(text_context_menu_entry_id_);
        } else if (index == 0 && window != nullptr) {
            const std::string text =
                selected_text_for_target(
                    text_context_menu_target_);
            if (!text.empty()) {
                (void)window->copy_text(text);
                status = "已复制选区";
            }
        }
        request_frame();
    }

bool App::sidebar_search_result_at(float x, float y, std::size_t &index) const {
        if (!search_active() ||
            !contains(sidebar_session_viewport(), x, y)) {
            return false;
        }
        const Rect view = sidebar_session_viewport();
        for (std::size_t candidate = 0;
             candidate < search_hits_.size(); ++candidate) {
            const float top =
                view.y + static_cast<float>(candidate) *
                             search_result_height -
                sidebar_scroll_;
            if (y >= top && y < top + search_result_height) {
                index = candidate;
                return true;
            }
        }
        return false;
    }

void App::handle_text(const TextInputEvent &event) {
        text_input_external_ = false;
        if (rename_session_dialog_open_) {
            if (rename_edit_) {
                (void)rename_edit_->apply_text_input(event);
            }
            request_frame();
            return;
        }
        if (pending_question_ && pending_question_->allow_free_text &&
            question_edit_) {
            (void)question_edit_->apply_text_input(event);
            request_frame();
            return;
        }
        if (account_panel_open_ && settings_tab_ == SettingsTab::account &&
            kimi_input_focused_) {
            if (kimi_edit_) {
                (void)kimi_edit_->apply_text_input(event);
            }
            request_frame();
            return;
        }
        if (!view_state_.terminal_focus_job_id.empty()) {
            if (account_panel_open_ || model_menu_open_ ||
                permission_menu_open_) {
                return;
            }
            if (terminal_edit_) {
                (void)terminal_edit_->apply_text_input(event);
            }
            request_frame();
            return;
        }
        if (search_focused_) {
            if (account_panel_open_ || model_menu_open_ ||
                permission_menu_open_) {
                return;
            }
            if (search_edit_) {
                (void)search_edit_->apply_text_input(event);
            }
            search_refresh();
            request_frame();
            return;
        }
        if (account_panel_open_ && settings_tab_ == SettingsTab::hosts &&
            host_input_focused_) {
            if (remote_session_) {
                return;
            }
            if (host_edit_) {
                (void)host_edit_->apply_text_input(event);
            }
            request_frame();
            return;
        }
        if (!input_focused_) {
            return;
        }
        if (account_panel_open_ || model_menu_open_ ||
            permission_menu_open_) {
            return;
        }
        if (input_edit_) {
            (void)input_edit_->apply_text_input(event);
        }
        request_frame();
    }

libliui_result LIBLIUI_CALL App::input_event(void *userdata, const char *event_json) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || app->window == nullptr ||
            event_json == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        try {
            const nlohmann::json event =
                nlohmann::json::parse(event_json);
            if (!event.is_object() || !event.contains("type") ||
                !event["type"].is_string()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::string type = event["type"].get<std::string>();
            if (type == "pointer") {
                libliui::core::PointerEvent pointer;
                const std::string phase =
                    event.value("phase", std::string("move"));
                if (phase == "enter") {
                    pointer.type = PointerEventType::enter;
                } else if (phase == "leave") {
                    pointer.type = PointerEventType::leave;
                } else if (phase == "move" ||
                           phase == "motion") {
                    pointer.type = PointerEventType::move;
                } else if (phase == "press") {
                    pointer.type = PointerEventType::press;
                } else if (phase == "release") {
                    pointer.type = PointerEventType::release;
                } else if (phase == "scroll") {
                    pointer.type = PointerEventType::scroll;
                } else if (phase == "relative_motion") {
                    pointer.type = PointerEventType::relative_motion;
                } else {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const double x = event.value("x", 0.0);
                const double y = event.value("y", 0.0);
                const double scroll_x =
                    event.value("scroll_x", 0.0);
                const double scroll_y =
                    event.value("scroll_y", 0.0);
                if (!std::isfinite(x) || !std::isfinite(y) ||
                    !std::isfinite(scroll_x) ||
                    !std::isfinite(scroll_y)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                pointer.x = static_cast<float>(x);
                pointer.y = static_cast<float>(y);
                pointer.scroll_x = static_cast<float>(scroll_x);
                pointer.scroll_y = static_cast<float>(scroll_y);
                pointer.mods = event.value("mods", 0u);
                pointer.time = event.value("time", 0u);
                pointer.wheel = event.value("wheel", false);
                pointer.stop = event.value("stop", false);
                pointer.click_count =
                    event.value("click_count", 0u);
                pointer.double_click =
                    event.value("double_click", false);
                pointer.cancelled =
                    event.value("cancelled", false);
                pointer.relative_x =
                    event.value("relative_x", 0.0f);
                pointer.relative_y =
                    event.value("relative_y", 0.0f);
                if (event.contains("button")) {
                    if (!event["button"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const std::string button =
                        event["button"].get<std::string>();
                    if (button == "left") {
                        pointer.button = PointerButton::left;
                    } else if (button == "right") {
                        pointer.button = PointerButton::right;
                    } else if (button == "middle") {
                        pointer.button = PointerButton::middle;
                    } else {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                const auto result =
                    app->window->inject_pointer(pointer);
                if (!result) {
                    return result.error().code;
                }
            } else if (type == "touch") {
                libliui::core::TouchEvent touch;
                const std::string phase =
                    event.value("phase", std::string("move"));
                if (phase == "down") {
                    touch.type = libliui::core::TouchEventType::down;
                } else if (phase == "move") {
                    touch.type = libliui::core::TouchEventType::move;
                } else if (phase == "up") {
                    touch.type = libliui::core::TouchEventType::up;
                } else if (phase == "cancel") {
                    touch.type = libliui::core::TouchEventType::cancel;
                } else {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (event.contains("id")) {
                    if (!event["id"].is_number_integer()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const auto id = event["id"].get<std::int64_t>();
                    if (id < 0 || id > 4294967295LL) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    touch.id = static_cast<std::uint32_t>(id);
                }
                const double x = event.value("x", 0.0);
                const double y = event.value("y", 0.0);
                if (!std::isfinite(x) || !std::isfinite(y)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                touch.x = static_cast<float>(x);
                touch.y = static_cast<float>(y);
                touch.serial = event.value("serial", 0u);
                touch.time = event.value("time", 0u);
                const auto result =
                    app->window->inject_touch(touch);
                if (!result) {
                    return result.error().code;
                }
            } else if (type == "key") {
                libliui::core::KeyEvent key;
                const std::string phase =
                    event.value("phase", std::string("press"));
                if (phase != "press" && phase != "release") {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                key.pressed = phase == "press";
                std::uint32_t keysym = event.value("keysym", 0u);
                if (keysym == 0 && event.contains("key")) {
                    if (!event["key"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    keysym = xkb_keysym_from_name(
                        event["key"].get<std::string>().c_str(),
                        XKB_KEYSYM_CASE_INSENSITIVE);
                    if (keysym == XKB_KEY_NoSymbol) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                key.keysym = keysym;
                key.mods = event.value("mods", 0u);
                key.serial = event.value("serial", 0u);
                key.repeat = event.value("repeat", false);
                const std::string text =
                    event.value("text", std::string());
                key.text = text;
                const auto result = app->window->inject_key(key);
                if (!result) {
                    return result.error().code;
                }
            } else if (type == "text" || type == "ime") {
                libliui::core::TextInputEvent text_event;
                const std::string fallback =
                    type == "text" ? event.value("text", std::string())
                                   : std::string();
                const std::string commit =
                    event.value("commit", fallback);
                const std::string preedit =
                    event.value("preedit", std::string());
                text_event.commit = commit;
                text_event.preedit = preedit;
                text_event.preedit_cursor =
                    event.value("preedit_cursor", -1);
                text_event.delete_before =
                    event.value("delete_before", 0u);
                text_event.delete_after =
                    event.value("delete_after", 0u);
                const auto result =
                    app->window->inject_text_input(text_event);
                if (!result) {
                    return result.error().code;
                }
            } else {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }

void App::sync_text_input_state() {
        if (window == nullptr) {
            return;
        }
        libliui::core::TextInputState state;
        state.change_cause =
            text_input_external_
                ? LIBLIUI_CORE_TEXT_INPUT_CAUSE_OTHER
                : LIBLIUI_CORE_TEXT_INPUT_CAUSE_INPUT_METHOD;
        // host_input_text() returns a std::string by value; keep it alive
        // until after set_text_input() reads state.surrounding.
        std::string host_surrounding;
        if (pending_question_ && pending_question_->allow_free_text &&
            question_edit_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 6;
            const Rect field =
                question_text_rect(*pending_question_);
            state.x = static_cast<std::int32_t>(
                std::lround(field.x + 12.0f));
            state.y = static_cast<std::int32_t>(
                std::lround(field.y + 8.0f));
            state.w = 2;
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(field.height - 16.0f)));
            host_surrounding = std::string(question_edit_->text());
            state.surrounding = host_surrounding;
            state.cursor = static_cast<std::int32_t>(
                question_edit_->cursor());
            state.anchor = static_cast<std::int32_t>(
                question_edit_->anchor());
        } else if (rename_session_dialog_open_ && rename_edit_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 1;
            const Rect field = rename_session_field_rect();
            state.x = static_cast<std::int32_t>(
                std::lround(field.x + 12.0f));
            state.y = static_cast<std::int32_t>(
                std::lround(field.y + 8.0f));
            state.w = 2;
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(field.height - 16.0f)));
            host_surrounding = std::string(rename_edit_->text());
            state.surrounding = host_surrounding;
            state.cursor = static_cast<std::int32_t>(
                rename_edit_->cursor());
            state.anchor = static_cast<std::int32_t>(
                rename_edit_->anchor());
        } else if (search_focused_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 2;
            Rect caret = search_caret_rect_;
            if (caret.width <= 0.0f || caret.height <= 0.0f) {
                const Rect field = sidebar_search_field_rect();
                caret = Rect{field.x + 10.0f, field.y + 8.0f,
                             2.0f, field.height - 16.0f};
            }
            state.x = static_cast<std::int32_t>(std::lround(caret.x));
            state.y = static_cast<std::int32_t>(std::lround(caret.y));
            state.w = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(caret.width)));
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(caret.height)));
            state.surrounding = search_text();
            if (search_edit_) {
                state.cursor = static_cast<std::int32_t>(
                    search_edit_->cursor());
                state.anchor = static_cast<std::int32_t>(
                    search_edit_->anchor());
            }
        } else if (host_input_focused_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 3;
            const Rect field = host_input_rect();
            state.x = static_cast<std::int32_t>(
                std::lround(field.x + 12.0f));
            state.y = static_cast<std::int32_t>(
                std::lround(field.y + 8.0f));
            state.w = 2;
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(field.height - 16.0f)));
            host_surrounding = host_input_text();
            state.surrounding = host_surrounding;
            if (host_edit_) {
                state.cursor = static_cast<std::int32_t>(
                    host_edit_->cursor());
                state.anchor = static_cast<std::int32_t>(
                    host_edit_->anchor());
            }
        } else if (kimi_input_focused_ && kimi_edit_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 5;
            const Rect field = kimi_key_field_rect();
            state.x = static_cast<std::int32_t>(
                std::lround(field.x + 12.0f));
            state.y = static_cast<std::int32_t>(
                std::lround(field.y + 8.0f));
            state.w = 2;
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(field.height - 16.0f)));
            host_surrounding = std::string(kimi_edit_->text());
            state.surrounding = host_surrounding;
            state.cursor = static_cast<std::int32_t>(
                kimi_edit_->cursor());
            state.anchor = static_cast<std::int32_t>(
                kimi_edit_->anchor());
        } else if (input_focused_) {
            state.enabled = true;
            state.content_hint =
                LIBLIUI_CORE_TEXT_INPUT_HINT_PREEDIT_SHOWN |
                LIBLIUI_CORE_TEXT_INPUT_HINT_MULTILINE;
            state.content_purpose =
                LIBLIUI_CORE_TEXT_INPUT_PURPOSE_NORMAL;
            state.field_id = 4;
            Rect caret = input_caret_rect_;
            if (caret.width <= 0.0f || caret.height <= 0.0f) {
                const Rect field = input_field_rect();
                caret = Rect{field.x + 14.0f, field.y + 10.0f,
                             2.0f, 22.0f};
            }
            state.x = static_cast<std::int32_t>(std::lround(caret.x));
            state.y = static_cast<std::int32_t>(std::lround(caret.y));
            state.w = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(caret.width)));
            state.h = std::max(
                1, static_cast<std::int32_t>(
                       std::lround(caret.height)));
            state.surrounding = input_text();
            if (input_edit_) {
                state.cursor = static_cast<std::int32_t>(
                    input_edit_->cursor());
                state.anchor = static_cast<std::int32_t>(
                    input_edit_->anchor());
            }
        }
        (void)window->set_text_input(state);
        text_input_external_ = false;
    }

void App::set_input_focus(bool focused) {
        if (focused && search_focused_) {
            search_focused_ = false;
            if (search_edit_) {
                (void)search_edit_->clear_preedit();
            }
        }
        if (focused && host_input_focused_) {
            host_input_focused_ = false;
            if (host_edit_) {
                (void)host_edit_->clear_preedit();
            }
        }
        if (focused && kimi_input_focused_) {
            kimi_input_focused_ = false;
            if (kimi_edit_) {
                (void)kimi_edit_->clear_preedit();
            }
        }
        input_focused_ = focused;
        if (!focused) {
            if (input_edit_) {
                (void)input_edit_->clear_preedit();
            }
            input_dragging_ = false;
            input_wheel_detached_ = false;
            input_scrollbar_dragging_ = false;
        }
        sync_text_input_state();
        request_frame();
    }

void App::set_kimi_input_focus(bool focused) {
        if (focused) {
            if (search_focused_) {
                set_search_focus(false);
            }
            if (input_focused_) {
                set_input_focus(false);
            }
            if (host_input_focused_) {
                host_input_focused_ = false;
                if (host_edit_) {
                    (void)host_edit_->clear_preedit();
                }
            }
            kimi_input_focused_ = true;
        } else {
            kimi_input_focused_ = false;
            if (kimi_edit_) {
                (void)kimi_edit_->clear_preedit();
            }
        }
        sync_text_input_state();
        request_frame();
    }

void App::set_search_focus(bool focused) {
        if (search_focused_ == focused) {
            return;
        }
        if (focused) {
            input_focused_ = false;
            if (input_edit_) {
                (void)input_edit_->clear_preedit();
            }
            if (host_input_focused_) {
                host_input_focused_ = false;
                if (host_edit_) {
                    (void)host_edit_->clear_preedit();
                }
            }
            if (kimi_input_focused_) {
                kimi_input_focused_ = false;
                if (kimi_edit_) {
                    (void)kimi_edit_->clear_preedit();
                }
            }
            input_dragging_ = false;
            search_focused_ = true;
            sync_text_input_state();
            request_frame();
            return;
        }
        search_focused_ = false;
        if (search_edit_) {
            (void)search_edit_->clear_preedit();
        }
        sync_text_input_state();
        request_frame();
    }

libliui::core::Texture *App::texture_for(libliui::core::Canvas &base, const ImageThumbInfo &info, const DecodedImage &image) {
        const auto found =
            image_texture_cache_.find(info.artifact_id);
        if (found != image_texture_cache_.end()) {
            return &found->second;
        }
        auto created = base.create_texture(image.width, image.height,
                                           image.pixels, 0);
        if (!created) {
            return nullptr;
        }
        auto inserted = image_texture_cache_.emplace(
            info.artifact_id, std::move(*created));
        return &inserted.first->second;
    }

} // namespace jing::app
