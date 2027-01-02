#include <deque>
#pragma once

// 景主窗口类 App 声明（ARCH-1：类外成员函数实现按职责拆入独立 TU 编译）。
// 布局与辅助类型同源来自 app_ui_common.hpp；应用层内部接口，无公共 C ABI。

#include "app_ui_common.hpp"
#include "app_view_state.hpp"
#include "app_theme.hpp"
#include <libliui/ui/behavior.hpp>
#include <libliui/ui/menu_button.hpp>
#include <libliui/ui/menu.hpp>
#include <libliui/ui/segmented.hpp>
#include <libliui/ui/dialog.hpp>
#include <libliui/ui/toast.hpp>
#include <libliui/ui/tooltip.hpp>
#include <libliui/ui/spinner.hpp>
#include <libliui/ui/skeleton.hpp>
#include <libliui/ui/progress.hpp>
#include <unordered_map>
#include "rpc_messages.hpp"
#include "app_common.hpp"
#include "app_rpc_server.hpp"
#include "app_remote_client.hpp"
#include "app_model_bridge.hpp"
#include "jing_app_state.hpp"

namespace rpcmsg = jing::rpcmsg;
namespace rpcsrv = jing::rpcserver;

namespace jing::app {

struct TerminalGroup {
    std::size_t group_index = 0;
    std::string key;       // 稳定 key（job_id 或 g<index>）
    std::string command;
    std::string output;
    std::string job_id;
    bool finished = false;
    bool has_exit = false;
    bool stop_requested = false;
    bool cancelled = false;
    int exit_code = 0;
};

struct TerminalCardLayout {
    std::size_t group_pos = 0;
    Rect card;
    Rect output;
    Rect stop;
    Rect input;
    Rect expand;
    Rect expand_hint;
    bool has_io = false;
    bool show_expand = false;
    bool expanded = false;
};

struct JingMenuEntry {
    std::string label;
    std::string icon;
    libliui::ui::MenuItemFlag flags = libliui::ui::MenuItemFlag::none;
    std::string node_id;
};

class App {
public:

App();

App(const App &) = delete;

App &operator=(const App &) = delete;

~App();

libliui::core::Application *application = nullptr;

libliui::core::Window *window = nullptr;

const Theme *theme_ = nullptr;
libliui_core_canvas *frame_core_canvas_ = nullptr; // draw 帧内临时画布句柄，供帧首文本测量使用

std::function<void(std::string_view)> on_theme_preference_change;

const Theme *cache_theme_ = nullptr;

std::shared_ptr<jing::Agent> agent;

std::unique_ptr<jing::SessionStore> session_store;

std::unique_ptr<jing::StorageActor> storage_actor_;

std::unique_ptr<jing::AsyncBackupJobs> backup_jobs;

std::shared_ptr<jing::DeepSeekAccount> account;

std::shared_ptr<jing::ModelCatalog> model_catalog;

std::string deepseek_api_key_;

std::string deepseek_endpoint_;

CatalogRefreshWorker catalog_refresher_;

std::chrono::steady_clock::time_point catalog_last_check_{};

std::string default_model = "deepseek-flash";

std::string default_reasoning_effort = "high";

std::string default_permission_mode = "workspace_write";

std::string status;

unsigned frame_count = 0;

libliui_example::AgencyFrameSnapshot frame_snapshot;

void apply_session_settings();

void refresh_kimi_key();

void set_kimi_api_key(std::string key);

std::string current_catalog_cred_key() const;

std::vector<std::string> available_models() const;

bool model_supports_image_hint(std::string_view model) const;

void maybe_start_catalog_refresh();

void apply_model_provider(std::string_view model);

void save_kimi_api_key();

std::vector<RemoteHostConfig> configured_hosts() const;

bool remote_connections_enabled() const;

void toggle_remote_connections_enabled();

std::string host_input_text() const;

    // Settings "主机" tab: turns the typed target (IP, hostname or
    // user@host) into a configured host. A background ssh probe reads the
    // remote hostname / runtime dir so the list entry carries a proper
    // name (e.g. note) and remote socket; without ssh access the input
    // host part is used as the name.
bool start_add_remote_host();

bool delete_remote_host(const std::string &name);

    // Opens another Jing window bound to `name` ("" = local machine).
    // Each host runs as its own process with its own instance lock, so the
    // local window keeps the local channel while a remote window serves
    // the selected host; its title bar shows the host name.
bool open_host_window(const std::string &name);

void notify_account_changed() {
        wake_ui();
    }

void notify_window_resized(std::uint32_t width,
                               std::uint32_t height);

void notify_window_focus(bool focused);

void notify_window_state(
        const libliui::core::WindowState &state);

void set_input_text(std::string text);

std::string_view input_text() const {
        return input_edit_ ? input_edit_->text() : std::string_view{};
    }

void input_clear_state();

void reset_appearance_caches();

std::string_view search_text() const {
        return search_edit_ ? search_edit_->text() : std::string_view{};
    }

bool search_has_selection() const {
        return search_edit_ && search_edit_->has_selection();
    }

std::pair<std::size_t, std::size_t> search_selection() const;

void search_set_cursor(std::size_t target, bool extend);

void search_insert_text(std::string_view text);

bool search_active() const {
        return !trim_copy(search_text()).empty();
    }

std::string session_title_for(std::string_view id) const;

void search_refresh();

[[nodiscard]] bool input_has_selection() const {
        return input_edit_ && input_edit_->has_selection();
    }

[[nodiscard]] std::pair<std::size_t, std::size_t>
    input_selection() const;

void input_undo();

void input_redo();

void input_set_cursor(std::size_t position, bool extend);

void input_insert_text(std::string_view text);

void input_insert_key_text(std::string_view text);

void input_discard_key_fallback(std::string_view composition);

bool input_erase_selection();

void input_delete_backward();

void input_delete_forward();

void input_select_all();

libliui::ui::TextLayout *input_text_layout() const;

float input_layout_width() const {
        return std::max(1.0f, input_field_rect().width - 28.0f);
    }

std::pair<std::size_t, std::size_t>
    input_line_bounds(std::size_t offset);

std::size_t input_offset_from_point(float x, float y) const;

void input_move_vertical(int delta, bool extend);

void input_delete_word_backward();

void input_delete_word_forward();

void input_select_word_at(std::size_t offset);

void input_select_line_at(std::size_t offset);

