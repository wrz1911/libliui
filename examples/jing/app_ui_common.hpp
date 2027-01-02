#pragma once

#include <libliui/ui/splitter.hpp>
#include <libliui/ui/badge.hpp>
#include <unordered_map>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cctype>
#include <charconv>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <systemd/sd-bus.h>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/un.h>
#include <pwd.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>
#include <xxhash.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <png.h>
#include "agent.hpp"
#include "core/base64.hpp"
#include "backup_agent.hpp"
#include "backup.hpp"
#include "deepseek_account.hpp"
#include "file_provider.hpp"
#include "git_history.hpp"
#include "goal.hpp"
#include "job_service.hpp"
#include "libliui/ui/markdown.hpp"
#include "libliui/ui/markdown_edit.hpp"
#include "memory_service.hpp"
#include "recovery.hpp"
#include "retention.hpp"
#include "session_recall.hpp"
#include "model_catalog.hpp"
#include "session_store.hpp"
#include "rpc_messages.hpp"
#include "app_rpc_server.hpp"
#include "app_common.hpp"
#include "jing_app_state.hpp"
#include "app_model_bridge.hpp"
#include "app_remote_client.hpp"
#include "state_backup.hpp"
#include "storage_capabilities.hpp"
#include "libliui/agency/agency.h"
#include "libliui/agency_host/host.h"
#include "libliui/core/application.hpp"
#include "libliui/core/color.hpp"
#include "libliui/core/input.hpp"
#include "libliui/core/text_layout.hpp"
#include "libliui/core/window.hpp"
#include "libliui/desktop/desktop.h"
#include "libliui/tray/tray.h"
#include "libliui/ui/button.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/checkbox.hpp"
#include "libliui/ui/document.hpp"
#include "libliui/ui/document_flow.hpp"
#include "libliui/ui/label.hpp"
#include "libliui/ui/scroll_area.hpp"
#include "libliui/ui/scrollbar.hpp"
#include "libliui/ui/text_edit.hpp"
#include "libliui/ui/text_field.hpp"
#include "libliui/ui/text_layout.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/unix/unix.hpp"
#include "../common/agency_frame_snapshot.hpp"

#ifndef JING_BACKUP_HELPER_PATH
#define JING_BACKUP_HELPER_PATH \
    "/usr/local/libexec/libliui_jing_backup_helper"
#endif

namespace jing::app {

using libliui::core::Canvas;

using libliui::core::KeyEvent;

using libliui::core::PointerButton;

using libliui::core::PointerEvent;

using libliui::core::PointerEventType;

using libliui::core::Rect;

using libliui::core::TextInputEvent;

using libliui::core::TouchEvent;

using libliui::ui::TextRole;

using libliui::ui::Theme;

using libliui::ui::ThemeColor;

using libliui::ui::DocumentHitTester;

using libliui::ui::ScrollbarDesc;

using libliui::ui::ScrollbarOrientation;

using libliui::ui::ScrollbarPart;

using libliui::ui::TextEdit;

using libliui::ui::DocumentBuilder;

using libliui::ui::DocumentRun;

libliui::ui::markdown::Options jing_markdown_options(float indent,
                                                     float after);

using Entry = jing::Entry;

struct TextPoint {
    std::size_t entry = 0;
    std::uint32_t block = 0;
    std::uint32_t byte = 0;
};

struct TextSelection {
    bool active = false;
    bool all_channels = false;
    Entry::Channel channel = Entry::Channel::conversation;
    TextPoint anchor;
    TextPoint cursor;
};

constexpr std::uint32_t tray_show_item_id = 1;

constexpr std::uint32_t tray_exit_item_id = 2;

enum class AgentWindowAction : int {
    none = 0,
    hide = 1,
    restore = 2,
};

enum class AgentWindowResult : int {
    pending = 0,
    ok = 1,
    tray_unavailable = 2,
    desktop_not_ready = 3,
    window_unavailable = 4,
    busy = 5,
    shutting_down = 6,
    timeout = 7,
};

// The window is resizable/fullscreen capable; all layout below reads these
// values so the three columns follow the compositor's current surface size.

extern float window_width;

extern float window_height;

extern float g_settings_content_scroll;

float sidebar_width();

float right_width();

float sidebar_width_for(float w);
float right_width_for(float w);
// FE-04 栏宽单一来源：override_px<=0 用默认比例宽度；>0 为用户偏好宽度并在当前窗口宽度下临时 clamp。
void resolve_column_pair_for(float w, float left_override_px,
                             float right_override_px, float &left_out,
                             float &right_out, bool right_collapsed = false);
void set_right_panel_collapsed(bool collapsed);
void set_column_width_overrides(float left_px, float right_px);
float effective_sidebar_width(float w);
float effective_right_width(float w);
struct ColumnSplitterSpec {
    libliui::ui::SplitterDesc desc;
    Rect area;
    Rect handle;
};
ColumnSplitterSpec left_column_splitter_for(float w, float h, float left_w,
                                            float right_w, bool hovered,
                                            bool dragging);
ColumnSplitterSpec right_column_splitter_for(float w, float h, float left_w,
                                             float right_w, bool hovered,
                                             bool dragging);
Rect sidebar_rect_for(float w, float h);
Rect center_rect_for(float w, float h);
Rect right_rect_for(float w, float h);
Rect sidebar_rect();

Rect center_rect();

Rect right_rect();

constexpr int composer_min_lines = 1;
constexpr int composer_max_lines = 8;
// FE-05 单行集成工具行 + 自适应文本区高度固定开销：
// field 顶距 panel 6 + field 上下内边距 20 + field 到工具行 6 + 工具行高 36 + 工具行底距 panel 10 = 78。
constexpr float composer_toolbar_height = 30.0f;
constexpr float composer_height_fixed_extra = 78.0f;
constexpr float composer_height_compact = 100.0f;

constexpr float composer_height_wrapped = 204.0f;

constexpr float composer_bottom_margin = 36.0f;

constexpr float composer_toolbar_gap = 4.0f;

constexpr float composer_toolbar_padding = 12.0f;

constexpr float desktop_control_button_min_width = 132.0f;

constexpr float permission_settings_button_min_width = 118.0f;

constexpr float model_settings_button_min_width = 184.0f;

constexpr float send_button_min_width = 64.0f;

constexpr float goal_strip_height = 58.0f;

constexpr std::uint32_t key_mod_shift = 1u;

constexpr std::uint32_t key_mod_ctrl = 2u;

constexpr std::uint32_t key_mod_alt = 4u;

constexpr std::uint32_t key_mod_super = 8u;

constexpr float scrollbar_thickness = 12.0f;

constexpr std::chrono::milliseconds layout_background_budget{2};

enum class ScrollDragTarget {
    none,
    conversation,
    system,
    trajectory,
};

enum class ContentPanTarget {
    none,
    conversation,
    system,
    trajectory,
};

enum class CenterTab {
    trajectory,
    chat,
};

enum class TextContextMenuTarget {
    none,
    conversation,
    system,
    trajectory,
    input,
};

enum class SettingsTab {
    account,
    workspace,
    hosts,
    backup,
    recovery,
};

constexpr std::string_view settings_tab_key(SettingsTab tab) {
    switch (tab) {
    case SettingsTab::account:
        return "account";
    case SettingsTab::workspace:
        return "workspace";
    case SettingsTab::hosts:
        return "hosts";
    case SettingsTab::backup:
        return "backup";
    case SettingsTab::recovery:
        return "recovery";
    }
    return "";
}

inline bool settings_tab_from_key(std::string_view key,
                                  SettingsTab &out) {
    for (std::size_t index = 0; index < 5; ++index) {
        if ((index == 0 && key == "account") ||
            (index == 1 && key == "workspace") ||
            (index == 2 && key == "hosts") ||
            (index == 3 && key == "backup") ||
            (index == 4 && key == "recovery")) {
            out = index == 0   ? SettingsTab::account
                  : index == 1 ? SettingsTab::workspace
                  : index == 2 ? SettingsTab::hosts
                  : index == 3 ? SettingsTab::backup
                               : SettingsTab::recovery;
            return true;
        }
    }
    return false;
}

enum class PathPickerTarget {
    workspace,
    git_backup,
    recovery_export,
    state_backup,
};

struct PathPickerResult {
    PathPickerTarget target = PathPickerTarget::workspace;
    std::string path;
};

struct GitBackupOutcome {
    bool ok = false;
    bool changed = false;
    std::string commit;
    std::string error;
    std::string source;
    std::string target;
    std::string message;
    std::string session_id;
    std::uint64_t turn_anchor_seq = 0;
    std::uint64_t turn_start_seq = 0;
    std::string origin = "manual";
};

enum class SnapshotOperation {
    initialize_subvolume,
    create,
    remove,
};

struct SnapshotOutcome {
    SnapshotOperation operation = SnapshotOperation::create;
    bool ok = false;
    std::string snapshot;
    std::string source;
    std::string message;
    std::uint64_t turn_anchor_seq = 0;
    std::uint64_t turn_start_seq = 0;
    std::string origin = "manual";
    std::vector<std::string> pruned;
};

enum class RecoveryTask {
    compare,
    restore,
    export_offline,
};

struct RecoveryOutcome {
    RecoveryTask task = RecoveryTask::compare;
    bool ok = false;
    bool files_ready = false;
    std::vector<jing::RecoveryFile> files;
    std::string message;
    std::string operation_call_id;
    std::string pre_restore_kind;
    std::string pre_restore_source;
    std::string pre_restore_target;
    std::string pre_restore_ref;
    bool pre_restore_changed = false;
    std::string exported_artifact;
    std::string restore_script;
    std::uint64_t restore_backup_id = 0;
};

struct StateBackupOutcome {
    bool ok = false;
    std::string path;
    std::string message;
    std::uint64_t turn_anchor_seq = 0;
    std::uint64_t turn_start_seq = 0;
};

struct ScrollDragGeometry {
    ScrollbarDesc scrollbar;
    Rect track;
    float max_scroll = 0.0f;
};

ScrollDragGeometry vertical_scroll_drag_geometry(Rect viewport,
                                                 float content_height,
                                                 float scroll);

float composer_panel_width_for(float w);
float conversation_max_width_for_center(float center_width);
float composer_inner_width_for(float w);
bool composer_toolbar_wraps_for(float w);
float composer_height_for(float w);
void set_composer_metrics(int line_count, float line_height);
Rect input_panel_rect_for_metrics(float w, float h, int line_count, float line_height);
Rect input_field_rect_for_metrics(float w, float h, int line_count, float line_height);
std::string fit_text_to_width(const libliui::ui::Canvas &canvas,
                              std::string_view text, float max_w,
                              TextRole role);

// 左栏会话/搜索结果行扁平自绘：不套 ui::List 浮层托盘，保持 48px 逻辑步距与命中/World bounds 不变。
struct SidebarRowStyleInput {
    std::string label;
    std::string detail;
    std::string icon;
    bool selected = false;
    bool hovered = false;
    int depth = 0;
    bool reserve_trailing = false;
};

libliui::core::Color jing_theme_custom_color(
    const libliui::ui::Theme &theme, std::string_view name,
    libliui::core::Color fallback);

// 可视行背景矩形：与左右 14px 侧栏内容网格对齐（view.x+4 至 view.right-4），上下各留 2px 呼吸间隙。
Rect sidebar_session_row_visual_rect(const Rect &view, float row_top);
// 行右侧悬停 ellipsis 按钮矩形：垂直居中于可视行，绘制、点击命中与避让宽度共用。
Rect sidebar_session_ellipsis_rect(const Rect &view, float row_top);
void draw_sidebar_row(const libliui::ui::Canvas &canvas,
                      const libliui::ui::Theme &theme,
                      const Rect &view, float row_top,
                      const SidebarRowStyleInput &row);

// 设置页分组卡片与行式布局纯函数（draw、点击命中与 World bounds 三方共用）。
constexpr float kSettingsNavWidth = 168.0f;

Rect settings_card_rect(float top_offset, float card_h);
Rect settings_content_viewport_rect();
Rect settings_col_card_rect(bool right_col, float top_offset, float card_h);
Rect settings_row_in_card(const Rect &card, float offset_in_card, float row_h);
// 行内第 slot 行文字槽位（slot 0..total_slots-1），基线统一取 r.y + 15.0f。
Rect settings_row_slot(const Rect &row, int slot, int total_slots,
                       float reserve_right);

// 常用卡片/行命名入口（供绘制、label bounds 和控件 rect 复用同一坐标来源）。
Rect settings_account_main_card();
Rect settings_account_kimi_card();
Rect settings_account_pref_card();
Rect settings_account_row();
Rect settings_workspace_dir_card();
Rect settings_workspace_theme_card();
Rect settings_workspace_fold_card();
Rect settings_hosts_exec_row();
Rect settings_hosts_add_card();
Rect settings_hosts_note_slot();
Rect settings_hosts_list_top(); // 仅 y 起点信息由 host_row_rect 表达
Rect settings_hosts_hint_slot(float list_h);
Rect settings_backup_git_card();
Rect settings_backup_state_card();
Rect settings_backup_snapshot_card(float card_h);
Rect settings_recovery_hint_slot();
Rect settings_recovery_list_card(float card_h);
Rect recovery_go_backup_rect();
constexpr float kRecoveryEmptyCardH = 108.0f;
Rect settings_recovery_detail_info_card();
Rect settings_recovery_file_card();

// 通用弹层面板（冷归档/账本/记忆待办/任务中心）行与行文字框纯函数：绘制、按钮与 World bounds 同源。
Rect archive_row_box(std::size_t index);
Rect archive_row_text_box(std::size_t index);
Rect operations_row_box(std::size_t index);
Rect operations_row_text_box(std::size_t index);
Rect memory_note_row_box(std::size_t row);
Rect memory_note_text_box(std::size_t row);
Rect memory_todo_row_box(std::size_t row);
Rect memory_todo_text_box(std::size_t row);
Rect memory_notes_card_rect();
Rect memory_todos_card_rect();
Rect jobs_row_box(std::size_t row, std::size_t rows);
Rect jobs_row_text_box(std::size_t row, std::size_t rows);
Rect panel_list_card_rect(const Rect &panel, float top_offset,
                          float bottom_reserved);

void draw_settings_row_text(const libliui::ui::Canvas &canvas,
                            const Rect &row, int slot, int total_slots,
                            float reserve_right, std::string_view text,
                            TextRole role, ThemeColor color);
void draw_settings_text_in_box(const libliui::ui::Canvas &canvas,
                               const Rect &box, std::string_view text,
                               TextRole role, ThemeColor color);
void draw_settings_switch_row(const libliui::ui::Canvas &canvas,
                              const Rect &row, bool on, bool disabled,
                              bool hovered);
Rect input_panel_rect_for(float w, float h);
Rect input_field_rect_for(float w, float h);
float composer_panel_width();

float composer_inner_width();

// The four toolbar buttons fit on one row as long as the panel keeps at
// least their minimum widths; narrower windows move the desktop-control
// toggle to a short row above the rest instead of letting the buttons
// collide (the default 1180px window used to overlap by 26px).

bool composer_toolbar_wraps();

float composer_height();

Rect input_panel_rect();

Rect conversation_rect();

Rect input_field_rect();
Rect input_scrollbar_track_rect(const Rect &field);
Rect input_scrollbar_hit_rect(const Rect &field);

struct ComposerToolbarRects {
    Rect desktop_control;
    Rect permission;
    Rect model;
    Rect send;
};

ComposerToolbarRects composer_toolbar_rects();
ComposerToolbarRects composer_toolbar_rects_for(float w, float h);
ComposerToolbarRects composer_toolbar_rects_for_metrics(float w, float h,
                                                        int line_count,
                                                        float line_height, float model_label_px = 0.0f, float perm_label_px = 0.0f);

Rect send_button_rect();

constexpr std::array<std::string_view, 4> kReasoningEfforts{
    "none", "low", "high", "max"};

constexpr std::array<std::string_view, 4> kReasoningLabels{
    "关闭", "低", "高", "最大"};

constexpr std::array<std::string_view, 3> kPermissionKeys{
    "read_only", "workspace_write", "full_access"};

constexpr std::array<std::string_view, 3> kPermissionLabels{
    "可查看", "工作区内修改", "完全权限"};

float model_menu_effort_label_baseline(std::size_t model_count);

float model_menu_effort_row0_offset(std::size_t model_count);

// 后台非阻塞拉取 GET /models 的 RAII 工作线程（析构自动取消并 join，绝不卡退出）。

class CatalogRefreshWorker {
public:
    CatalogRefreshWorker()
        : running_(std::make_shared<std::atomic<bool>>(false)) {}
    ~CatalogRefreshWorker() {
        stop();
    }
    CatalogRefreshWorker(const CatalogRefreshWorker &) = delete;
    CatalogRefreshWorker &operator=(const CatalogRefreshWorker &) = delete;

