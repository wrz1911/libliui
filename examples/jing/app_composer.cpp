#include "app_window.hpp"
#include "rpc_messages.hpp"
#include "app_common.hpp"
#include "app_model_bridge.hpp"
#include "app_remote_client.hpp"
#include "app_rpc_server.hpp"
#include "jing_app_state.hpp"
#include "core/base64.hpp"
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

void App::input_clear_state() {
        if (input_edit_) {
            (void)input_edit_->set_text(std::string_view{});
        }
        input_scroll_line_ = 0;
        input_scroll_x_ = 0.0f;
        input_dragging_ = false;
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
            (void)input_edit_->undo();
        }
    }

void App::input_redo() {
        if (input_edit_) {
            (void)input_edit_->redo();
        }
    }

void App::input_set_cursor(std::size_t position, bool extend) {
        if (!input_edit_) {
            return;
        }
        position = std::min(position, input_edit_->text().size());
        (void)input_edit_->set_selection(
            extend ? input_edit_->anchor() : position, position);
    }

void App::input_insert_text(std::string_view text) {
        if (!input_edit_) {
            return;
        }
        (void)input_edit_->insert_text(text);
    }

void App::input_insert_key_text(std::string_view text) {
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
        if (!input_edit_) {
            return false;
        }
        const auto erased = input_edit_->erase_selection();
        return erased && *erased;
    }

void App::input_delete_backward() {
        if (input_edit_) {
            (void)input_edit_->delete_backward();
        }
    }

void App::input_delete_forward() {
        if (input_edit_) {
            (void)input_edit_->delete_forward();
        }
    }

void App::input_select_all() {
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
        if (input_edit_) {
            (void)input_edit_->select_word(offset);
        }
    }

void App::input_select_line_at(std::size_t offset) {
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
        if (scroll_pump_.joinable()) {
            scroll_pump_.join();
        }
        if (application == nullptr) {
            return;
        }
        scroll_animation_active_.store(true);
        scroll_animation_last_seconds_ = animation_time_seconds();
        scroll_pump_ = std::jthread(
            [this](std::stop_token stop) {
                while (!stop.stop_requested() &&
                       !shutting_down_.load()) {
                    if (!scroll_animation_active_.load()) {
                        break;
                    }
                    (void)application->post(&App::scroll_tick_task,
                                            this);
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(16));
                }
            });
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
            if (worker_.joinable()) {
                worker_.join();
            }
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
        if (input_focused_) {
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
    }

void App::draw_model_menu(libliui::ui::Canvas &canvas) {
        const std::vector<std::string> models = available_models();
        const std::size_t model_count = models.size();
        const Rect menu = model_menu_rect(model_count);
        (void)canvas.fill(menu, 12.0f, ThemeColor::elevated);
        (void)canvas.stroke(menu, 12.0f, 1.0f, ThemeColor::border);
        (void)canvas.draw_text(menu.x + 14.0f, menu.y + 25.0f, "模型",
                               TextRole::label, ThemeColor::text_dim);
        const std::string current_model =
            agent ? agent->model() : default_model;
        for (std::size_t index = 0; index < model_count;
             ++index) {
            const Rect row = model_menu_model_row_rect(
                static_cast<int>(index), model_count);
            const bool selected = current_model == models[index];
            if (selected) {
                (void)canvas.fill(row, 8.0f, ThemeColor::surface);
            }
            std::string label = models[index];
            if (model_supports_image_hint(models[index])) {
                if (label.size() > 26) {
                    label = label.substr(0, 25) + "…";
                }
                (void)canvas.draw_text(
                    row.x + row.width - 38.0f, row.y + 19.0f,
                    "视觉", TextRole::label, ThemeColor::text_dim);
            } else if (label.size() > 32) {
                label = label.substr(0, 31) + "…";
            }
            (void)canvas.draw_text(
                row.x + 10.0f, row.y + 20.0f,
                label, TextRole::body,
                selected ? ThemeColor::accent : ThemeColor::text);
        }
        (void)canvas.draw_text(
            menu.x + 14.0f,
            menu.y + model_menu_effort_label_baseline(model_count),
            "思考强度", TextRole::label, ThemeColor::text_dim);
        const std::string current_effort =
            agent ? agent->reasoning_effort()
                  : default_reasoning_effort;
        for (std::size_t index = 0; index < kReasoningEfforts.size();
             ++index) {
            const Rect row = model_menu_effort_row_rect(
                static_cast<int>(index), model_count);
            const bool selected =
                current_effort == kReasoningEfforts[index];
            if (selected) {
                (void)canvas.fill(row, 8.0f, ThemeColor::surface);
            }
            (void)canvas.draw_text(
                row.x + 10.0f, row.y + 20.0f,
                std::string(kReasoningLabels[index]) + " (" +
                    std::string(kReasoningEfforts[index]) + ")",
                TextRole::body,
                selected ? ThemeColor::accent : ThemeColor::text);
        }
    }