    std::size_t background_task_row_count() const;

float background_tasks_strip_height() const;

Rect background_tasks_strip_rect() const;

Rect background_task_row_rect(std::size_t index) const;

bool activate_background_task_row(float x, float y);

void draw_background_tasks_strip(libliui::ui::Canvas &canvas);

Rect conversation_viewport_rect() const;

Rect goal_strip_rect() const;

Rect goal_toggle_rect() const;

Rect goal_clear_rect() const;

float conversation_max_scroll() const;

float system_max_scroll() const;

float trajectory_max_scroll() const;

float sidebar_max_scroll() const;

const std::vector<SidebarSessionItem> &
    cached_sidebar_session_items(
        const std::shared_ptr<
            const std::vector<jing::SessionSummary>> &sessions) const;

double animation_time_seconds() const;

void settle_scroll_animation();

void start_scroll_animation();

static void LIBLIUI_CALL scroll_tick_task(void *userdata);

bool advance_scroll_animation();

bool begin_content_pan(float x, float y);

void update_content_pan(float y);

void end_content_pan();

bool begin_scroll_drag(float x, float y);

void update_scroll_drag(float y);

void focus_composer() {
        set_input_focus(true);
    }

bool submit_wish(std::string_view text);

bool new_conversation();

bool fork_conversation();
bool update_session_workspace_root(std::string_view session_id, std::string_view workspace_root);
bool fork_session_command(std::string_view source_sid,
                          std::optional<std::uint64_t> entry_seq,
                          bool open_view, std::string &out_new_id,
                          std::string &out_prefill);

bool fork_conversation_from_entry(std::uint64_t entry_seq,
                                      std::string &prefill);

    // In-place edit/resend: truncate the current session at this user
    // message, restore the Agent checkpoint, and put the message back in the
    // input box for editing before sending again.
bool begin_edit_resend(std::uint64_t entry_seq);

    // Exports one entry as a Markdown file under <state>/exports/.
bool export_entry_by_id(std::uint64_t entry_id);

bool export_context_entry() {
        return export_entry_by_id(text_context_menu_entry_id_);
    }

void open_rename_session_dialog(const std::string &id);

void close_rename_session_dialog();

bool confirm_rename_session();

bool export_conversation(std::string *jsonl_path = nullptr,
                             std::string *html_path = nullptr);

bool archive_conversation(std::string_view id, bool archived);

bool open_conversation(std::string_view id);

bool entry_loaded(std::uint64_t seq) const;

bool open_search_hit(std::size_t index);

void resolve_trajectory_jump(
        const std::vector<Entry> &entries);

void resolve_search_jump(
        libliui::ui::Canvas &canvas,
        const std::shared_ptr<const std::vector<Entry>> &entries_snapshot);

bool load_older_conversation();

void enqueue_agent_for(const std::string &session_id,
                           jing::AgentEvent event);

void enqueue_agent(jing::AgentEvent event);

    // `tag->foreground` is checked twice: in the agent factory's approval
    // lambda (a background turn never reaches the UI) and again here.
    // Each request carries its own state object, so a stale modal or a
    // background request can never wake or resolve another request.
bool request_approval_for(const std::shared_ptr<SessionTag> &tag,
                              std::string_view command);

void reset_turn_approvals();
bool resolve_approval_by_id(const std::string &request_id, bool allow,
                            bool for_turn = false, bool remember = false,
                            const std::string &answered_by = "human_ui");
std::size_t pending_approval_count_for(const std::string &session_id);

    // `for_turn`: also auto-approve every remaining approval request in this
    // turn; `remember`: remember this exact command for this session.
void resolve_approval(bool allow, bool for_turn = false,
                          bool remember = false, std::string actor = "human_ui");
std::string current_lap_actor() const;
void record_actor_change(const std::string &title, const std::string &actor,
                         const std::string &detail, const std::string &sid = "");
bool approval_host_only_enabled() const;
void poll_agency_hello_authorizations();
void decide_agency_hello(std::uint64_t request_id, bool allow);
struct PendingAgencyAuth {
    std::uint64_t request_id = 0;
    std::string profile;
    std::uint32_t requested_caps = 0;
    std::int32_t pid = 0;
};
std::deque<PendingAgencyAuth> agency_auth_queue_;
bool agency_ask_on_hello_ = false;
bool last_approval_host_only_state_ = false;

std::optional<jing::UserQuestionAnswer> request_question_for(
        const std::shared_ptr<SessionTag> &tag,
        const jing::UserQuestion &question);

void resolve_question(bool skipped, std::size_t index,
                          std::string custom = {});

void cancel_question();

void refresh_goal();

void toggle_goal();

void clear_goal();

void pause_goal_for_stop();

bool shutting_down() const noexcept { return shutting_down_.load(); }

bool attach_agency(std::string_view socket, bool atspi_requested,
                           bool ask_on_hello = false);

void manual_compact();

void send_wish();

void launch_compaction_worker();

void launch_worker(std::string wish);

    // ---- parallel sessions: background turns ---------------------------
// M4: per-session fixed execution slot. Never moved to/from the foreground;
// App::agent is only a shared_ptr alias to the currently viewed slot's Agent.
struct BackgroundTurn {
        std::string session_id;
        std::string title;
        std::chrono::steady_clock::time_point started_at{};
        std::string activity;
        std::shared_ptr<jing::Agent> agent;
        std::thread worker;
        std::shared_ptr<AgentWorkerState> state;
        std::shared_ptr<SessionTag> tag;
        bool running = false;
        bool initialized = false;
        bool compaction_only = false;
        std::string live_text;
    };
std::vector<BackgroundTurn *> active_background_slots() const;

bool create_foreground_agent();