    void stop() {
        if (thread_.joinable()) {
            thread_.request_stop();
            thread_.join();
        }
    }

    [[nodiscard]] bool running() const {
        return running_->load(std::memory_order_acquire);
    }

    void start(
        std::function<void(std::function<bool()> cancelled)> job) {
        stop();
        running_->store(true, std::memory_order_release);
        auto running = running_;
        thread_ = std::jthread(
            [running, job = std::move(job)](std::stop_token st) {
                try {
                    job([&st] { return st.stop_requested(); });
                } catch (...) {
                }
                running->store(false, std::memory_order_release);
            });
    }

private:
    std::jthread thread_;
    std::shared_ptr<std::atomic<bool>> running_;
};

constexpr std::array<std::string_view, 5> kSettingsTabKeys{
    "account", "workspace", "hosts", "backup", "recovery"};

constexpr std::array<std::string_view, 5> kSettingsTabLabels{
    "账号", "工作区", "主机", "备份", "恢复"};

Rect desktop_control_button_rect();

Rect model_settings_button_rect();

Rect permission_settings_button_rect();

void set_cached_overlay_menu_rect(std::string_view kind, const Rect &rect);
Rect model_menu_rect(std::size_t model_count);

Rect permission_menu_rect();

Rect permission_menu_row_rect(int index);

Rect model_menu_model_row_rect(int index, std::size_t model_count);

Rect model_menu_effort_row_rect(int index, std::size_t model_count);

Rect sidebar_settings_rect();

Rect sidebar_memory_rect();

Rect sidebar_operations_rect();

Rect sidebar_archive_rect();

constexpr std::size_t memory_notes_panel_rows = 5;

constexpr std::size_t memory_todos_panel_rows = 4;

constexpr std::size_t operations_panel_rows = 6;

constexpr std::size_t archive_panel_rows = 6;

Rect memory_panel_rect();

Rect memory_close_rect();

Rect memory_note_delete_rect(std::size_t row);

Rect memory_todo_toggle_rect(std::size_t row);

Rect operations_panel_rect();

Rect operations_close_rect();

Rect operations_replay_rect(std::size_t row);

void set_list_dialog_row_hints(std::size_t archive_rows, std::size_t operation_rows);
Rect archive_panel_rect();

Rect archive_close_rect();

Rect archive_open_rect(std::size_t row);

Rect account_panel_rect();

Rect account_action_rect();

Rect kimi_key_field_rect();

Rect kimi_key_save_rect();

Rect auth_mode_button_rect(int index);

Rect web_chat_button_rect();

std::string auth_mode_label_for(const std::string &mode);

std::string ensure_anonymous_user_id(jing::SessionStore *store);

Rect account_close_rect();

Rect settings_tab_rect(int index);

Rect workspace_pick_rect();
Rect theme_mode_button_rect(int index);
Rect reasoning_fold_button_rect(int index);

// ---- backup tab (Git / btrfs snapshots / state) ------------------------
// Two columns: left x+24..304 (Git, then state), right x+320..616
// (btrfs snapshots). Button pairs are 134 wide on the left, 140 on the
// right; each section is a header plus a line of context and one row of
// controls, so the three backup kinds read as one page.

Rect backup_git_pick_rect();

Rect backup_git_run_rect();

Rect backup_git_auto_rect();

Rect backup_git_history_rect();

Rect backup_state_pick_rect();

Rect backup_state_run_rect();

Rect backup_state_retention_rect();

Rect backup_snapshot_init_rect();

Rect backup_snapshot_create_rect();

Rect backup_snapshot_auto_rect();

Rect backup_helper_cache_rect();

Rect snapshot_row_rect(int index);

Rect snapshot_delete_rect(int index);

// Hosts tab: switch / new-connection form / host rows (row 0 is 本机,
// remote rows carry their own connect + delete buttons).

Rect host_toggle_rect();

Rect host_input_rect();

Rect host_add_rect();

Rect host_row_rect(int index);

Rect host_delete_rect(int row);

Rect recovery_backup_row_rect(int index);

Rect recovery_file_row_rect(int index);

Rect recovery_restore_selected_rect();

Rect recovery_restore_all_rect();

Rect recovery_back_rect();

Rect recovery_export_rect();

Rect sidebar_new_chat_rect_in(const Rect &sb);
Rect sidebar_fork_rect_in(const Rect &sb);
Rect sidebar_export_rect_in(const Rect &sb);
Rect sidebar_search_rect_in(const Rect &sb);
Rect sidebar_search_field_rect_in(const Rect &sb);
Rect sidebar_search_scope_rect_in(const Rect &sb);
Rect sidebar_archive_rect_in(const Rect &sb);
Rect sidebar_operations_rect_in(const Rect &sb);
Rect sidebar_memory_rect_in(const Rect &sb);
Rect sidebar_settings_rect_in(const Rect &sb);
Rect sidebar_session_viewport_in(const Rect &sb);
Rect sidebar_new_chat_rect();

Rect sidebar_fork_rect();

Rect sidebar_search_rect();

Rect sidebar_search_field_rect();

Rect sidebar_search_scope_rect();

Rect sidebar_export_rect();

Rect sidebar_session_viewport();

constexpr float search_result_height = 48.0f;

struct SidebarSessionItem {
    bool header = false;
    std::string label;
    std::size_t session_index = 0;
    int depth = 0;
    float height = 0.0f;
};

std::vector<SidebarSessionItem> sidebar_session_items(
    const std::vector<jing::SessionSummary> &sessions);

Rect system_rect();
Rect status_label_rect();
Rect right_collapse_button_rect();
Rect system_segmented_rect();

Rect system_action_rect();

constexpr std::size_t jobs_panel_max_rows = 6;

Rect jobs_button_rect();

Rect jobs_panel_rect(std::size_t rows);

Rect jobs_row_stop_rect(std::size_t row, std::size_t rows);

Rect jobs_close_rect(std::size_t rows);

Rect approval_panel_rect();

Rect approval_allow_rect();

Rect approval_deny_rect();

Rect approval_allow_turn_rect();

Rect approval_remember_rect();

// The approval dialog has a fixed height; very long shell commands must not
// push the buttons out of view. Show a bounded UTF-8-safe prefix plus the
// original byte count.

void set_approval_expanded(bool expanded);
bool approval_expanded_state();
void set_approval_expand_pref_height(float h);
Rect approval_expand_rect();
Rect approval_copy_rect();
std::string approval_command_display_preview(const std::string &command,
                                             float box_height);

std::string approval_command_preview(std::string_view command,
                                     std::size_t max_bytes = 600);

float question_row_height(const jing::UserQuestion &question);
extern std::size_t g_question_opt_scroll;
extern float g_confirm_dialog_height;
std::size_t question_visible_option_count(const jing::UserQuestion &question);
std::size_t clamp_question_opt_scroll(const jing::UserQuestion &question);
void reveal_question_option_in_window(std::size_t focus_index, const jing::UserQuestion &question);

Rect question_panel_rect(const jing::UserQuestion &question);

Rect question_option_rect(const jing::UserQuestion &question,
                          std::size_t index);

Rect question_skip_rect(const jing::UserQuestion &question);

Rect question_text_rect(const jing::UserQuestion &question);

Rect question_submit_rect(const jing::UserQuestion &question);

Rect delete_session_dialog_rect();

Rect delete_session_confirm_ok_rect();

Rect delete_session_confirm_cancel_rect();

Rect rename_session_dialog_rect();

Rect rename_session_field_rect();

Rect rename_session_ok_rect();

Rect rename_session_cancel_rect();

bool contains(const Rect &rect, float x, float y);

bool has_non_space(std::string_view text);

std::string trim_copy(std::string_view text);

std::string truncate_text(std::string_view text, std::size_t limit);

std::optional<std::size_t> parse_index_suffix(
    std::string_view text, std::string_view prefix);

std::string compact_token_count(std::uint64_t value);

// Jing's tray IconPixmap uses dedicated borderless tray artwork drawn by
// tools/jing-icon/main.cpp (assets/jing-icon/libliui-jing-tray-{22,32,64}.png),
// embedded and decoded with libpng so it stays crisp on both dark and light
// panels; the desktop/window icon uses the full tiled libliui-jing PNG set.

std::vector<std::uint8_t> decode_jing_icon_png(const unsigned char *png,
                                               std::size_t size);

std::vector<std::uint8_t> make_jing_tray_icon(std::uint32_t size);

std::int64_t main_now_unix_ms();

void send_desktop_notification(const std::string &summary,
                               const std::string &body,
                               std::uint8_t urgency = 1);

void send_tray_background_notification();

std::size_t previous_codepoint(std::string_view text,
                               std::size_t position);

std::size_t next_codepoint(std::string_view text, std::size_t position);

bool ascii_space(char character);

std::size_t previous_word(std::string_view text, std::size_t position);

std::size_t next_word(std::string_view text, std::size_t position);

void append_live_text(std::string &target, std::string_view text,
                      std::size_t limit);

std::string live_tool_title(std::string_view tool,
                            std::string_view arguments);

std::string tool_step_label(std::string_view tool,
                            std::string_view arguments);

std::string operation_command_from_arguments(std::string_view arguments);

std::int32_t operation_pid_from_text(std::string_view text);

std::string process_text_for_entry(std::string_view text);

// observe.snapshot may ship the whole current session (thousands of nodes).
// Long entries (shell output, thinking text) are published as a head+tail
// preview instead of the full text; the omitted byte count and the session
// entry id are in the value marker and help_text. The full text stays in the
// session record and agent history. Keep docs/JING.md in sync.

constexpr std::size_t kWorldMessageValueLimit = 16384;

constexpr std::size_t kWorldMessagePreviewPart = 7168;

std::string world_message_preview(const Entry &entry, std::string &help);

std::string choose_directory_dialog();

std::expected<std::string, std::string> resolve_backup_helper();

std::string pkexec_program();

// One Jing instance owns a state directory at a time. The lock is an
// advisory flock on <state>/jing.lock held for the process lifetime; the
// descriptor is close-on-exec so shell children never inherit it.

std::string sanitize_host_tag(std::string_view name);

// Each execution host is its own Jing process with its own instance lock:
// the local window uses jing.lock, a host window uses
// jing-host-<name>.lock. The state directory (sessions, settings) stays
// shared so both windows see the same conversations and credentials.

std::string instance_lock_path(const std::string &state_root,
                               std::string_view host);

// True when another Jing process already holds the lock for this host.

bool host_window_running(const std::string &state_root,
                         std::string_view host);

std::string local_runtime_dir();

std::string current_user_name();

// Launches a detached copy of this executable bound to another execution
// host: `--unix-host NAME` for a configured host, `--unix-host local` for
// the local window. Double-fork so the parent reaps the intermediate child
// immediately and the window is re-parented to init.

bool spawn_host_window(const std::string &host, std::string &error);

bool acquire_instance_lock(const std::string &state_root,
                           std::string_view host, InstanceLock &lock,
                           bool quiet = false);

std::string default_workspace_root();

std::string resolve_workspace_root(const jing::SessionStore &store);

bool apply_workspace_root(jing::AgentSettings &settings,
                          jing::SessionStore &store,
                          std::string *error = nullptr);

// 会话级工作目录覆盖：仅改传入 settings 的 workspace_root 与 prompt 工作区描述，
// 绝不调用 std::filesystem::current_path 改进程 cwd，也绝不写全局 app_setting。
// 若该 sid 无 workspace_root:<sid> 覆盖设置，保持 settings.workspace_root 不变并返回 true。
std::string replace_workspace_guidance_line(std::string system_prompt,
                                              const std::string &new_root);

bool apply_workspace_root_for_sid(jing::AgentSettings &settings,
                                  std::string_view workspace_root_value,
                                  std::string *error = nullptr);

jing::BackupAgentConfig make_backup_agent_config(
    const jing::SessionStore &store,
    const std::filesystem::path &fallback_workspace);

void append_workspace_guidance(jing::AgentSettings &settings,
                               const jing::SessionStore &store);

std::string environment_text();

std::string environment_cwd(std::string_view environment);

std::string build_system_prompt(const std::string &environment);

// One pending approval / question request. Each request owns its state
// so a background turn can never resolve (or be resolved by) the visible
// session's modal: a waiting worker only wakes on its own request's flag,
// on shutdown, or when its agent is stopped.

struct ApprovalRequestState {
    std::string request_id;
    std::string session_id;
    std::string source_label;
    std::string command;
    std::string answered_by;
    bool from_remote = false;
    bool decided = false;
    bool granted = false;
};

struct QuestionRequestState {
    std::string request_id;
    std::string session_id;
    std::string source_label;
    jing::UserQuestion question;
    bool from_remote = false;
    bool answered = false;
    jing::UserQuestionAnswer answer;
};

struct QueuedEvent {
    enum class Kind {
        agent,
        approval,
        question,
    };