void App::draw_permission_menu(libliui::ui::Canvas &canvas) {
        const Rect menu = permission_menu_rect();
        (void)canvas.fill(menu, 12.0f, ThemeColor::elevated);
        (void)canvas.stroke(menu, 12.0f, 1.0f, ThemeColor::border);
        (void)canvas.draw_text(menu.x + 14.0f, menu.y + 25.0f, "权限",
                               TextRole::label, ThemeColor::text_dim);
        const jing::PermissionMode current =
            agent ? agent->permission_mode()
                  : jing::PermissionMode::workspace_write;
        for (std::size_t index = 0; index < kPermissionKeys.size();
             ++index) {
            const Rect row =
                permission_menu_row_rect(static_cast<int>(index));
            const bool selected =
                kPermissionKeys[index] == jing::permission_mode_key(current);
            if (selected) {
                (void)canvas.fill(row, 8.0f, ThemeColor::surface);
            }
            (void)canvas.draw_text(
                row.x + 10.0f, row.y + 24.0f,
                std::string(kPermissionLabels[index]), TextRole::body,
                selected ? ThemeColor::accent : ThemeColor::text);
        }
    }

int App::session_context_menu_count() const {
        // Every session can be archived and renamed; archived sessions also
        // offer delete (with confirmation).
        return session_context_menu_archived_ ? 3 : 2;
    }

Rect App::session_context_menu_rect() const {
        constexpr float width = 132.0f;
        constexpr float row_height = 30.0f;
        const float height =
            row_height * static_cast<float>(session_context_menu_count()) +
            8.0f;
        const float x = std::clamp(
            session_context_menu_x_, 0.0f,
            std::max(0.0f, window_width - width));
        const float y = std::clamp(
            session_context_menu_y_, 0.0f,
            std::max(0.0f, window_height - height));
        return Rect{x, y, width, height};
    }

Rect App::session_context_menu_item_rect(int index) const {
        const Rect menu = session_context_menu_rect();
        return Rect{menu.x + 6.0f, menu.y + 4.0f + 30.0f * index,
                    menu.width - 12.0f, 26.0f};
    }

std::string App::session_context_menu_label(int index) const {
        if (index == 0) {
            return session_context_menu_archived_ ? "取消归档" : "归档";
        }
        if (index == 1) {
            return "重命名";
        }
        return "删除";
    }

void App::draw_session_context_menu(libliui::ui::Canvas &canvas) {
        if (!session_context_menu_open_) {
            return;
        }
        const Rect menu = session_context_menu_rect();
        (void)canvas.fill(menu, 10.0f, ThemeColor::elevated);
        (void)canvas.stroke(menu, 10.0f, 1.0f, ThemeColor::line);
        for (int index = 0; index < session_context_menu_count();
             ++index) {
            const Rect row = session_context_menu_item_rect(index);
            (void)canvas.draw_text(
                row.x + 6.0f, row.y + 19.0f,
                session_context_menu_label(index), TextRole::body,
                session_context_menu_label(index) == "删除"
                    ? ThemeColor::danger
                    : ThemeColor::text);
        }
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

Rect App::text_context_menu_rect() const {
        const float width = 168.0f;
        const float height =
            8.0f +
            static_cast<float>(text_context_menu_count()) * 30.0f;
        const float x = std::clamp(
            text_context_menu_x_, 0.0f,
            std::max(0.0f, window_width - width));
        const float y = std::clamp(
            text_context_menu_y_, 0.0f,
            std::max(0.0f, window_height - height));
        return Rect{x, y, width, height};
    }

Rect App::text_context_menu_item_rect(int index) const {
        const Rect menu = text_context_menu_rect();
        return Rect{menu.x + 4.0f,
                    menu.y + 4.0f + index * 30.0f,
                    menu.width - 8.0f, 28.0f};
    }

void App::draw_text_context_menu(libliui::ui::Canvas &canvas) {
        if (text_context_menu_target_ ==
            TextContextMenuTarget::none) {
            return;
        }
        const Rect menu = text_context_menu_rect();
        (void)canvas.fill(menu, 10.0f, ThemeColor::elevated);
        (void)canvas.stroke(menu, 10.0f, 1.0f, ThemeColor::line);
        for (int index = 0;
             index < text_context_menu_count(); ++index) {
            const Rect row = text_context_menu_item_rect(index);
            (void)canvas.draw_text(
                row.x + 10.0f, row.y + 20.0f,
                text_context_menu_label(index), TextRole::body,
                text_context_menu_enabled(index)
                    ? ThemeColor::text
                    : ThemeColor::faint);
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