    // Fixed per-session slots: view binding never moves or joins running turns.
BackgroundTurn *slot_for(const std::string &session_id) const;
BackgroundTurn *view_slot() const;
BackgroundTurn &ensure_session_slot(const std::string &session_id);
bool bind_view_to_session(const std::string &session_id);
void ensure_view_slot_binding();
bool view_worker_joinable() const;
void join_view_worker_if_done();

bool session_is_running_background(std::string_view session_id) const;
bool session_slot_is_running(std::string_view session_id) const;

void finish_background_turn(const std::string &session_id);

void handle_background_event(const std::string &session_id,
                                 const jing::AgentEvent &event);

bool start_goal_round(const jing::Goal &goal);

bool maybe_continue_goal();

void finish_foreground_turn_after_join();
void notify_timer_changed();

bool maybe_fire_timer();

void start_timer_pump();

bool cancel_current_turn();

void shutdown();

static void LIBLIUI_CALL desktop_state_callback(void *userdata,
                                                    uint32_t state,
                                                    uint32_t granted);

std::string desktop_control_state_text() const;

bool desktop_control_opening() const;

bool desktop_control_ready() const;

std::uint32_t desktop_data_plane_capabilities() const;

std::string desktop_control_description() const;

void sync_desktop_control_state();

void stop_desktop_control(bool update_status = true);

void start_desktop_control();

void toggle_desktop_control();

static void LIBLIUI_CALL tray_activate_callback(void *userdata);

static void LIBLIUI_CALL tray_menu_callback(void *userdata,
                                                std::uint32_t item_id);

void update_tray_menu();

void update_tray_icon();

void initialize_tray();

void handle_window_close();

    // System notifications fire only when the user is not looking at the
    // window (minimized to tray or not the active window). Tests set
    // JING_DESKTOP_NOTIFY=0 so they never poke the live session bus.
bool desktop_notify_enabled() const;

bool window_unattended() const {
        return window_minimized_.load() || !window_active_.load();
    }

void notify_desktop(std::string summary, std::string body,
                        std::uint8_t urgency = 1);

void notify_shell_job_finished(const std::string &text) {
        notify_desktop("后台命令完成", text);
    }

void notify_tray_background_once();

void hide_window_to_tray(bool by_agent, bool notify = true);

void restore_window_from_tray();

std::string agent_window_result_json(
        AgentWindowResult result) const;

AgentWindowResult request_agent_window_action(
        AgentWindowAction action);

std::string agent_hide_window();

std::string agent_restore_window();

void process_agent_window_action();

std::string desktop_capabilities_report_json() const;

std::string desktop_control_status_json() const;

std::string agent_desktop_windows();

std::string agent_desktop_activate_window(
        std::string_view arguments);

std::string agent_desktop_observe(std::string_view arguments);

std::string agent_desktop_input(std::string_view arguments);

    // Built-in tools are always exposed: hiding schemas by keyword made
    // the tool list disagree with the system prompt and broke recall/backup
    // lookups when the user's wording lacked a magic word. Only desktop
    // tools stay gated on the live desktop authorization state;
    // desktop_control_status is always available so the model can explain
    // what is missing.
bool agent_tool_allowed(std::string_view name);

std::string agent_tool_result_preview(std::string_view name,
                                          std::string_view result);

nlohmann::json agent_local_resource_status();

void start_account_login();

void start_account_logout();

void start_directory_picker(PathPickerTarget target);

bool set_workspace_root_path(const std::string &path);

bool set_git_backup_path(const std::string &path);

std::string state_backup_path() const;

bool set_state_backup_path(const std::string &path);

void start_state_backup();

void apply_state_backup_outcome(
        const StateBackupOutcome &outcome);

void apply_path_picker_result(const PathPickerResult &result);

bool git_backup_enabled() const;

bool btrfs_snapshot_enabled() const;

void toggle_btrfs_snapshot_enabled();

bool helper_auth_cache_enabled() const;

void toggle_helper_auth_cache();

bool state_retention_enabled() const;

void toggle_state_retention();

bool git_history_retention_enabled() const;

void toggle_git_history_retention();

std::string backup_source_path() const;

void toggle_git_backup_enabled();

void start_git_backup(bool announce = true,
                          bool automatic = false);

void apply_git_backup_outcome(const GitBackupOutcome &outcome);

std::filesystem::path snapshot_root_path() const;

std::vector<std::string> snapshot_names() const;

void link_turn_backup(std::uint64_t backup_id,
                          std::string_view session_id,
                          std::uint64_t turn_anchor_seq,
                          std::uint64_t turn_start_seq = 0);

bool snapshot_retention_enabled() const;

std::vector<std::string>
    snapshot_prune_candidates() const;

bool helper_supports_snapshot_prune(
        const std::string &helper) const;

static std::uint64_t filesystem_free_bytes(
        std::filesystem::path path);

bool backup_space_available(
        const std::filesystem::path &path,
        std::string &message) const;

std::size_t auto_snapshot_count() const;

std::size_t auto_snapshot_cap() const;

std::time_t latest_auto_snapshot_time() const;

std::time_t auto_snapshot_min_interval() const;

void start_snapshot_operation(SnapshotOperation operation,
                                  std::string snapshot_name = {},
                                  bool automatic = false);

void apply_snapshot_outcome(const SnapshotOutcome &outcome);

std::vector<jing::BackupInfo> recovery_backups() const;

void start_recovery_compare(const jing::BackupInfo &backup);

void start_recovery_restore(bool all);

void start_recovery_export(const std::string &directory);

void apply_recovery_outcome(const RecoveryOutcome &outcome);

void select_model_settings(std::string model, std::string effort,
                                   std::string actor = "human_ui");

void select_permission_mode(jing::PermissionMode mode,
                                std::string actor = "human_ui");

std::string permission_label(jing::PermissionMode mode) const;

std::string reasoning_label(std::string_view effort) const;

void draw_input_editor(libliui::ui::Canvas &canvas,
                           const Theme &theme, const Rect &field);

void draw_model_menu(libliui::ui::Canvas &canvas);

void draw_permission_menu(libliui::ui::Canvas &canvas);

void draw_account_panel(libliui::ui::Canvas &canvas);

int session_context_menu_count() const;

Rect session_context_menu_rect() const;

Rect session_context_menu_item_rect(int index) const;

std::string session_context_menu_label(int index) const;

void draw_session_context_menu(libliui::ui::Canvas &canvas);

    // Shows the one-shot confirmation dialog for deleting an archived
    // session tree. Backups and the cold archive are untouched.
bool request_delete_archived_session(std::string_view id);

bool confirm_delete_archived_session();

std::string selected_text_for_target(
        TextContextMenuTarget target) const;

libliui::ui::DocumentHitTester *document_hit_tester();

bool text_position_at(Entry::Channel channel, float x, float y,
                          TextPoint &point, bool trajectory = false);

std::uint64_t branchable_entry_at(
        TextContextMenuTarget target, float x, float y) const;