    Kind kind = Kind::agent;
    jing::AgentEvent agent;
    std::string command;
    jing::UserQuestion question;
    // Session that produced / requested this event. Empty means "the
    // current session" (legacy callers); background sessions carry their
    // own session id so events keep landing in the right log even after the
    // user switches the visible session.
    std::string session_id;
    std::shared_ptr<ApprovalRequestState> approval_request;
    std::shared_ptr<QuestionRequestState> question_request;
};

// Per-Agent identity shared between the App and an Agent's callbacks.
// `id` is the session the agent's turn belongs to; `foreground` is true
// only while the agent is the visible session's agent (background agents
// never open approval/question modals).

struct SessionTag {
    std::string id;
    std::atomic<jing::Agent *> agent{nullptr};
    std::atomic<bool> foreground{true};
};

struct AgentWorkerState {
    std::atomic<bool> finished{false};
    std::atomic<bool> history_persisted{false};
};

std::string format_token_count(std::uint64_t tokens);

std::string format_duration_ms(std::int64_t milliseconds);

std::string entry_time_label(std::int64_t milliseconds);
std::string entry_message_time_label(std::int64_t milliseconds);

// Presentation state that changes how an entry's document is built:
// process entries fold to one summary line unless expanded, and artifact
// previews can expand to their full text. Owned by App; the cache reads it
// while building documents.
// Inline image preview metadata for tool results that reference an image
// artifact (desktop_observe screenshots and future media tools).

// 图片缩略图布局共享常量：append_image_thumb 占位与 draw_entry_image_overlay 绘制同源。
inline constexpr float kImageThumbIndent = 12.0f;
inline constexpr float kImageThumbFrameH = 168.0f;
inline constexpr float kImageThumbAfter = 4.0f;

// 按原始宽高比 contain 进给定最大框（不裁切、不拉伸）。
inline void image_thumb_fit_size(float src_w, float src_h,
                                 float max_w, float max_h,
                                 float &out_w, float &out_h) {
    if (src_w <= 1.0f || src_h <= 1.0f) {
        src_w = 16.0f;
        src_h = 10.0f;
    }
    const float scale = std::min(max_w / src_w, max_h / src_h);
    out_w = std::max(8.0f, src_w * scale);
    out_h = std::max(8.0f, src_h * scale);
}

struct ImageThumbInfo {
    std::string artifact_id;
    std::string media_type; // image/bgra8 or image/png
    int width = 0;
    int height = 0;
    int stride = 0;
};

// 弹层三级明度阶梯（遵循深色层级原则「越靠近用户越亮、边框略亮于所在表面」）：
// 浅色保持经典「外灰 bg → 内白 elevated」；深色改「主界面 surface → 弹层 elevated → 内卡 fill」，
// 避免弹层外框用 bg 导致比主界面 surface 更暗、像凹下去的黑洞。按实际 bg 亮度判深浅，兼容自定义 theme.ini。
inline bool jing_theme_is_dark(const libliui::ui::Theme &t) {
    const auto bg = t.color(ThemeColor::bg);
    return bg && (bg->r + bg->g + bg->b) < 1.5f;
}
inline ThemeColor jing_dialog_bg_token(const libliui::ui::Theme &t) {
    return jing_theme_is_dark(t) ? ThemeColor::elevated : ThemeColor::bg;
}
inline ThemeColor jing_dialog_card_token(const libliui::ui::Theme &t) {
    return jing_theme_is_dark(t) ? ThemeColor::fill : ThemeColor::elevated;
}
inline ThemeColor jing_dialog_card_edge_token(const libliui::ui::Theme &t) {
    return jing_theme_is_dark(t) ? ThemeColor::surface_edge : ThemeColor::line;
}

// 错误条目语义分级：failure（真实故障，柔红语义卡）与 notice（降级/截断/锁定等提示，青瓷 accent_soft 卡）。
enum class ErrorEntrySeverity { failure, notice };
ErrorEntrySeverity error_entry_severity(const Entry &entry);
std::string error_event_title(std::string_view event_title,
                              std::string_view text);
std::string error_entry_display_title(const Entry &entry,
                                      ErrorEntrySeverity severity);

// 条目内净排版宽度：测量高度、绘制折行、位置命中与链接命中共用同一宽度（同源）。
inline float entry_doc_layout_width(Entry::Kind kind, float content_width) {
    if (kind == Entry::Kind::tool) {
        return std::max(40.0f, content_width - 16.0f);
    }
    if (kind == Entry::Kind::error) {
        // Callout 卡片：左图标列 + 文字列 indent 36，右侧预留约 18px 内边距。
        return std::max(40.0f, content_width - 28.0f);
    }
    return content_width;
}

struct EntryRenderContext {
    const std::set<std::uint64_t> *expanded_process = nullptr;
    const std::set<std::uint64_t> *expanded_artifact = nullptr;
    const std::set<std::uint64_t> *expanded_shell = nullptr;
    const std::set<std::uint64_t> *expanded_tool = nullptr;
    const std::map<std::uint64_t, std::string> *artifact_texts = nullptr;
    // Active sidebar search text; matching substrings in entry text are
    // recolored (metal) when the document is built.
    const std::string *search_query = nullptr;
    // Inline image thumbnails (desktop_observe screenshots ...).
    const jing::SessionStore *image_store = nullptr;
    std::map<std::string, std::optional<ImageThumbInfo>> *image_cache =
        nullptr;
    const std::string *session_id = nullptr;
    // FE-07 追加在末尾以兼容 App 中按位置聚合初始化 entry_render_context_。
    bool reasoning_auto_fold = true;
    const std::set<std::uint64_t> *collapsed_process = nullptr;
    // FE-08 统一卡片展开 map（优先于上方旧 set 指针，旧指针仅作独立测试 fallback）。
    const std::unordered_map<std::uint64_t, bool> *card_expanded = nullptr;
};

inline bool card_expanded_lookup(
    const std::unordered_map<std::uint64_t, bool> *map,
    const std::set<std::uint64_t> *legacy_set, std::uint64_t id) {
    if (map != nullptr) {
        const auto it = map->find(id);
        return it != map->end() && it->second;
    }
    return legacy_set != nullptr && legacy_set->contains(id);
}

// Resolves a tool entry's JSON result to an inline image thumbnail: the
// desktop_observe result carries artifact_id/width/height/media info and the
// artifact blob is either raw BGRA8 or PNG. Unsupported formats and ordinary
// text entries return nullopt. Results are cached per session + entry id.

inline std::optional<ImageThumbInfo> lookup_image_thumb(
    const Entry &entry, const EntryRenderContext *context) {
    if (context == nullptr || context->image_store == nullptr ||
        context->image_cache == nullptr || context->session_id == nullptr ||
        entry.id == 0 || entry.kind != Entry::Kind::tool ||
        entry.text.empty() || entry.text.front() != '{') {
        return std::nullopt;
    }
    std::string key = *context->session_id;
    key.push_back(':');
    key += std::to_string(entry.id);
    auto &cache = *context->image_cache;
    const auto found = cache.find(key);
    if (found != cache.end()) {
        return found->second;
    }
    std::optional<ImageThumbInfo> result;
    try {
        const nlohmann::json parsed = nlohmann::json::parse(entry.text);
        if (parsed.is_object()) {
            std::string artifact_id;
            if (parsed.contains("artifact_id") &&
                parsed["artifact_id"].is_string()) {
                artifact_id = parsed["artifact_id"].get<std::string>();
            }
            std::string media_type;
            int width = 0;
            int height = 0;
            int stride = 0;
            if (parsed.contains("media") && parsed["media"].is_object()) {
                const auto &media = parsed["media"];
                if (media.contains("artifact") &&
                    media["artifact"].is_object()) {
                    const auto &artifact = media["artifact"];
                    if (artifact_id.empty() &&
                        artifact.contains("id") &&
                        artifact["id"].is_string()) {
                        artifact_id = artifact["id"].get<std::string>();
                    }
                    if (artifact.contains("media_type") &&
                        artifact["media_type"].is_string()) {
                        media_type =
                            artifact["media_type"].get<std::string>();
                    }
                }
                if (media.contains("mime") && media["mime"].is_string()) {
                    const std::string mime =
                        media["mime"].get<std::string>();
                    if (media_type.empty() || mime == "image/png") {
                        media_type = mime;
                    }
                }
                if (media.contains("width") &&
                    media["width"].is_number_integer()) {
                    width = media["width"].get<int>();
                }
                if (media.contains("height") &&
                    media["height"].is_number_integer()) {
                    height = media["height"].get<int>();
                }
                if (media.contains("stride") &&
                    media["stride"].is_number_integer()) {
                    stride = media["stride"].get<int>();
                }
            }
            if (parsed.contains("width") &&
                parsed["width"].is_number_integer()) {
                width = parsed["width"].get<int>();
            }
            if (parsed.contains("height") &&
                parsed["height"].is_number_integer()) {
                height = parsed["height"].get<int>();
            }
            if (parsed.contains("stride") &&
                parsed["stride"].is_number_integer()) {
                stride = parsed["stride"].get<int>();
            }
            if (media_type.empty() && parsed.contains("format") &&
                parsed["format"].is_string()) {
                const std::string format =
                    parsed["format"].get<std::string>();
                if (format == "bgra8") {
                    media_type = "image/bgra8";
                } else if (format == "png") {
                    media_type = "image/png";
                }
            }
            if (media_type.empty() && !artifact_id.empty()) {
                const auto info =
                    context->image_store->artifact_info(artifact_id);
                if (info) {
                    media_type = info->media_type;
                }
            }
            if (!artifact_id.empty() && width > 0 && height > 0 &&
                (media_type == "image/bgra8" ||
                 media_type == "image/png")) {
                if (media_type == "image/bgra8" && stride <= 0) {
                    stride = width * 4;
                }
                ImageThumbInfo info;
                info.artifact_id = std::move(artifact_id);
                info.media_type = media_type;
                info.width = width;
                info.height = height;
                info.stride = stride;
                result = std::move(info);
            }
        }
    } catch (...) {
    }
    if (cache.size() >= 512) {
        cache.clear();
    }
    cache.emplace(std::move(key), result);
    return result;
}

// Case-insensitive (ASCII) substring search for search-term highlighting.

inline std::size_t find_ci(std::string_view haystack, std::string_view needle,
                           std::size_t from) {
    if (needle.empty() || from >= haystack.size() ||
        needle.size() > haystack.size() - from) {
        return std::string_view::npos;
    }
    const auto fold = [](char c) -> unsigned char {
        const unsigned char u = static_cast<unsigned char>(c);
        return (u >= 'A' && u <= 'Z') ? static_cast<unsigned char>(u + 32)
                                      : u;
    };
    for (std::size_t i = from; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (fold(haystack[i + j]) != fold(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return i;
        }
    }
    return std::string_view::npos;
}

// Splits one run around occurrences of any term; matched pieces keep the
// run's role/font/link and switch color to metal (no layout change: same
// glyphs, so cached flow heights stay valid).

inline std::vector<DocumentRun> highlight_run(
    const DocumentRun &run, const std::vector<std::string> &terms) {
    std::vector<DocumentRun> out;
    if (run.text.empty()) {
        out.push_back(run);
        return out;
    }
    const std::string_view text = run.text;
    std::size_t pos = 0;
    bool matched = false;
    while (pos < text.size()) {
        std::size_t best = std::string_view::npos;
        std::size_t best_len = 0;
        for (const std::string &term : terms) {
            const std::size_t found = find_ci(text, term, pos);
            if (found != std::string_view::npos &&
                (best == std::string_view::npos || found < best ||
                 (found == best && term.size() > best_len))) {
                best = found;
                best_len = term.size();
            }
        }
        if (best == std::string_view::npos) {
            break;
        }
        matched = true;
        if (best > pos) {
            DocumentRun before = run;
            before.text = text.substr(pos, best - pos);
            out.push_back(before);
        }
        DocumentRun hit = run;
        hit.text = text.substr(best, best_len);
        // 青瓷 accent 字色高亮、无下划线，与全站界面无下划线语言统一；字宽不变不引起折行跳动。
        hit.underline = false;
        hit.color = ThemeColor::accent;
        out.push_back(hit);
        pos = best + best_len;
    }
    if (!matched) {
        out.push_back(run);
        return out;
    }
    if (pos < text.size()) {
        DocumentRun tail = run;
        tail.text = text.substr(pos);
        out.push_back(tail);
    }
    return out;
}

inline void highlight_document_builder(DocumentBuilder &builder,
                                       std::string_view query) {
    std::vector<std::string> terms;
    {
        std::size_t start = 0;
        while (start < query.size()) {
            while (start < query.size() &&
                   (query[start] == ' ' || query[start] == '\t' ||
                    query[start] == '\n')) {
                ++start;
            }
            const std::size_t end = query.find_first_of(" \t\n", start);
            const std::string_view term =
                end == std::string_view::npos
                    ? query.substr(start)
                    : query.substr(start, end - start);
            if (!term.empty()) {
                terms.emplace_back(term);
            }
            if (end == std::string_view::npos) {
                break;
            }
            start = end + 1;
        }
    }
    if (terms.empty()) {
        return;
    }
    DocumentBuilder out;
    const auto &paragraphs = builder.paragraphs();
    const auto &runs = builder.runs();
    for (const DocumentBuilder::Paragraph &paragraph : paragraphs) {
        if (paragraph.run_count == 0) {
            if ((paragraph.style & LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE) != 0 &&
                paragraph.image != nullptr) {
                out.add_owned_image(*paragraph.image,
                                    paragraph.spacing_before,
                                    paragraph.spacing_after, paragraph.indent);
            } else if ((paragraph.style & LIBLIUI_UI_DOCUMENT_BLOCK_TABLE) != 0 &&
                       paragraph.table != nullptr) {
                out.add_owned_table(*paragraph.table,
                                    paragraph.spacing_before,
                                    paragraph.spacing_after, paragraph.indent);
            } else {
                out.add_empty_block(paragraph.style,
                                    paragraph.spacing_before,
                                    paragraph.spacing_after, paragraph.indent);
            }
            continue;
        }
        std::vector<DocumentRun> new_runs;
        for (std::size_t index = 0; index < paragraph.run_count; ++index) {
            const DocumentRun &run = runs[paragraph.run + index];
            std::vector<DocumentRun> split = highlight_run(run, terms);
            new_runs.insert(new_runs.end(), split.begin(), split.end());
        }
        out.add_owned_runs(std::move(new_runs), paragraph.spacing_before,
                           paragraph.spacing_after, paragraph.indent,
                           paragraph.style, paragraph.pad_x,
                           paragraph.pad_y);
    }
    builder = std::move(out);
}

void add_entry_blocks(DocumentBuilder &builder, const Entry &entry,
                      Entry::Channel channel, bool show_channel = false,
                      bool stream_continuation = false,
                      bool tool_result_continuation = false,
                      const EntryRenderContext *context = nullptr,
                      bool live = false);

bool is_shell_stream_entry(const Entry &entry);

// Tool calls, file operations and their results fold to one summary line by
// default (like process entries); shell stdout/stderr chunks keep their own
// head+tail folding.

bool tool_entry_collapsible(const Entry &entry);

// FE-07 代码块头部栏样式后处理（只原地改 DocumentBlock 字段，不改 blocks 个数与 runs 指针）。
bool tool_card_badge(const Entry &entry, std::string &label,
                     libliui::ui::BadgeTone &tone);

void polish_entry_code_headers(
    std::vector<libliui::ui::DocumentBlock> &blocks,
    std::uint64_t entry_id = 0);
void mark_copy_feedback(std::string_view token);
std::string_view active_copy_feedback_token();
bool is_copy_feedback_token_active(const std::string &token);
bool is_any_copy_feedback_active();

struct EntryViewCache {
    std::optional<libliui::ui::DocumentFlow> flow;
    libliui::ui::DocumentHitTester *tester = nullptr;
    const EntryRenderContext *render_context = nullptr;
    // Keeps the store snapshot alive while slots reference entries in it:
    // a raw pointer dangled once entries()/entries_snapshot() returned and
    // the write path reset the snapshot before the next draw/update.
    std::shared_ptr<const std::vector<Entry>> source;
    std::string session_id;
    float width = 0.0f;
    bool include_all_channels = false;
    bool show_channel = false;
    Entry::Channel entry_channel = Entry::Channel::conversation;
    std::size_t processed = 0;
    std::vector<std::size_t> indices;
    float last_content_height = 0.0f;
    std::vector<Entry> live_entries;
    std::uint64_t live_generation = 0;
    bool compact_streams = false;
    bool last_update_reset = false;

    // Per-slot document memo. Building the block list for an entry copies
    // its text, splits it into lines and allocates one string per line;
    // measuring, hit-testing and drawing used to rebuild it on every call,
    // and the draw path rebuilt the visible entries' documents on every
    // frame. Each slot keeps the built document (builder + blocks) plus the
    // last measured height, keyed by a content signature so a slot reused
    // for another entry (a live slot moving to a new index) rebuilds.
    struct CachedDocument {
        std::uint64_t signature = 0;
        std::uint64_t last_used = 0;
        DocumentBuilder builder;
        std::vector<libliui::ui::DocumentBlock> blocks;
        libliui::ui::DocumentDesc desc{};
        float measured_width = 0.0f;
        float measured_height = 0.0f;
        bool has_measured = false;
        std::optional<ImageThumbInfo> image_thumb;
    };
    mutable std::uint64_t doc_rebuild_count = 0;
    mutable std::uint64_t doc_rebuild_this_frame = 0;
    mutable std::map<std::size_t, CachedDocument> document_cache_;
    mutable std::uint64_t document_cache_clock_ = 0;
    static constexpr std::size_t document_cache_limit = 64;

    static std::uint64_t mix_document_hash(std::uint64_t seed,
                                           std::string_view bytes) {
        for (const char character : bytes) {
            seed ^= static_cast<unsigned char>(character);
            seed *= 1099511628211ull;
        }
        return seed;
    }

    static std::uint64_t mix_document_value(std::uint64_t seed,
                                            std::uint64_t value) {
        return seed ^ (value + 0x9e3779b97f4a7c15ull +
                       (seed << 6) + (seed >> 2));
    }

    [[nodiscard]] bool process_expanded(const Entry &entry,
                                        bool live) const {
        if (live) {
            return true;
        }
        if (entry.kind != Entry::Kind::process ||
            entry.channel != Entry::Channel::conversation) {
            return false;
        }
        if (render_context != nullptr) {
            if (render_context->collapsed_process != nullptr &&
                render_context->collapsed_process->contains(entry.id)) {
                return false;
            }
            if (!render_context->reasoning_auto_fold) {
                return true;
            }
            return render_context->expanded_process != nullptr &&
                   render_context->expanded_process->contains(entry.id);
        }
        return false;
    }

    [[nodiscard]] bool artifact_expanded(const Entry &entry) const {
        return !entry.artifact_id.empty() && render_context != nullptr &&
               card_expanded_lookup(render_context->card_expanded,
                                    render_context->expanded_artifact,
                                    entry.id);
    }

    [[nodiscard]] bool shell_expanded(const Entry &entry,
                                      bool live) const {
        if (live) {
            return false;
        }
        return render_context != nullptr &&
               card_expanded_lookup(render_context->card_expanded,
                                    render_context->expanded_shell,
                                    entry.id);
    }

    [[nodiscard]] bool tool_expanded(const Entry &entry,
                                     bool live) const {
        if (live) {
            return false;
        }
        return render_context != nullptr &&
               card_expanded_lookup(render_context->card_expanded,
                                    render_context->expanded_tool,
                                    entry.id);
    }

    [[nodiscard]] std::uint64_t document_signature(
        std::size_t slot, const Entry &entry, bool continuation,
        bool tool_continuation) const {
        std::uint64_t signature = 1469598103934665603ull;
        const bool live = slot >= indices.size();
        if (live && live_generation != 0) {
            signature = mix_document_value(
                signature, live_generation);
            signature = mix_document_value(
                signature, slot - indices.size());
            signature = mix_document_value(signature, entry.id);
            signature = mix_document_value(
                signature, entry.timestamp);
            signature = mix_document_value(
                signature, entry.text.size());
            signature = mix_document_value(
                signature, entry.title.size());
        } else if (!live && entry.id != 0) {
            // Stored entries are append-only and immutable after load. Their
            // id identifies the content; the cheap sizes catch an unexpected
            // same-id replacement without re-hashing the whole body.
            signature = mix_document_value(signature, entry.id);
            signature = mix_document_value(
                signature, entry.timestamp);
            signature = mix_document_value(
                signature, entry.text.size());
            signature = mix_document_value(
                signature, entry.title.size());
        } else {
            // Live entries without a generation (or synthetic entries) are
            // rare; keep the exact content signature as a safe fallback.
            signature = mix_document_hash(signature, entry.title);
            signature = mix_document_hash(signature, entry.text);
        }
        if (render_context != nullptr &&
            render_context->search_query != nullptr &&
            !render_context->search_query->empty()) {
            signature = mix_document_hash(signature,
                                          *render_context->search_query);
        }
        // 原地复制反馈 token 混入签名：切换复制目标或到期清空时精确触发缓存重建恢复文案。
        signature = mix_document_hash(signature, active_copy_feedback_token());
        const std::uint64_t flags =
            (static_cast<std::uint64_t>(entry.id) << 8) ^
            (static_cast<std::uint64_t>(entry.timestamp) << 24) ^
            (static_cast<std::uint64_t>(static_cast<int>(entry.kind))
             << 4) ^
            static_cast<std::uint64_t>(static_cast<int>(entry.channel)) ^
            (include_all_channels ? 1ull : 0ull) ^
            (show_channel ? 2ull : 0ull) ^
            (continuation ? 4ull : 0ull) ^
            (entry.artifact_id.empty() ? 0ull : 8ull) ^
            (process_expanded(entry, live) ? 16ull : 0ull) ^
            (artifact_expanded(entry) ? 32ull : 0ull) ^
            (tool_continuation ? 64ull : 0ull) ^
            (shell_expanded(entry, live) ? 128ull : 0ull) ^
            (tool_expanded(entry, live) ? 256ull : 0ull);
        signature = mix_document_value(signature, flags);
        return signature;
    }

    CachedDocument &document_for_slot(std::size_t slot,
                                      const Entry &entry) const {
        const bool continuation = stream_continuation_at(slot);
        const bool tool_continuation = tool_result_continuation_at(slot);
        const std::uint64_t signature =
            document_signature(slot, entry, continuation,
                               tool_continuation);
        auto found = document_cache_.find(slot);
        if (found != document_cache_.end() &&
            found->second.signature == signature) {
            found->second.last_used = ++document_cache_clock_;
            return found->second;
        }
        CachedDocument cached;
        cached.signature = signature;
        cached.last_used = ++document_cache_clock_;
        ++doc_rebuild_count;
        ++doc_rebuild_this_frame;
        add_entry_blocks(cached.builder, entry,
                         include_all_channels ? entry.channel
                                              : entry_channel,
                         show_channel, continuation, tool_continuation,
                         render_context, slot >= indices.size());
        if (render_context != nullptr &&
            render_context->search_query != nullptr &&
            !render_context->search_query->empty()) {
            highlight_document_builder(cached.builder,
                                       *render_context->search_query);
        }
        const bool slot_live = slot >= indices.size();
        cached.image_thumb =
            (tool_entry_collapsible(entry) && !slot_live &&
             !tool_expanded(entry, slot_live))
                ? std::nullopt
                : lookup_image_thumb(entry, render_context);
        cached.desc = cached.builder.make(cached.blocks);
        polish_entry_code_headers(cached.blocks, entry.id);
        if (entry.kind == Entry::Kind::tool) {
            // FE-08 工具卡片体部统一左内缩 14px，落入卡片内边距内（高度仍由 DocumentFlow 测量）。
            for (auto &b : cached.blocks) {
                if (b.image == nullptr && b.table == nullptr) {
                    b.indent += 14.0f;
                }
            }
        }
        if (found == document_cache_.end() &&
            document_cache_.size() >= document_cache_limit) {
            auto oldest = document_cache_.begin();
            for (auto it = document_cache_.begin();
                 it != document_cache_.end(); ++it) {
                if (it->second.last_used < oldest->second.last_used) {
                    oldest = it;
                }
            }
            document_cache_.erase(oldest);
        }
        auto inserted =
            document_cache_.insert_or_assign(slot, std::move(cached));
        return inserted.first->second;
    }

    static bool same_entry(const Entry &left, const Entry &right) {
        return left.kind == right.kind &&
               left.channel == right.channel &&
               left.id == right.id &&
               left.timestamp == right.timestamp &&
               left.title == right.title &&
               left.text == right.text &&
               left.artifact_id == right.artifact_id;
    }

    static bool same_live_entries(const std::vector<Entry> &left,
                                  const std::vector<Entry> &right) {
        if (left.size() != right.size()) {
            return false;
        }
        for (std::size_t index = 0; index < left.size(); ++index) {
            if (!same_entry(left[index], right[index])) {
                return false;
            }
        }
        return true;
    }

    EntryViewCache() {
        auto created = libliui::ui::DocumentFlow::create();
        if (!created) {
            return;
        }
        flow.emplace(std::move(*created));
        (void)flow->set_callbacks(
            [this](std::uint32_t slot, float content_width) {
                return measure_flow(slot, content_width);
            },
            [this](std::uint32_t slot, float content_width, float x,
                   float y) {
                return position_flow(slot, content_width, x, y);
            });
    }
    EntryViewCache(const EntryViewCache &) = delete;
    EntryViewCache &operator=(const EntryViewCache &) = delete;
    EntryViewCache(EntryViewCache &&) = delete;
    EntryViewCache &operator=(EntryViewCache &&) = delete;

    [[nodiscard]] const Entry *entry_for_slot(std::size_t slot) const {
        if (slot < indices.size()) {
            if (source == nullptr || indices[slot] >= source->size()) {
                return nullptr;
            }
            return &(*source)[indices[slot]];
        }
        const std::size_t live_index = slot - indices.size();
        return live_index < live_entries.size()
                   ? &live_entries[live_index]
                   : nullptr;
    }

    [[nodiscard]] std::optional<std::size_t>
    source_index_for_slot(std::size_t slot) const {
        if (slot >= indices.size()) {
            return std::nullopt;
        }
        return indices[slot];
    }

    [[nodiscard]] bool stream_continuation_at(
        std::size_t slot) const {
        if (!compact_streams || slot == 0) {
            return false;
        }
        const Entry *previous = entry_for_slot(slot - 1);
        const Entry *current = entry_for_slot(slot);
        return previous != nullptr && current != nullptr &&
               is_shell_stream_entry(*previous) &&
               is_shell_stream_entry(*current) &&
               previous->title == current->title;
    }

    // A tool result that belongs to the preceding tool call in the same
    // channel renders with a small "↳" header instead of a full one.
    [[nodiscard]] bool tool_result_continuation_at(
        std::size_t slot) const {
        if (include_all_channels || show_channel ||
            entry_channel != Entry::Channel::system ||
            source == nullptr || slot >= indices.size()) {
            return false;
        }
        const std::size_t index = indices[slot];
        if (index >= source->size()) {
            return false;
        }
        const Entry &entry = (*source)[index];
        if (entry.kind != Entry::Kind::tool ||
            entry.channel != Entry::Channel::system) {
            return false;
        }
        const bool result_title =
            entry.title == "询问 · 回答" ||
            (entry.title.size() > 6 &&
             entry.title.ends_with("结果"));
        if (!result_title) {
            return false;
        }
        for (std::size_t previous = slot; previous-- > 0;) {
            const std::size_t previous_index = indices[previous];
            if (previous_index >= source->size()) {
                continue;
            }
            const Entry &candidate = (*source)[previous_index];
            if (candidate.channel != Entry::Channel::system) {
                continue;
            }
            if (is_shell_stream_entry(candidate)) {
                continue;
            }
            return candidate.kind == Entry::Kind::tool;
        }
        return false;
    }

    [[nodiscard]] std::expected<float, libliui::ui::Error>
    measure_flow(std::uint32_t slot, float content_width) {
        const Entry *entry = entry_for_slot(slot);
        if (tester == nullptr || entry == nullptr) {
            return std::unexpected(
                libliui::ui::make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        CachedDocument &document = document_for_slot(slot, *entry);
        if (document.has_measured &&
            document.measured_width == content_width) {
            return document.measured_height;
        }
        const auto layout = tester->measure(
            document.desc, entry_doc_layout_width(entry->kind, content_width));
        if (!layout) {
            return std::unexpected(layout.error());
        }
        document.measured_width = content_width;
        document.measured_height = std::max(1.0f, layout->height);
        document.has_measured = true;
        return document.measured_height;
    }

    [[nodiscard]] std::expected<libliui::ui::DocumentFlowHit,
                                libliui::ui::Error>
    position_flow(std::uint32_t slot, float content_width, float x,
                  float y) {
        const Entry *entry = entry_for_slot(slot);
        if (tester == nullptr || entry == nullptr) {
            return std::unexpected(
                libliui::ui::make_error(LIBLIUI_RESULT_INVALID_STATE));
        }
        CachedDocument &document = document_for_slot(slot, *entry);
        const auto position =
            tester->position_at(document.desc,
                                entry_doc_layout_width(entry->kind, content_width),
                                x, y);
        if (!position) {
            return std::unexpected(position.error());
        }
        libliui::ui::DocumentFlowHit hit;
        hit.hit = position->hit;
        hit.block = position->block;
        hit.byte_offset = position->byte_offset;
        return hit;
    }

    void clear() {
        processed = 0;
        indices.clear();
        live_entries.clear();
        live_generation = 0;
        last_content_height = 0.0f;
        source = nullptr;
        document_cache_.clear();
        document_cache_clock_ = 0;
        if (flow) {
            (void)flow->clear();
        }
    }

    // Rebuild every slot after presentation state changed (process fold or
    // artifact expansion toggled): drop cached documents and ask the flow to
    // re-measure all slots.
    void invalidate_documents() {
        document_cache_.clear();
        if (flow) {
            const std::uint32_t count =
                static_cast<std::uint32_t>(entry_count());
            if (count > 0) {
                (void)flow->invalidate(0, count);
            }
        }
    }

    void ensure_visible(
        const libliui::ui::Canvas &canvas,
        const std::shared_ptr<const std::vector<Entry>> &entries) {
        (void)canvas;
        if (!flow || entry_count() == 0 || !entries) {
            return;
        }
        source = entries;
        (void)flow->ensure_visible();
    }

    void sync_view(float scroll, float viewport_height) {
        if (!flow) {
            return;
        }
        const auto metrics = flow->metrics();
        if (!metrics) {
            return;
        }
        if (metrics->scroll != scroll) {
            (void)flow->clear_scroll_anchor();
            (void)flow->set_scroll(scroll);
        }
        (void)flow->set_viewport_height(viewport_height);
    }

    void clear_scroll_anchor() {
        if (flow) {
            (void)flow->clear_scroll_anchor();
        }
    }

    [[nodiscard]] float flow_scroll(float fallback) const {
        if (!flow) {
            return fallback;
        }
        const auto metrics = flow->metrics();
        return metrics ? metrics->scroll : fallback;
    }

    void ensure_all(
        const libliui::ui::Canvas &canvas,
        const std::shared_ptr<const std::vector<Entry>> &entries) {
        (void)canvas;
        if (!flow || entry_count() == 0 || !entries) {
            return;
        }
        source = entries;
        (void)flow->measure_all();
    }

    [[nodiscard]] bool has_pending() const {
        if (!flow) {
            return false;
        }
        const auto metrics = flow->metrics();
        return metrics && metrics->stale_count != 0;
    }

    bool advance_background(
        const libliui::ui::Canvas &canvas,
        const std::shared_ptr<const std::vector<Entry>> &entries,
        std::chrono::milliseconds budget) {
        (void)canvas;
        if (!flow || entry_count() == 0 || !entries) {
            return false;
        }
        source = entries;
        const auto pending = flow->advance_background(
            static_cast<std::uint32_t>(
                std::max<std::int64_t>(0, budget.count())));
        return pending ? *pending : has_pending();
    }

    void update(const std::shared_ptr<const std::vector<Entry>> &entries,
                Entry::Channel channel, float new_width,
                std::string_view new_session_id,
                libliui::ui::DocumentHitTester *document_tester,
                bool all_channels = false,
                bool show_channel_prefix = false,
                const std::vector<Entry> *new_live_entries = nullptr,
                std::uint64_t new_live_generation = 0) {
        static const std::shared_ptr<const std::vector<Entry>> empty_snapshot =
            std::make_shared<const std::vector<Entry>>();
        const std::shared_ptr<const std::vector<Entry>> &source_snapshot =
            entries ? entries : empty_snapshot;
        const std::vector<Entry> &store_entries = *source_snapshot;
        const std::size_t old_indices_count = indices.size();
        const bool store_entries_changed = store_entries.size() != processed;
        // Appending store entries (or changing the live tail) no longer
        // resets the whole view. A reset clears the flow and re-measured
        // every entry synchronously, which during a streaming turn means
        // re-shaping the whole conversation history on each new event; the
        // tail invalidate below only re-measures slots from the old live
        // position onwards.
        const bool reset =
            session_id != new_session_id ||
            include_all_channels != all_channels ||
            show_channel != show_channel_prefix ||
            entry_channel != channel ||
            store_entries.size() < processed;
        last_update_reset = reset;
        bool width_changed = false;
        if (!reset && flow && !indices.empty()) {
            const auto metrics = flow->metrics();
            width_changed =
                metrics && metrics->width > 0.0f &&
                metrics->width != new_width;
        }
        if (reset) {
            session_id = std::string(new_session_id);
            width = new_width;
            include_all_channels = all_channels;
            show_channel = show_channel_prefix;
            entry_channel = channel;
            clear();
        } else {
            width = new_width;
        }
        // When the caller passes the live snapshot's generation counter and
        // it did not change since the last update, the live entries are
        // identical: skip the vector copy and text comparison entirely (the
        // streaming text is tens of kilobytes and this runs every frame).
        const bool live_same =
            !reset && new_live_entries != nullptr &&
            new_live_generation != 0 &&
            new_live_generation == live_generation;
        std::vector<Entry> filtered_live;
        bool old_live_present = false;
        bool new_live_present = false;
        bool live_count_changed = false;
        bool live_content_changed = false;
        if (!live_same) {
            old_live_present = !live_entries.empty();
            if (new_live_entries != nullptr) {
                filtered_live.reserve(new_live_entries->size());
                for (const Entry &entry : *new_live_entries) {
                    if (all_channels || entry.channel == channel) {
                        filtered_live.push_back(entry);
                    }
                }
            }
            new_live_present = !filtered_live.empty();
            live_count_changed =
                live_entries.size() != filtered_live.size();
            live_content_changed =
                !live_count_changed &&
                !same_live_entries(live_entries, filtered_live);
        }
        source = source_snapshot;
        tester = document_tester;
        compact_streams =
            channel == Entry::Channel::system && !all_channels &&
            !show_channel_prefix;
        for (std::size_t index = processed;
             index < store_entries.size();
             ++index) {
            const Entry &entry = store_entries[index];
            if (!include_all_channels &&
                entry.channel != entry_channel) {
                continue;
            }
            indices.push_back(index);
        }
        if (!live_same) {
            live_entries = std::move(filtered_live);
            live_generation = new_live_generation;
        }
        const std::uint32_t entry_count = static_cast<std::uint32_t>(
            indices.size() + live_entries.size());
        if (flow) {
            if (width_changed) {
                (void)flow->update_anchored(entry_count, width);
            } else {
                (void)flow->update(entry_count, width);
            }
            // Slots below old_indices_count keep their meaning (indices
            // are only appended). Everything from the old live boundary
            // on changed meaning or content: store entries may have been
            // appended in front of the live tail and the live text may
            // have changed. Invalidate just that range.
            const bool tail_changed =
                !reset && entry_count > 0 && old_indices_count < entry_count &&
                (live_count_changed || live_content_changed ||
                 (store_entries_changed &&
                  (old_live_present || new_live_present)));
            if (tail_changed) {
                (void)flow->invalidate(
                    static_cast<std::uint32_t>(old_indices_count),
                    static_cast<std::uint32_t>(entry_count -
                                               old_indices_count));
            }
        }
        processed = store_entries.size();
    }

    [[nodiscard]] std::size_t entry_count() const {
        return indices.size() + live_entries.size();
    }

    [[nodiscard]] bool entry_metrics(std::size_t slot, float &offset,
                                     float &height) const {
        if (!flow || slot >= entry_count()) {
            return false;
        }
        const auto metrics = flow->entry_metrics(
            static_cast<std::uint32_t>(slot));
        if (!metrics) {
            return false;
        }
        offset = metrics->offset;
        height = metrics->height;
        return true;
    }

    [[nodiscard]] float total_height() const {
        if (!flow) {
            return 0.0f;
        }
        const auto metrics = flow->metrics();
        return metrics ? metrics->total_height : 0.0f;
    }

    [[nodiscard]] std::size_t slot_at_or_before(float content_y) const {
        if (entry_count() == 0) {
            return 0;
        }
        std::size_t low = 0;
        std::size_t high = entry_count();
        while (low < high) {
            const std::size_t middle = low + (high - low) / 2;
            float offset = 0.0f;
            float height = 0.0f;
            if (!entry_metrics(middle, offset, height)) {
                break;
            }
            if (offset <= content_y) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }
        return low == 0 ? 0 : low - 1;
    }

    bool position_at(
        const std::shared_ptr<const std::vector<Entry>> &entries,
        float x, float y, float scroll, float viewport_height,
        TextPoint &point) {
        if (!flow || entry_count() == 0 || !entries) {
            return false;
        }
        source = entries;
        sync_view(scroll, viewport_height);
        const auto position = flow->position_at(x, y);
        if (!position || !position->hit ||
            position->entry >= indices.size()) {
            return false;
        }
        point = TextPoint{indices[position->entry], position->block,
                          position->byte_offset};
        return true;
    }

    // 双击选词：直接复用渲染同源的 document_for_slot 取该块拼接文本计算词边界字节区间，
    // 保证与 selected_text_for / 高亮绘制使用的 block 与 byte 坐标系 100% 一致。
    std::string block_joined_text_for_point(
        const std::shared_ptr<const std::vector<Entry>> &entries,
        const TextPoint &point) const {
        if (!entries || point.entry >= entries->size()) {
            return {};
        }
        std::size_t slot = indices.size();
        for (std::size_t i = 0; i < indices.size(); ++i) {
            if (indices[i] == point.entry) {
                slot = i;
                break;
            }
        }
        if (slot >= indices.size()) {
            return {};
        }
        const Entry &entry = (*entries)[point.entry];
        const auto &desc = document_for_slot(slot, entry).desc;
        if (point.block >= desc.blocks.size()) {
            return {};
        }
        std::string joined;
        for (const auto &r : desc.blocks[point.block].runs) {
            joined.append(r.text);
        }
        return joined;
    }

    // 三击选段：选中当前文本块全部字节 [0, len]（与 document_selection_for_entry 整块范围一致）。
    bool paragraph_range_at_point(
        const std::shared_ptr<const std::vector<Entry>> &entries,
        const TextPoint &point, std::uint32_t &out_begin, std::uint32_t &out_end) const {
        const std::string joined = block_joined_text_for_point(entries, point);
        if (joined.empty()) {
            return false;
        }
        out_begin = 0;
        out_end = static_cast<std::uint32_t>(joined.size());
        return true;
    }

    bool word_range_at_point(
        const std::shared_ptr<const std::vector<Entry>> &entries,
        const TextPoint &point, std::uint32_t &out_begin, std::uint32_t &out_end) const {
        const std::string joined = block_joined_text_for_point(entries, point);
        if (joined.empty()) {
            return false;
        }
        const auto is_word_cp = [](unsigned char b0) -> bool {
            return b0 >= 0x80u || (b0 >= 'A' && b0 <= 'Z') ||
                   (b0 >= 'a' && b0 <= 'z') || (b0 >= '0' && b0 <= '9') ||
                   b0 == '_';
        };
        const auto step_back = [&](std::size_t p) -> std::size_t {
            if (p == 0) return 0;
            std::size_t prev = p - 1;
            while (prev > 0 &&
                   (static_cast<unsigned char>(joined[prev]) & 0xC0u) == 0x80u) {
                --prev;
            }
            return prev;
        };
        const auto step_fwd = [&](std::size_t p) -> std::size_t {
            if (p >= joined.size()) return joined.size();
            unsigned char b0 = static_cast<unsigned char>(joined[p]);
            std::size_t st = b0 < 0x80u ? 1u : (b0 < 0xE0u ? 2u : (b0 < 0xF0u ? 3u : 4u));
            return std::min(joined.size(), p + st);
        };
        std::size_t pos = std::min<std::size_t>(point.byte, joined.size());
        if (joined.empty()) return false;
        if (pos >= joined.size() || !is_word_cp(static_cast<unsigned char>(joined[pos]))) {
            // 点在词间空格/标点上：若左侧紧邻词尾则向左归入左侧词（桌面双击常见习惯），否则放弃。
            if (pos == 0) return false;
            const std::size_t prev = step_back(pos);
            if (!is_word_cp(static_cast<unsigned char>(joined[prev]))) return false;
            pos = prev;
        }
        std::size_t lo = pos;
        while (lo > 0) {
            const std::size_t prev = step_back(lo);
            if (!is_word_cp(static_cast<unsigned char>(joined[prev]))) break;
            lo = prev;
        }
        std::size_t hi = step_fwd(pos);
        while (hi < joined.size() &&
               is_word_cp(static_cast<unsigned char>(joined[hi]))) {
            hi = step_fwd(hi);
        }
        if (hi <= lo) return false;
        out_begin = static_cast<std::uint32_t>(lo);
        out_end = static_cast<std::uint32_t>(hi);
        return true;
    }
};

std::string display_clean_text(std::string_view text);

std::optional<std::string> display_pretty_json(std::string_view text);

struct ShellDisplay {
    bool cancelled = false;
    bool timed_out = false;
    bool truncated = false;
    std::string status;
    std::string exit_code;
    std::string job_id;
    std::string pid;
    std::string term_signal;
    std::string stdout_text;
    std::string stderr_text;
    std::string hint;
};

std::optional<ShellDisplay> parse_shell_display(const Entry &entry);

void add_display_text(DocumentBuilder &builder, std::string_view text,
                      TextRole role, ThemeColor color, float indent,
                      bool code_blocks, float after = 8.0f);

bool looks_like_unified_diff(std::string_view text);

void add_diff_text(DocumentBuilder &builder, std::string_view text,
                   float indent, float after);

std::string fold_process_display(
    std::string_view text, std::size_t max_bytes, std::size_t max_lines,
    std::size_t head_bytes, std::size_t tail_bytes,
    std::size_t head_lines, std::size_t tail_lines,
    std::string_view note);

// Shell stdout/stderr larger than this is shown folded (head + tail) by
// default; the footer link toggles the full text.

constexpr std::size_t shell_display_max_bytes = 4000;

constexpr std::size_t shell_display_max_lines = 40;

constexpr std::size_t shell_display_head_bytes = 2200;

constexpr std::size_t shell_display_tail_bytes = 2200;

constexpr std::size_t shell_display_head_lines = 12;

constexpr std::size_t shell_display_tail_lines = 12;

void add_shell_display_blocks(DocumentBuilder &builder,
                              const ShellDisplay &display,
                              bool expanded = false);

// Unified-diff detection for shell output: colored verbatim instead of
// plain text. Only the common git/`diff -u` markers are recognized.

bool looks_like_unified_diff(std::string_view text);

void add_diff_text(DocumentBuilder &builder, std::string_view text,
                   float indent, float after);

// Pretty-printed JSON gets per-token colors: object keys accent, string
// values wood, numbers water, true/false fire, null faint, and punctuation /
// indentation keep a dim body run. Falls back to plain rendering for text
// that is not line-structured JSON (never happens for display_pretty_json
// output, but the lexer is deliberately lenient).

void add_json_text(DocumentBuilder &builder, std::string_view json,
                   float indent, float after);

// Process (thinking) entries can be huge (a long reasoning run is often
// hundreds of kilobytes across thousands of lines). Measuring and drawing
// every line of them dominated the conversation view's frame cost, so large
// process text is shown folded: a head and tail window around a marker with
// the omitted line/byte counts. The full text stays in the session store.

constexpr std::size_t process_display_max_bytes = 8000;

constexpr std::size_t process_display_max_lines = 80;

constexpr std::size_t process_display_head_bytes = 3000;

constexpr std::size_t process_display_tail_bytes = 3000;

constexpr std::size_t process_display_head_lines = 24;

constexpr std::size_t process_display_tail_lines = 24;

std::string fold_process_display(
    std::string_view text,
    std::size_t max_bytes = process_display_max_bytes,
    std::size_t max_lines = process_display_max_lines,
    std::size_t head_bytes = process_display_head_bytes,
    std::size_t tail_bytes = process_display_tail_bytes,
    std::size_t head_lines = process_display_head_lines,
    std::size_t tail_lines = process_display_tail_lines,
    std::string_view note = "；完整内容保存在会话记录中");

std::size_t text_line_count(std::string_view text);

// SessionStore stores long entry text as a head preview followed by
// "\n…[artifact <id>]"; the GUI shows the preview and an expand footer, so
// the raw marker line is stripped from the visible text.

std::string strip_artifact_preview(std::string_view text,
                                   std::string_view artifact_id);

// One-line summary for a collapsed tool entry: artifact previews stripped,
// first line of the content, whitespace collapsed and bounded to 48 bytes.

std::string summarize_tool_entry_text(const Entry &entry);

// Expanded process text: reasoning lines stay dim body text, "[工具] ..." lines
// are label-colored and "[结果] ..." lines are indented captions, so each
// call and its result read as one group.

void add_process_blocks(DocumentBuilder &builder, std::string_view text,
                        float after);

void add_entry_blocks(DocumentBuilder &builder, const Entry &entry,
                      Entry::Channel channel, bool show_channel,
                      bool stream_continuation,
                      bool tool_result_continuation,
                      const EntryRenderContext *context, bool live);

bool text_point_before(const TextPoint &left, const TextPoint &right);

std::optional<libliui::ui::DocumentSelection>
document_selection_for_entry(const TextSelection &selection,
                             std::size_t entry_index,
                             Entry::Channel channel,
                             const Entry &entry,
                             bool all_channels = false,
                             bool show_channel = false,
                             bool stream_continuation = false,
                             bool tool_result_continuation = false,
                             const EntryRenderContext *context = nullptr,
                             bool live = false);

std::string extract_document_selection(
    const DocumentBuilder &builder,
    const libliui::ui::DocumentSelection &selection);

bool stream_continuation_in_entries(const std::vector<Entry> &entries,
                                    std::size_t index,
                                    Entry::Channel channel,
                                    bool all_channels,
                                    bool show_channel);

bool tool_result_continuation_in_entries(
    const std::vector<Entry> &entries, std::size_t index,
    Entry::Channel channel, bool all_channels, bool show_channel);

std::string selected_text_for(const TextSelection &selection,
                              const std::vector<Entry> &entries,
                              const EntryRenderContext *context);

std::string session_time_label(std::int64_t milliseconds);

std::string first_glyph(std::string_view text);

std::string ellipsize_utf8(std::string_view text,
                           std::size_t max_codepoints);

std::string file_tool_label(std::string_view name);

std::array<Rect, 3> welcome_starter_card_rects(const Rect &viewport, bool *out_roomy = nullptr);
std::array<std::string, 3> welcome_starter_prompts();
void draw_entries_view(
                       libliui::ui::Canvas &canvas,
                       const std::shared_ptr<const std::vector<Entry>> &entries,
                       EntryViewCache &cache,
                       libliui::ui::DocumentHitTester *tester,
                       Entry::Channel channel, Rect viewport,
                       std::string_view empty_text, float &scroll,
                       bool &scroll_to_bottom,
                       std::string_view session_id,
                       const TextSelection *selection = nullptr,
                       float *scroll_target = nullptr,
                       bool include_all_channels = false,
                       bool show_channel_prefix = false,
                       const std::vector<Entry> *live_entries = nullptr,
                       std::uint64_t live_generation = 0,
                       void (*entry_overlay)(
                           void *, libliui::ui::Canvas &, const Rect &,
                           const EntryViewCache::CachedDocument &,
                           float) = nullptr,
                       void *overlay_userdata = nullptr);

// ---- remote host configuration ----------------------------------------
// Named remote hosts live in app_settings.remote_hosts as a JSON array:
// [{"name":"box","socket":"/run/user/1000/box.sock",
//   "ssh":"user@host","remote_socket":"/run/user/1000/libliui/unix.sock"}]
// socket is the local (or forwarded) UDS path; ssh/remote_socket are
// optional and make jing spawn `ssh -N -L socket:remote_socket target`
// when the socket is not already connectable. remote_host_default names
// the host used when neither --unix-socket nor --unix-host is given.
// Remote session windows address a configured host by its list name, but
// ssh needs the entry's `ssh` target when it is set (e.g. user@192.168.1.3
// for a host discovered from an IP); entries without ssh fall back to the
// name itself (an ssh alias).
// Null-tolerant accessors for JSON coming from the remote session server
// (session.list/session.entries use null for absent parent_id etc.).
// ---- remote session client link ----------------------------------------
//
// Remote host mode is server/client: the target host runs
// `libliui_jing --mode rpc` (its own state dir, sessions, model calls and
// shell/fs tools); this local process is the client that shows and drives
// those sessions over the JSONL protocol on the child's stdin/stdout. The
// transport is `ssh [-T] HOST libliui_jing --mode rpc` (JING_REMOTE_SSH and
// JING_REMOTE_COMMAND override the ssh program / remote command for tests
// and unusual setups).

bool agent_event_kind_from_rpc_name(std::string_view name,
                                    jing::AgentEventKind &out);

jing::Entry::Channel entry_channel_from_key(std::string_view key);

jing::Entry::Kind entry_kind_from_key(std::string_view key);

// Mirror state root for a remote session client: sessions/entries of the
// server are mirrored into their own SQLite store so the existing window UI
// can display them without touching the local sessions.

std::string remote_mirror_root(const std::string &host);

} // namespace jing::app
