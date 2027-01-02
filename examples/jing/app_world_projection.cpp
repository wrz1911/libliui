#include "app_window.hpp"
#include "session_workspace.hpp"
#include "../../src/core/detail/agency/action_schema.hpp"
#include "state_backup.hpp"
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
namespace {
thread_local libliui_desktop_frame *t_prefetched_frame = nullptr;
}

extern "C" const char *libliui_agency_world_active_caller_session_id(libliui_agency_world *world);

bool App::attach_agency(std::string_view socket, bool atspi_requested, bool ask_on_hello) {
        if (host_ != nullptr) {
            return true;
        }
        libliui_agency_grant grant{};
        grant.struct_size = static_cast<std::uint32_t>(sizeof(grant));
        grant.profiles = LIBLIUI_AGENCY_PROFILE_AGENT;
        grant.capabilities = LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                             LIBLIUI_AGENCY_CAPABILITY_ACT |
                             LIBLIUI_AGENCY_CAPABILITY_INPUT |
                             LIBLIUI_AGENCY_CAPABILITY_COMMAND |
                             LIBLIUI_AGENCY_CAPABILITY_TIME |
                             LIBLIUI_AGENCY_CAPABILITY_RENDER;
        const std::string socket_path(socket);
        libliui_agency_server_desc server{};
        if (!socket_path.empty()) {
            server.struct_size =
                static_cast<std::uint32_t>(sizeof(server));
            server.socket_path = socket_path.c_str();
            server.grant = &grant;
            server.max_clients = 4;
            const bool want_ask = ask_on_hello ||
                (session_store && session_store->app_setting("agency_ask").value_or("0") == "1");
            if (want_ask) {
                server.flags |= LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO;
                agency_ask_on_hello_ = true;
            }
        }
        libliui_agency_host_desc description{};
        description.struct_size =
            static_cast<std::uint32_t>(sizeof(description));
        description.app_name = "景";
        description.app_version = "0.1";
        description.mode = LIBLIUI_AGENCY_MODE_LIVE;
        description.server =
            socket_path.empty() ? nullptr : &server;
        description.atspi_application_name =
            atspi_requested ? "libliui jing" : nullptr;
        libliui_agency_host *created = nullptr;
        if (libliui_agency_host_create(&description, &created) !=
                LIBLIUI_RESULT_OK ||
            created == nullptr) {
            return false;
        }
        host_ = created;
        world_ = libliui_agency_host_world(host_);
        if (world_ == nullptr) {
            libliui_agency_host_destroy(host_);
            host_ = nullptr;
            return false;
        }
        if (!socket_path.empty()) {
            (void)frame_snapshot.attach(world_);
            frame_snapshot.set_refresh([this] { request_frame(); });
        }
        static constexpr char kWishArgs[] =
            "{\"type\":\"object\",\"properties\":{\"text\":"
            "{\"type\":\"string\"}},\"required\":[\"text\"]}";
        static constexpr char kNoArgs[] = "{}";
        static constexpr char kIdArgs[] =
            "{\"type\":\"object\",\"properties\":{\"id\":"
            "{\"type\":\"string\"}},\"required\":[\"id\"]}";
        static constexpr char kEntryArgs[] =
            "{\"type\":\"object\",\"properties\":{\"entry_seq\":"
            "{\"type\":\"integer\"}},\"required\":[\"entry_seq\"]}";
        static constexpr char kSessionForkArgs[] =
            "{\"type\":\"object\",\"properties\":{"
            "\"session_id\":{\"type\":\"string\",\"description\":\"源会话 id（可选，缺省当前会话）\"},"
            "\"open\":{\"type\":\"boolean\",\"description\":\"是否在本窗口打开新分支（默认 true；后台静默分叉传 false）\"}}}";
        static constexpr char kSessionForkFromArgs[] =
            "{\"type\":\"object\",\"properties\":{"
            "\"entry_seq\":{\"type\":\"integer\"},"
            "\"session_id\":{\"type\":\"string\",\"description\":\"源会话 id（可选，缺省当前会话）\"},"
            "\"open\":{\"type\":\"boolean\",\"description\":\"是否在本窗口打开并预填输入框（默认 true；后台分叉传 false）\"}},"
            "\"required\":[\"entry_seq\"]}";
        static constexpr char kSessionWorkspaceArgs[] =
            "{\"type\":\"object\",\"properties\":{"
            "\"session_id\":{\"type\":\"string\",\"description\":\"目标会话 id（可选，缺省当前会话）\"},"
            "\"workspace_mode\":{\"type\":\"string\",\"description\":\"设为 worktree（隔离 git 工作区）或 shared（切回共享目录不删文件）\"},"
            "\"source_repo\":{\"type\":\"string\",\"description\":\"源 git 仓库路径（可选）\"},"
            "\"base_ref\":{\"type\":\"string\",\"description\":\"基准 ref（可选，默认 HEAD）\"},"
            "\"include_uncommitted\":{\"type\":\"boolean\",\"description\":\"是否把源未提交改动带入新 worktree（默认 false）\"},"
            "\"export_patch\":{\"type\":\"boolean\",\"description\":\"查询时导出 patch 文件路径（默认 false）\"},"
            "\"cleanup\":{\"type\":\"boolean\",\"description\":\"清理该会话 worktree（默认保护未提交改动）\"},"
            "\"force\":{\"type\":\"boolean\",\"description\":\"强制清理有未提交改动的 worktree（默认 false）\"}}}";
        static constexpr char kSearchArgs[] =
            "{\"type\":\"object\",\"properties\":{\"query\":"
            "{\"type\":\"string\"},\"session_id\":{\"type\":\"string\"},"
            "\"since\":{\"type\":\"string\"},"
            "\"until\":{\"type\":\"string\"},"
            "\"limit\":{\"type\":\"integer\"}}}";
        static constexpr char kReadArgs[] =
            "{\"type\":\"object\",\"properties\":{\"session_id\":"
            "{\"type\":\"string\"},\"after_seq\":{\"type\":\"integer\"},"
            "\"limit\":{\"type\":\"integer\"}},\"required\":[\"session_id\"]}";
        static constexpr char kArtifactArgs[] =
            "{\"type\":\"object\",\"properties\":{\"artifact_id\":"
            "{\"type\":\"string\"},\"offset\":{\"type\":\"integer\"},"
            "\"max_bytes\":{\"type\":\"integer\"}},\"required\":[\"artifact_id\"]}";
        static constexpr char kPermissionArgs[] =
            "{\"type\":\"object\",\"properties\":{\"mode\":"
            "{\"type\":\"string\",\"enum\":[\"read_only\","
            "\"workspace_write\",\"full_access\"]}},\"required\":[\"mode\"]}";
        static constexpr char kModelArgs[] =
            "{\"type\":\"object\",\"properties\":{\"model\":"
            "{\"type\":\"string\",\"description\":\"模型 id（如 deepseek-flash、"
            "deepseek-v4-pro 或 /models 目录中的模型，允许显式手填合法 id）\"},"
            "\"effort\":{\"type\":\"string\","
            "\"enum\":[\"none\",\"low\",\"high\",\"max\"]}},"
            "\"required\":[\"model\",\"effort\"]}";
        const libliui_agency_command_desc commands[] = {
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "wish.submit",
                .description = "Submit a wish to the Jing window",
                .arguments_json = kWishArgs,
                .example_json = "{\"text\":\"Hello\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "wish.cancel",
                .description = "Stop the current Jing turn",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "approval.allow",
                .description = "Allow the pending shell command",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "approval.allow_turn",
                .description =
                    "Allow the pending command and every later approval in this turn",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "approval.remember",
                .description =
                    "Allow the pending command and remember it for this session",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.new",
                .description = "Create a new conversation session",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.fork",
                .description = "Create a branch of a conversation (session_id optional; open=false branches in background without changing GUI view)",
                .arguments_json = kSessionForkArgs,
                .example_json = "{\"open\":false}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.fork_from",
                .description = "Branch before a historical user message (session_id selects source; open=false branches without changing GUI view or prefill)",
                .arguments_json = kSessionForkFromArgs,
                .example_json = "{\"entry_seq\":3,\"open\":false}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.workspace",
                .description = "Inspect or configure session workspace isolation (worktree/shared, patch export, safe cleanup)",
                .arguments_json = kSessionWorkspaceArgs,
                .example_json = "{\"workspace_mode\":\"worktree\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.list",
                .description = "List conversation sessions and current id",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.open",
                .description = "Open a prior conversation session",
                .arguments_json = kIdArgs,
                .example_json = "{\"id\":\"...\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.export",
                .description = "Export the current session as JSONL and HTML",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.search",
                .description = "Search local session events with FTS5",
                .arguments_json = kSearchArgs,
                .example_json = "{\"query\":\"...\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "session.read",
                .description = "Read session events by seq range",
                .arguments_json = kReadArgs,
                .example_json = "{\"session_id\":\"...\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "artifact.read",
                .description = "Read a local session artifact range",
                .arguments_json = kArtifactArgs,
                .example_json = "{\"artifact_id\":\"...\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "desktop.windows",
                .description =
                    "List KWin windows with logical geometry and scale",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "desktop.activate_window",
                .description = "Activate a KWin window by window_id",
                .arguments_json =
                    "{\"type\":\"object\",\"properties\":{"
                    "\"window_id\":{\"type\":\"string\"}},"
                    "\"required\":[\"window_id\"]}",
                .example_json = "{\"window_id\":\"{...}\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "approval.deny",
                .description = "Deny the pending shell command",
                .arguments_json = kNoArgs,
                .example_json = kNoArgs},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "permission.set",
                .description = "Set the Jing file permission mode",
                .arguments_json = kPermissionArgs,
                .example_json = "{\"mode\":\"workspace_write\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "usage.summary",
                .description = "Summarize usage_ledger tokens, timings and counts (optional filter object)",
                .arguments_json = "{\"type\":\"object\"}",
                .example_json = "{\"filter\":{}}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "usage.export",
                .description = "Export usage_ledger to .jsonl or .csv and reconcile totals with DB",
                .arguments_json = "{\"type\":\"object\",\"required\":[\"path\"]}",
                .example_json = "{\"path\":\"/tmp/usage.jsonl\",\"format\":\"jsonl\"}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "storage.reconcile",
                .description = "Reconcile online DB/blobs or a backup directory against its manifest",
                .arguments_json = "{\"type\":\"object\"}",
                .example_json = "{}"},
            libliui_agency_command_desc{
                .struct_size =
                    static_cast<std::uint32_t>(
                        sizeof(libliui_agency_command_desc)),
                .name = "model.set",
                .description = "Set the Jing model and reasoning effort",
                .arguments_json = kModelArgs,
                .example_json =
                    "{\"model\":\"deepseek-flash\",\"effort\":\"high\"}"},
        };
        for (const libliui_agency_command_desc &command : commands) {
            (void)libliui_agency_world_add_command(world_, &command);
        }
        std::uint64_t command_token = 0;
        (void)libliui_agency_world_add_command_result_handler(
            world_, &App::command_result, this, &command_token);
        std::uint64_t p3g_action_result_token = 0;
        (void)libliui_agency_world_add_action_result_handler(
            world_, &App::world_action_actor_result, this,
            &p3g_action_result_token);
        libliui_agency_world_set_action_handler(
            world_, &App::world_action, this);
        (void)libliui_agency_world_set_input_handler(
            world_, &App::input_event, this);
        (void)libliui_agency_world_set_desktop_observe_handler(
            world_, &App::desktop_observe_result, this);
        (void)libliui_agency_world_set_desktop_input_handler(
            world_, &App::desktop_input_event, this);
        if (atspi_requested &&
            !libliui_agency_host_atspi_available(host_)) {
            std::fprintf(stderr, "atspi unavailable: libliui jing\n");
        }
        published_entry_count_ = 0;
        world_dirty_ = true;
        sync_world();
        install_agency_event_loop();
        return true;
    }

std::string App::agent_window_result_json(AgentWindowResult result) const {
        if (result == AgentWindowResult::ok) {
            return nlohmann::json{
                {"ok", true},
                {"window", window_minimized_.load() ? "tray"
                                                    : "visible"}}
                .dump();
        }
        const char *error = "窗口操作失败";
        switch (result) {
        case AgentWindowResult::tray_unavailable:
            error = "系统托盘不可用";
            break;
        case AgentWindowResult::desktop_not_ready:
            error = "屏幕和键鼠控制尚未授权";
            break;
        case AgentWindowResult::window_unavailable:
            error = "窗口不可用";
            break;
        case AgentWindowResult::busy:
            error = "窗口操作正在进行";
            break;
        case AgentWindowResult::shutting_down:
            error = "景正在退出";
            break;
        case AgentWindowResult::timeout:
            error = "窗口操作超时";
            break;
        default:
            break;
        }
        return nlohmann::json{
            {"ok", false},
            {"error", error},
            {"window", window_minimized_.load() ? "tray"
                                                : "visible"}}
            .dump();
    }

AgentWindowResult App::request_agent_window_action(AgentWindowAction action) {
        if (shutting_down_.load()) {
            return AgentWindowResult::shutting_down;
        }
        int expected = static_cast<int>(AgentWindowAction::none);
        if (!window_action_request_.compare_exchange_strong(
                expected, static_cast<int>(action))) {
            return AgentWindowResult::busy;
        }
        window_action_result_.store(
            static_cast<int>(AgentWindowResult::pending));
        wake_ui();
        std::unique_lock lock(window_action_mutex_);
        const bool finished = window_action_cv_.wait_for(
            lock, std::chrono::seconds(5), [&] {
                return window_action_result_.load() !=
                           static_cast<int>(
                               AgentWindowResult::pending) ||
                       shutting_down_.load();
            });
        if (!finished) {
            int pending = static_cast<int>(action);
            (void)window_action_request_.compare_exchange_strong(
                pending, static_cast<int>(AgentWindowAction::none));
            return AgentWindowResult::timeout;
        }
        if (shutting_down_.load() &&
            window_action_result_.load() ==
                static_cast<int>(AgentWindowResult::pending)) {
            return AgentWindowResult::shutting_down;
        }
        return static_cast<AgentWindowResult>(
            window_action_result_.load());
    }

void App::process_agent_window_action() {
        const int raw_action =
            window_action_request_.exchange(
                static_cast<int>(AgentWindowAction::none));
        if (raw_action == static_cast<int>(AgentWindowAction::none)) {
            return;
        }
        const auto action = static_cast<AgentWindowAction>(raw_action);
        AgentWindowResult result = AgentWindowResult::ok;
        if (action == AgentWindowAction::hide) {
            if (!tray_available_.load()) {
                result = AgentWindowResult::tray_unavailable;
            } else if (desktop_public_state_.load() !=
                       static_cast<std::uint32_t>(
                           LIBLIUI_DESKTOP_SESSION_READY)) {
                result = AgentWindowResult::desktop_not_ready;
            } else if (window == nullptr) {
                result = AgentWindowResult::window_unavailable;
            } else {
                hide_window_to_tray(true);
            }
        } else if (action == AgentWindowAction::restore) {
            if (window == nullptr) {
                result = AgentWindowResult::window_unavailable;
            } else {
                restore_window_from_tray();
            }
        }
        window_action_result_.store(static_cast<int>(result));
        window_action_cv_.notify_all();
    }