    // Clicking a collapsed process summary expands it (and its header
    // collapses it again); clicking an "展开全文/收起全文" artifact footer
    // toggles the full text. Returns true when the click was consumed.
bool toggle_process_fold(std::uint64_t entry_id);
bool card_entry_is_expanded(std::uint64_t entry_id) const {
    const auto it = view_state_.card_expanded_map.find(entry_id);
    return it != view_state_.card_expanded_map.end() && it->second;
}
void set_card_entry_expanded(std::uint64_t entry_id, bool expanded);
bool toggle_entry_at(const PointerEvent &event,
                         Entry::Channel channel);

bool handle_text_selection_press(const PointerEvent &event);

bool handle_text_selection_drag(const PointerEvent &event);

void clear_text_selection();

int text_context_edit_index() const {
        return text_context_menu_branch_entry_ != 0 ? 2 : -1;
    }

int text_context_copy_entry_index() const;

int text_context_export_index() const;

int text_context_menu_count() const;
std::string text_context_menu_icon(int index) const;

std::string text_context_menu_label(int index) const;

bool text_context_menu_enabled(int index) const;

Rect text_context_menu_rect() const;

Rect text_context_menu_item_rect(int slot) const;
// 菜单显示槽位列表：元素 >=0 为原 action 索引，-1 为分隔线槽位（draw/命中/键盘共用同一序列）。
std::vector<int> text_context_menu_slots() const;

void draw_text_context_menu(libliui::ui::Canvas &canvas);

void text_context_menu_action(int index);

    // Copies the whole entry under the context-menu cursor (expanding an
    // artifact preview to its full text when the session store has it).
bool copy_entry_by_id(std::uint64_t entry_id,
                          std::string_view copied_status = "已复制此条");

bool copy_context_entry() {
        return copy_entry_by_id(text_context_menu_entry_id_);
    }

    // Resolves a clicked document link in the conversation or system view.
    // "jing-copy-code:<n>" copies the nth fenced code block of the entry,
    // "jing-copy-entry:<id>" copies the whole entry; links are hit-tested
    // with the same offscreen DocumentHitTester used for text selection.
bool activate_document_link(float x, float y);

    // Entry id at a point in the conversation/system/trajectory document,
    // or 0 when the point is not on a stored entry.
std::uint64_t entry_id_at_point(TextContextMenuTarget target,
                                    float x, float y);

bool sidebar_session_at(float x, float y, std::string &id,
                            bool &archived) const;

bool sidebar_search_result_at(float x, float y,
                                  std::size_t &index) const;

void handle_touch(const TouchEvent &event);

void handle_pointer(const PointerEvent &event);

void handle_key(const KeyEvent &event);

// L2-5: schedule a coalesced sd_event task that runs sync_world() when human
// input changes public semantics, so seq advances without an Agent RPC poll.
void schedule_agency_world_sync();

void handle_text(const TextInputEvent &event);

void handle_paste(std::string_view text);

void draw(Canvas &base, const Theme &theme);
void prepare_frame_data();
void set_active_theme(const libliui::ui::Theme &theme);
void draw_tracked_button(libliui::ui::Canvas &canvas, const Rect &rect,
                         libliui::ui::ButtonDesc desc,
                         const char *action_node = nullptr);
std::vector<JingMenuEntry> build_menu_entries(std::string_view kind) const;
std::string active_overlay_menu_kind() const;
bool handle_overlay_menu_key(const KeyEvent &event, const std::string &kind);
void draw_component_menu(libliui::ui::Canvas &canvas, std::string_view kind);
void apply_welcome_starter(int index);
void draw_welcome_starter_overlay(libliui::ui::Canvas &canvas);
void register_sidebar_row_focus(libliui::ui::Canvas &canvas, const Rect &vis_rect, const std::string &action_node);
std::array<Rect, 3> welcome_starter_rects_frame_{};
bool welcome_starter_visible_frame_ = false;
void draw_tracked_menu_button(libliui::ui::Canvas &canvas, const Rect &rect,
                              libliui::ui::MenuButtonDesc desc,
                              const char *action_node = nullptr,
                              bool warn_tone = false);
void sync_composer_metrics();
void toggle_right_panel_collapsed();
void set_terminal_input_focus(const std::string &key);
bool handle_terminal_input_key(const KeyEvent &event);
void submit_terminal_input();
std::vector<TerminalGroup> build_terminal_groups() const;
float terminal_cards_total_height(const std::vector<TerminalGroup> &groups) const;
std::vector<TerminalCardLayout> compute_terminal_card_layouts(
    const std::vector<TerminalGroup> &groups) const;
void toggle_terminal_expanded(const std::string &key);
float term_mono_ascii_w_ = 0.0f;
float term_mono_cjk_w_ = 16.0f;
float term_mono_lh_ = 18.0f;
void draw_terminal_cards_view(libliui::ui::Canvas &canvas);
std::string active_confirm_kind() const;
void open_confirm_dialog(const std::string &kind, const std::string &title,
                         const std::string &detail, const std::string &action_label,
                         const std::string &target, const std::string &restore_focus);
void close_active_confirm_dialog(bool cancelled);
void confirm_active_confirm_dialog();
bool handle_active_confirm_key(const KeyEvent &event);
void draw_active_confirm_dialog(libliui::ui::Canvas &canvas);
void draw_list_dialog_chrome(libliui::ui::Canvas &canvas, const Rect &panel,
                              std::string_view title, std::string_view subtitle,
                              const Rect &close_rect,
                              const char *close_action_node = nullptr);
void draw_list_dialog_footer(libliui::ui::Canvas &canvas, const Rect &panel,
                              std::string_view hint);
void draw_list_card_box(libliui::ui::Canvas &canvas, const Rect &card);
void draw_jobs_dialog_panel(libliui::ui::Canvas &canvas);
void draw_archive_dialog_panel(libliui::ui::Canvas &canvas);
void draw_operations_dialog_panel(libliui::ui::Canvas &canvas);
void draw_memory_dialog_panel(libliui::ui::Canvas &canvas);
void request_recovery_restore(bool all);
bool perform_delete_remote_host(const std::string &name);
void push_toast(std::string text, std::string icon = "circle-check",
                bool error = false);
void draw_toast_overlay(libliui::ui::Canvas &canvas);
void draw_tooltip_overlay(libliui::ui::Canvas &canvas);
void feed_pointer_to_behavior(const PointerEvent &event);
bool handle_tab_focus_or_escape(const KeyEvent &event);
bool handle_column_splitter_pointer(const PointerEvent &event);
void update_column_splitter_hover(float x, float y);
std::optional<Rect> session_hover_ellipsis_rect() const;

    // Installed by main(): builds a fresh Agent bound to a SessionTag
    // (session id + foreground flag). Used for the visible session and for
    // agents that keep running in the background after a session switch.
    // Records which execution host this window serves ("" = local);
    // shown in the settings "主机" tab and used by open_host_window.
void configure_host(std::string active_host) {
        active_host_name_ = std::move(active_host);
    }

bool remote_session_mode() const { return remote_session_; }

void configure_remote_session(std::string host,
                                  std::shared_ptr<RemoteSessionLink> link,
                                  bool local_daemon = false);

void enqueue_remote_event(nlohmann::json value);

    // Server settings (model/reasoning_effort/permission_mode) are the only
    // source of truth for a remote session: mirror them into the local agent
    // (display, buttons) and the mirror store.
void apply_remote_agent_settings(const nlohmann::json &value);

void send_remote_command(const nlohmann::json &command);

    // Switches the window to the session the server says is current (from
    // a streamed `session` payload), loading its entries on demand.
bool apply_remote_session_switch(const std::string &next_current);

long long request_remote_artifact(const std::string &artifact_id,
                                      std::uint64_t max_bytes);

    // Pulls a session's entries from the server into the mirror store (used
    // when the user opens a conversation the mirror has not loaded yet).
bool mirror_remote_entries(const std::string &session_id);

void configure_agent_factory(
        std::function<std::unique_ptr<jing::Agent>(
            std::shared_ptr<SessionTag>)> factory) {
        agent_factory = std::move(factory);
    }

bool has_agent_factory() const { return agent_factory != nullptr; }

// 打开任意菜单前重置跨菜单可能残留的键盘导航焦点，避免继承上一个菜单的焦点下标。
void reset_overlay_menu_keyboard_state();

// 提问卡键盘/鼠标焦点：-1 表示自由文本输入框聚焦，>=0 表示对应选项行聚焦。
int question_focus_index_ = -1;
bool question_text_dragging_ = false;
std::size_t question_offset_from_point(float x, float y) const;

private:

std::uint64_t append_entry(Entry::Channel channel, Entry::Kind kind,
                               std::string title, std::string text);

void record_operation_start(const jing::AgentEvent &event,
                                std::uint64_t entry_seq);

void record_operation_end(const jing::AgentEvent &event,
                              std::uint64_t result_seq);

std::string turn_process_title() const;

    // The live snapshot (streaming thinking text + streaming answer) is what
    // the conversation view measures and draws. Rebuilding it on every chunk
    // re-measures the whole streaming text each time; instead refresh it at
    // most every live_refresh_interval_ms, immediately when the text shrinks
    // (flush/clear), grows by live_refresh_growth_bytes, or on the first text
    // of a turn. A deferred refresh schedules one wake-up through the timer
    // pump so the tail of a burst still lands on screen.
static constexpr std::int64_t live_refresh_interval_ms = 100;

static constexpr std::size_t live_refresh_growth_bytes = 4096;

    // True when the live snapshot differs from what the view last saw.
bool live_snapshot_changed() const;

    // True when a changed live snapshot must be rebuilt right now rather
    // than waiting for the refresh interval to elapse.
bool live_refresh_due_now() const;

void refresh_live_conversation_entries();

    // Clears the live stream text and the snapshot derived from it together
    // so the view sees exactly one generation change.
void clear_live_stream_state();

void flush_turn_process();

void persist_agent_history();

void clear_published_messages();

static libliui_result copy_result(const nlohmann::json &result,
                                      char **out_result_json);

static libliui_result LIBLIUI_CALL command_result(
        void *userdata, const char *name, const char *args_json,
        char **out_result_json,
                                     char **out_error_message);

static libliui_result LIBLIUI_CALL world_action(
        void *userdata, const char *node, const char *action,
        const char *args_json);

static libliui_result LIBLIUI_CALL world_action_actor_result(
        void *userdata, const char *node, const char *action,
        const char *args_json, char **out_result_json,
        char **out_error_message);

static libliui_result LIBLIUI_CALL desktop_observe_result(
        void *userdata, const char *args_json, char **out_json);

static std::uint32_t desktop_button_code(const nlohmann::json &event);

static libliui_result LIBLIUI_CALL desktop_input_event(
        void *userdata, const char *event_json);

static libliui_result LIBLIUI_CALL input_event(
        void *userdata, const char *event_json);

void start_agency_pump();

static void LIBLIUI_CALL tick_task(void *userdata);

bool settings_action(std::string_view node);

void refresh_jobs_snapshot();

std::size_t jobs_row_count() const {
        return jobs_snapshot_.size() + backup_jobs_snapshot_.size();
    }

void refresh_memory_snapshot();

void refresh_operations_snapshot();

void refresh_archive_snapshot();

void sync_world();

void wake_ui();

static void LIBLIUI_CALL drain_task(void *userdata) {
        App *self = static_cast<App *>(userdata);
        self->wake_drain_posted_.store(false, std::memory_order_release);
        self->drain_events();
    }
    static void LIBLIUI_CALL agency_poll_task(void *userdata) {
        App *self = static_cast<App *>(userdata);
        self->agency_poll_posted_.store(false, std::memory_order_release);
        if (self->host_ != nullptr && !self->shutting_down_.load()) {
            self->poll_agency_hello_authorizations();
            const double t_before = libliui_agency_world_time(self->world_);
            (void)libliui_agency_host_tick(self->host_);
            const double t_after = libliui_agency_world_time(self->world_);
            if (t_after != t_before) {
                if (t_after > t_before && self->has_unsettled_scroll_target()) {
                    // Settle world-time delta immediately; never overwrite last_seconds_ while already active.
                    if (!self->scroll_animation_active_.load()) {
                        self->start_scroll_animation();
                        self->scroll_animation_last_seconds_ = t_before / 1000.0;
                    }
                    if (self->advance_scroll_animation()) {
                        self->world_dirty_ = true;
                        self->sync_world();
                        if (self->window != nullptr) {
                            (void)self->window->request_frame();
                        }
                    } else {
                        (void)self->scroll_timer_source_.cancel();
                        self->scroll_animation_active_.store(false);
                    }
                } else if (libliui_agency_world_is_paused(self->world_) != 0 &&
                           self->window != nullptr) {
                    // Explicit step while paused without scroll: single native redraw, no agency_poll_task post.
                    (void)self->window->request_frame();
                }
            }
            self->poll_agency_hello_authorizations();
            self->sync_world_clock_timer();
            if (self->world_dirty_) self->sync_world();
        }
    }
    void install_agency_event_loop();
    void teardown_agency_event_loop();
    void on_agency_fd_watch(int fd, bool active, std::uint32_t events);
    void on_scroll_timer_tick();
    static void LIBLIUI_CALL agency_fd_watch_bridge(void *userdata, int fd,
                                                     bool active, std::uint32_t events) {
        static_cast<App *>(userdata)->on_agency_fd_watch(fd, active, events);
    }
    static bool LIBLIUI_CALL desktop_observe_async_bridge(
        void *userdata, const char *args_json,
        libliui_agency_async_done_fn done, void *done_userdata);
    static void LIBLIUI_CALL desktop_async_finish_task(void *userdata);

void drain_events();