libliui_result App::copy_result(const nlohmann::json &result, char **out_result_json) {
        const std::string text = result.dump();
        char *out =
            static_cast<char *>(std::malloc(text.size() + 1));
        if (out == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(out, text.c_str(), text.size() + 1);
        *out_result_json = out;
        return LIBLIUI_RESULT_OK;
    }

libliui_result LIBLIUI_CALL App::command_result(void *userdata, const char *name, const char *args_json, char **out_result_json,
                                     char **out_error_message) {
    (void)out_error_message;
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || name == nullptr ||
            out_result_json == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        *out_result_json = nullptr;
        try {
            nlohmann::json result = nlohmann::json::object();
            if (std::strcmp(name, "wish.submit") == 0) {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("text") ||
                    !args["text"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string text =
                    args["text"].get<std::string>();
                if (!has_non_space(text)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (!app->submit_wish(text)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["submitted"] = true;
                result["text"] = text;
            } else if (std::strcmp(name, "wish.cancel") == 0) {
                if (!app->cancel_current_turn()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["aborting"] = true;
            } else if (std::strcmp(name, "approval.allow") == 0 ||
                       std::strcmp(name, "approval.deny") == 0 ||
                       std::strcmp(name, "approval.allow_turn") == 0 ||
                       std::strcmp(name, "approval.remember") == 0) {
                if (app->approval_host_only_enabled()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (!app->approval_command_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const bool allow =
                    std::strcmp(name, "approval.deny") != 0;
                const bool for_turn =
                    std::strcmp(name, "approval.allow_turn") == 0;
                const bool remember =
                    std::strcmp(name, "approval.remember") == 0;
                const std::string actor = app->current_lap_actor();
                const std::string cmd_text =
                    app->approval_command_.value_or("");
                app->resolve_approval(allow, for_turn, remember, actor);
                app->sync_world();
                nlohmann::json trusted_arr = nlohmann::json::array();
                {
                    std::lock_guard<std::mutex> lk(app->approval_mutex_);
                    for (const auto &tc : app->trusted_approval_commands_) {
                        trusted_arr.push_back(tc);
                    }
                }
                const std::string scope = !allow ? "deny"
                    : (for_turn ? "turn" : (remember ? "session" : "once"));
                const std::string scope_desc =
                    !allow ? "拒绝当前命令（无放权覆盖）"
                    : (for_turn ? "允许当前命令并自动放行本回合后续所有审批命令"
                    : (remember ? "允许当前命令，并在本会话后续自动放行相同命令文本"
                                : "仅允许当前这一条命令，不影响后续审批"));
                result["resolved"] = true;
                result["allowed"] = allow;
                result["for_turn"] = for_turn;
                result["remember"] = remember;
                result["actor"] = actor;
                result["answered_by"] = actor;
                result["delegated"] = (actor != "human_ui");
                result["scope"] = scope;
                result["scope_description"] = scope_desc;
                result["coverage"] = {
                    {"mode", scope},
                    {"current_command", cmd_text},
                    {"all_subsequent_commands_in_turn", allow && for_turn},
                    {"remembered_command_for_session",
                     (allow && remember) ? nlohmann::json(cmd_text)
                                         : nlohmann::json(nullptr)},
                    {"trusted_commands_for_session", trusted_arr},
                    {"delegated_external", actor != "human_ui"},
                    {"summary", scope_desc}};
            } else if (std::strcmp(name, "permission.set") == 0) {
                if (app->busy_ || !app->agent || !app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("mode") ||
                    !args["mode"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const auto mode = jing::parse_permission_mode(
                    args["mode"].get<std::string>());
                if (!mode) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string prev_mode = std::string(jing::permission_mode_key(app->agent->permission_mode()));
                const std::string actor = app->current_lap_actor();
                app->select_permission_mode(*mode, actor);
                if (app->agent->permission_mode() != *mode) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["mode"] =
                    std::string(jing::permission_mode_key(*mode));
                result["previous_mode"] = prev_mode;
                result["actor"] = actor;
            } else if (std::strcmp(name, "model.set") == 0) {
                if (app->busy_ || !app->agent || !app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("model") ||
                    !args["model"].is_string() ||
                    !args.contains("effort") ||
                    !args["effort"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string model =
                    args["model"].get<std::string>();
                const std::string effort =
                    args["effort"].get<std::string>();
                const bool known_model = jing::is_valid_model_id(model);
                const bool known_effort = std::any_of(
                    kReasoningEfforts.begin(),
                    kReasoningEfforts.end(),
                    [&](std::string_view item) {
                        return item == effort;
                    });
                if (!known_model || !known_effort) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string actor = app->current_lap_actor();
                app->select_model_settings(model, effort, actor);
                if (app->agent->model() != model ||
                    app->agent->reasoning_effort() != effort) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["model"] = model;
                result["effort"] = effort;
                result["actor"] = actor;
            } else if (std::strcmp(name, "session.new") == 0) {
                if (!app->new_conversation()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["id"] = app->session_store->current_id();
                result["title"] = app->session_store->current_title();
            } else if (std::strcmp(name, "session.list") == 0) {
                if (!app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                nlohmann::json sessions = nlohmann::json::array();
                const auto session_snapshot =
                    app->session_store->sessions_snapshot();
                for (const jing::SessionSummary &summary :
                     *session_snapshot) {
                    nlohmann::json item = nlohmann::json::object();
                    item["id"] = summary.id;
                    item["title"] = summary.title;
                    item["created_at"] = summary.created_at;
                    item["updated_at"] = summary.updated_at;
                    item["entry_count"] = summary.entry_count;
                    item["parent_id"] = summary.parent_id;
                    item["archived"] = summary.archived;
                    sessions.push_back(std::move(item));
                }
                result["sessions"] = std::move(sessions);
                result["current"] = app->session_store->current_id();
            } else if (std::strcmp(name, "session.fork") == 0 ||
                       std::strcmp(name, "session.fork_from") == 0) {
                const bool is_from = (std::strcmp(name, "session.fork_from") == 0);
                if (!app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                nlohmann::json args = nlohmann::json::object();
                if (args_json != nullptr && *args_json != '\0') {
                    try { args = nlohmann::json::parse(args_json); }
                    catch (...) { return LIBLIUI_RESULT_INVALID_ARGUMENT; }
                }
                if (!args.is_object()) return LIBLIUI_RESULT_INVALID_ARGUMENT;
                std::string src_sid = app->session_store->current_id();
                if (args.contains("session_id")) {
                    if (!args["session_id"].is_string() ||
                        args["session_id"].get<std::string>().empty()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    src_sid = args["session_id"].get<std::string>();
                }
                // LAP 驱动本窗口：默认保持原行为打开分支并预填 prefill；Agent 后台分叉可显式传 open:false。
                bool open_new = true;
                if (args.contains("open")) {
                    if (!args["open"].is_boolean()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    open_new = args["open"].get<bool>();
                }
                std::optional<std::uint64_t> entry_seq_opt;
                if (is_from) {
                    if (!args.contains("entry_seq") ||
                        !args["entry_seq"].is_number_integer() ||
                        args["entry_seq"].get<std::int64_t>() <= 0) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    entry_seq_opt = static_cast<std::uint64_t>(
                        args["entry_seq"].get<std::int64_t>());
                }
                std::string new_id, prefill;
                if (!app->fork_session_command(src_sid, entry_seq_opt, open_new,
                                               new_id, prefill)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                std::string new_title = app->session_store->current_title();
                for (const auto &s : app->session_store->sessions()) {
                    if (s.id == new_id) { new_title = s.title; break; }
                }
                result["id"] = new_id;
                result["title"] = new_title;
                result["source_session_id"] = src_sid;
                result["open"] = open_new;
                if (is_from) result["prefill"] = prefill;
                        } else if (std::strcmp(name, "session.workspace") == 0) {
                if (!app->session_store) return LIBLIUI_RESULT_INVALID_STATE;
                nlohmann::json args = nlohmann::json::object();
                if (args_json != nullptr && *args_json != '\0') {
                    try { args = nlohmann::json::parse(args_json); }
                    catch (...) { return LIBLIUI_RESULT_INVALID_ARGUMENT; }
                }
                if (!args.is_object()) return LIBLIUI_RESULT_INVALID_ARGUMENT;
                std::string ws_sid = app->session_store->current_id();
                if (args.contains("session_id")) {
                    if (!args["session_id"].is_string() || args["session_id"].get<std::string>().empty()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    ws_sid = args["session_id"].get<std::string>();
                }
                const bool cleanup_req = args.value("cleanup", false);
                const bool force_req = args.value("force", false);
                const std::string mode_req = args.value("workspace_mode", std::string{});
                const bool is_mutation = cleanup_req || !mode_req.empty();
                if (is_mutation && app->busy_ && ws_sid == app->session_store->current_id()) {
                    result = nlohmann::json{{"ok", false}, {"error", "当前视图会话任务运行中，完成后再变更工作区"}};
                } else {
                    WorkspaceOpResult op;
                    if (cleanup_req) {
                        op = session_workspace_cleanup(*app->session_store, ws_sid, force_req);
                    } else if (!mode_req.empty()) {
                        if (mode_req == "worktree") {
                            std::vector<std::string> env_links;
                            if (args.contains("env_links") && args["env_links"].is_array()) {
                                for (const auto &el : args["env_links"]) {
                                    if (el.is_string()) env_links.push_back(el.get<std::string>());
                                }
                            }
                            op = session_workspace_enable_worktree(
                                *app->session_store, ws_sid,
                                args.contains("source_repo") && args["source_repo"].is_string()
                                    ? std::optional<std::string>(args["source_repo"].get<std::string>()) : std::nullopt,
                                args.contains("base_ref") && args["base_ref"].is_string()
                                    ? std::optional<std::string>(args["base_ref"].get<std::string>()) : std::nullopt,
                                args.value("include_uncommitted", false), env_links);
                        } else if (mode_req == "shared") {
                            op = session_workspace_set_shared(
                                *app->session_store, ws_sid,
                                args.contains("workspace_root") && args["workspace_root"].is_string()
                                    ? std::optional<std::string>(args["workspace_root"].get<std::string>()) : std::nullopt);
                        } else {
                            return LIBLIUI_RESULT_INVALID_ARGUMENT;
                        }
                    } else {
                        op = session_workspace_info(*app->session_store, ws_sid,
                                                    args.value("export_patch", false));
                    }
                    if (is_mutation) {
                        const std::string latest_root = app->session_store->app_setting("workspace_root:" + ws_sid).value_or("");
                        if (!latest_root.empty()) {
                            app->update_session_workspace_root(ws_sid, latest_root);
                        }
                        if (app->world_) app->sync_world();
                    }
                    result = op.data;
                    result["ok"] = op.ok;
                    if (!op.ok) result["error"] = op.error;
                }
            } else if (std::strcmp(name, "session.export") == 0) {
                std::string jsonl_path;
                std::string html_path;
                if (!app->export_conversation(&jsonl_path,
                                              &html_path)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["jsonl"] = jsonl_path;
                result["html"] = html_path;
            } else if (std::strcmp(name, "usage.summary") == 0) {
                const nlohmann::json args = nlohmann::json::parse(args_json != nullptr ? args_json : "{}");
                if (!app->session_store) return LIBLIUI_RESULT_INVALID_STATE;
                const auto filter = args.is_object() ? args.value("filter", nlohmann::json::object()) : nlohmann::json::object();
                result = app->session_store->usage_ledger_summary(filter);
            } else if (std::strcmp(name, "usage.export") == 0) {
                const nlohmann::json args = nlohmann::json::parse(args_json != nullptr ? args_json : "{}");
                if (!app->session_store || !args.is_object() || !args.contains("path") || !args["path"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string fmt = args.value("format", std::string{"jsonl"});
                const auto filter = args.value("filter", nlohmann::json::object());
                result = app->session_store->usage_ledger_export(args["path"].get<std::string>(), fmt, filter);
            } else if (std::strcmp(name, "storage.reconcile") == 0) {
                const nlohmann::json args = nlohmann::json::parse(args_json != nullptr ? args_json : "{}");
                if (!app->session_store) return LIBLIUI_RESULT_INVALID_STATE;
                const std::string bpath = args.is_object() ? args.value("backup_path", std::string{}) : std::string{};
                if (!bpath.empty()) result = jing::reconcile_state_backup(bpath);
                else result = app->session_store->reconcile_storage_integrity();
            } else if (std::strcmp(name, "session.open") == 0) {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("id") ||
                    !args["id"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (!app->open_conversation(
                        args["id"].get<std::string>())) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                result["id"] = app->session_store->current_id();
                result["title"] = app->session_store->current_title();
            } else if (std::strcmp(name, "session.search") == 0) {
                if (!app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::string query;
                if (args.contains("query")) {
                    if (!args["query"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    query = args["query"].get<std::string>();
                }
                std::optional<std::string_view> scope;
                if (args.contains("session_id")) {
                    if (!args["session_id"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const std::string &value =
                        args["session_id"].get_ref<const std::string &>();
                    if (!value.empty()) {
                        scope = value;
                    }
                }
                std::int64_t since_ms = 0;
                std::int64_t until_ms = 0;
                const auto read_world_time =
                    [&](const char *name_key, bool end_of_range,
                        std::int64_t &out) -> bool {
                    if (!args.contains(name_key)) {
                        return true;
                    }
                    const nlohmann::json &value = args[name_key];
                    if (value.is_number_integer()) {
                        const auto number = value.get<std::int64_t>();
                        if (number < 0) {
                            return false;
                        }
                        out = number;
                        return true;
                    }
                    if (!value.is_string()) {
                        return false;
                    }
                    const auto parsed_time = jing::parse_session_time(
                        value.get<std::string>(), end_of_range);
                    if (!parsed_time) {
                        return false;
                    }
                    out = *parsed_time;
                    return true;
                };
                if (!read_world_time("since", false, since_ms) ||
                    !read_world_time("until", true, until_ms) ||
                    (since_ms > 0 && until_ms > 0 &&
                     since_ms > until_ms)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (query.empty() && since_ms == 0 && until_ms == 0) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::size_t limit = 20;
                if (args.contains("limit")) {
                    if (!args["limit"].is_number_integer()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const auto value = args["limit"].get<std::int64_t>();
                    if (value < 1 || value > 100) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    limit = static_cast<std::size_t>(value);
                }
                result = nlohmann::json::parse(
                    jing::session_search_json(*app->session_store, query,
                                              scope, limit, since_ms,
                                              until_ms));
            } else if (std::strcmp(name, "session.read") == 0) {
                if (!app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("session_id") ||
                    !args["session_id"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::uint64_t after_seq = 0;
                if (args.contains("after_seq")) {
                    if (!args["after_seq"].is_number_integer() ||
                        args["after_seq"].get<std::int64_t>() < 0) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    after_seq = args["after_seq"].get<std::uint64_t>();
                }
                std::size_t limit = 50;
                if (args.contains("limit")) {
                    if (!args["limit"].is_number_integer()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const auto value = args["limit"].get<std::int64_t>();
                    if (value < 1 || value > 200) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    limit = static_cast<std::size_t>(value);
                }
                result = nlohmann::json::parse(
                    jing::session_read_json(
                        *app->session_store,
                        args["session_id"].get<std::string>(), after_seq,
                        limit));
                if (result.is_object() && app->session_store &&
                    args["session_id"].get<std::string>() ==
                        app->session_store->current_id()) {
                    result["live_assistant_preview"] = app->live_assistant_;
                }
            } else if (std::strcmp(name, "artifact.read") == 0) {
                if (!app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() ||
                    !args.contains("artifact_id") ||
                    !args["artifact_id"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::uint64_t offset = 0;
                if (args.contains("offset")) {
                    if (!args["offset"].is_number_integer() ||
                        args["offset"].get<std::int64_t>() < 0) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    offset = args["offset"].get<std::uint64_t>();
                }
                std::uint64_t max_bytes = 1048576;
                if (args.contains("max_bytes")) {
                    if (!args["max_bytes"].is_number_integer() ||
                        args["max_bytes"].get<std::int64_t>() < 0) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    max_bytes = args["max_bytes"].get<std::uint64_t>();
                    if (max_bytes > 16u * 1024u * 1024u) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                max_bytes = std::min<std::uint64_t>(max_bytes, 600u * 1024u);
                result = nlohmann::json::parse(
                    jing::artifact_read_json(
                        *app->session_store,
                        args["artifact_id"].get<std::string>(), offset,
                        max_bytes));
            } else if (std::strcmp(name, "desktop.windows") == 0) {
                char *json = nullptr;
                const libliui_result value =
                    libliui_desktop_windows_json(&json);
                if (value != LIBLIUI_RESULT_OK || json == nullptr) {
                    libliui_desktop_string_free(json);
                    return value == LIBLIUI_RESULT_OK
                               ? LIBLIUI_RESULT_INTERNAL
                               : value;
                }
                result = nlohmann::json::parse(json);
                libliui_desktop_string_free(json);
            } else if (std::strcmp(name,
                                   "desktop.activate_window") == 0) {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() ||
                    !args.contains("window_id") ||
                    !args["window_id"].is_string() ||
                    args["window_id"].get<std::string>().empty()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                char *json = nullptr;
                const libliui_result value =
                    libliui_desktop_activate_window_json(
                        args["window_id"].get<std::string>().c_str(),
                        &json);
                if (value != LIBLIUI_RESULT_OK || json == nullptr) {
                    libliui_desktop_string_free(json);
                    return value == LIBLIUI_RESULT_OK
                               ? LIBLIUI_RESULT_INTERNAL
                               : value;
                }
                result = nlohmann::json::parse(json);
                libliui_desktop_string_free(json);
            } else {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            app->sync_world();
            return copy_result(result, out_result_json);
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }

libliui_result LIBLIUI_CALL App::world_action_actor_result(
        void *userdata, const char *node, const char *action,
        const char *, char **out_result_json,
        char **out_error_message) {
    (void)action;
    if (out_error_message != nullptr) *out_error_message = nullptr;
    auto *app = static_cast<App *>(userdata);
    if (app == nullptr || node == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    const std::string_view nv(node);
    const std::string actor = app->current_lap_actor();

    auto make_json_result = [&](const nlohmann::json &j) -> libliui_result {
        app->request_frame();
        app->sync_world();
        return copy_result(j, out_result_json);
    };

    if (nv == "jing.approval.allow" || nv == "jing.approval.allow_turn" ||
        nv == "jing.approval.remember" || nv == "jing.approval.deny") {
        if (app->approval_host_only_enabled()) return LIBLIUI_RESULT_INVALID_STATE;
        if (!app->approval_command_) return LIBLIUI_RESULT_INVALID_STATE;
        const bool allow = (nv != "jing.approval.deny");
        const bool for_turn = (nv == "jing.approval.allow_turn");
        const bool remember = (nv == "jing.approval.remember");
        const std::string cmd_text = app->approval_command_.value_or("");
        app->resolve_approval(allow, for_turn, remember, actor);
        nlohmann::json trusted_arr = nlohmann::json::array();
        {
            std::lock_guard<std::mutex> lk(app->approval_mutex_);
            for (const auto &tc : app->trusted_approval_commands_) {
                trusted_arr.push_back(tc);
            }
        }
        const std::string scope = !allow ? "deny"
            : (for_turn ? "turn" : (remember ? "session" : "once"));
        const std::string scope_desc =
            !allow ? "拒绝当前命令（无放权覆盖）"
            : (for_turn ? "允许当前命令并自动放行本回合后续所有审批命令"
            : (remember ? "允许当前命令，并在本会话后续自动放行相同命令文本"
                        : "仅允许当前这一条命令，不影响后续审批"));
        return make_json_result({
            {"resolved", true}, {"allowed", allow}, {"for_turn", for_turn},
            {"remember", remember}, {"actor", actor}, {"answered_by", actor},
            {"delegated", actor != "human_ui"}, {"scope", scope},
            {"scope_description", scope_desc},
            {"coverage", {
                {"mode", scope}, {"current_command", cmd_text},
                {"all_subsequent_commands_in_turn", allow && for_turn},
                {"remembered_command_for_session",
                 (allow && remember) ? nlohmann::json(cmd_text) : nlohmann::json(nullptr)},
                {"trusted_commands_for_session", trusted_arr},
                {"summary", scope_desc}}}});
    }
    if (nv.rfind("jing.permission.", 0) == 0) {
        if (app->busy_ || !app->agent) return LIBLIUI_RESULT_INVALID_STATE;
        const auto mode = jing::parse_permission_mode(std::string(nv.substr(std::string_view("jing.permission.").size())));
        if (!mode) return LIBLIUI_RESULT_INVALID_ARGUMENT;
        const std::string prev = std::string(jing::permission_mode_key(app->agent->permission_mode()));
        app->select_permission_mode(*mode, actor);
        if (app->agent->permission_mode() != *mode) return LIBLIUI_RESULT_INVALID_STATE;
        return make_json_result({
            {"mode", std::string(jing::permission_mode_key(*mode))},
            {"previous_mode", prev}, {"actor", actor}});
    }
    if (nv.rfind("jing.model_option.", 0) == 0) {
        if (app->busy_ || !app->agent) return LIBLIUI_RESULT_INVALID_STATE;
        const std::string model(nv.substr(std::string_view("jing.model_option.").size()));
        if (!jing::is_valid_model_id(model)) return LIBLIUI_RESULT_INVALID_ARGUMENT;
        const std::string effort = app->agent->reasoning_effort();
        app->select_model_settings(model, effort, actor);
        if (app->agent->model() != model) return LIBLIUI_RESULT_INVALID_STATE;
        return make_json_result({{"model", model}, {"effort", effort}, {"actor", actor}});
    }
    return LIBLIUI_RESULT_UNSUPPORTED;
}

libliui_result LIBLIUI_CALL App::world_action(void *userdata, const char *node, const char *action, const char *args_json) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || node == nullptr || action == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::string_view node_view(node);
        const std::string_view action_view(action);
        const auto finish = [&]() {
            app->request_frame();
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        };
        if (node_view == "jing.window") {
            if (action_view == "hide_to_tray") {
                if (app->tray_ == nullptr) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->hide_window_to_tray(false);
                return finish();
            }
            if (action_view == "restore_from_tray") {
                app->restore_window_from_tray();
                return finish();
            }
        }
        if (action_view == "invoke") {
            if (node_view.starts_with("jing.message.")) {
                const std::string_view digits = node_view.substr(
                    std::string_view("jing.message.").size());
                std::uint64_t msg_id = 0;
                const auto parsed = std::from_chars(
                    digits.data(), digits.data() + digits.size(), msg_id);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != digits.data() + digits.size() ||
                    msg_id == 0 || !app->toggle_process_fold(msg_id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.new_chat") {
                if (!app->new_conversation()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.background.")) {
                const std::string id(
                    node_view.substr(std::string_view("jing.background.")
                                         .size()));
                if (id.empty() || !app->open_conversation(id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.fork") {
                if (!app->fork_conversation()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.welcome.starter.")) {
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.welcome.starter.").size());
                if (action_view == "invoke" && suffix.size() == 1 &&
                    suffix[0] >= '0' && suffix[0] <= '2') {
                    app->apply_welcome_starter(suffix[0] - '0');
                    return finish();
                }
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (node_view.starts_with("jing.terminal.expand.")) {
                const std::string key(node_view.substr(
                    std::string_view("jing.terminal.expand.").size()));
                if (key.empty()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->toggle_terminal_expanded(key);
                return finish();
            }
            if (node_view == "jing.export") {
                if (!app->export_conversation()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.send") {
                if (app->busy_) {
                    (void)app->cancel_current_turn();
                    return finish();
                }
                if (!has_non_space(app->input_text())) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->send_wish();
                return finish();
            }
            if (node_view == "jing.desktop_control") {
                if (app->desktop_control_opening()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->toggle_desktop_control();
                return finish();
            }
            if (node_view == "jing.approval.expand" ||
                node_view == "jing.approval.copy") {
                if (!app->approval_command_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (node_view == "jing.approval.expand") {
                    set_approval_expanded(!approval_expanded_state());
                } else {
                    if (app->window != nullptr) {
                        (void)app->window->copy_text(*app->approval_command_);
                    }
                    app->status = "已复制完整命令";
                    app->push_toast("已复制完整命令", "copy", false);
                }
                return finish();
            }
            if (node_view == "jing.approval.allow" ||
                node_view == "jing.approval.allow_turn" ||
                node_view == "jing.approval.remember" ||
                node_view == "jing.approval.deny") {
                if (!app->approval_command_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const bool allow = node_view != "jing.approval.deny";
                const bool for_turn =
                    node_view == "jing.approval.allow_turn";
                const bool remember =
                    node_view == "jing.approval.remember";
                app->resolve_approval(allow, for_turn, remember, app->current_lap_actor());
                return finish();
            }
            if (node_view == "jing.agency_auth.allow" ||
                node_view == "jing.agency_auth.deny") {
                const bool allow_conn = (node_view == "jing.agency_auth.allow");
                if (!app->agency_auth_queue_.empty()) {
                    app->decide_agency_hello(app->agency_auth_queue_.front().request_id, allow_conn);
                }
                return finish();
            }
            if (node_view == "jing.question.skip") {
                if (!app->pending_question_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->resolve_question(true, 0);
                return finish();
            }
            if (node_view.starts_with("jing.question.option.")) {
                if (!app->pending_question_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix =
                    node_view.substr(
                        std::string_view("jing.question.option.")
                            .size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(),
                    index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->pending_question_->options.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->resolve_question(false, index);
                return finish();
            }
            if (node_view == "jing.question.submit") {
                if (!app->pending_question_ ||
                    !app->pending_question_->allow_free_text ||
                    !app->question_edit_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                std::string text =
                    trim_copy(app->question_edit_->text());
                if (text.empty()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->resolve_question(
                    false, app->pending_question_->options.size(),
                    std::move(text));
                return finish();
            }
            if (node_view == "jing.session_menu.toggle") {
                if (!app->session_context_menu_open_ ||
                    !app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string id = app->session_context_menu_id_;
                const bool archived =
                    app->session_context_menu_archived_;
                app->session_context_menu_open_ = false;
                if (!app->archive_conversation(id, !archived)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.session_menu.rename") {
                if (!app->session_context_menu_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string id = app->session_context_menu_id_;
                app->session_context_menu_open_ = false;
                app->open_rename_session_dialog(id);
                return finish();
            }
            if (node_view == "jing.session_menu.export" ||
                node_view == "jing.session_menu.fork") {
                if (!app->session_context_menu_open_ || !app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string target_id = app->session_context_menu_id_;
                app->session_context_menu_open_ = false;
                if (!target_id.empty() &&
                    app->session_store->current_id() != target_id) {
                    if (!app->open_conversation(target_id)) {
                        return LIBLIUI_RESULT_INVALID_STATE;
                    }
                }
                const bool ok = node_view == "jing.session_menu.fork"
                    ? app->fork_conversation()
                    : app->export_conversation();
                if (!ok) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.session_menu.delete") {
                if (!app->session_context_menu_open_ ||
                    !app->session_context_menu_archived_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (!app->request_delete_archived_session(
                        app->session_context_menu_id_)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }

            if (node_view == "jing.archive") {
                app->archive_panel_open_ = !app->archive_panel_open_;
                if (app->archive_panel_open_) {
                    app->archive_scroll_ = 0;
                    app->refresh_archive_snapshot();
                    app->operations_panel_open_ = false;
                    app->memory_panel_open_ = false;
                    app->account_panel_open_ = false;
                    app->jobs_panel_open_ = false;
                    app->model_menu_open_ = false;
                    app->permission_menu_open_ = false;
                }
                return finish();
            }
            if (node_view == "jing.archive.close") {
                if (!app->archive_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->archive_panel_open_ = false;
                return finish();
            }
            if (node_view.starts_with("jing.archive.open.")) {
                if (!app->archive_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.archive.open.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(), index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->archive_sessions_snapshot_.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string id =
                    app->archive_sessions_snapshot_[index].id;
                if (!app->open_conversation(id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->archive_panel_open_ = false;
                app->status = "已打开归档会话";
                return finish();
            }
            if (node_view == "jing.operations") {
                app->operations_panel_open_ =
                    !app->operations_panel_open_;
                if (app->operations_panel_open_) {
                    app->operations_scroll_ = 0;
                    app->refresh_operations_snapshot();
                    app->archive_panel_open_ = false;
                    app->memory_panel_open_ = false;
                    app->account_panel_open_ = false;
                    app->jobs_panel_open_ = false;
                    app->model_menu_open_ = false;
                    app->permission_menu_open_ = false;
                }
                return finish();
            }
            if (node_view == "jing.operations.close") {
                if (!app->operations_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->operations_panel_open_ = false;
                return finish();
            }
            if (node_view.starts_with("jing.operations.replay.")) {
                if (!app->operations_panel_open_ || !app->agent) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.operations.replay.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(), index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->operations_snapshot_.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const jing::Operation &operation =
                    app->operations_snapshot_[index];
                if (operation.tool != "shell" ||
                    !jing::shell_command_read_only(operation.command)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->status = "重放只读命令: " + ellipsize_utf8(
                    app->agent->replay_read_only_command(
                        operation.command), 100);
                return finish();
            }
            if (node_view == "jing.memory") {
                app->memory_panel_open_ = !app->memory_panel_open_;
                if (app->memory_panel_open_) {
                    app->memory_notes_scroll_ = 0;
                    app->memory_todos_scroll_ = 0;
                    app->refresh_memory_snapshot();
                    app->operations_panel_open_ = false;
                    app->archive_panel_open_ = false;
                    app->account_panel_open_ = false;
                    app->jobs_panel_open_ = false;
                    app->model_menu_open_ = false;
                    app->permission_menu_open_ = false;
                }
                return finish();
            }
            if (node_view == "jing.memory.close") {
                if (!app->memory_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->memory_panel_open_ = false;
                return finish();
            }
            if (node_view.starts_with("jing.memory.delete.")) {
                if (!app->memory_panel_open_ || !app->session_store) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.memory.delete.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(), index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->memory_notes_snapshot_.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::uint64_t deleted_id =
                    app->memory_notes_snapshot_[index].id;
                if (!app->session_store->delete_memory_note(deleted_id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->refresh_memory_snapshot();
                app->status = "已删除记忆笔记 #" +
                              std::to_string(deleted_id);
                return finish();
            }
            if (node_view.starts_with("jing.todo.toggle.")) {
                if (!app->memory_panel_open_ || !app->session_store ||
                    !app->session_store->has_current()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.todo.toggle.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(), index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->todo_snapshot_.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                std::vector<jing::SessionTodoItem> todos =
                    app->todo_snapshot_;
                todos[index].status =
                    todos[index].status == "completed"
                        ? "pending" : "completed";
                if (!app->session_store->set_session_todos(
                        app->session_store->current_id(), todos)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->refresh_memory_snapshot();
                app->status = "已更新待办状态";
                return finish();
            }
            if (node_view == "jing.jobs") {
                if (app->jobs_row_count() == 0 &&
                    !app->jobs_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->jobs_panel_open_ = !app->jobs_panel_open_;
                if (app->jobs_panel_open_) {
                    app->jobs_scroll_ = 0;
                    app->memory_panel_open_ = false;
                    app->operations_panel_open_ = false;
                    app->archive_panel_open_ = false;
                    app->model_menu_open_ = false;
                    app->permission_menu_open_ = false;
                    app->session_context_menu_open_ = false;
                }
                return finish();
            }
            if (node_view == "jing.jobs.close") {
                if (!app->jobs_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->jobs_panel_open_ = false;
                return finish();
            }
            if (node_view == "jing.right.collapse") {
                app->toggle_right_panel_collapsed();
                return finish();
            }
            if (node_view.starts_with("jing.terminal.stop.")) {
                const std::string job_id = std::string(node_view.substr(
                    std::string_view("jing.terminal.stop.").size()));
                if (job_id.empty() || !app->agent) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (!app->agent->request_stop_job(job_id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->status = "已请求停止后台任务";
                app->refresh_jobs_snapshot();
                return finish();
            }
            if (node_view.starts_with("jing.jobs.stop.")) {
                if (!app->jobs_panel_open_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string_view suffix =
                    node_view.substr(
                        std::string_view("jing.jobs.stop.").size());
                std::size_t index = 0;
                const auto parsed = std::from_chars(
                    suffix.data(), suffix.data() + suffix.size(),
                    index);
                if (parsed.ec != std::errc() ||
                    parsed.ptr != suffix.data() + suffix.size() ||
                    index >= app->jobs_row_count()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (index < app->jobs_snapshot_.size()) {
                    if (!app->agent ||
                        app->jobs_snapshot_[index].finished) {
                        return LIBLIUI_RESULT_INVALID_STATE;
                    }
                    if (!app->jobs_snapshot_[index].stop_requested) {
                        (void)app->agent->request_stop_job(
                            app->jobs_snapshot_[index].id);
                        app->status = "已请求停止后台任务";
                    }
                } else {
                    const jing::JobInfo &job =
                        app->backup_jobs_snapshot_[
                            index - app->jobs_snapshot_.size()];
                    const bool active =
                        job.status == "queued" ||
                        job.status == "running";
                    if (!active || !app->backup_jobs) {
                        return LIBLIUI_RESULT_INVALID_STATE;
                    }
                    (void)app->backup_jobs->cancel(job.id);
                    app->status = "正在取消 " + job.id;
                }
                return finish();
            }
            if (node_view == "jing.goal.toggle") {
                if (!app->goal_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->toggle_goal();
                return finish();
            }
            if (node_view == "jing.goal.clear") {
                if (!app->goal_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                app->clear_goal();
                return finish();
            }
            if (node_view == "jing.stop") {
                if (!app->cancel_current_turn()) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view == "jing.settings") {
                g_settings_content_scroll = 0.0f;
                app->account_panel_open_ = true;
                app->memory_panel_open_ = false;
                app->operations_panel_open_ = false;
                app->archive_panel_open_ = false;
                app->model_menu_open_ = false;
                app->permission_menu_open_ = false;
                return finish();
            }
            if (node_view == "jing.permission") {
                app->reset_overlay_menu_keyboard_state();
                app->permission_menu_open_ =
                    !app->permission_menu_open_;
                app->model_menu_open_ = false;
                return finish();
            }
            if (node_view == "jing.model") {
                app->reset_overlay_menu_keyboard_state();
                app->model_menu_open_ = !app->model_menu_open_;
                app->permission_menu_open_ = false;
                return finish();
            }
            if (node_view.starts_with("jing.session.")) {
                const std::string_view id =
                    node_view.substr(std::string_view("jing.session.").size());
                if (id.empty()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (app->session_store &&
                    id == app->session_store->current_id()) {
                    return finish();
                }
                if (!app->open_conversation(id)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.search_result.")) {
                const std::string_view suffix = node_view.substr(
                    std::string_view("jing.search_result.").size());
                const std::size_t dot = suffix.rfind('.');
                if (dot == std::string_view::npos || dot == 0 ||
                    dot + 1 >= suffix.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string session_id(suffix.substr(0, dot));
                const std::string seq_text(suffix.substr(dot + 1));
                std::size_t consumed = 0;
                unsigned long long seq = 0;
                try {
                    seq = std::stoull(seq_text, &consumed);
                } catch (...) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (consumed != seq_text.size()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                for (std::size_t index = 0;
                     index < app->search_hits_.size(); ++index) {
                    const jing::SessionSearchHit &hit =
                        app->search_hits_[index];
                    if (hit.session_id == session_id &&
                        hit.seq == static_cast<std::uint64_t>(seq)) {
                        if (!app->open_search_hit(index)) {
                            return LIBLIUI_RESULT_INVALID_STATE;
                        }
                        return finish();
                    }
                }
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            if (node_view.starts_with("jing.permission.")) {
                if (app->busy_) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string suffix(
                    node_view.substr(
                        std::string_view("jing.permission.").size()));
                const auto mode = jing::parse_permission_mode(suffix);
                if (!mode) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->select_permission_mode(*mode, app->current_lap_actor());
                if (!app->agent ||
                    app->agent->permission_mode() != *mode) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.model_option.")) {
                if (app->busy_ || !app->agent) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string model(
                    node_view.substr(
                        std::string_view("jing.model_option.").size()));
                if (!jing::is_valid_model_id(model)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string effort =
                    app->agent->reasoning_effort();
                app->select_model_settings(model, effort, app->current_lap_actor());
                if (app->agent->model() != model) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.effort_option.")) {
                if (app->busy_ || !app->agent) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const std::string effort(
                    node_view.substr(
                        std::string_view("jing.effort_option.").size()));
                const auto known = std::any_of(
                    kReasoningEfforts.begin(),
                    kReasoningEfforts.end(),
                    [&](std::string_view item) {
                        return item == effort;
                    });
                if (!known) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string model = app->agent->model();
                app->select_model_settings(model, effort, app->current_lap_actor());
                if (app->agent->reasoning_effort() != effort) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
            if (node_view.starts_with("jing.settings.tab.")) {
                const std::string_view key = node_view.substr(
                    std::string_view("jing.settings.tab.").size());
                SettingsTab tab = SettingsTab::account;
                if (!settings_tab_from_key(key, tab)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->set_settings_tab(tab);
                return finish();
            }
            if (node_view == "jing.confirm_dialog.ok") {
                app->confirm_active_confirm_dialog();
                return finish();
            }
            if (node_view == "jing.confirm_dialog.cancel") {
                app->close_active_confirm_dialog(true);
                return finish();
            }
            if (node_view == "jing.session_delete_confirm.ok") {
                app->confirm_active_confirm_dialog();
                return finish();
            }
            if (node_view == "jing.session_delete_confirm.cancel") {
                app->close_active_confirm_dialog(true);
                return finish();
            }
            if (node_view.starts_with("jing.settings.")) {
                if (!app->settings_action(node_view)) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                return finish();
            }
        }
        if (node_view == "jing.settings_panel" &&
            action_view == "close") {
            app->account_panel_open_ = false;
            app->host_input_focused_ = false;
            return finish();
        }
        if ((std::strcmp(node, "jing.question.text") == 0) &&
            (std::strcmp(action, "set_text") == 0 ||
             std::strcmp(action, "focus") == 0)) {
            if (!app->pending_question_ ||
                !app->pending_question_->allow_free_text ||
                !app->question_edit_) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            if (std::strcmp(action, "set_text") == 0) {
                try {
                    const nlohmann::json args =
                        nlohmann::json::parse(args_json != nullptr
                                                  ? args_json
                                                  : "{}");
                    if (!args.is_object() || !args.contains("text") ||
                        !args["text"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    (void)app->question_edit_->clear_preedit();
                    (void)app->question_edit_->set_text(
                        args["text"].get<std::string>());
                } catch (...) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
            }
            const std::size_t end = app->question_edit_->text().size();
            (void)app->question_edit_->set_selection(end, end);
            app->question_focus_index_ = -1;
            app->question_text_dragging_ = false;
            app->request_frame();
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(node, "jing.wish") == 0 &&
            std::strcmp(action, "set_text") == 0) {
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("text") ||
                    !args["text"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                app->set_input_text(
                    args["text"].get<std::string>());
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if (std::strcmp(node, "jing.search") == 0 &&
            std::strcmp(action, "set_text") == 0) {
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("text") ||
                    !args["text"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (app->search_edit_) {
                    (void)app->search_edit_->clear_preedit();
                    (void)app->search_edit_->set_text(
                        args["text"].get<std::string>());
                    const std::size_t end =
                        app->search_edit_->text().size();
                    (void)app->search_edit_->set_selection(end, end);
                }
                app->search_refresh();
                app->request_frame();
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if (std::strcmp(node, "jing.search") == 0 &&
            std::strcmp(action, "focus") == 0) {
            if (app->search_edit_) {
                const std::size_t end =
                    app->search_edit_->text().size();
                (void)app->search_edit_->set_selection(end, end);
            }
            app->set_search_focus(true);
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(node, "jing.settings.hosts.input") == 0 &&
            std::strcmp(action, "focus") == 0) {
            if (app->remote_session_) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            app->host_input_focused_ = true;
            app->set_input_focus(false);
            app->request_frame();
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(node, "jing.settings.hosts.input") == 0 &&
            std::strcmp(action, "set_text") == 0) {
            if (app->remote_session_) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("text") ||
                    !args["text"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (app->host_edit_) {
                    (void)app->host_edit_->clear_preedit();
                    (void)app->host_edit_->set_text(
                        args["text"].get<std::string>());
                    const std::size_t end =
                        app->host_edit_->text().size();
                    (void)app->host_edit_->set_selection(end, end);
                }
                app->request_frame();
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if (std::strcmp(node, "jing.wish") == 0 &&
            std::strcmp(action, "focus") == 0) {
            app->set_input_focus(true);
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        if (std::strcmp(node, "jing.wish") == 0 &&
            std::strcmp(action, "set_text_selection") == 0) {
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("caret") ||
                    !args.contains("anchor") ||
                    !args["caret"].is_number_integer() ||
                    !args["anchor"].is_number_integer()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::int64_t caret =
                    args["caret"].get<std::int64_t>();
                const std::int64_t anchor =
                    args["anchor"].get<std::int64_t>();
                if (caret < 0 || anchor < 0) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (app->input_edit_) {
                    (void)app->input_edit_->set_selection(
                        std::min<std::size_t>(
                            static_cast<std::size_t>(anchor),
                            app->input_edit_->text().size()),
                        std::min<std::size_t>(
                            static_cast<std::size_t>(caret),
                            app->input_edit_->text().size()));
                }
                app->input_dragging_ = false;
                app->request_frame();
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if ((std::strcmp(node, "jing.chat") == 0 ||
             std::strcmp(node, "jing.log") == 0) &&
            std::strcmp(action, "scroll") == 0) {
            try {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json != nullptr
                                              ? args_json
                                              : "{}");
                if (!args.is_object() || !args.contains("type") ||
                    !args["type"].is_number_integer()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const int type = args["type"].get<int>();
                if (type != 0 && type != 1 && type != 4 && type != 5) {
                    return LIBLIUI_RESULT_UNSUPPORTED;
                }
                float *target = nullptr;
                float maximum = 0.0f;
                float viewport = 0.0f;
                if (std::strcmp(node, "jing.log") == 0) {
                    target = &app->system_scroll_target_;
                    maximum = app->system_max_scroll();
                    viewport = system_rect().height;
                } else {
                    target = &app->conversation_scroll_target_;
                    maximum = app->conversation_max_scroll();
                    viewport =
                        app->conversation_viewport_rect().height;
                }
                float delta = 48.0f;
                if (type == 4 || type == 5) {
                    delta = std::max(48.0f, viewport * 0.85f);
                }
                if (type == 0 || type == 4) {
                    delta = -delta;
                }
                const float previous = *target;
                *target = std::clamp(previous + delta, 0.0f, maximum);
                if (std::strcmp(node, "jing.chat") == 0) {
                    app->conversation_scroll_to_bottom_ = false;
                    app->conversation_follow_live_ =
                        *target >= app->conversation_max_scroll() - 1.0f;
                } else if (std::strcmp(node, "jing.log") == 0) {
                    app->system_scroll_to_bottom_ = false;
                }
                if (*target != previous) {
                    app->start_scroll_animation();
                }
                app->request_frame();
                app->sync_world();
                return LIBLIUI_RESULT_OK;
            } catch (...) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if (std::strcmp(node, "jing.approval") == 0 &&
            (std::strcmp(action, "allow") == 0 ||
             std::strcmp(action, "deny") == 0 ||
             std::strcmp(action, "allow_turn") == 0 ||
             std::strcmp(action, "remember") == 0)) {
            if (!app->approval_command_) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            const bool allow = std::strcmp(action, "deny") != 0;
            const bool for_turn = std::strcmp(action, "allow_turn") == 0;
            const bool remember = std::strcmp(action, "remember") == 0;
            app->resolve_approval(allow, for_turn, remember);
            app->sync_world();
            return LIBLIUI_RESULT_OK;
        }
        return LIBLIUI_RESULT_UNSUPPORTED;
    }

libliui_result LIBLIUI_CALL App::desktop_observe_result(void *userdata, const char *args_json, char **out_json) {
        auto *app = static_cast<App *>(userdata);
        if (app == nullptr || out_json == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        *out_json = nullptr;
        std::uint64_t after_seq = 0;
        std::int32_t timeout_ms = 0;
        std::string transport = "auto";
        std::string encoding = "bgra8";
        std::uint32_t max_width = 0;
        std::uint32_t max_height = 0;
        std::uint32_t quality = 0;
        bool ocr = false;
        std::string ocr_languages = "chi_sim+eng";
        try {
            if (args_json != nullptr && args_json[0] != '\0') {
                const nlohmann::json args =
                    nlohmann::json::parse(args_json);
                if (!args.is_object()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                after_seq = args.value("after_seq", 0ULL);
                if (args.contains("kind")) {
                    if (!args["kind"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    if (args["kind"].get<std::string>() != "video") {
                        return LIBLIUI_RESULT_UNSUPPORTED;
                    }
                }
                if (args.contains("encoding")) {
                    if (!args["encoding"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    encoding = args["encoding"].get<std::string>();
                    if (encoding != "bgra8" && encoding != "png" &&
                        encoding != "jpeg") {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                const auto read_dimension = [&](const char *key,
                                                std::uint32_t &out) {
                    if (!args.contains(key)) {
                        return true;
                    }
                    if (!args[key].is_number_integer()) {
                        return false;
                    }
                    const long long value =
                        args[key].get<long long>();
                    if (value < 0 || value > 16384) {
                        return false;
                    }
                    out = static_cast<std::uint32_t>(value);
                    return true;
                };
                if (!read_dimension("max_width", max_width) ||
                    !read_dimension("max_height", max_height)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (args.contains("quality")) {
                    if (!args["quality"].is_number_integer()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    const long long value =
                        args["quality"].get<long long>();
                    if (value < 0 || value > 100) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    quality = static_cast<std::uint32_t>(value);
                }
                if (encoding == "bgra8" &&
                    (max_width != 0 || max_height != 0 ||
                     quality != 0)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (encoding != "jpeg" && quality != 0) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (args.contains("ocr")) {
                    if (!args["ocr"].is_boolean()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    ocr = args["ocr"].get<bool>();
                }
                if (args.contains("ocr_languages")) {
                    if (!args["ocr_languages"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    ocr_languages =
                        args["ocr_languages"].get<std::string>();
                }
                if (args.contains("transport")) {
                    if (!args["transport"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    transport = args["transport"].get<std::string>();
                    if (transport != "auto" &&
                        transport != "inline" &&
                        transport != "artifact") {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                }
                const auto timeout = args.value(
                    "timeout_ms", nlohmann::json(0));
                if (!timeout.is_number_integer()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const long long value = timeout.get<long long>();
                if (value < 0 || value > 60'000) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                timeout_ms = static_cast<std::int32_t>(value);
            }
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        libliui_desktop_frame *frame = nullptr;
        std::uint64_t session_generation = 0;
        if (t_prefetched_frame != nullptr) {
            frame = t_prefetched_frame;
            t_prefetched_frame = nullptr;
            session_generation = app->desktop_session_generation_.load();
        } else {
            libliui_desktop_session *session = nullptr;
            {
                std::lock_guard<std::recursive_mutex> lock(
                    app->desktop_session_mutex_);
                session = app->desktop_session_;
            }
            if (session == nullptr) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            libliui_result result = LIBLIUI_RESULT_OK;
            if (after_seq == 0 && timeout_ms == 0) {
                result = libliui_desktop_session_observe(session, &frame);
            } else {
                result = libliui_desktop_session_wait_frame(
                    session, after_seq, timeout_ms, &frame);
            }
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            session_generation =
                app->desktop_session_generation_.load();
        }
        libliui_desktop_frame_info info{};
        const libliui_result info_result =
            libliui_desktop_frame_get_info(frame, &info);
        const std::uint8_t *pixels =
            libliui_desktop_frame_pixels(frame);
        if (info_result != LIBLIUI_RESULT_OK || pixels == nullptr ||
            info.stride == 0 || info.height == 0 ||
            static_cast<std::uint64_t>(info.stride) * info.height >
                std::numeric_limits<std::size_t>::max()) {
            libliui_desktop_frame_release(frame);
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        try {
            const std::size_t source_bytes =
                static_cast<std::size_t>(info.stride) * info.height;
            const auto frame_hash = [](const std::uint8_t *data,
                                       std::size_t bytes) {
#if defined(JING_HAVE_XXHASH)
                return static_cast<std::uint64_t>(
                    XXH3_64bits(data, bytes));
#else
                std::uint64_t hash = 14695981039346656037ULL;
                for (std::size_t index = 0; index < bytes;
                     index += 8) {
                    std::uint64_t word = 0;
                    const std::size_t count =
                        std::min<std::size_t>(8, bytes - index);
                    std::memcpy(&word, data + index, count);
                    hash ^= word;
                    hash *= 1099511628211ULL;
                }
                return hash;
#endif
            };
            const std::uint64_t content_hash =
                frame_hash(pixels, source_bytes);
            char hash_text[17] = {};
            std::snprintf(hash_text, sizeof(hash_text), "%016llx",
                          static_cast<unsigned long long>(content_hash));
            constexpr std::size_t inline_limit = 2u << 20;
            struct EncodedHolder {
                libliui_desktop_encoded_image image{};
                EncodedHolder() {
                    image.struct_size = sizeof(image);
                }
                ~EncodedHolder() {
                    libliui_desktop_encoded_image_free(&image);
                }
            } encoded;
            const std::uint8_t *payload = pixels;
            std::size_t payload_size = source_bytes;
            std::uint32_t image_width = info.width;
            std::uint32_t image_height = info.height;
            std::string mime = "image/bgra8";
            std::string media_kind = "video";
            std::string ocr_text;
            bool ocr_cache_hit = false;
            bool frame_changed = false;
            {
                std::lock_guard cache_lock(
                    app->desktop_ocr_cache_mutex_);
                frame_changed =
                    app->desktop_last_frame_hash_generation_ !=
                        session_generation ||
                    app->desktop_last_frame_hash_ != content_hash;
                app->desktop_last_frame_hash_generation_ =
                    session_generation;
                app->desktop_last_frame_hash_ = content_hash;
            }
            const bool encoded_request = encoding != "bgra8";
            if (encoded_request) {
                libliui_desktop_encode_options options{};
                options.struct_size = sizeof(options);
                options.encoding =
                    encoding == "jpeg"
                        ? LIBLIUI_DESKTOP_IMAGE_ENCODING_JPEG
                        : LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG;
                options.max_width = max_width;
                options.max_height = max_height;
                options.quality = quality;
                const libliui_result result =
                    libliui_desktop_frame_encode(
                        frame, &options, &encoded.image);
                if (result != LIBLIUI_RESULT_OK) {
                    libliui_desktop_frame_release(frame);
                    return result;
                }
                payload = encoded.image.data;
                payload_size =
                    static_cast<std::size_t>(encoded.image.size);
                image_width = encoded.image.width;
                image_height = encoded.image.height;
                mime = encoding == "jpeg" ? "image/jpeg"
                                          : "image/png";
                media_kind = "image";
            }
            if (ocr) {
                {
                    std::lock_guard cache_lock(
                        app->desktop_ocr_cache_mutex_);
                    for (const auto &entry :
                         app->desktop_ocr_cache_) {
                        if (entry.generation == session_generation &&
                            entry.frame_hash == content_hash &&
                            entry.width == info.width &&
                            entry.height == info.height &&
                            entry.languages == ocr_languages) {
                            ocr_text = entry.text;
                            ocr_cache_hit = true;
                            app->desktop_ocr_cache_hits_.fetch_add(1);
                            break;
                        }
                    }
                }
                if (!ocr_cache_hit) {
                    app->desktop_ocr_cache_misses_.fetch_add(1);
                    char *text = nullptr;
                    const libliui_result result =
                        libliui_desktop_frame_ocr(
                            frame, ocr_languages.c_str(), &text);
                    if (result != LIBLIUI_RESULT_OK) {
                        libliui_desktop_frame_release(frame);
                        return result;
                    }
                    if (text != nullptr) {
                        ocr_text = text;
                        libliui_desktop_string_free(text);
                    }
                    {
                        std::lock_guard cache_lock(
                            app->desktop_ocr_cache_mutex_);
                        app->desktop_ocr_cache_.push_back(
                            App::DesktopOcrCacheEntry{
                                .generation = session_generation,
                                .frame_hash = content_hash,
                                .width = info.width,
                                .height = info.height,
                                .languages = ocr_languages,
                                .text = ocr_text,
                            });
                        while (app->desktop_ocr_cache_.size() > 8) {
                            app->desktop_ocr_cache_.pop_front();
                        }
                        std::size_t cache_bytes = 0;
                        for (const auto &entry :
                             app->desktop_ocr_cache_) {
                            cache_bytes += entry.text.size();
                        }
                        while (cache_bytes > (1u << 20) &&
                               !app->desktop_ocr_cache_.empty()) {
                            cache_bytes -=
                                app->desktop_ocr_cache_.front().text.size();
                            app->desktop_ocr_cache_.pop_front();
                        }
                    }
                }
            }
            const std::size_t base64_size =
                ((payload_size + 2u) / 3u) * 4u;
            const bool inline_fits = base64_size <= inline_limit;
            if (transport == "inline" && !inline_fits) {
                libliui_desktop_frame_release(frame);
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const bool use_artifact =
                transport == "artifact" ||
                (transport == "auto" && !inline_fits);
            App *const app_ref = app;
            if (use_artifact && !app_ref->session_store) {
                libliui_desktop_frame_release(frame);
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            nlohmann::json artifact;
            if (use_artifact) {
                std::lock_guard lock(
                    app_ref->desktop_frame_artifact_mutex_);
                const auto stored = app_ref->session_store->put_artifact(
                    std::string_view(
                        reinterpret_cast<const char *>(payload),
                        payload_size),
                    mime);
                if (!stored) {
                    libliui_desktop_frame_release(frame);
                    return LIBLIUI_RESULT_INTERNAL;
                }
                artifact = {
                    {"id", stored->id},
                    {"size", stored->size},
                    {"media_type", stored->media_type},
                    {"encoding", encoding},
                };
            }
            nlohmann::json result = {
                {"source", "desktop"},
                {"media",
                 {
                     {"kind", media_kind},
                     {"mime", mime},
                     {"encoding", encoding},
                     {"transport", use_artifact ? "artifact" : "cpu"},
                     {"inline_base64", !use_artifact},
                     {"seq", info.seq},
                     {"timestamp_ns", info.timestamp_ns},
                     {"width", image_width},
                     {"height", image_height},
                     {"source_width", info.width},
                     {"source_height", info.height},
                 }},
                {"seq", info.seq},
                {"stream_index", info.stream_index},
                {"width", image_width},
                {"height", image_height},
                {"source_width", info.width},
                {"source_height", info.height},
                {"source_stride", info.stride},
                {"stride", encoded_request ? 0u : info.stride},
                {"format", encoding},
                {"timestamp_ns", info.timestamp_ns},
                {"dropped", info.dropped},
            };
            if (!encoded_request) {
                result["media"]["stride"] = info.stride;
            }
            if (use_artifact) {
                result["media"]["artifact"] = artifact;
                result["artifact_id"] = artifact["id"];
            } else {
                result["image_base64"] =
                    base64_encode_main(std::string_view(
                        reinterpret_cast<const char *>(payload),
                        payload_size));
            }
            if (ocr) {
                result["ocr_text"] = ocr_text;
                result["ocr_languages"] = ocr_languages;
                result["ocr_cache_hit"] = ocr_cache_hit;
            }
            result["frame_hash"] = hash_text;
            result["frame_changed"] = frame_changed;
            if (frame_changed) {
                app->desktop_frame_changed_count_.fetch_add(1);
            } else {
                app->desktop_frame_unchanged_count_.fetch_add(1);
            }
            const std::string text = result.dump();
            char *buffer =
                static_cast<char *>(std::malloc(text.size() + 1));
            libliui_desktop_frame_release(frame);
            if (buffer == nullptr) {
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
            std::memcpy(buffer, text.data(), text.size());
            buffer[text.size()] = '\0';
            *out_json = buffer;
            return LIBLIUI_RESULT_OK;
        } catch (...) {
            libliui_desktop_frame_release(frame);
            return LIBLIUI_RESULT_INTERNAL;
        }
    }

namespace {
struct AsyncDeskCtx {
    App *app = nullptr;
    std::string args;
    libliui_desktop_frame *frame = nullptr;
    libliui_result status = LIBLIUI_RESULT_INVALID_STATE;
    libliui_agency_async_done_fn done = nullptr;
    void *done_userdata = nullptr;
    std::weak_ptr<std::atomic<bool>> token;
};

void finish_ctx_error(AsyncDeskCtx *raw) {
    std::unique_ptr<AsyncDeskCtx> ctx(raw);
    if (ctx->frame != nullptr) {
        libliui_desktop_frame_release(ctx->frame);
        ctx->frame = nullptr;
    }
    if (ctx->done != nullptr) {
        ctx->done(ctx->done_userdata, LIBLIUI_RESULT_INVALID_STATE, nullptr,
                  "desktop observe cancelled or app closing");
    }
}
} // namespace

bool LIBLIUI_CALL App::desktop_observe_async_bridge(
    void *userdata, const char *args_json,
    libliui_agency_async_done_fn done, void *done_userdata) {
    auto *app = static_cast<App *>(userdata);
    if (app == nullptr || done == nullptr) {
        return false;
    }
    if (app->shutting_down_.load()) {
        done(done_userdata, LIBLIUI_RESULT_INVALID_STATE, nullptr, "app shutting down");
        return true;
    }
    std::string args_copy = args_json != nullptr ? args_json : "{}";
    std::uint64_t after_seq = 0;
    std::int32_t timeout_ms = 0;
    try {
        const auto j = nlohmann::json::parse(args_copy);
        if (!j.is_object()) {
            done(done_userdata, LIBLIUI_RESULT_INVALID_ARGUMENT, nullptr, "args must be object");
            return true;
        }
        after_seq = j.value("after_seq", 0ULL);
        timeout_ms = j.value("timeout_ms", 0);
        if (timeout_ms < 0 || timeout_ms > 60000) {
            done(done_userdata, LIBLIUI_RESULT_INVALID_ARGUMENT, nullptr, "timeout_ms out of range");
            return true;
        }
    } catch (const std::exception &e) {
        done(done_userdata, LIBLIUI_RESULT_INVALID_ARGUMENT, nullptr, e.what());
        return true;
    }
    libliui_desktop_session *session = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(app->desktop_session_mutex_);
        session = app->desktop_session_;
    }
    if (session == nullptr) {
        done(done_userdata, LIBLIUI_RESULT_INVALID_STATE, nullptr, "no desktop session");
        return true;
    }

    auto ctx = std::make_unique<AsyncDeskCtx>();
    ctx->app = app;
    ctx->args = std::move(args_copy);
    ctx->done = done;
    ctx->done_userdata = done_userdata;
    ctx->token = app->lifetime_token_;
    AsyncDeskCtx *raw = ctx.release();
    std::thread([raw, session, after_seq, timeout_ms]() mutable {
        libliui_desktop_frame *frame = nullptr;
        libliui_result st = LIBLIUI_RESULT_OK;
        if (after_seq == 0 && timeout_ms == 0) {
            st = libliui_desktop_session_observe(session, &frame);
        } else {
            st = libliui_desktop_session_wait_frame(session, after_seq,
                                                    timeout_ms, &frame);
        }
        raw->frame = frame;
        raw->status = st;
        auto alive = raw->token.lock();
        if (alive && alive->load(std::memory_order_acquire) &&
            !raw->app->shutting_down_.load() &&
            raw->app->application != nullptr) {
            auto pr = raw->app->application->post(&App::desktop_async_finish_task, raw);
            if (pr.has_value()) {
                return;
            }
        }
        finish_ctx_error(raw);
    }).detach();
    return true;
}

void LIBLIUI_CALL App::desktop_async_finish_task(void *userdata) {
    std::unique_ptr<AsyncDeskCtx> ctx(static_cast<AsyncDeskCtx *>(userdata));
    if (!ctx) return;
    auto alive = ctx->token.lock();
    if (!alive || !alive->load(std::memory_order_acquire) ||
        ctx->app == nullptr || ctx->app->shutting_down_.load()) {
        if (ctx->frame != nullptr) libliui_desktop_frame_release(ctx->frame);
        if (ctx->done != nullptr) {
            ctx->done(ctx->done_userdata, LIBLIUI_RESULT_INVALID_STATE, nullptr, "app closing");
        }
        return;
    }
    if (ctx->status != LIBLIUI_RESULT_OK || ctx->frame == nullptr) {
        if (ctx->frame != nullptr) libliui_desktop_frame_release(ctx->frame);
        if (ctx->done != nullptr) {
            ctx->done(ctx->done_userdata,
                      ctx->status == LIBLIUI_RESULT_OK ? LIBLIUI_RESULT_INVALID_STATE : ctx->status,
                      nullptr, "desktop frame timeout or unavailable");
        }
        return;
    }
    t_prefetched_frame = ctx->frame;
    struct PrefetchReset {
        ~PrefetchReset() { t_prefetched_frame = nullptr; }
    } reset_guard;
    char *out_json = nullptr;
    libliui_result rc = App::desktop_observe_result(ctx->app, ctx->args.c_str(), &out_json);
    if (ctx->done != nullptr) {
        ctx->done(ctx->done_userdata, rc, out_json,
                  rc == LIBLIUI_RESULT_OK ? nullptr : "desktop observe failed");
    }
    if (out_json != nullptr) {
        libliui_agency_string_free(out_json);
    }
}

void App::start_agency_pump() {
        // R11 AG-04：已改为 sd_event fd 监听桥接，不再启动 16ms sleep 线程。
    }

void App::schedule_agency_world_sync() {
        if (application == nullptr || host_ == nullptr ||
            shutting_down_.load()) {
            return;
        }
        if (!agency_poll_posted_.exchange(true, std::memory_order_acq_rel)) {
            (void)application->post(&App::agency_poll_task, this);
        }
    }

void App::on_agency_fd_watch(int fd, bool active, std::uint32_t events) {
        if (application == nullptr) return;
        if (!active) {
            auto it = agency_fd_sources_.find(fd);
            if (it != agency_fd_sources_.end()) {
                (void)it->second.cancel();
                agency_fd_sources_.erase(it);
            }
            return;
        }
        libliui::core::EventFlag ef = static_cast<libliui::core::EventFlag>(events & 3u);
        if (static_cast<std::uint32_t>(ef) == 0) ef = libliui::core::EventFlag::read;
        auto old = agency_fd_sources_.find(fd);
        if (old != agency_fd_sources_.end()) {
            (void)old->second.cancel();
            agency_fd_sources_.erase(old);
        }
        auto src = application->watch_fd(
            fd, ef, [this](libliui::core::EventFlag) {
                schedule_agency_world_sync();
            });
        if (src.has_value()) {
            agency_fd_sources_.insert_or_assign(fd, std::move(*src));
        }
    }

void App::install_agency_event_loop() {
        if (host_ == nullptr || application == nullptr) {
            return;
        }
        libliui_agency_server *server = libliui_agency_host_server(host_);
        if (server != nullptr) {
            (void)libliui_agency_server_set_fd_listener(
                server, &App::agency_fd_watch_bridge, this);
        }
        libliui_agency_world *w = libliui_agency_host_world(host_);
        if (w != nullptr) {
            (void)libliui_agency_world_set_desktop_observe_async_handler(
                w, &App::desktop_observe_async_bridge, this);
        }
        if (libliui_agency_host_atspi_available(host_)) {
            auto t = application->add_timer(
                std::chrono::milliseconds(250), std::chrono::milliseconds(250),
                [this] {
                    if (host_ != nullptr && !shutting_down_.load()) {
                        poll_agency_hello_authorizations();
                        (void)libliui_agency_host_tick(host_);
                        poll_agency_hello_authorizations();
                        sync_world_clock_timer();
                        if (world_dirty_) sync_world();
                    }
                });
            if (t.has_value()) agency_atspi_timer_ = std::move(*t);
        }
        (void)libliui_agency_host_tick(host_);
        sync_world_clock_timer();
    }

void App::teardown_agency_event_loop() {
        if (host_ != nullptr) {
            libliui_agency_server *server = libliui_agency_host_server(host_);
            if (server != nullptr) {
                (void)libliui_agency_server_set_fd_listener(server, nullptr, nullptr);
            }
            libliui_agency_world *w = libliui_agency_host_world(host_);
            if (w != nullptr) {
                (void)libliui_agency_world_set_desktop_observe_async_handler(w, nullptr, nullptr);
            }
        }
        for (auto &kv : agency_fd_sources_) {
            (void)kv.second.cancel();
        }
        agency_fd_sources_.clear();
        (void)agency_atspi_timer_.cancel();
    }

void App::sync_world() {
        if (world_ == nullptr) {
            return;
        }
        const bool ho_state_now = approval_host_only_enabled();
        if (ho_state_now != last_approval_host_only_state_) {
            last_approval_host_only_state_ = ho_state_now;
            world_dirty_ = true;
        }
        if (!world_dirty_) {
            return;
        }
        const auto layout = compute_layout_snapshot(
            window_width, window_height, view_state_);
        world_dirty_ = false;
        refresh_jobs_snapshot();
        if (memory_panel_open_) {
            refresh_memory_snapshot();
        }
        if (operations_panel_open_) {
            refresh_operations_snapshot();
        }
        if (archive_panel_open_) {
            refresh_archive_snapshot();
        }
        const std::vector<jing::SessionSummary> empty_sessions;
        const std::vector<Entry> empty_entries;
        const auto sessions_snapshot =
            session_store ? session_store->sessions_snapshot() : nullptr;
        const auto entries_snapshot =
            session_store ? session_store->entries_snapshot() : nullptr;
        const std::vector<jing::SessionSummary> &session_summaries =
            sessions_snapshot ? *sessions_snapshot : empty_sessions;
        const std::vector<Entry> &entries =
            entries_snapshot ? *entries_snapshot : empty_entries;
        const auto set_node = [&](const libliui_agency_node_desc &node) {
            libliui_agency_node_desc copy = node;
            libliui::agency::detail::ActionDetailsPack pack;
            if (copy.action_details == nullptr && copy.actions != nullptr && copy.action_count > 0) {
                pack.build_from_c(reinterpret_cast<const char *const *>(copy.actions), copy.action_count);
                if (!pack.descs.empty()) {
                    copy.action_details = pack.descs.data();
                    copy.action_detail_count = static_cast<std::uint32_t>(pack.descs.size());
                }
            }
            (void)libliui_agency_world_set_node(world_, &copy);
        };
        libliui_agency_node_desc window_node{};
        window_node.struct_size =
            static_cast<std::uint32_t>(sizeof(window_node));
        window_node.id = "jing.window";
        window_node.role = "window";
        window_node.name = "景";
        if (remote_session_ && remote_local_daemon_) {
            window_description_ = "实现愿望的窗口 · 本机服务端";
        } else if (remote_session_) {
            window_description_ =
                "实现愿望的窗口 · 远程会话 " + remote_host_;
        } else if (!active_host_name_.empty()) {
            window_description_ =
                "实现愿望的窗口 · 执行主机 " + active_host_name_;
        } else {
            window_description_ = "实现愿望的窗口";
        }
        window_node.description = window_description_.c_str();
        window_node.value =
            window_minimized_.load() ? "托盘" : "显示";
        window_node.bounds[0] = 0.0;
        window_node.bounds[1] = 0.0;
        window_node.bounds[2] = layout.window_width;
        window_node.bounds[3] = layout.window_height;
        window_node.flags =
            (window_active_.load() && !window_minimized_.load())
                ? LIBLIUI_AGENCY_NODE_ACTIVE
                : 0u;
        static const char *window_actions[] = {
            "hide_to_tray", "restore_from_tray"};
        window_node.actions = window_actions;
        window_node.action_count = 2;
        set_node(window_node);

        std::set<std::string> next_dynamic_nodes;
        static const char *invoke_actions[] = {"invoke"};
        const auto set_dynamic_node =
            [&](const libliui_agency_node_desc &node) {
                libliui_agency_node_desc copy = node;
                // 键盘按钮焦点与屏幕焦点环同源：凡是当前 focused_control_id 对应的动态节点都带 FOCUSED（含手动构造的弹层关闭按钮）。
                if (node.id != nullptr &&
                    view_state_.focused_control_id == node.id) {
                    copy.flags |= LIBLIUI_AGENCY_NODE_FOCUSED;
                }
                set_node(copy);
                if (node.id != nullptr) {
                    next_dynamic_nodes.emplace(node.id);
                }
            };
        const auto set_button = [&](const char *id, const Rect &bounds,
                                    std::string_view name,
                                    std::string_view description,
                                    std::string_view value,
                                    bool disabled, bool checked = false) {
            const std::string name_text(name);
            const std::string description_text(description);
            const std::string value_text(value);
            libliui_agency_node_desc button{};
            button.struct_size =
                static_cast<std::uint32_t>(sizeof(button));
            button.id = id;
            button.parent = "jing.window";
            button.role = "button";
            button.name = name_text.c_str();
            button.description = description_text.c_str();
            button.value = value_text.c_str();
            button.bounds[0] = bounds.x;
            button.bounds[1] = bounds.y;
            button.bounds[2] = bounds.width;
            button.bounds[3] = bounds.height;
            button.flags =
                (disabled ? LIBLIUI_AGENCY_NODE_DISABLED : 0u) |
                (checked ? LIBLIUI_AGENCY_NODE_CHECKED : 0u) |
                (view_state_.focused_control_id == id
                     ? LIBLIUI_AGENCY_NODE_FOCUSED : 0u);
            button.actions = invoke_actions;
            button.action_count = 1;
            set_node(button);
        };
        const jing::PermissionMode current_permission =
            agent ? agent->permission_mode()
                  : jing::PermissionMode::workspace_write;
        const std::string permission_text =
            permission_label(current_permission);
        const std::string current_model =
            agent ? agent->model() : default_model;
        const std::string current_effort =
            agent ? agent->reasoning_effort()
                  : default_reasoning_effort;
        const std::string model_text =
            current_model + " · " + reasoning_label(current_effort);
        set_button("jing.new_chat", layout.new_chat, "新对话", "新建会话", {}, false);
        set_button("jing.fork", layout.fork, "分支",
                   "创建当前会话的分支", {}, busy_);
        set_button("jing.export", layout.export_btn, "导出",
                   "导出当前会话", {}, busy_);
        set_button("jing.archive", layout.archive, "冷归档",
                   "查看冷归档统计与归档会话", {}, false);
        set_button("jing.operations", layout.operations, "操作账本",
                   "查看最近操作并重放只读 shell 命令", {}, false);
        set_button("jing.memory", layout.memory, "记忆与待办",
                   "查看跨会话记忆和当前会话待办", {}, false);
        set_button("jing.settings", layout.settings, "设置",
                   "打开设置面板", {}, false);
        set_button("jing.permission", layout.toolbar.permission, "权限: " + permission_text,
                     current_permission == jing::PermissionMode::full_access
                         ? "当前权限模式：完全权限（自动执行命令与文件修改，无需逐次审批）"
                         : "当前权限模式",
                     permission_text, false);
        set_button("jing.model", layout.toolbar.model, "模型: " + model_text, "当前模型与思考强度", model_text, false);
        if (welcome_starter_visible_frame_) {
            const char *w_names[3] = {"编写与修改", "执行与调试", "检索与阅读"};
            const auto w_prompts = welcome_starter_prompts();
            for (int wi = 0; wi < 3; ++wi) {
                const std::string wid = "jing.welcome.starter." + std::to_string(wi);
                set_button(wid.c_str(), welcome_starter_rects_frame_[static_cast<std::size_t>(wi)],
                           w_names[wi], "在输入框填入起手提示（可继续编辑后发送）",
                           w_prompts[static_cast<std::size_t>(wi)], false);
            }
        }
        set_button("jing.desktop_control", layout.toolbar.desktop_control,
                   "屏幕和键鼠控制", desktop_control_description(),
                   desktop_control_state_text(), desktop_control_opening(),
                   desktop_control_ready());
        if (desktop_public_state_.load() ==
            static_cast<std::uint32_t>(
                LIBLIUI_DESKTOP_SESSION_READY)) {
            const std::string report =
                desktop_capabilities_report_json();
            const Rect boundaries = layout.toolbar.desktop_control;
            libliui_agency_node_desc capabilities{};
            capabilities.struct_size =
                static_cast<std::uint32_t>(
                    sizeof(capabilities));
            capabilities.id = "jing.desktop.capabilities";
            capabilities.parent = "jing.desktop_control";
            capabilities.role = "label";
            capabilities.name = "桌面后端能力";
            capabilities.description =
                "后端自动探测报告（含缓存信息）";
            capabilities.value = report.c_str();
            capabilities.bounds[0] = boundaries.x;
            capabilities.bounds[1] = boundaries.y;
            capabilities.bounds[2] = boundaries.width;
            capabilities.bounds[3] = boundaries.height;
            set_dynamic_node(capabilities);
        }
        set_button("jing.send", layout.toolbar.send, busy_ ? "停止" : "发送", busy_ ? "停止当前回合（Enter 可追加排队）" : "发送愿望", {}, !busy_ && !has_non_space(input_text()));
        if (busy_ && agent) {
            libliui_agency_node_desc stop_node{};
            stop_node.struct_size =
                static_cast<std::uint32_t>(sizeof(stop_node));
            stop_node.id = "jing.stop";
            stop_node.parent = "jing.window";
            stop_node.role = "button";
            stop_node.name = "停止";
            stop_node.description = "停止当前回合";
            const Rect stop = system_action_rect();
            stop_node.bounds[0] = stop.x;
            stop_node.bounds[1] = stop.y;
            stop_node.bounds[2] = stop.width;
            stop_node.bounds[3] = stop.height;
            stop_node.actions = invoke_actions;
            stop_node.action_count = 1;
            set_dynamic_node(stop_node);
        }

        {
            std::size_t running_jobs = 0;
            std::string jobs_description;
            for (const auto &job : jobs_snapshot_) {
                if (!job.finished) {
                    ++running_jobs;
                }
                if (!jobs_description.empty()) {
                    jobs_description += "; ";
                }
                jobs_description += job.id + " ";
                jobs_description += job.finished ? "已结束" : "运行中";
                jobs_description += " · " + job.command;
            }
            for (const auto &job : backup_jobs_snapshot_) {
                if (job.status == "queued" ||
                    job.status == "running") {
                    ++running_jobs;
                }
                if (!jobs_description.empty()) {
                    jobs_description += "; ";
                }
                jobs_description += job.kind + " " + job.id + " " +
                                    job.status;
                if (!job.error.empty()) {
                    jobs_description += " · " + job.error;
                }
            }
            libliui_agency_node_desc jobs_node{};
            jobs_node.struct_size =
                static_cast<std::uint32_t>(sizeof(jobs_node));
            jobs_node.id = "jing.jobs";
            jobs_node.parent = "jing.window";
            jobs_node.role = "button";
            jobs_node.name = "作业";
            jobs_node.description =
                jobs_description.empty() ? "当前没有任务"
                                         : jobs_description.c_str();
            const std::string jobs_value =
                jobs_row_count() == 0
                    ? std::string("0")
                    : std::to_string(running_jobs) + "/" +
                          std::to_string(jobs_row_count());
            jobs_node.value = jobs_value.c_str();
            const Rect bounds = jobs_button_rect();
            jobs_node.bounds[0] = bounds.x;
            jobs_node.bounds[1] = bounds.y;
            jobs_node.bounds[2] = bounds.width;
            jobs_node.bounds[3] = bounds.height;
            jobs_node.flags =
                (jobs_panel_open_ ? LIBLIUI_AGENCY_NODE_CHECKED : 0u) |
                (jobs_row_count() == 0 && !jobs_panel_open_
                     ? LIBLIUI_AGENCY_NODE_DISABLED
                     : 0u);
            jobs_node.actions = invoke_actions;
            jobs_node.action_count = 1;
            set_dynamic_node(jobs_node);
            if (jobs_panel_open_) {
                const std::size_t rows = jobs_row_count();
                const std::size_t shell_rows = jobs_snapshot_.size();
                const Rect panel = jobs_panel_rect(rows);
                libliui_agency_node_desc panel_node{};
                panel_node.struct_size =
                    static_cast<std::uint32_t>(sizeof(panel_node));
                panel_node.id = "jing.jobs.panel";
                panel_node.parent = "jing.window";
                panel_node.role = "dialog";
                panel_node.name = "任务中心";
                panel_node.description = "shell 与备份/恢复任务列表";
                panel_node.value = jobs_value.c_str();
                panel_node.bounds[0] = panel.x;
                panel_node.bounds[1] = panel.y;
                panel_node.bounds[2] = panel.width;
                panel_node.bounds[3] = panel.height;
                set_dynamic_node(panel_node);
                {
                    const std::size_t jobs_max_scroll = rows > jobs_panel_max_rows ? rows - jobs_panel_max_rows : 0;
                    if (jobs_scroll_ > jobs_max_scroll) jobs_scroll_ = jobs_max_scroll;
                }
                for (std::size_t slot = 0; slot < jobs_panel_max_rows &&
                     jobs_scroll_ + slot < rows; ++slot) {
                    const std::size_t index = jobs_scroll_ + slot;
                    libliui_agency_node_desc row{};
                    row.struct_size =
                        static_cast<std::uint32_t>(sizeof(row));
                    const std::string row_id =
                        "jing.jobs.row." + std::to_string(index);
                    row.id = row_id.c_str();
                    row.parent = "jing.jobs.panel";
                    row.role = "label";
                    const Rect row_rect = jobs_row_stop_rect(slot, rows);
                    const Rect row_text = jobs_row_text_box(slot, rows);
                    row.bounds[0] = row_text.x;
                    row.bounds[1] = row_text.y;
                    row.bounds[2] = row_text.width;
                    row.bounds[3] = row_text.height;
                    row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                    std::string row_name;
                    std::string row_description;
                    std::string row_value;
                    bool active = false;
                    if (index < shell_rows) {
                        const jing::Agent::ShellJobInfo &job =
                            jobs_snapshot_[index];
                        row_name = job.id;
                        row_description = job.command;
                        row_value = job.id +
                                    (job.finished
                                         ? std::string(" 已结束")
                                         : std::string(" 运行中"));
                        active = !job.finished;
                    } else {
                        const jing::JobInfo &job =
                            backup_jobs_snapshot_[index - shell_rows];
                        row_name = job.kind + " " + job.id;
                        row_description = job.request + " · " +
                                          job.status;
                        if (!job.error.empty()) {
                            row_description += " · " + job.error;
                        }
                        row_value = job.id + " " + job.status;
                        active = job.status == "queued" ||
                                 job.status == "running";
                    }
                    row.name = row_name.c_str();
                    row.description = row_description.c_str();
                    row.value = row_value.c_str();
                    set_dynamic_node(row);
                    if (active) {
                        libliui_agency_node_desc stop_button{};
                        stop_button.struct_size =
                            static_cast<std::uint32_t>(
                                sizeof(stop_button));
                        const std::string stop_id =
                            "jing.jobs.stop." + std::to_string(index);
                        stop_button.id = stop_id.c_str();
                        stop_button.parent = row_id.c_str();
                        stop_button.role = "button";
                        stop_button.name =
                            index < shell_rows ? "停止" : "取消";
                        stop_button.description =
                            index < shell_rows
                                ? "停止这个 shell 作业"
                                : "取消这个异步任务";
                        stop_button.bounds[0] = row_rect.x;
                        stop_button.bounds[1] = row_rect.y;
                        stop_button.bounds[2] = row_rect.width;
                        stop_button.bounds[3] = row_rect.height;
                        stop_button.flags =
                            LIBLIUI_AGENCY_NODE_FOCUSABLE;
                        stop_button.actions = invoke_actions;
                        stop_button.action_count = 1;
                        set_dynamic_node(stop_button);
                    }
                }
                libliui_agency_node_desc close_button{};
                close_button.struct_size =
                    static_cast<std::uint32_t>(sizeof(close_button));
                close_button.id = "jing.jobs.close";
                close_button.parent = "jing.jobs.panel";
                close_button.role = "button";
                close_button.name = "关闭";
                close_button.description = "关闭作业面板";
                const Rect close_rect = jobs_close_rect(rows);
                close_button.bounds[0] = close_rect.x;
                close_button.bounds[1] = close_rect.y;
                close_button.bounds[2] = close_rect.width;
                close_button.bounds[3] = close_rect.height;
                close_button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                close_button.actions = invoke_actions;
                close_button.action_count = 1;
                set_dynamic_node(close_button);
            }
        }

        if (archive_panel_open_ && !account_panel_open_) {
            const Rect panel = archive_panel_rect();
            libliui_agency_node_desc panel_node{};
            panel_node.struct_size =
                static_cast<std::uint32_t>(sizeof(panel_node));
            panel_node.id = "jing.archive.panel";
            panel_node.parent = "jing.window";
            panel_node.role = "dialog";
            panel_node.name = "冷归档";
            panel_node.description = "冷归档统计与归档会话列表";
            panel_node.bounds[0] = panel.x;
            panel_node.bounds[1] = panel.y;
            panel_node.bounds[2] = panel.width;
            panel_node.bounds[3] = panel.height;
            set_dynamic_node(panel_node);
            {
                const std::size_t max_scroll = archive_sessions_snapshot_.size() > archive_panel_rows
                    ? archive_sessions_snapshot_.size() - archive_panel_rows : 0;
                if (archive_scroll_ > max_scroll) archive_scroll_ = max_scroll;
            }
            for (std::size_t slot = 0; slot < archive_panel_rows &&
                 archive_scroll_ + slot < archive_sessions_snapshot_.size(); ++slot) {
                const std::size_t index = archive_scroll_ + slot;
                const jing::SessionSummary &session =
                    archive_sessions_snapshot_[index];
                libliui_agency_node_desc row{};
                row.struct_size =
                    static_cast<std::uint32_t>(sizeof(row));
                const std::string row_id =
                    "jing.archive.row." + std::to_string(index);
                row.id = row_id.c_str();
                row.parent = "jing.archive.panel";
                row.role = "label";
                row.name = session.title.c_str();
                row.description = session.id.c_str();
                row.value = session.id.c_str();
                const Rect row_rect = archive_open_rect(slot);
                const Rect row_text = archive_row_text_box(slot);
                row.bounds[0] = row_text.x;
                row.bounds[1] = row_text.y;
                row.bounds[2] = row_text.width;
                row.bounds[3] = row_text.height;
                row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                set_dynamic_node(row);
                libliui_agency_node_desc open{};
                open.struct_size =
                    static_cast<std::uint32_t>(sizeof(open));
                const std::string open_id =
                    "jing.archive.open." + std::to_string(index);
                open.id = open_id.c_str();
                open.parent = row_id.c_str();
                open.role = "button";
                open.name = "打开";
                open.description = "打开归档会话并把事件移回热库";
                open.bounds[0] = row_rect.x;
                open.bounds[1] = row_rect.y;
                open.bounds[2] = row_rect.width;
                open.bounds[3] = row_rect.height;
                open.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                open.actions = invoke_actions;
                open.action_count = 1;
                set_dynamic_node(open);
            }
            libliui_agency_node_desc close{};
            close.struct_size =
                static_cast<std::uint32_t>(sizeof(close));
            close.id = "jing.archive.close";
            close.parent = "jing.archive.panel";
            close.role = "button";
            close.name = "关闭";
            close.description = "关闭冷归档面板";
            const Rect close_rect = archive_close_rect();
            close.bounds[0] = close_rect.x;
            close.bounds[1] = close_rect.y;
            close.bounds[2] = close_rect.width;
            close.bounds[3] = close_rect.height;
            close.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
            close.actions = invoke_actions;
            close.action_count = 1;
            set_dynamic_node(close);
        }

        if (operations_panel_open_ && !account_panel_open_) {
            const Rect panel = operations_panel_rect();
            libliui_agency_node_desc panel_node{};
            panel_node.struct_size =
                static_cast<std::uint32_t>(sizeof(panel_node));
            panel_node.id = "jing.operations.panel";
            panel_node.parent = "jing.window";
            panel_node.role = "dialog";
            panel_node.name = "操作账本";
            panel_node.description = "最近操作记录与只读重放";
            panel_node.bounds[0] = panel.x;
            panel_node.bounds[1] = panel.y;
            panel_node.bounds[2] = panel.width;
            panel_node.bounds[3] = panel.height;
            set_dynamic_node(panel_node);
            {
                const std::size_t max_scroll = operations_snapshot_.size() > operations_panel_rows
                    ? operations_snapshot_.size() - operations_panel_rows : 0;
                if (operations_scroll_ > max_scroll) operations_scroll_ = max_scroll;
            }
            for (std::size_t slot = 0; slot < operations_panel_rows &&
                 operations_scroll_ + slot < operations_snapshot_.size(); ++slot) {
                const std::size_t index = operations_scroll_ + slot;
                const jing::Operation &operation =
                    operations_snapshot_[index];
                libliui_agency_node_desc row{};
                row.struct_size =
                    static_cast<std::uint32_t>(sizeof(row));
                const std::string row_id =
                    "jing.operations.row." + std::to_string(index);
                row.id = row_id.c_str();
                row.parent = "jing.operations.panel";
                row.role = "label";
                row.name = operation.tool.c_str();
                row.description = operation.command.c_str();
                row.value = operation.command.c_str();
                const Rect row_rect = operations_replay_rect(slot);
                const Rect row_text = operations_row_text_box(slot);
                row.bounds[0] = row_text.x;
                row.bounds[1] = row_text.y;
                row.bounds[2] = row_text.width;
                row.bounds[3] = row_text.height;
                row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                set_dynamic_node(row);
                if (operation.tool == "shell" &&
                    jing::shell_command_read_only(operation.command)) {
                    libliui_agency_node_desc replay{};
                    replay.struct_size =
                        static_cast<std::uint32_t>(sizeof(replay));
                    const std::string replay_id =
                        "jing.operations.replay." + std::to_string(index);
                    replay.id = replay_id.c_str();
                    replay.parent = row_id.c_str();
                    replay.role = "button";
                    replay.name = "重放";
                    replay.description = "只读重放这条 shell 命令";
                    replay.bounds[0] = row_rect.x;
                    replay.bounds[1] = row_rect.y;
                    replay.bounds[2] = row_rect.width;
                    replay.bounds[3] = row_rect.height;
                    replay.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                    replay.actions = invoke_actions;
                    replay.action_count = 1;
                    set_dynamic_node(replay);
                }
            }
            libliui_agency_node_desc close{};
            close.struct_size =
                static_cast<std::uint32_t>(sizeof(close));
            close.id = "jing.operations.close";
            close.parent = "jing.operations.panel";
            close.role = "button";
            close.name = "关闭";
            close.description = "关闭操作账本";
            const Rect close_rect = operations_close_rect();
            close.bounds[0] = close_rect.x;
            close.bounds[1] = close_rect.y;
            close.bounds[2] = close_rect.width;
            close.bounds[3] = close_rect.height;
            close.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
            close.actions = invoke_actions;
            close.action_count = 1;
            set_dynamic_node(close);
        }

        if (memory_panel_open_ && !account_panel_open_) {
            const Rect panel = memory_panel_rect();
            libliui_agency_node_desc panel_node{};
            panel_node.struct_size =
                static_cast<std::uint32_t>(sizeof(panel_node));
            panel_node.id = "jing.memory.panel";
            panel_node.parent = "jing.window";
            panel_node.role = "dialog";
            panel_node.name = "记忆与待办";
            panel_node.description = "长期记忆笔记与当前会话待办";
            panel_node.bounds[0] = panel.x;
            panel_node.bounds[1] = panel.y;
            panel_node.bounds[2] = panel.width;
            panel_node.bounds[3] = panel.height;
            set_dynamic_node(panel_node);
            {
                const std::size_t notes_max = memory_notes_snapshot_.size() > memory_notes_panel_rows
                    ? memory_notes_snapshot_.size() - memory_notes_panel_rows : 0;
                if (memory_notes_scroll_ > notes_max) memory_notes_scroll_ = notes_max;
                const std::size_t todos_max = todo_snapshot_.size() > memory_todos_panel_rows
                    ? todo_snapshot_.size() - memory_todos_panel_rows : 0;
                if (memory_todos_scroll_ > todos_max) memory_todos_scroll_ = todos_max;
            }
            for (std::size_t slot = 0; slot < memory_notes_panel_rows &&
                 memory_notes_scroll_ + slot < memory_notes_snapshot_.size(); ++slot) {
                const std::size_t index = memory_notes_scroll_ + slot;
                const jing::MemoryNote &note =
                    memory_notes_snapshot_[index];
                libliui_agency_node_desc row{};
                row.struct_size =
                    static_cast<std::uint32_t>(sizeof(row));
                const std::string row_id =
                    "jing.memory.note." + std::to_string(index);
                row.id = row_id.c_str();
                row.parent = "jing.memory.panel";
                row.role = "label";
                const std::string note_name =
                    "#" + std::to_string(note.id);
                row.name = note_name.c_str();
                row.description = note.text.c_str();
                row.value = note.text.c_str();
                const Rect row_rect = memory_note_delete_rect(slot);
                const Rect row_text = memory_note_text_box(slot);
                row.bounds[0] = row_text.x;
                row.bounds[1] = row_text.y;
                row.bounds[2] = row_text.width;
                row.bounds[3] = row_text.height;
                row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                set_dynamic_node(row);
                libliui_agency_node_desc remove{};
                remove.struct_size =
                    static_cast<std::uint32_t>(sizeof(remove));
                const std::string remove_id =
                    "jing.memory.delete." + std::to_string(index);
                remove.id = remove_id.c_str();
                remove.parent = row_id.c_str();
                remove.role = "button";
                remove.name = "删除";
                remove.description = "删除这条记忆笔记";
                remove.bounds[0] = row_rect.x;
                remove.bounds[1] = row_rect.y;
                remove.bounds[2] = row_rect.width;
                remove.bounds[3] = row_rect.height;
                remove.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                remove.actions = invoke_actions;
                remove.action_count = 1;
                set_dynamic_node(remove);
            }
            for (std::size_t slot = 0; slot < memory_todos_panel_rows &&
                 memory_todos_scroll_ + slot < todo_snapshot_.size(); ++slot) {
                const std::size_t index = memory_todos_scroll_ + slot;
                const jing::SessionTodoItem &todo =
                    todo_snapshot_[index];
                libliui_agency_node_desc row{};
                row.struct_size =
                    static_cast<std::uint32_t>(sizeof(row));
                const std::string row_id =
                    "jing.todo.row." + std::to_string(index);
                row.id = row_id.c_str();
                row.parent = "jing.memory.panel";
                row.role = "label";
                row.name = todo.status.c_str();
                row.description = todo.content.c_str();
                row.value = todo.content.c_str();
                const Rect row_rect = memory_todo_toggle_rect(slot);
                const Rect row_text = memory_todo_text_box(slot);
                row.bounds[0] = row_text.x;
                row.bounds[1] = row_text.y;
                row.bounds[2] = row_text.width;
                row.bounds[3] = row_text.height;
                row.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                set_dynamic_node(row);
                libliui_agency_node_desc toggle{};
                toggle.struct_size =
                    static_cast<std::uint32_t>(sizeof(toggle));
                const std::string toggle_id =
                    "jing.todo.toggle." + std::to_string(index);
                toggle.id = toggle_id.c_str();
                toggle.parent = row_id.c_str();
                toggle.role = "button";
                toggle.name =
                    todo.status == "completed" ? "恢复" : "完成";
                toggle.description = "切换这个待办的状态";
                toggle.bounds[0] = row_rect.x;
                toggle.bounds[1] = row_rect.y;
                toggle.bounds[2] = row_rect.width;
                toggle.bounds[3] = row_rect.height;
                toggle.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                toggle.actions = invoke_actions;
                toggle.action_count = 1;
                set_dynamic_node(toggle);
            }
            libliui_agency_node_desc close{};
            close.struct_size =
                static_cast<std::uint32_t>(sizeof(close));
            close.id = "jing.memory.close";
            close.parent = "jing.memory.panel";
            close.role = "button";
            close.name = "关闭";
            close.description = "关闭记忆与待办面板";
            const Rect close_rect = memory_close_rect();
            close.bounds[0] = close_rect.x;
            close.bounds[1] = close_rect.y;
            close.bounds[2] = close_rect.width;
            close.bounds[3] = close_rect.height;
            close.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
            close.actions = invoke_actions;
            close.action_count = 1;
            set_dynamic_node(close);
        }

        static const char *wish_actions[] = {
            "focus", "set_text", "set_text_selection"};
        libliui_agency_node_desc wish_node{};
        wish_node.struct_size =
            static_cast<std::uint32_t>(sizeof(wish_node));
        wish_node.id = "jing.wish";
        wish_node.parent = "jing.window";
        wish_node.role = "text_field";
        wish_node.name = "愿望";
        wish_node.description = "输入要交给景的愿望";
        const std::string_view wish_text = input_text();
        wish_node.value =
            wish_text.empty() ? "" : wish_text.data();
        const Rect field = layout.input_field;
        wish_node.bounds[0] = field.x;
        wish_node.bounds[1] = field.y;
        wish_node.bounds[2] = field.width;
        wish_node.bounds[3] = field.height;
        wish_node.flags =
            LIBLIUI_AGENCY_NODE_HAS_TEXT |
            LIBLIUI_AGENCY_NODE_EDITABLE |
            LIBLIUI_AGENCY_NODE_FOCUSABLE |
            ((input_focused_ && view_state_.focused_control_id.empty())
                 ? LIBLIUI_AGENCY_NODE_FOCUSED
                 : 0u);
        wish_node.caret =
            input_edit_ ? input_edit_->cursor() : 0;
        wish_node.anchor =
            input_edit_ ? input_edit_->anchor() : 0;
        wish_node.actions = wish_actions;
        wish_node.action_count = 3;
        set_node(wish_node);

        static const char *scroll_actions[] = {"scroll"};
        libliui_agency_node_desc chat_scroll_node{};
        chat_scroll_node.struct_size =
            static_cast<std::uint32_t>(sizeof(chat_scroll_node));
        chat_scroll_node.id = "jing.chat";
        chat_scroll_node.parent = "jing.window";
        chat_scroll_node.role = "scroll_pane";
        chat_scroll_node.name = "会话";
        chat_scroll_node.description = "当前聊天视口";
        const Rect chat_viewport = conversation_viewport_rect();
        chat_scroll_node.bounds[0] = chat_viewport.x;
        chat_scroll_node.bounds[1] = chat_viewport.y;
        chat_scroll_node.bounds[2] = chat_viewport.width;
        chat_scroll_node.bounds[3] = chat_viewport.height;
        chat_scroll_node.flags =
            LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
        chat_scroll_node.numeric_value = conversation_scroll_target_;
        const std::string chat_scroll_value_str = std::to_string(conversation_scroll_);
        chat_scroll_node.value = chat_scroll_value_str.c_str();
        chat_scroll_node.numeric_min = 0.0;
        chat_scroll_node.numeric_max = conversation_max_scroll();
        chat_scroll_node.numeric_increment = 48.0;
        chat_scroll_node.actions = scroll_actions;
        chat_scroll_node.action_count = 1;
        set_node(chat_scroll_node);

        libliui_agency_node_desc log_scroll_node{};
        log_scroll_node.struct_size =
            static_cast<std::uint32_t>(sizeof(log_scroll_node));
        log_scroll_node.id = "jing.log";
        log_scroll_node.parent = "jing.window";
        log_scroll_node.role = "scroll_pane";
        log_scroll_node.name = "控制流";
        log_scroll_node.description = "右侧系统控制流视口";
        const Rect log_viewport = system_rect();
        log_scroll_node.bounds[0] = log_viewport.x;
        log_scroll_node.bounds[1] = log_viewport.y;
        log_scroll_node.bounds[2] = log_viewport.width;
        log_scroll_node.bounds[3] = log_viewport.height;
        log_scroll_node.flags =
            LIBLIUI_AGENCY_NODE_HAS_NUMERIC;
        log_scroll_node.numeric_value = system_scroll_target_;
        log_scroll_node.numeric_min = 0.0;
        log_scroll_node.numeric_max = system_max_scroll();
        log_scroll_node.numeric_increment = 48.0;
        log_scroll_node.actions = scroll_actions;
        log_scroll_node.action_count = 1;
        set_node(log_scroll_node);

        libliui_agency_node_desc status_node{};
        status_node.struct_size =
            static_cast<std::uint32_t>(sizeof(status_node));
        status_node.id = "jing.status";
        status_node.parent = "jing.window";
        status_node.role = "label";
        status_node.name = "状态";
        status_node.value = status.c_str();
        status_node.bounds[0] = layout.status_label.x;
        status_node.bounds[1] = layout.status_label.y;
        status_node.bounds[2] = layout.status_label.width;
        status_node.bounds[3] = layout.status_label.height;
        status_node.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
        set_node(status_node);

        libliui_agency_node_desc session_node{};
        session_node.struct_size =
            static_cast<std::uint32_t>(sizeof(session_node));
        session_node.id = "jing.session";
        session_node.parent = "jing.window";
        session_node.role = "label";
        session_node.name = "当前会话";
        const std::string session_id_text =
            session_store ? session_store->current_id() : std::string{};
        const std::string session_title_text =
            session_store ? session_store->current_title()
                          : std::string("新对话");
        session_node.description = session_id_text.c_str();
        session_node.value = session_title_text.c_str();
        session_node.bounds[0] = layout.session_anchor.x;
        session_node.bounds[1] = layout.session_anchor.y;
        session_node.bounds[2] = layout.session_anchor.width;
        session_node.bounds[3] = layout.session_anchor.height;
        session_node.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
        set_node(session_node);

        static const char *search_actions[] = {"focus", "set_text"};
        libliui_agency_node_desc search_node{};
        search_node.struct_size =
            static_cast<std::uint32_t>(sizeof(search_node));
        search_node.id = "jing.search";
        search_node.parent = "jing.window";
        search_node.role = "text_field";
        search_node.name = "搜索";
        const std::string search_description =
            search_active()
                ? std::string("FTS 搜索结果 ") +
                      std::to_string(search_hits_.size()) + " 条"
                : std::string("搜索当前或全部会话");
        const std::string search_value(search_text());
        search_node.description = search_description.c_str();
        search_node.value =
            search_value.empty() ? "" : search_value.c_str();
        const Rect search_field = layout.search_field;
        search_node.bounds[0] = search_field.x;
        search_node.bounds[1] = search_field.y;
        search_node.bounds[2] = search_field.width;
        search_node.bounds[3] = search_field.height;
        search_node.flags =
            LIBLIUI_AGENCY_NODE_HAS_TEXT |
            LIBLIUI_AGENCY_NODE_EDITABLE |
            LIBLIUI_AGENCY_NODE_FOCUSABLE |
            (search_focused_ ? LIBLIUI_AGENCY_NODE_FOCUSED : 0u);
        search_node.actions = search_actions;
        search_node.action_count = 2;
        search_node.caret = search_edit_ ? search_edit_->cursor() : 0;
        search_node.anchor = search_edit_ ? search_edit_->anchor() : 0;
        set_node(search_node);

        static const char *approval_actions[] = {
            "allow", "deny", "allow_turn", "remember"};
        libliui_agency_node_desc approval_node{};
        approval_node.struct_size =
            static_cast<std::uint32_t>(sizeof(approval_node));
        approval_node.id = "jing.approval";
        approval_node.parent = "jing.window";
        approval_node.role = "dialog";
        approval_node.name = "工具审批";
        approval_node.description = "当前等待确认的系统操作";
        approval_node.value =
            approval_command_ ? approval_command_->c_str() : "";
        approval_node.bounds[0] = approval_panel_rect().x;
        approval_node.bounds[1] = approval_panel_rect().y;
        approval_node.bounds[2] = approval_panel_rect().width;
        approval_node.bounds[3] = approval_panel_rect().height;
        approval_node.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
        if (approval_command_) {
            approval_node.actions = approval_actions;
            approval_node.action_count = 4;
        }
        set_node(approval_node);
        if (approval_command_) {
            const auto add_approval_button =
                [&](const char *id, const Rect &rect,
                    const char *name, const char *description) {
                    libliui_agency_node_desc button{};
                    button.struct_size =
                        static_cast<std::uint32_t>(sizeof(button));
                    button.id = id;
                    button.parent = "jing.approval";
                    button.role = "button";
                    button.name = name;
                    button.description = description;
                    button.bounds[0] = rect.x;
                    button.bounds[1] = rect.y;
                    button.bounds[2] = rect.width;
                    button.bounds[3] = rect.height;
                    button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                    if (approval_host_only_enabled()) {
                        button.flags |= LIBLIUI_AGENCY_NODE_HOST_ONLY;
                    }
                    button.actions = invoke_actions;
                    button.action_count = 1;
                    set_dynamic_node(button);
                };
            add_approval_button(
                "jing.approval.expand", approval_expand_rect(),
                approval_expanded_state() ? "收起" : "展开全部",
                "展开或收起完整命令预览");
            add_approval_button(
                "jing.approval.copy", approval_copy_rect(),
                "复制命令", "复制完整命令到剪贴板");
            add_approval_button(
                "jing.approval.remember", approval_remember_rect(),
                "本会话记住",
                "允许当前命令并在本会话记住该命令");
            add_approval_button(
                "jing.approval.allow_turn", approval_allow_turn_rect(),
                "本回合全部允许",
                "允许当前命令以及本回合之后的所有审批请求");
            add_approval_button(
                "jing.approval.allow", approval_allow_rect(),
                "允许执行", "允许执行当前等待确认的系统操作");
            add_approval_button(
                "jing.approval.deny", approval_deny_rect(),
                "拒绝", "拒绝当前等待确认的系统操作");
        }
        if (!agency_auth_queue_.empty()) {
            const PendingAgencyAuth &front_auth = agency_auth_queue_.front();
            libliui_agency_node_desc card{};
            card.struct_size = static_cast<std::uint32_t>(sizeof(card));
            card.id = "jing.agency_auth";
            card.parent = "jing.window";
            card.role = "dialog";
            card.name = "Agent 连接授权请求";
            const std::string desc_txt =
                "PID " + std::to_string(front_auth.pid) + " 请求接入（profile=" +
                front_auth.profile + "），队列剩余 " +
                std::to_string(agency_auth_queue_.size()) + " 个";
            card.description = desc_txt.c_str();
            card.flags = LIBLIUI_AGENCY_NODE_HOST_ONLY;
            set_dynamic_node(card);
            const struct { const char *id; const char *label; const char *desc; } kAuthBtns[2] = {
                {"jing.agency_auth.allow", "允许接入", "允许当前挂起的 Agent 连接通过握手"},
                {"jing.agency_auth.deny", "拒绝接入", "拒绝当前挂起的 Agent 连接"}};
            for (const auto &binfo : kAuthBtns) {
                libliui_agency_node_desc b{};
                b.struct_size = static_cast<std::uint32_t>(sizeof(b));
                b.id = binfo.id;
                b.parent = "jing.agency_auth";
                b.role = "button";
                b.name = binfo.label;
                b.description = binfo.desc;
                b.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE | LIBLIUI_AGENCY_NODE_HOST_ONLY;
                b.actions = invoke_actions;
                b.action_count = 1;
                set_dynamic_node(b);
            }
        }
        if (pending_question_) {
            const jing::UserQuestion &question = *pending_question_;
            const std::string header =
                question.header.empty() ? "需要你的选择"
                                        : question.header;
            libliui_agency_node_desc dialog{};
            dialog.struct_size =
                static_cast<std::uint32_t>(sizeof(dialog));
            dialog.id = "jing.question";
            dialog.parent = "jing.window";
            dialog.role = "dialog";
            dialog.name = header.c_str();
            dialog.description = "需要用户选择的决策";
            dialog.value = question.question.c_str();
            const Rect panel = question_panel_rect(question);
            dialog.bounds[0] = panel.x;
            dialog.bounds[1] = panel.y;
            dialog.bounds[2] = panel.width;
            dialog.bounds[3] = panel.height;
            dialog.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
            set_dynamic_node(dialog);
            const std::size_t opt_scroll = clamp_question_opt_scroll(question);
            const std::size_t vis_n = question_visible_option_count(question);
            for (std::size_t slot = 0; slot < vis_n; ++slot) {
                const std::size_t index = opt_scroll + slot;
                const std::string id =
                    "jing.question.option." +
                    std::to_string(index);
                const std::string label =
                    std::to_string(index + 1) + ". " +
                    question.options[index].label;
                const Rect rect =
                    question_option_rect(question, slot);
                libliui_agency_node_desc button{};
                button.struct_size =
                    static_cast<std::uint32_t>(sizeof(button));
                button.id = id.c_str();
                button.parent = "jing.question";
                button.role = "button";
                button.name = label.c_str();
                button.description =
                    question.options[index].description.c_str();
                button.bounds[0] = rect.x;
                button.bounds[1] = rect.y;
                button.bounds[2] = rect.width;
                button.bounds[3] = rect.height;
                button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                if (question_focus_index_ == static_cast<int>(index)) {
                    button.flags |= LIBLIUI_AGENCY_NODE_FOCUSED;
                }
                button.actions = invoke_actions;
                button.action_count = 1;
                set_dynamic_node(button);
            }
            if (question.allow_free_text) {
                static const char *question_text_actions[] = {
                    "focus", "set_text"};
                const Rect text_rect = question_text_rect(question);
                libliui_agency_node_desc text_node{};
                text_node.struct_size =
                    static_cast<std::uint32_t>(sizeof(text_node));
                text_node.id = "jing.question.text";
                text_node.parent = "jing.question";
                text_node.role = "text_field";
                text_node.name = "其他回答";
                text_node.description = "输入选项之外的补充回答";
                const std::string_view answer_text =
                    question_edit_ ? question_edit_->text()
                                   : std::string_view{};
                text_node.value =
                    answer_text.empty() ? "" : answer_text.data();
                text_node.bounds[0] = text_rect.x;
                text_node.bounds[1] = text_rect.y;
                text_node.bounds[2] = text_rect.width;
                text_node.bounds[3] = text_rect.height;
                text_node.flags =
                    LIBLIUI_AGENCY_NODE_HAS_TEXT |
                    LIBLIUI_AGENCY_NODE_EDITABLE |
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (question_focus_index_ < 0 ? LIBLIUI_AGENCY_NODE_FOCUSED : 0u);
                text_node.caret =
                    question_edit_ ? question_edit_->cursor() : 0;
                text_node.actions = question_text_actions;
                text_node.action_count = 2;
                set_dynamic_node(text_node);
                const Rect submit = question_submit_rect(question);
                libliui_agency_node_desc submit_button{};
                submit_button.struct_size =
                    static_cast<std::uint32_t>(sizeof(submit_button));
                submit_button.id = "jing.question.submit";
                submit_button.parent = "jing.question";
                submit_button.role = "button";
                submit_button.name = "使用此回答";
                submit_button.bounds[0] = submit.x;
                submit_button.bounds[1] = submit.y;
                submit_button.bounds[2] = submit.width;
                submit_button.bounds[3] = submit.height;
                submit_button.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE;
                submit_button.actions = invoke_actions;
                submit_button.action_count = 1;
                set_dynamic_node(submit_button);
            }
            const Rect skip = question_skip_rect(question);
            libliui_agency_node_desc skip_button{};
            skip_button.struct_size =
                static_cast<std::uint32_t>(sizeof(skip_button));
            skip_button.id = "jing.question.skip";
            skip_button.parent = "jing.question";
            skip_button.role = "button";
            skip_button.name = "跳过";
            skip_button.description = "跳过这个问题并继续";
            skip_button.bounds[0] = skip.x;
            skip_button.bounds[1] = skip.y;
            skip_button.bounds[2] = skip.width;
            skip_button.bounds[3] = skip.height;
            skip_button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
            skip_button.actions = invoke_actions;
            skip_button.action_count = 1;
            set_dynamic_node(skip_button);
        }
        if (goal_) {
            const jing::Goal &goal = *goal_;
            const Rect strip = goal_strip_rect();
            libliui_agency_node_desc goal_node{};
            goal_node.struct_size =
                static_cast<std::uint32_t>(sizeof(goal_node));
            goal_node.id = "jing.goal";
            goal_node.parent = "jing.window";
            goal_node.role = "label";
            goal_node.name = "目标";
            goal_node.description = goal.status.c_str();
            goal_node.value = goal.objective.c_str();
            goal_node.bounds[0] = strip.x;
            goal_node.bounds[1] = strip.y;
            goal_node.bounds[2] = strip.width;
            goal_node.bounds[3] = strip.height;
            goal_node.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
            set_dynamic_node(goal_node);
            const auto add_goal_button =
                [&](const char *id, const Rect &rect,
                    const char *name, const char *description) {
                    libliui_agency_node_desc button{};
                    button.struct_size =
                        static_cast<std::uint32_t>(sizeof(button));
                    button.id = id;
                    button.parent = "jing.goal";
                    button.role = "button";
                    button.name = name;
                    button.description = description;
                    button.bounds[0] = rect.x;
                    button.bounds[1] = rect.y;
                    button.bounds[2] = rect.width;
                    button.bounds[3] = rect.height;
                    button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                    button.actions = invoke_actions;
                    button.action_count = 1;
                    set_dynamic_node(button);
                };
            if (goal.status != "completed") {
                add_goal_button(
                    "jing.goal.toggle", goal_toggle_rect(),
                    goal.status == "active" ? "暂停" : "继续",
                    goal.status == "active" ? "暂停目标自动推进"
                                            : "继续目标自动推进");
            }
            add_goal_button("jing.goal.clear", goal_clear_rect(),
                            "清除", "清除当前目标");
        }

        const Rect sidebar_view = layout.session_viewport;
        if (!search_active()) {
            libliui_agency_node_desc sessions_node{};
            sessions_node.struct_size =
                static_cast<std::uint32_t>(sizeof(sessions_node));
            sessions_node.id = "jing.sessions";
            sessions_node.parent = "jing.window";
            sessions_node.role = "group";
            sessions_node.name = "会话";
            sessions_node.description = "会话列表";
            sessions_node.bounds[0] = sidebar_view.x;
            sessions_node.bounds[1] = sidebar_view.y;
            sessions_node.bounds[2] = sidebar_view.width;
            sessions_node.bounds[3] = sidebar_view.height;
            set_dynamic_node(sessions_node);
            const auto &items =
                cached_sidebar_session_items(sessions_snapshot);
            float item_y = sidebar_view.y - sidebar_scroll_;
            for (const SidebarSessionItem &item : items) {
                if (item.header) {
                    item_y += item.height;
                    continue;
                }
                if (item.session_index < session_summaries.size()) {
                    const jing::SessionSummary &summary =
                        session_summaries[item.session_index];
                    const std::string node_id =
                        "jing.session." + summary.id;
                    const std::string title =
                        summary.title.empty() ? "新对话"
                                              : summary.title;
                    std::string description =
                        summary.archived ? "已归档会话" : "会话";
                    if (!summary.parent_id.empty()) {
                        description += " · 分支";
                    }
                    const bool slot_running_desc =
                        session_slot_is_running(summary.id);
                    if (session_is_running_background(summary.id)) {
                        description += " · 运行中 · 后台运行";
                    } else if (slot_running_desc) {
                        description += " · 运行中";
                    }
                    const std::size_t pend_appr_desc =
                        pending_approval_count_for(summary.id);
                    if (pend_appr_desc > 0) {
                        description += " · 待审批(" +
                            std::to_string(pend_appr_desc) + ")";
                    } else if (!slot_running_desc) {
                        description += " · 空闲";
                    }
                    description += " · " +
                                   std::to_string(summary.entry_count) +
                                   " 条";
                    const std::string value = summary.id;
                    libliui_agency_node_desc session_node{};
                    session_node.struct_size =
                        static_cast<std::uint32_t>(
                            sizeof(session_node));
                    session_node.id = node_id.c_str();
                    session_node.parent = "jing.sessions";
                    session_node.role = "button";
                    session_node.name = title.c_str();
                    session_node.description = description.c_str();
                    session_node.value = value.c_str();
                    session_node.bounds[0] = sidebar_view.x;
                    session_node.bounds[1] = item_y;
                    session_node.bounds[2] = sidebar_view.width;
                    session_node.bounds[3] = item.height;
                    session_node.flags =
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                        (session_store &&
                                 summary.id == session_store->current_id()
                             ? LIBLIUI_AGENCY_NODE_SELECTED
                             : 0u);
                    session_node.actions = invoke_actions;
                    session_node.action_count = 1;
                    set_dynamic_node(session_node);
                }
                item_y += item.height;
            }
        } else {
            libliui_agency_node_desc results_node{};
            results_node.struct_size =
                static_cast<std::uint32_t>(sizeof(results_node));
            results_node.id = "jing.search_results";
            results_node.parent = "jing.window";
            results_node.role = "group";
            results_node.name = "搜索结果";
            const std::string results_description =
                std::to_string(search_hits_.size()) + " 条";
            results_node.description = results_description.c_str();
            results_node.bounds[0] = sidebar_view.x;
            results_node.bounds[1] = sidebar_view.y;
            results_node.bounds[2] = sidebar_view.width;
            results_node.bounds[3] = sidebar_view.height;
            set_dynamic_node(results_node);
            for (std::size_t index = 0;
                 index < search_hits_.size(); ++index) {
                const jing::SessionSearchHit &hit = search_hits_[index];
                const std::string node_id =
                    "jing.search_result." + hit.session_id + "." +
                    std::to_string(hit.seq);
                const std::string event_title =
                    hit.title.empty()
                        ? (hit.channel == "system" ? "控制流" : "聊天")
                        : hit.title;
                const std::string title =
                    session_title_for(hit.session_id) + " · " +
                    event_title;
                const std::string description =
                    std::string(hit.channel == "system" ? "控制流"
                                                         : "聊天") +
                    " · 事件 " +
                    std::to_string(hit.seq);
                libliui_agency_node_desc hit_node{};
                hit_node.struct_size =
                    static_cast<std::uint32_t>(sizeof(hit_node));
                hit_node.id = node_id.c_str();
                hit_node.parent = "jing.search_results";
                hit_node.role = "button";
                hit_node.name = title.c_str();
                hit_node.description = description.c_str();
                hit_node.value = hit.snippet.c_str();
                hit_node.bounds[0] = sidebar_view.x;
                hit_node.bounds[1] =
                    sidebar_view.y - sidebar_scroll_ +
                    static_cast<float>(index) * search_result_height;
                hit_node.bounds[2] = sidebar_view.width;
                hit_node.bounds[3] = search_result_height;
                hit_node.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (session_store &&
                             hit.session_id ==
                                 session_store->current_id()
                         ? LIBLIUI_AGENCY_NODE_SELECTED
                         : 0u);
                hit_node.actions = invoke_actions;
                hit_node.action_count = 1;
                set_dynamic_node(hit_node);
            }
        }

        const auto world_bg_slots = active_background_slots();
        if (!world_bg_slots.empty()) {
            const Rect strip = background_tasks_strip_rect();
            libliui_agency_node_desc group{};
            group.struct_size =
                static_cast<std::uint32_t>(sizeof(group));
            group.id = "jing.background";
            group.parent = "jing.window";
            group.role = "group";
            group.name = "后台任务";
            const std::string group_desc =
                std::to_string(world_bg_slots.size()) +
                " 个后台会话正在运行";
            group.description = group_desc.c_str();
            group.bounds[0] = strip.x;
            group.bounds[1] = strip.y;
            group.bounds[2] = strip.width;
            group.bounds[3] = strip.height;
            set_dynamic_node(group);
            const std::size_t rows = background_task_row_count();
            for (std::size_t index = 0; index < rows; ++index) {
                const BackgroundTurn &turn = *world_bg_slots[index];
                const std::string title =
                    turn.title.empty()
                        ? session_title_for(turn.session_id)
                        : turn.title;
                const std::string node_id =
                    "jing.background." + turn.session_id;
                std::string description = "后台运行 · " + turn.activity;
                const Rect row = background_task_row_rect(index);
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.background";
                item.role = "button";
                item.name = title.c_str();
                item.description = description.c_str();
                item.value = turn.session_id.c_str();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
        }
        if (session_context_menu_open_) {
            libliui_agency_node_desc menu{};
            menu.struct_size =
                static_cast<std::uint32_t>(sizeof(menu));
            menu.id = "jing.session_menu";
            menu.parent = "jing.window";
            menu.role = "menu";
            menu.name = "会话操作";
            menu.description = session_context_menu_archived_
                                   ? "已归档会话：取消归档或删除"
                                   : "会话：归档";
            menu.value = session_context_menu_id_.c_str();
            const Rect bounds = session_context_menu_rect();
            menu.bounds[0] = bounds.x;
            menu.bounds[1] = bounds.y;
            menu.bounds[2] = bounds.width;
            menu.bounds[3] = bounds.height;
            set_dynamic_node(menu);
            const auto sm_entries = build_menu_entries("session");
            for (int slot = 0; slot < static_cast<int>(sm_entries.size()); ++slot) {
                const JingMenuEntry &e = sm_entries[static_cast<std::size_t>(slot)];
                const bool sep = (static_cast<std::uint32_t>(e.flags) &
                    static_cast<std::uint32_t>(libliui::ui::MenuItemFlag::separator)) != 0;
                if (sep || e.node_id.empty()) {
                    continue;
                }
                const std::string label = e.label;
                const std::string node_id = e.node_id;
                const Rect row = session_context_menu_item_rect(slot);
                const std::string desc_s =
                    node_id == "jing.session_menu.toggle" ? "归档或取消归档这个会话" :
                    node_id == "jing.session_menu.rename" ? "重命名这个会话" :
                    node_id == "jing.session_menu.delete" ? "删除已归档会话树（需确认）" :
                    node_id == "jing.session_menu.fork" ? "从该会话创建分支" :
                    "导出该会话为 JSONL 与 HTML";
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.session_menu";
                item.role = "menu_item";
                item.name = label.c_str();
                item.description = desc_s.c_str();
                item.value = label.c_str();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
        }
        if (delete_session_pending_) {
            const Rect dialog = delete_session_dialog_rect();
            libliui_agency_node_desc confirm_dialog{};
            confirm_dialog.struct_size =
                static_cast<std::uint32_t>(sizeof(confirm_dialog));
            confirm_dialog.id = "jing.session_delete_confirm";
            confirm_dialog.parent = "jing.window";
            confirm_dialog.role = "dialog";
            confirm_dialog.name = "删除已归档会话";
            confirm_dialog.description =
                delete_session_pending_->tree_count > 1
                    ? "确认删除该会话及其分支（备份存档保留）"
                    : "确认删除该会话（备份存档保留）";
            confirm_dialog.value =
                delete_session_pending_->title.c_str();
            confirm_dialog.bounds[0] = dialog.x;
            confirm_dialog.bounds[1] = dialog.y;
            confirm_dialog.bounds[2] = dialog.width;
            confirm_dialog.bounds[3] = dialog.height;
            set_dynamic_node(confirm_dialog);
            const auto add_dialog_button =
                [&](const char *id, const Rect &rect, const char *name) {
                    libliui_agency_node_desc button{};
                    button.struct_size =
                        static_cast<std::uint32_t>(sizeof(button));
                    button.id = id;
                    button.parent = "jing.session_delete_confirm";
                    button.role = "button";
                    button.name = name;
                    button.bounds[0] = rect.x;
                    button.bounds[1] = rect.y;
                    button.bounds[2] = rect.width;
                    button.bounds[3] = rect.height;
                    button.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                        ((std::string_view(id) == "jing.session_delete_confirm.ok" &&
                          view_state_.confirm_dialog_focus == 0) ||
                         (std::string_view(id) == "jing.session_delete_confirm.cancel" &&
                          view_state_.confirm_dialog_focus == 1)
                             ? LIBLIUI_AGENCY_NODE_FOCUSED : 0u);
                    button.actions = invoke_actions;
                    button.action_count = 1;
                    set_dynamic_node(button);
                };
            add_dialog_button(
                "jing.session_delete_confirm.ok",
                delete_session_confirm_ok_rect(), "删除");
            add_dialog_button(
                "jing.session_delete_confirm.cancel",
                delete_session_confirm_cancel_rect(), "取消");
        }

        if (view_state_.confirm_dialog.open && !delete_session_pending_) {
            const Rect dialog = delete_session_dialog_rect();
            const std::string cid = "jing.confirm_dialog";
            libliui_agency_node_desc cdlg{};
            cdlg.struct_size = sizeof(cdlg);
            cdlg.id = cid.c_str();
            cdlg.parent = "jing.window";
            cdlg.role = "dialog";
            cdlg.name = view_state_.confirm_dialog.title.c_str();
            cdlg.description = view_state_.confirm_dialog.detail.c_str();
            cdlg.bounds[0] = dialog.x;
            cdlg.bounds[1] = dialog.y;
            cdlg.bounds[2] = dialog.width;
            cdlg.bounds[3] = dialog.height;
            set_dynamic_node(cdlg);
            const auto add_cbtn = [&](const char *id, const Rect &r,
                                      const std::string &label, bool focused) {
                libliui_agency_node_desc b{};
                b.struct_size = sizeof(b);
                b.id = id;
                b.parent = "jing.confirm_dialog";
                b.role = "button";
                b.name = label.c_str();
                b.bounds[0] = r.x;
                b.bounds[1] = r.y;
                b.bounds[2] = r.width;
                b.bounds[3] = r.height;
                b.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                          (focused ? LIBLIUI_AGENCY_NODE_FOCUSED : 0u);
                b.actions = invoke_actions;
                b.action_count = 1;
                set_dynamic_node(b);
            };
            add_cbtn("jing.confirm_dialog.ok", delete_session_confirm_ok_rect(),
                     view_state_.confirm_dialog.action_label,
                     view_state_.confirm_dialog_focus == 0);
            add_cbtn("jing.confirm_dialog.cancel", delete_session_confirm_cancel_rect(),
                     "取消", view_state_.confirm_dialog_focus == 1);
        }

        {
            // FE-12 渲染/滚动性能诊断节点（value 为 JSON 指标文本，供 LAP 量化验证无每帧全量重排）
            nlohmann::json perf;
            perf["frame_count"] = frame_count;
            perf["doc_rebuilds_total"] = conversation_view_cache_.doc_rebuild_count;
            perf["last_frame_doc_rebuilds"] = view_state_.last_frame_doc_rebuilds;
            perf["cached_documents"] = conversation_view_cache_.document_cache_.size();
            perf["entry_count"] = entries.size();
            const std::string perf_text = perf.dump();
            libliui_agency_node_desc pn{};
            pn.struct_size = sizeof(pn);
            pn.id = "jing.perf";
            pn.parent = "jing.window";
            pn.role = "label";
            pn.name = "渲染性能指标";
            pn.description = "帧计数与 DocumentFlow 文档重建计数（JSON）";
            pn.value = perf_text.c_str();
            pn.bounds[0] = 0; pn.bounds[1] = 0; pn.bounds[2] = 1; pn.bounds[3] = 1;
            set_dynamic_node(pn);
        }

        {
            // FE-09 右栏一键折叠/展开节点（常驻，宽/坐标与屏幕绘制完全同源）
            const Rect cr = right_collapse_button_rect();
            libliui_agency_node_desc cnode{};
            cnode.struct_size = sizeof(cnode);
            cnode.id = "jing.right.collapse";
            cnode.parent = "jing.window";
            cnode.role = "button";
            cnode.name = view_state_.right_panel_collapsed ? "展开系统面板" : "折叠系统面板";
            cnode.description = "折叠或展开右侧系统 I/O 面板";
            cnode.value = view_state_.right_panel_collapsed ? "collapsed" : "expanded";
            cnode.bounds[0] = cr.x;
            cnode.bounds[1] = cr.y;
            cnode.bounds[2] = cr.width;
            cnode.bounds[3] = cr.height;
            cnode.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
            cnode.actions = invoke_actions;
            cnode.action_count = 1;
            set_dynamic_node(cnode);
        }
        if (!view_state_.right_panel_collapsed &&
            view_state_.system_view_mode == 0) {
            // FE-09 终端卡片模式的容器、输出文本节点、停止按钮与 PTY 输入行节点
            const Rect tv = system_rect();
            libliui_agency_node_desc troot{};
            troot.struct_size = sizeof(troot);
            troot.id = "jing.terminal";
            troot.parent = "jing.window";
            troot.role = "group";
            troot.name = "终端卡片视图";
            troot.description = "按作业分组的 shell 终端卡片";
            troot.bounds[0] = tv.x;
            troot.bounds[1] = tv.y;
            troot.bounds[2] = tv.width;
            troot.bounds[3] = tv.height;
            set_dynamic_node(troot);

            const auto groups = build_terminal_groups();
            const auto layouts = compute_terminal_card_layouts(groups);
            for (const auto &l : layouts) {
                const auto &g = groups[l.group_pos];
                const std::string out_id = "jing.terminal.output." + g.key;
                libliui_agency_node_desc onode{};
                onode.struct_size = sizeof(onode);
                onode.id = out_id.c_str();
                onode.parent = "jing.terminal";
                onode.role = "log";
                onode.name = g.command.c_str();
                onode.description = "终端实时输出文本";
                std::string oval = g.output;
                if (oval.size() > 16000) {
                    oval = oval.substr(oval.size() - 16000);
                }
                onode.value = oval.c_str();
                onode.bounds[0] = l.output.x;
                onode.bounds[1] = l.output.y;
                onode.bounds[2] = l.output.width;
                onode.bounds[3] = l.output.height;
                onode.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
                set_dynamic_node(onode);

                if (l.show_expand) {
                    libliui_agency_node_desc enode{};
                    enode.struct_size = sizeof(enode);
                    const std::string eid = "jing.terminal.expand." + g.key;
                    enode.id = eid.c_str();
                    enode.parent = "jing.terminal";
                    enode.role = "button";
                    const std::string ename = l.expanded ? "收起" : "展开";
                    enode.name = ename.c_str();
                    enode.description = l.expanded
                        ? "收起终端输出为紧凑预览"
                        : "展开查看完整终端输出";
                    enode.bounds[0] = l.expand.x;
                    enode.bounds[1] = l.expand.y;
                    enode.bounds[2] = l.expand.width;
                    enode.bounds[3] = l.expand.height;
                    enode.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                        ((view_state_.focused_control_id == eid)
                             ? LIBLIUI_AGENCY_NODE_FOCUSED : 0u);
                    enode.actions = invoke_actions;
                    enode.action_count = 1;
                    set_dynamic_node(enode);
                }

                if (l.has_io) {
                    const std::string sid = "jing.terminal.stop." + g.job_id;
                    libliui_agency_node_desc snode{};
                    snode.struct_size = sizeof(snode);
                    snode.id = sid.c_str();
                    snode.parent = "jing.terminal";
                    snode.role = "button";
                    snode.name = "停止";
                    snode.description = "停止该 shell 作业";
                    snode.bounds[0] = l.stop.x;
                    snode.bounds[1] = l.stop.y;
                    snode.bounds[2] = l.stop.width;
                    snode.bounds[3] = l.stop.height;
                    snode.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE;
                    snode.actions = invoke_actions;
                    snode.action_count = 1;
                    set_dynamic_node(snode);

                    const std::string iid = "jing.terminal.input." + g.key;
                    libliui_agency_node_desc inode{};
                    inode.struct_size = sizeof(inode);
                    inode.id = iid.c_str();
                    inode.parent = "jing.terminal";
                    inode.role = "text_field";
                    inode.name = "终端输入行";
                    inode.description = "输入要发送到该 shell 作业的命令";
                    const auto dit = view_state_.terminal_drafts.find(g.key);
                    std::string dval =
                        (view_state_.terminal_focus_job_id == g.key && terminal_edit_)
                            ? std::string(terminal_edit_->text())
                            : (dit != view_state_.terminal_drafts.end() ? dit->second : "");
                    inode.value = dval.c_str();
                    inode.bounds[0] = l.input.x;
                    inode.bounds[1] = l.input.y;
                    inode.bounds[2] = l.input.width;
                    inode.bounds[3] = l.input.height;
                    inode.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT |
                                  LIBLIUI_AGENCY_NODE_EDITABLE |
                                  LIBLIUI_AGENCY_NODE_FOCUSABLE;
                    set_dynamic_node(inode);
                }
            }
        }

        if (permission_menu_open_ && !account_panel_open_) {
            libliui_agency_node_desc menu{};
            menu.struct_size =
                static_cast<std::uint32_t>(sizeof(menu));
            menu.id = "jing.permission_menu";
            menu.parent = "jing.window";
            menu.role = "menu";
            menu.name = "权限";
            menu.description = "选择文件与 shell 权限模式";
            const Rect bounds = permission_menu_rect();
            menu.bounds[0] = bounds.x;
            menu.bounds[1] = bounds.y;
            menu.bounds[2] = bounds.width;
            menu.bounds[3] = bounds.height;
            set_dynamic_node(menu);
            for (std::size_t index = 0;
                 index < kPermissionKeys.size(); ++index) {
                const std::string node_id =
                    "jing.permission." +
                    std::string(kPermissionKeys[index]);
                const Rect row = permission_menu_row_rect(
                    static_cast<int>(index));
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.permission_menu";
                item.role = "menu_item";
                item.name = kPermissionLabels[index].data();
                item.description = "选择权限模式";
                item.value = kPermissionKeys[index].data();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (kPermissionKeys[index] ==
                             jing::permission_mode_key(
                                 current_permission)
                         ? LIBLIUI_AGENCY_NODE_SELECTED
                         : 0u);
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
        }

        if (model_menu_open_ && !account_panel_open_ &&
            !permission_menu_open_) {
            libliui_agency_node_desc menu{};
            menu.struct_size =
                static_cast<std::uint32_t>(sizeof(menu));
            menu.id = "jing.model_menu";
            menu.parent = "jing.window";
            menu.role = "menu";
            menu.name = "模型";
            menu.description = "选择模型与思考强度";
            const std::vector<std::string> models = available_models();
            const Rect bounds = model_menu_rect(models.size());
            menu.bounds[0] = bounds.x;
            menu.bounds[1] = bounds.y;
            menu.bounds[2] = bounds.width;
            menu.bounds[3] = bounds.height;
            set_dynamic_node(menu);
            for (std::size_t index = 0;
                 index < models.size(); ++index) {
                const std::string node_id =
                    "jing.model_option." + models[index];
                const Rect row = model_menu_model_row_rect(
                    static_cast<int>(index), models.size());
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.model_menu";
                item.role = "menu_item";
                item.name = models[index].c_str();
                const std::string desc =
                    "选择模型" +
                    (model_supports_image_hint(models[index])
                         ? std::string("（支持原生视觉输入）")
                         : std::string("（纯文本输入）"));
                item.description = desc.c_str();
                item.value = models[index].c_str();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (current_model == models[index]
                         ? LIBLIUI_AGENCY_NODE_SELECTED
                         : 0u);
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
            for (std::size_t index = 0;
                 index < kReasoningEfforts.size(); ++index) {
                const std::string node_id =
                    "jing.effort_option." + std::string(
                        kReasoningEfforts[index]);
                const Rect row = model_menu_effort_row_rect(
                    static_cast<int>(index), models.size());
                const std::string label =
                    std::string(kReasoningLabels[index]) + " (" +
                    std::string(kReasoningEfforts[index]) + ")";
                libliui_agency_node_desc item{};
                item.struct_size =
                    static_cast<std::uint32_t>(sizeof(item));
                item.id = node_id.c_str();
                item.parent = "jing.model_menu";
                item.role = "menu_item";
                item.name = label.c_str();
                item.description = "选择思考强度";
                item.value = kReasoningEfforts[index].data();
                item.bounds[0] = row.x;
                item.bounds[1] = row.y;
                item.bounds[2] = row.width;
                item.bounds[3] = row.height;
                item.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (current_effort == kReasoningEfforts[index]
                         ? LIBLIUI_AGENCY_NODE_SELECTED
                         : 0u);
                item.actions = invoke_actions;
                item.action_count = 1;
                set_dynamic_node(item);
            }
        }

        if (account_panel_open_) {
            static const char *close_actions[] = {"close"};
            libliui_agency_node_desc panel{};
            panel.struct_size =
                static_cast<std::uint32_t>(sizeof(panel));
            panel.id = "jing.settings_panel";
            panel.parent = "jing.window";
            panel.role = "dialog";
            panel.name = "设置";
            panel.description = "景的设置面板";
            const Rect bounds = account_panel_rect();
            panel.bounds[0] = bounds.x;
            panel.bounds[1] = bounds.y;
            panel.bounds[2] = bounds.width;
            panel.bounds[3] = bounds.height;
            panel.actions = close_actions;
            panel.action_count = 1;
            set_dynamic_node(panel);
            const std::string_view active_tab_key =
                settings_tab_key(settings_tab_);
            for (std::size_t index = 0;
                 index < kSettingsTabKeys.size(); ++index) {
                const std::string node_id =
                    "jing.settings.tab." +
                    std::string(kSettingsTabKeys[index]);
                const Rect tab = settings_tab_rect(
                    static_cast<int>(index));
                const bool active =
                    kSettingsTabKeys[index] == active_tab_key;
                libliui_agency_node_desc tab_node{};
                tab_node.struct_size =
                    static_cast<std::uint32_t>(sizeof(tab_node));
                tab_node.id = node_id.c_str();
                tab_node.parent = "jing.settings_panel";
                tab_node.role = "tab";
                tab_node.name = kSettingsTabLabels[index].data();
                tab_node.description = "设置页签";
                const Rect tab_bounds = tab;
                tab_node.bounds[0] = tab_bounds.x;
                tab_node.bounds[1] = tab_bounds.y;
                tab_node.bounds[2] = tab_bounds.width;
                tab_node.bounds[3] = tab_bounds.height;
                tab_node.flags =
                    LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (active ? LIBLIUI_AGENCY_NODE_SELECTED : 0u);
                tab_node.actions = invoke_actions;
                tab_node.action_count = 1;
                set_dynamic_node(tab_node);
            }

            const auto add_settings_node =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view role, std::string_view name,
                    std::string_view description,
                    std::string_view value, std::uint32_t flags,
                    bool disabled, const char *const *actions,
                    std::uint32_t action_count) {
                    const std::string name_text(name);
                    const std::string description_text(description);
                    const std::string value_text(value);
                    libliui_agency_node_desc node{};
                    node.struct_size =
                        static_cast<std::uint32_t>(sizeof(node));
                    node.id = id.c_str();
                    node.parent = "jing.settings_panel";
                    node.role = role.data();
                    node.name = name_text.c_str();
                    node.description = description_text.c_str();
                    node.value = value_text.c_str();
                    node.bounds[0] = bounds.x;
                    node.bounds[1] = bounds.y;
                    node.bounds[2] = bounds.width;
                    node.bounds[3] = bounds.height;
                    node.flags = flags |
                                 (disabled
                                      ? LIBLIUI_AGENCY_NODE_DISABLED : 0u);
                    if (view_state_.focused_control_id == id) {
                        node.flags |= LIBLIUI_AGENCY_NODE_FOCUSED;
                    }
                    node.actions = actions;
                    node.action_count = action_count;
                    set_dynamic_node(node);
                };
            const auto add_settings_label =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view name,
                    std::string_view description,
                    std::string_view value) {
                    add_settings_node(id, bounds, "label", name,
                                      description, value, 0u, false,
                                      nullptr, 0);
                };
            const auto add_settings_button =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view name,
                    std::string_view description,
                    std::string_view value, bool disabled) {
                    add_settings_node(
                        id, bounds, "button", name, description, value,
                        LIBLIUI_AGENCY_NODE_FOCUSABLE, disabled,
                        invoke_actions, 1);
                };
            const auto add_settings_switch =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view name,
                    std::string_view description,
                    std::string_view value, bool checked,
                    bool disabled) {
                    add_settings_node(
                        id, bounds, "switch", name, description, value,
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                            (checked ? LIBLIUI_AGENCY_NODE_CHECKED : 0u),
                        disabled, invoke_actions, 1);
                };
            const auto add_settings_checkbox =
                [&](const std::string &id, const Rect &bounds,
                    std::string_view name,
                    std::string_view description,
                    std::string_view value, bool checked,
                    bool disabled) {
                    add_settings_node(
                        id, bounds, "checkbox", name, description, value,
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                            (checked ? LIBLIUI_AGENCY_NODE_CHECKED : 0u),
                        disabled, invoke_actions, 1);
                };


            switch (settings_tab_) {
            case SettingsTab::account: {
                const bool logged_in =
                    account && account->logged_in();
                std::string account_status =
                    logged_in ? "已连接" : "尚未连接";
                if (logged_in) {
                    const std::string name = account->name();
                    const std::string contact = account->contact();
                    if (!name.empty()) {
                        account_status += " · " + name;
                    }
                    if (!contact.empty()) {
                        account_status += " · " + contact;
                    }
                }
                const std::string world_auth_mode = session_store
                    ? session_store->app_setting("deepseek_auth_mode").value_or("auto")
                    : std::string("auto");
                account_status += " · 认证方式：" + auth_mode_label_for(world_auth_mode);
                if (account_busy_.load()) {
                    account_status = "正在处理 DeepSeek 账号…";
                }
                add_settings_label(
                    "jing.settings.account.status",
                    settings_row_slot(settings_account_row(), 0, 2, 184.0f),
                    "DeepSeek 账号", "账号连接状态",
                    account_status);
                std::string account_error;
                {
                    std::lock_guard lock(account_state_mutex_);
                    account_error = account_error_;
                }
                if (account_error.empty() && account) {
                    account_error = account->auth_invalid_reason();
                }
                if (!account_error.empty()) {
                    add_settings_label(
                        "jing.settings.account.error",
                        settings_row_slot(settings_account_row(), 1, 2, 184.0f),
                        "账号错误", "最近的账号错误",
                        account_error);
                }
                add_settings_button(
                    "jing.settings.account.action",
                    account_action_rect(),
                    logged_in ? "退出登录" : "连接 DeepSeek 账号",
                    "切换 DeepSeek 账号登录状态", {},
                    account_busy_.load());
                add_settings_button(
                    "jing.settings.auth_mode.auto", auth_mode_button_rect(0),
                    "认证方式：自动（账号优先，无账号回退 Key）",
                    "选择模型请求使用自动认证方式",
                    world_auth_mode == "auto" ? "当前" : "", false);
                add_settings_button(
                    "jing.settings.auth_mode.account", auth_mode_button_rect(1),
                    "认证方式：仅 DeepSeek 账号", "强制仅使用 DeepSeek 登录账号凭据",
                    world_auth_mode == "account" ? "当前" : "", false);
                add_settings_button(
                    "jing.settings.auth_mode.key", auth_mode_button_rect(2),
                    "认证方式：仅 API Key", "强制仅使用 DeepSeek API Key",
                    world_auth_mode == "api_key" ? "当前" : "", false);
                const bool world_wc = session_store &&
                    session_store->app_setting("web_chat_mode").value_or("off") == "on";
                add_settings_button(
                    "jing.settings.web_chat", web_chat_button_rect(),
                    world_wc ? "联网问答：已开启" : "联网问答：已关闭",
                    "切换免费服务端联网问答模式（仅 deepseek-flash 支持）",
                    world_wc ? "当前" : "", false);
                break;
            }
            case SettingsTab::workspace: {
                const std::string workspace =
                    agent
                        ? agent->workspace_root().string()
                        : (session_store
                               ? session_store
                                     ->app_setting("workspace_root")
                                     .value_or(
                                         default_workspace_root())
                               : default_workspace_root());
                add_settings_label(
                    "jing.settings.workspace.path",
                    settings_row_slot(settings_row_in_card(settings_workspace_dir_card(), 0.0f, 70.0f), 1, 2, 172.0f),
                    "默认工作区", "当前 Agent 工作区路径",
                    workspace);
                add_settings_button(
                    "jing.settings.workspace.pick",
                    workspace_pick_rect(), "选择工作区目录",
                    "打开系统目录选择器", {},
                    path_picker_busy_.load());
                const std::string mode_key =
                    session_store
                        ? session_store->app_setting("theme_mode")
                              .value_or("system")
                        : std::string("system");
                add_settings_button(
                    "jing.settings.theme.system",
                    theme_mode_button_rect(0), "外观：跟随系统",
                    "按桌面 color-scheme 自动切换浅色/深色",
                    mode_key == "system" ? "当前" : "", false);
                add_settings_button(
                    "jing.settings.theme.light",
                    theme_mode_button_rect(1), "外观：浅色",
                    "使用浅色主题",
                    mode_key == "light" ? "当前" : "", false);
                add_settings_button(
                    "jing.settings.theme.dark",
                    theme_mode_button_rect(2), "外观：深色",
                    "使用深色主题",
                    mode_key == "dark" ? "当前" : "", false);
                add_settings_button(
                    "jing.settings.reasoning.autofold",
                    reasoning_fold_button_rect(0), "思考：完成后折叠",
                    "流式展开，回合完成后折叠为摘要卡片",
                    view_state_.reasoning_auto_fold ? "当前" : "", false);
                add_settings_button(
                    "jing.settings.reasoning.keep",
                    reasoning_fold_button_rect(1), "思考：保持展开",
                    "回合完成后思考过程仍保持展开",
                    !view_state_.reasoning_auto_fold ? "当前" : "", false);
                break;
            }
            case SettingsTab::hosts: {
                const auto hosts = configured_hosts();
                const bool enabled = remote_connections_enabled();
                std::string current =
                    active_host_name_.empty()
                        ? std::string("本机")
                        : active_host_name_;
                if (remote_session_) {
                    if (!remote_local_daemon_) {
                        current += " · 远程会话";
                    }
                } else if (agent) {
                    const auto &host = agent->exec_host();
                    if (!host.hostname.empty()) {
                        current += " · " + host.hostname;
                    }
                }
                add_settings_label(
                    "jing.settings.hosts.current",
                    settings_row_slot(settings_hosts_exec_row(), 1, 2, 72.0f),
                    "执行主机", "当前 shell 与文件工具的执行主机",
                    current);
                add_settings_switch(
                    "jing.settings.hosts.remote_toggle",
                    host_toggle_rect(), "允许远程连接",
                    "打开后才建立 ssh 转发与远程会话窗口",
                    enabled ? "开" : "关", enabled, remote_session_);
                {
                    const std::string input_text(host_input_text());
                    libliui_agency_node_desc input_node{};
                    input_node.struct_size =
                        static_cast<std::uint32_t>(sizeof(input_node));
                    input_node.id = "jing.settings.hosts.input";
                    input_node.parent = "jing.settings_panel";
                    input_node.role = "text_field";
                    input_node.name = "远程连接目标";
                    input_node.description = "目标 IP 或 user@host";
                    input_node.value = input_text.c_str();
                    const Rect input_bounds = host_input_rect();
                    input_node.bounds[0] = input_bounds.x;
                    input_node.bounds[1] = input_bounds.y;
                    input_node.bounds[2] = input_bounds.width;
                    input_node.bounds[3] = input_bounds.height;
                    input_node.flags =
                        LIBLIUI_AGENCY_NODE_HAS_TEXT |
                        LIBLIUI_AGENCY_NODE_EDITABLE |
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                        (host_input_focused_
                             ? LIBLIUI_AGENCY_NODE_FOCUSED
                             : 0u) |
                        ((!enabled || remote_session_)
                             ? LIBLIUI_AGENCY_NODE_DISABLED
                             : 0u);
                    static const char *host_input_actions[] = {
                        "focus", "set_text"};
                    input_node.actions = host_input_actions;
                    input_node.action_count = 2;
                    input_node.caret =
                        host_edit_ ? host_edit_->cursor() : 0;
                    input_node.anchor =
                        host_edit_ ? host_edit_->anchor() : 0;
                    set_dynamic_node(input_node);
                }
                add_settings_button(
                    "jing.settings.hosts.add", host_add_rect(),
                    "添加主机", "探测目标并加入主机列表", {},
                    host_probe_busy_.load() || !enabled ||
                        remote_session_);
                add_settings_label(
                    "jing.settings.hosts.note",
                    settings_hosts_note_slot(),
                    "远程连接提示", "新建远程连接提示",
                    host_probe_note_);
                const std::size_t visible =
                    std::min<std::size_t>(hosts.size() + 1, 4);
                for (std::size_t index = 0; index < visible;
                     ++index) {
                    const std::string id =
                        "jing.settings.hosts.item." +
                        std::to_string(index);
                    const std::string label =
                        index == 0 ? std::string("本机")
                                   : hosts[index - 1].name;
                    const bool selected =
                        index == 0
                            ? active_host_name_.empty()
                            : hosts[index - 1].name ==
                                  active_host_name_;
                    const std::string value =
                        index == 0
                            ? std::string("本机")
                            : (!hosts[index - 1].ssh.empty()
                                   ? hosts[index - 1].ssh
                                   : hosts[index - 1].socket);
                    add_settings_node(
                        id,
                        host_row_rect(static_cast<int>(index)),
                        "button", label,
                        selected ? "当前窗口的主机"
                                 : "在新窗口打开该主机",
                        value,
                        LIBLIUI_AGENCY_NODE_FOCUSABLE |
                            (selected ? LIBLIUI_AGENCY_NODE_SELECTED
                                      : 0u),
                        false, invoke_actions, 1);
                    if (index > 0 && !remote_session_) {
                        const bool pending =
                            host_delete_pending_ ==
                            hosts[index - 1].name;
                        add_settings_button(
                            "jing.settings.hosts.delete." +
                                std::to_string(index - 1),
                            host_delete_rect(
                                static_cast<int>(index)),
                            pending ? "确认删除" : "删除",
                            "删除该主机（需二次确认）",
                            hosts[index - 1].name, false);
                    }
                }
                add_settings_label(
                    "jing.settings.hosts.hint",
                    settings_hosts_hint_slot(static_cast<float>(std::min<std::size_t>(hosts.size() + 1, 4)) * 34.0f),
                    "主机说明", "主机切换说明",
                    enabled
                        ? "本机始终本机；点击远程主机在独立窗口打开远程会话。"
                        : "允许远程连接已关闭：只使用本机；打开开关后可连接远程主机。");
                break;
            }
            case SettingsTab::backup: {
                const std::string backup_source =
                    session_store
                        ? session_store
                              ->app_setting("backup_source")
                              .value_or(default_workspace_root())
                        : default_workspace_root();
                const std::string git_backup =
                    session_store
                        ? session_store
                              ->app_setting("git_backup_path")
                              .value_or(std::string{})
                        : std::string{};
                const bool helper_available =
                    static_cast<bool>(resolve_backup_helper());
                const std::string source = backup_source_path();
                const bool is_subvolume =
                    !source.empty() &&
                    jing::is_btrfs_subvolume_root(source);
                const auto snapshots = snapshot_names();
                add_settings_label(
                    "jing.settings.backup.source",
                    settings_row_slot(settings_row_in_card(settings_backup_git_card(), 52.0f, 54.0f), 1, 2, 106.0f),
                    "默认备份范围", "当前备份源路径",
                    backup_source);
                add_settings_label(
                    "jing.settings.backup.git_path",
                    settings_row_slot(settings_row_in_card(settings_backup_git_card(), 0.0f, 52.0f), 1, 2, 100.0f),
                    "Git 备份目录", "当前 Git 备份目录",
                    git_backup.empty() ? "未设置" : git_backup);
                add_settings_button(
                    "jing.settings.backup.pick",
                    backup_git_pick_rect(), "选择 Git 备份目录",
                    "打开系统目录选择器", {},
                    path_picker_busy_.load());
                add_settings_button(
                    "jing.settings.backup.run",
                    backup_git_run_rect(), "立即 Git 备份",
                    "创建一次 Git 备份", {},
                    git_backup_busy_.load() || git_backup.empty() ||
                        busy_);
                add_settings_switch(
                    "jing.settings.backup.auto",
                    backup_git_auto_rect(),
                    "自动 Git 备份", "自动 Git 备份开关",
                    git_backup_enabled() ? "开" : "关",
                    git_backup_enabled(),
                    git_backup_busy_.load());
                add_settings_switch(
                    "jing.settings.backup.history",
                    backup_git_history_rect(),
                    "Git 历史轮换", "Git 历史自动归档开关",
                    git_history_retention_enabled() ? "开" : "关",
                    git_history_retention_enabled(),
                    git_backup.empty() ||
                        git_backup_busy_.load() || busy_);
                std::string backup_note = backup_note_;
                if (backup_note.empty() && session_store) {
                    const auto latest =
                        session_store->latest_backup("git");
                    if (latest) {
                        backup_note =
                            "最近 Git 备份 · " +
                            latest->ref.substr(
                                0, std::min<std::size_t>(
                                       latest->ref.size(), 12)) +
                            " · " +
                            entry_time_label(latest->created_at);
                    }
                }
                if (backup_note.empty()) {
                    backup_note =
                        "Git 备份目录应与工作区分离。";
                }
                add_settings_label(
                    "jing.settings.backup.note",
                    settings_row_slot(backup_git_auto_rect(), 1, 2, 62.0f),
                    "Git 备份状态", "最近 Git 备份或提示",
                    backup_note);
                add_settings_label(
                    "jing.settings.backup.history_note",
                    settings_row_slot(backup_git_history_rect(), 1, 2, 62.0f),
                    "历史轮换状态", "Git 历史轮换说明",
                    git_history_retention_enabled()
                        ? "Git 历史按阈值轮换归档；仅自动/检查点历史可被清理，手动/Agent/恢复前保留。"
                        : "Git 历史轮换关闭：不会自动归档或清理历史。");
                add_settings_switch(
                    "jing.settings.backup.helper_cache",
                    backup_helper_cache_rect(),
                    "备份授权缓存", "btrfs 授权缓存开关",
                    helper_auth_cache_enabled() ? "开" : "关",
                    helper_auth_cache_enabled(),
                    !helper_available || snapshot_busy_.load() ||
                        busy_);
                std::string helper_note = helper_auth_note_;
                if (helper_note.empty()) {
                    helper_note =
                        helper_auth_cache_enabled()
                            ? "授权缓存开启：下次 btrfs 授权后 30 分钟内免重复授权。"
                            : "未开启授权缓存：btrfs 操作每次经 Polkit 授权。";
                }
                add_settings_label(
                    "jing.settings.backup.helper_note",
                    settings_row_slot(backup_helper_cache_rect(), 1, 2, 62.0f),
                    "授权缓存状态", "btrfs helper 授权提示",
                    helper_note);
                add_settings_label(
                    "jing.settings.snapshots.source",
                    settings_row_slot(settings_row_in_card(settings_col_card_rect(true, 122.0f, 0.0f), 0.0f, 52.0f), 1, 2, 0.0f),
                    "快照源", "当前 btrfs 快照源路径",
                    source);
                add_settings_label(
                    "jing.settings.snapshots.status",
                    settings_row_slot(settings_row_in_card(settings_col_card_rect(true, 122.0f, 0.0f), 52.0f, 52.0f), 1, 2, 104.0f),
                    "快照源状态", "当前工作区是否 btrfs 子卷",
                    is_subvolume
                        ? "btrfs 子卷已就绪"
                        : "工作区不是 btrfs 子卷，需要先初始化");
                add_settings_button(
                    "jing.settings.snapshots.initialize",
                    backup_snapshot_init_rect(),
                    "初始化工作区子卷",
                    "将工作区初始化为 btrfs 子卷", {},
                    is_subvolume || snapshot_busy_.load() || busy_ ||
                        !helper_available);
                add_settings_button(
                    "jing.settings.snapshots.create",
                    backup_snapshot_create_rect(),
                    "创建 btrfs 快照", "创建一次 btrfs 快照", {},
                    !is_subvolume || snapshot_busy_.load() || busy_ ||
                        !helper_available);
                add_settings_switch(
                    "jing.settings.snapshots.auto",
                    backup_snapshot_auto_rect(), "自动快照",
                    "自动 btrfs 快照开关",
                    btrfs_snapshot_enabled() ? "开" : "关",
                    btrfs_snapshot_enabled(),
                    !is_subvolume || snapshot_busy_.load() || busy_ ||
                        !helper_available);
                std::string note = snapshot_note_;
                if (note.empty() && !helper_available) {
                    const auto helper = resolve_backup_helper();
                    note = helper ? std::string{}
                                  : helper.error();
                }
                if (!note.empty()) {
                    add_settings_label(
                        "jing.settings.snapshots.note",
                        settings_row_slot(settings_row_in_card(settings_col_card_rect(true, 122.0f, 0.0f), 104.0f, 52.0f), 1, 2, 104.0f),
                        "快照状态", "最近快照操作提示", note);
                }
                add_settings_label(
                    "jing.settings.snapshots.count",
                    settings_row_slot(backup_snapshot_auto_rect(), 1, 2, 62.0f),
                    "快照列表", "当前快照数量",
                    std::to_string(snapshots.size()));
                const std::size_t visible =
                    std::min<std::size_t>(snapshots.size(), 3);
                for (std::size_t index = 0; index < visible; ++index) {
                    const std::string item_name =
                        "jing.settings.snapshots.item." +
                        std::to_string(index);
                    const Rect row = snapshot_row_rect(
                        static_cast<int>(index));
                    add_settings_label(
                        item_name, row, "快照",
                        "btrfs 快照名称", snapshots[index]);
                    const bool pending =
                        snapshot_delete_pending_ == snapshots[index];
                    add_settings_button(
                        "jing.settings.snapshots.delete." +
                            std::to_string(index),
                        snapshot_delete_rect(
                            static_cast<int>(index)),
                        pending ? "确认删除" : "删除",
                        "删除该 btrfs 快照（需二次确认）",
                        snapshots[index],
                        snapshot_busy_.load() || busy_ ||
                            !helper_available);
                }
                const std::string state_root =
                    session_store ? session_store->root().string()
                                  : std::string{};
                const std::string destination = state_backup_path();
                add_settings_label(
                    "jing.settings.state.root",
                    settings_row_slot(settings_row_in_card(settings_backup_state_card(), 52.0f, 52.0f), 1, 2, 106.0f),
                    "状态数据目录", "当前状态数据库目录",
                    state_root);
                add_settings_label(
                    "jing.settings.state.destination",
                    settings_row_slot(settings_row_in_card(settings_backup_state_card(), 0.0f, 52.0f), 1, 2, 100.0f),
                    "状态备份目录", "当前状态备份目标",
                    destination.empty() ? "未设置" : destination);
                add_settings_button(
                    "jing.settings.state.pick",
                    backup_state_pick_rect(), "选择状态备份目录",
                    "打开系统目录选择器", {},
                    path_picker_busy_.load() ||
                        state_backup_busy_.load() ||
                        recovery_busy_.load());
                add_settings_button(
                    "jing.settings.state.run",
                    backup_state_run_rect(), "立即备份景状态",
                    "创建一次状态备份", {},
                    state_backup_busy_.load() || busy_ ||
                        destination.empty() || git_backup_busy_.load() ||
                        snapshot_busy_.load() ||
                        recovery_busy_.load() ||
                        path_picker_busy_.load());
                add_settings_switch(
                    "jing.settings.state.retention",
                    backup_state_retention_rect(), "状态自动保留",
                    "状态备份自动保留开关",
                    state_retention_enabled() ? "开" : "关",
                    state_retention_enabled(),
                    state_backup_busy_.load() || busy_ ||
                        path_picker_busy_.load());
                std::string state_note = state_backup_note_;
                if (state_note.empty() && session_store) {
                    const auto latest =
                        session_store->latest_backup("state");
                    if (latest) {
                        state_note = "最近状态备份: " +
                               std::filesystem::path(
                                   latest->target)
                                   .filename()
                                   .string() +
                               " · " +
                               entry_time_label(latest->created_at);
                    }
                }
                if (state_note.empty()) {
                    state_note = "状态备份需在停止景后离线恢复。";
                }
                add_settings_label(
                    "jing.settings.state.note",
                    settings_row_slot(backup_state_retention_rect(), 1, 2, 62.0f),
                    "状态备份提示", "最近状态备份或提示",
                    state_note);
                break;
            }
            case SettingsTab::recovery: {
                if (!recovery_backup_) {
                    const auto backups = recovery_backups();
                    add_settings_label(
                        "jing.settings.recovery.hint",
                        settings_recovery_hint_slot(),
                        "恢复", "恢复备份选择提示",
                        backups.empty()
                            ? "尚无可用备份记录"
                            : "选择一行查看备份差异");
                    const std::size_t visible =
                        std::min<std::size_t>(backups.size(), 8);
                    for (std::size_t index = 0;
                         index < visible; ++index) {
                        const auto &backup = backups[index];
                        std::string label =
                            (backup.kind == "git"
                                 ? "Git"
                                 : backup.kind == "btrfs"
                                       ? "btrfs"
                                       : backup.kind) +
                            std::string(" · ") +
                            truncate_text(backup.ref, 16) + " · " +
                            entry_time_label(backup.created_at);
                        if (!backup.source.empty()) {
                            label += " · " +
                                     std::filesystem::path(
                                         backup.source)
                                         .filename()
                                         .string();
                        }
                        add_settings_button(
                            "jing.settings.recovery.backup." +
                                std::to_string(index),
                            recovery_backup_row_rect(
                                static_cast<int>(index)),
                            truncate_text(label, 92),
                            "打开该备份的恢复差异", backup.ref, false);
                    }
                    if (backups.empty()) {
                        add_settings_button(
                            "jing.settings.recovery.go_backup",
                            recovery_go_backup_rect(),
                            "去备份",
                            "切换到备份页创建第一个备份",
                            "", false);
                    }
                } else {
                    const auto &backup = *recovery_backup_;
                    std::string header =
                        "恢复 · " +
                        (backup.kind == "git" ? "Git" : backup.kind) +
                        " " + truncate_text(backup.ref, 20);
                    add_settings_label(
                        "jing.settings.recovery.header",
                        settings_row_slot(settings_row_in_card(settings_recovery_detail_info_card(), 0.0f, 72.0f), 0, 2, 0.0f),
                        "恢复备份", "当前恢复比较的备份",
                        header);
                    std::string note = recovery_note_;
                    if (note.empty()) {
                        note = "恢复目标: " + backup_source_path() +
                               "；恢复前自动创建安全备份";
                    }
                    add_settings_label(
                        "jing.settings.recovery.note",
                        settings_row_slot(settings_row_in_card(settings_recovery_detail_info_card(), 0.0f, 72.0f), 1, 2, 0.0f),
                        "恢复提示", "当前恢复操作提示", note);
                    constexpr std::size_t visible_files = 7;
                    for (std::size_t row_index = 0;
                         row_index < visible_files; ++row_index) {
                        const std::size_t file_index =
                            recovery_scroll_ + row_index;
                        if (file_index >= recovery_files_.size()) {
                            break;
                        }
                        const jing::RecoveryFile &file =
                            recovery_files_[file_index];
                        std::string label = file.path;
                        if (!file.exists_in_workspace) {
                            label += "（当前缺失）";
                        }
                        add_settings_checkbox(
                            "jing.settings.recovery.file." +
                                std::to_string(file_index),
                            recovery_file_row_rect(
                                static_cast<int>(row_index)),
                            label, "恢复文件选择",
                            file.path,
                            file_index < recovery_selected_.size() &&
                                recovery_selected_[file_index] != 0,
                            recovery_busy_.load() || busy_);
                    }
                    std::size_t selected_count = 0;
                    for (const char selected : recovery_selected_) {
                        if (selected != 0) {
                            ++selected_count;
                        }
                    }
                    add_settings_button(
                        "jing.settings.recovery.restore_selected",
                        recovery_restore_selected_rect(),
                        "恢复选中 (" +
                            std::to_string(selected_count) + ")",
                        "恢复选中的文件", {},
                        selected_count == 0 || recovery_busy_.load() ||
                            busy_);
                    add_settings_button(
                        "jing.settings.recovery.restore_all",
                        recovery_restore_all_rect(), "恢复全部",
                        "恢复该备份中的全部文件", {},
                        recovery_files_.empty() ||
                            recovery_busy_.load() || busy_);
                    add_settings_button(
                        "jing.settings.recovery.back",
                        recovery_back_rect(), "返回列表",
                        "返回恢复备份列表", {},
                        recovery_busy_.load());
                    add_settings_button(
                        "jing.settings.recovery.export",
                        recovery_export_rect(), "导出离线包",
                        "选择目录导出恢复离线包", {},
                        recovery_busy_.load() ||
                            path_picker_busy_.load() ||
                            git_backup_busy_.load() ||
                            snapshot_busy_.load());
                }
                break;
            }
            }
            add_settings_button(
                "jing.settings.close", account_close_rect(),
                "关闭", "关闭设置面板", {}, false);
        }

        const Rect chat = conversation_viewport_rect();
        const Rect system = system_rect();
        // R11 AG-05：消息节点视口窗口投影 O(可见数)，历史几千条也不全量投影。
        const std::size_t visible_est = std::max<std::size_t>(
            8, static_cast<std::size_t>(std::max(80.0f, chat.height) / 56.0f));
        const std::size_t window_cap = std::min<std::size_t>(visible_est + 24, 96);
        const std::size_t total_n = entries.size();
        const std::size_t start_idx =
            total_n > window_cap ? total_n - window_cap : 0;
        std::vector<std::size_t> target_indices;
        target_indices.reserve(window_cap);
        for (std::size_t idx = start_idx; idx < total_n; ++idx) {
            target_indices.push_back(idx);
        }
        std::vector<std::string> old_to_remove;
        for (const std::string &old_id : published_message_ids_) {
            bool keep = false;
            for (std::size_t idx : target_indices) {
                if (old_id == "jing.message." + std::to_string(entries[idx].id)) {
                    keep = true;
                    break;
                }
            }
            if (!keep) old_to_remove.push_back(old_id);
        }
        if (!old_to_remove.empty() && world_ != nullptr) {
            std::vector<const char *> rp;
            rp.reserve(old_to_remove.size());
            for (const auto &s : old_to_remove) rp.push_back(s.c_str());
            (void)libliui_agency_world_remove_nodes_batch(
                world_, rp.data(), static_cast<std::uint32_t>(rp.size()));
        }
        published_message_ids_.clear();
        published_message_ids_.reserve(target_indices.size());
        for (std::size_t idx : target_indices) {
            const Entry &entry = entries[idx];
            const std::string id =
                "jing.message." + std::to_string(entry.id);
            libliui_agency_node_desc message{};
            message.struct_size =
                static_cast<std::uint32_t>(sizeof(message));
            message.id = id.c_str();
            message.parent = "jing.window";
            message.role = entry.channel == Entry::Channel::system
                               ? "log"
                               : "label";
            message.name = entry.title.c_str();
            message.description =
                entry.channel == Entry::Channel::system
                    ? "景的系统调用或 shell 输出"
                    : "景的对话消息";
            std::string preview_help;
            const std::string preview =
                world_message_preview(entry, preview_help);
            message.value = preview.c_str();
            if (!preview_help.empty()) {
                message.help_text = preview_help.c_str();
            }
            const Rect bounds =
                entry.channel == Entry::Channel::system ? system : chat;
            message.bounds[0] = bounds.x;
            message.bounds[1] = bounds.y;
            message.bounds[2] = bounds.width;
            message.bounds[3] = bounds.height;
            message.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT;
            if (entry.kind == Entry::Kind::process &&
                entry.channel == Entry::Channel::conversation) {
                message.actions = invoke_actions;
                message.action_count = 1;
            }
            set_node(message);
            published_message_ids_.push_back(id);
        }
        published_entry_count_ = entries.size();
        std::vector<std::string> dyn_to_remove;
        for (const std::string &id : dynamic_world_nodes_) {
            if (!next_dynamic_nodes.contains(id)) {
                dyn_to_remove.push_back(id);
            }
        }
        if (!dyn_to_remove.empty() && world_ != nullptr) {
            std::vector<const char *> dp2;
            dp2.reserve(dyn_to_remove.size());
            for (const auto &s : dyn_to_remove) dp2.push_back(s.c_str());
            (void)libliui_agency_world_remove_nodes_batch(
                world_, dp2.data(), static_cast<std::uint32_t>(dp2.size()));
        }
        dynamic_world_nodes_ = std::move(next_dynamic_nodes);
    }

} // namespace jing::app