    std::atomic<bool> wake_drain_posted_{false};
    std::atomic<bool> agency_poll_posted_{false};
    std::map<int, libliui::core::EventSource> agency_fd_sources_;
    libliui::core::EventSource agency_atspi_timer_;
    libliui::core::EventSource world_clock_timer_;
    bool world_clock_timer_running_ = false;
    void sync_world_clock_timer();
    bool has_unsettled_scroll_target() const;
    std::shared_ptr<std::atomic<bool>> lifetime_token_ =
        std::make_shared<std::atomic<bool>>(true);
    libliui::core::EventSource scroll_timer_source_;

void request_frame();

void sync_text_input_state();

void set_input_focus(bool focused);

void set_kimi_input_focus(bool focused);

void set_search_focus(bool focused);

std::optional<TextEdit> input_edit_;

std::optional<TextEdit> search_edit_;
std::optional<TextEdit> terminal_edit_;
bool right_pref_loaded_ = false;

std::optional<TextEdit> host_edit_;

JingUiViewState view_state_;

struct ButtonBridgeItem {
    std::string key;
    std::string action_node;
    Rect rect;
    bool disabled = false;
};
std::vector<ButtonBridgeItem> button_bridge_frame_;
std::vector<std::tuple<Rect, std::string, std::string>> tooltip_targets_frame_;
std::unordered_map<std::string, libliui::ui::BehaviorState> button_states_;
bool column_widths_loaded_ = false;
float splitter_drag_start_x_ = 0.0f;
float splitter_press_offset_x_ = 0.0f;

bool &host_input_focused_ = view_state_.host_input_focused;

std::optional<TextEdit> kimi_edit_;

bool &kimi_input_focused_ = view_state_.kimi_input_focused;

std::string kimi_api_key_;

std::atomic_bool host_probe_busy_{false};

std::mutex host_probe_mutex_;

std::optional<RemoteHostProbeOutcome> host_probe_outcome_;

std::string host_probe_note_;

std::thread host_probe_thread_;

std::string host_delete_pending_;

bool input_dragging_ = false;

bool touch_active_ = false;

std::uint32_t touch_id_ = 0;

float touch_x_ = 0.0f;

float touch_y_ = 0.0f;

std::uint32_t input_modifiers_ = 0;

std::size_t input_scroll_line_ = 0;
std::size_t input_max_scroll_line_ = 0;
bool input_wheel_detached_ = false;
bool input_scrollbar_dragging_ = false;
float input_scrollbar_drag_start_y_ = 0.0f;
std::size_t input_scrollbar_drag_start_line_ = 0;

float input_scroll_x_ = 0.0f;

std::size_t input_visible_lines_ = 1;

float input_line_height_ = 22.0f;

mutable std::optional<libliui::ui::TextLayout>
        input_text_layout_engine_;

mutable const Theme *input_text_layout_theme_ = nullptr;

Rect input_caret_rect_{};

Rect search_caret_rect_{};

bool &input_focused_ = view_state_.input_focused;

bool text_input_external_ = false;

std::vector<jing::SessionSearchHit> search_hits_;

bool &search_focused_ = view_state_.search_focused;

bool search_current_only_ = false;

std::uint64_t trajectory_jump_seq_ = 0;

std::uint64_t search_jump_seq_ = 0;

Entry::Channel search_jump_channel_ =
        Entry::Channel::conversation;

ScrollDragTarget scroll_drag_target_ = ScrollDragTarget::none;

float scroll_drag_grab_ = 0.0f;

bool busy_ = false;

bool turn_cancelled_ = false;

    // Manual /compact shares the normal turn drain/join path with a worker,
    // but has no conversation reply or turn stats.
bool compaction_only_turn_ = false;

bool compaction_only_succeeded_ = false;

std::uint64_t turn_start_seq_ = 0;

float conversation_scroll_ = 0.0f;

float system_scroll_ = 0.0f;

float sidebar_scroll_ = 0.0f;

mutable std::shared_ptr<
        const std::vector<jing::SessionSummary>>
        sidebar_items_sessions_;

mutable std::vector<SidebarSessionItem> sidebar_items_cache_;

float conversation_scroll_target_ = 0.0f;

float system_scroll_target_ = 0.0f;

float sidebar_scroll_target_ = 0.0f;

float trajectory_scroll_ = 0.0f;

float trajectory_scroll_target_ = 0.0f;

bool trajectory_scroll_to_bottom_ = false;

CenterTab center_tab_ = CenterTab::chat;

ContentPanTarget content_pan_target_ = ContentPanTarget::none;

float content_pan_last_y_ = 0.0f;

std::atomic<bool> scroll_animation_active_{false};

double scroll_animation_last_seconds_ = 0.0;


EntryViewCache conversation_view_cache_;

EntryViewCache system_view_cache_;

EntryViewCache trajectory_view_cache_;

    // Conversation presentation state: process entries collapse to a summary
    // line by default and artifact previews expand on click.
    // Per-turn stats accumulated from usage events; emitted as a meta
    // entry when the turn finishes.
std::chrono::steady_clock::time_point turn_wall_started_{};

std::int64_t turn_requests_ = 0;

std::int64_t turn_prompt_tokens_ = 0;

std::int64_t turn_cached_tokens_ = 0;

std::int64_t turn_cache_miss_tokens_ = 0;

bool turn_cache_miss_reported_ = false;

std::int64_t turn_failed_attempts_ = 0;

std::string turn_last_request_id_;

std::int64_t turn_cache_write_tokens_ = 0;

std::int64_t turn_completion_tokens_ = 0;

std::int64_t turn_model_ms_ = 0;

bool turn_cache_reported_ = false;

std::string turn_model_name_;

void begin_turn_timing();

void append_turn_stats();

std::set<std::uint64_t> &expanded_process_entries_ =
            view_state_.expanded_process_entries;
std::set<std::uint64_t> &collapsed_process_entries_ =
            view_state_.collapsed_process_entries;
bool reasoning_pref_loaded_ = false;

// FE-08 工具/shell/附件展开状态已统一收口到 view_state_.card_expanded_map。

std::map<std::uint64_t, std::string> artifact_text_cache_;

std::string search_highlight_query_;

std::string current_session_id_cache_;

EntryRenderContext entry_render_context_{
        &expanded_process_entries_, nullptr,
        nullptr, nullptr,
        &artifact_text_cache_, &search_highlight_query_, nullptr,
        &image_thumb_cache_, &current_session_id_cache_, true,
        &collapsed_process_entries_, &view_state_.card_expanded_map};

struct DecodedImage {
        bool failed = false;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> pixels;
    };

std::map<std::string, std::optional<ImageThumbInfo>> image_thumb_cache_;

std::map<std::string, DecodedImage> decoded_image_cache_;

std::map<std::string, libliui::core::Texture> image_texture_cache_;

DecodedImage *decoded_image_for(const ImageThumbInfo &info);

libliui::core::Texture *texture_for(libliui::core::Canvas &base,
                                        const ImageThumbInfo &info,
                                        const DecodedImage &image);

static void draw_entry_image_overlay(
        void *userdata, libliui::ui::Canvas &canvas,
        const Rect &entry_rect,
        const EntryViewCache::CachedDocument &document,
        float caption_line_height);

bool conversation_scroll_to_bottom_ = true;

bool conversation_follow_live_ = false;

bool system_scroll_to_bottom_ = false;

std::optional<std::string> approval_command_;

    // Approval options chosen from the modal: approve everything left in this
    // turn, or remember exact commands for this session (both guarded by
    // approval_mutex_).
bool turn_allow_all_approvals_ = false;

std::set<std::string> trusted_approval_commands_;

std::optional<jing::UserQuestion> pending_question_;

std::optional<TextEdit> question_edit_;

bool &jobs_panel_open_ = view_state_.jobs_panel_open;

std::vector<jing::Agent::ShellJobInfo> jobs_snapshot_;

std::vector<jing::JobInfo> backup_jobs_snapshot_;

bool &memory_panel_open_ = view_state_.memory_panel_open;

std::vector<jing::MemoryNote> memory_notes_snapshot_;

std::vector<jing::SessionTodoItem> todo_snapshot_;

bool &operations_panel_open_ = view_state_.operations_panel_open;

std::vector<jing::Operation> operations_snapshot_;

bool &archive_panel_open_ = view_state_.archive_panel_open;

std::vector<jing::SessionSummary> archive_sessions_snapshot_;

jing::StorageStats archive_stats_;

std::optional<jing::Goal> goal_;

std::string bound_slot_sid_;

std::shared_ptr<AgentWorkerState> worker_state_;

std::function<std::unique_ptr<jing::Agent>(
        std::shared_ptr<SessionTag>)>
        agent_factory;

std::shared_ptr<SessionTag> agent_tag;

std::vector<std::unique_ptr<BackgroundTurn>> background_turns_;

std::string last_background_reply_;


std::jthread timer_pump_;

std::mutex timer_pump_mutex_;

std::condition_variable_any timer_pump_cv_;

std::atomic<std::uint64_t> timer_generation_{0};

bool turn_finish_pending_ = false;

libliui_desktop_session *desktop_session_ = nullptr;

mutable std::recursive_mutex desktop_session_mutex_;

std::mutex desktop_frame_artifact_mutex_;

struct DesktopOcrCacheEntry {
        std::uint64_t generation = 0;
        std::uint64_t frame_hash = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::string languages;
        std::string text;
    };

std::atomic<std::uint64_t> desktop_session_generation_{0};

std::mutex desktop_ocr_cache_mutex_;

std::deque<DesktopOcrCacheEntry> desktop_ocr_cache_;

std::uint64_t desktop_last_frame_hash_ = 0;

std::uint64_t desktop_last_frame_hash_generation_ = 0;

std::atomic<std::uint64_t> desktop_ocr_cache_hits_{0};

std::atomic<std::uint64_t> desktop_ocr_cache_misses_{0};

std::atomic<std::uint64_t> desktop_frame_changed_count_{0};

std::atomic<std::uint64_t> desktop_frame_unchanged_count_{0};

std::atomic<std::uint64_t> tool_result_preview_count_{0};

std::atomic<std::uint64_t> tool_result_preview_chars_saved_{0};

std::uint32_t last_desktop_state_ = 0;

std::atomic<std::uint32_t> desktop_public_state_{
        LIBLIUI_DESKTOP_SESSION_CLOSED};

std::atomic<std::uint32_t> desktop_public_granted_{0};

libliui_tray *tray_ = nullptr;

std::atomic<bool> tray_available_{false};

std::atomic<bool> tray_notification_sent_{false};

std::jthread tray_notification_thread_;

std::atomic<bool> window_minimized_{false};

std::atomic<bool> window_active_{false};

std::atomic<bool> agent_hidden_window_{false};

std::atomic<bool> tray_restore_requested_{false};

std::atomic<bool> tray_toggle_requested_{false};

std::atomic<bool> tray_exit_requested_{false};

std::atomic<bool> tray_exit_confirmation_pending_{false};

std::atomic<int> window_action_request_{
        static_cast<int>(AgentWindowAction::none)};

std::atomic<int> window_action_result_{
        static_cast<int>(AgentWindowResult::pending)};

std::mutex window_action_mutex_;

std::condition_variable window_action_cv_;

std::jthread account_thread_;

std::atomic_bool account_busy_{false};

std::mutex account_state_mutex_;

std::string account_error_;

std::jthread path_picker_thread_;

std::atomic_bool path_picker_busy_{false};

std::mutex path_picker_mutex_;

std::optional<PathPickerResult> path_picker_result_;

std::jthread git_backup_thread_;

std::atomic_bool git_backup_busy_{false};

std::mutex git_backup_mutex_;

std::optional<GitBackupOutcome> git_backup_result_;

std::string backup_note_;

std::string helper_auth_note_;

std::jthread snapshot_thread_;

std::atomic_bool snapshot_busy_{false};

std::mutex snapshot_mutex_;

std::optional<SnapshotOutcome> snapshot_result_;

std::string snapshot_note_;

std::string snapshot_delete_pending_;

std::optional<jing::BackupInfo> recovery_backup_;

std::vector<jing::RecoveryFile> recovery_files_;

std::vector<char> recovery_selected_;

std::size_t recovery_scroll_ = 0;
std::size_t archive_scroll_ = 0;
std::size_t jobs_scroll_ = 0;
std::size_t operations_scroll_ = 0;
std::size_t memory_notes_scroll_ = 0;
std::size_t memory_todos_scroll_ = 0;

std::string recovery_note_;

std::jthread recovery_thread_;

std::atomic_bool recovery_busy_{false};

std::mutex recovery_mutex_;

std::optional<RecoveryOutcome> recovery_result_;

std::uint64_t recovery_operation_counter_ = 0;

std::jthread state_backup_thread_;

std::atomic_bool state_backup_busy_{false};

std::mutex state_backup_mutex_;

std::optional<StateBackupOutcome> state_backup_result_;

std::string state_backup_note_;

bool &model_menu_open_ = view_state_.model_menu_open;

bool &permission_menu_open_ = view_state_.permission_menu_open;

bool &account_panel_open_ = view_state_.account_panel_open;

SettingsTab settings_tab_ = SettingsTab::account;
void set_settings_tab(SettingsTab tab);
float settings_content_max_scroll() const;
void clamp_settings_content_scroll();

    // "" means the local machine; otherwise the name of a host entry in
    // app_settings.remote_hosts that shell / fs_* run against.
std::string active_host_name_;

std::string window_description_;

    // Remote session client mode: the window is a client of a
    // `libliui_jing --mode rpc` server on another host; session_store is a
    // local mirror of that server's sessions and agent is unused.
bool remote_session_ = false;

bool remote_local_daemon_ = false;

bool remote_enabled_cache_ = false;

std::string remote_host_;

std::string remote_client_label_;

    // Prompts this window already appended locally (non-busy send): the
    // server's queued_message broadcast for the same text is skipped so the
    // user entry is not shown twice.
std::vector<std::string> remote_inflight_msg_ids_;

std::uint64_t remote_msg_seq_ = 0;

    // Session the server switched to while this window still had a local
    // turn marked busy; applied as soon as the window is idle again.
std::string remote_pending_session_;

bool remote_link_closed_ = false;

std::shared_ptr<RemoteSessionLink> remote_link_;

std::mutex remote_events_mutex_;

std::deque<nlohmann::json> remote_events_;

bool remote_approval_pending_ = false;

bool remote_question_pending_ = false;

    // request id of the in-flight `settings.set` sent to the server, 0 when
    // none; its response/state echo updates the displayed settings.
long long remote_settings_request_id_ = 0;

long long remote_compact_request_id_ = 0;

std::map<long long, std::string> remote_artifact_requests_;

std::set<std::string> remote_artifact_inflight_;

long long remote_artifact_expand_request_ = 0;

std::uint64_t remote_artifact_expand_entry_ = 0;

std::vector<RemoteHostConfig> remote_hosts_cache_;

std::vector<Entry> live_conversation_entries_;

std::string live_assistant_;

std::uint64_t live_entries_generation_ = 0;

std::uint64_t live_assistant_generation_ = 0;

std::uint64_t live_refresh_generation_ = 0;

std::size_t live_refresh_bytes_ = 0;

std::chrono::steady_clock::time_point live_refresh_at_{};

bool live_refresh_ready_ = false;

std::atomic<std::int64_t> live_refresh_due_unix_ms_{0};

std::string last_assistant_reply_;

std::string turn_process_log_;

std::vector<std::string> turn_process_labels_;

bool context_usage_valid_ = false;

std::uint64_t context_tokens_ = 0;

std::uint64_t context_window_tokens_ = 0;

struct DeleteSessionConfirmation {
        std::string id;
        std::string title;
        std::size_t tree_count = 1;
    };

std::optional<DeleteSessionConfirmation> delete_session_pending_;

bool &session_context_menu_open_ = view_state_.session_context_menu_open;

std::string session_context_menu_id_;

bool session_context_menu_archived_ = false;

float session_context_menu_x_ = 0.0f;

float session_context_menu_y_ = 0.0f;

TextContextMenuTarget text_context_menu_target_ =
        TextContextMenuTarget::none;
int text_context_menu_focus_ = -1; // 文本右键菜单键盘焦点（-1 为未进入键盘导航）

float text_context_menu_x_ = 0.0f;

float text_context_menu_y_ = 0.0f;

std::uint64_t text_context_menu_branch_entry_ = 0;

std::uint64_t text_context_menu_entry_id_ = 0;

bool &rename_session_dialog_open_ = view_state_.rename_session_dialog_open;

std::string rename_session_id_;

Rect rename_caret_rect_{};

std::optional<TextEdit> rename_edit_;

TextSelection text_selection_;

bool text_selection_dragging_ = false;

std::unique_ptr<DocumentHitTester> hit_tester_;

libliui_agency_host *host_ = nullptr;

libliui_agency_world *world_ = nullptr;

std::size_t published_entry_count_ = 0;

std::vector<std::string> published_message_ids_;

std::set<std::string> dynamic_world_nodes_;

bool world_dirty_ = true;

std::mutex queue_mutex_;

std::deque<QueuedEvent> events_;

std::mutex approval_mutex_;

std::condition_variable approval_cv_;

bool sync_approval_queue_display_locked();
bool sync_question_queue_display_locked();
std::shared_ptr<ApprovalRequestState> approval_active_;
jing::SessionInboxRegistry gui_inbox_registry_;
std::deque<std::shared_ptr<ApprovalRequestState>> approval_queue_;

std::mutex question_mutex_;

std::condition_variable question_cv_;

std::shared_ptr<QuestionRequestState> question_active_;

    // UI-thread only: the request currently shown as the question modal.
std::shared_ptr<QuestionRequestState> question_displayed_;
std::deque<std::shared_ptr<QuestionRequestState>> question_queue_;

std::atomic_bool shutting_down_{false};

};

} // namespace jing::app
