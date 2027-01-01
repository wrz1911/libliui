#include "libliui/agency/agency.h"

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <deque>
#include <memory>
#include <unordered_map>
#include <atomic>
#include <exception>
#include <iostream>
#include <algorithm>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include "agency/protocol.hpp"
#include "agency/world.hpp"

namespace {
    using Json = libliui::agency::Json;

    constexpr const char *kInvalidWorld = "invalid world";
    constexpr const char *kInvalidSession = "invalid session";

    std::string result_message(libliui_result result) {
        switch (result) {
            case LIBLIUI_RESULT_OK:
                return "ok";
            case LIBLIUI_RESULT_INVALID_ARGUMENT:
                return "invalid argument";
            case LIBLIUI_RESULT_UNSUPPORTED:
                return "unsupported";
            case LIBLIUI_RESULT_INVALID_STATE:
                return "invalid state";
            case LIBLIUI_RESULT_OUT_OF_MEMORY:
                return "out of memory";
            case LIBLIUI_RESULT_PLATFORM:
                return "platform error";
            case LIBLIUI_RESULT_INTERNAL:
                return "internal error";
        }
        return "unknown error";
    }

    bool parse_json(const char *text, Json &out, std::string &error) {
        try {
            out = Json::parse(text);
            return true;
        } catch (const std::exception &exception) {
            error = std::string("invalid JSON: ") + exception.what();
            return false;
        }
    }

    libliui_result allocate_text(std::string_view text, char **out,
                                 std::string &error) {
        char *buffer = static_cast<char *>(std::malloc(text.size() + 1));
        if (buffer == nullptr) {
            error = "out of memory";
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        if (!text.empty()) {
            std::memcpy(buffer, text.data(), text.size());
        }
        buffer[text.size()] = '\0';
        *out = buffer;
        return LIBLIUI_RESULT_OK;
    }

    libliui_result allocate_json(const Json &value, char **out,
                                 std::string &error) {
        try {
            return allocate_text(value.dump(), out, error);
        } catch (const std::exception &exception) {
            error = exception.what();
            return LIBLIUI_RESULT_INTERNAL;
        }
    }

    libliui_result parse_object(const char *text, Json &out, std::string &error,
                                std::string_view name) {
        if (text == nullptr || text[0] == '\0') {
            out = Json::object();
            return LIBLIUI_RESULT_OK;
        }
        if (!parse_json(text, out, error)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (!out.is_object()) {
            error = std::string(name) + " must be a JSON object";
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        return LIBLIUI_RESULT_OK;
    }

    const char *or_empty(const char *value) {
        return value == nullptr ? "" : value;
    }

    std::uint32_t to_internal_profiles(std::uint32_t profiles) {
        std::uint32_t result = 0;
        if ((profiles & LIBLIUI_AGENCY_PROFILE_AGENT) != 0) {
            result |= libliui::agency::kProfileAgent;
        }
        if ((profiles & LIBLIUI_AGENCY_PROFILE_AT) != 0) {
            result |= libliui::agency::kProfileAt;
        }
        return result;
    }

    std::uint32_t to_internal_capabilities(std::uint32_t capabilities) {
        std::uint32_t result = 0;
        if ((capabilities & LIBLIUI_AGENCY_CAPABILITY_OBSERVE) != 0) {
            result |= libliui::agency::kCapabilityObserve;
        }
        if ((capabilities & LIBLIUI_AGENCY_CAPABILITY_ACT) != 0) {
            result |= libliui::agency::kCapabilityAct;
        }
        if ((capabilities & LIBLIUI_AGENCY_CAPABILITY_INPUT) != 0) {
            result |= libliui::agency::kCapabilityInput;
        }
        if ((capabilities & LIBLIUI_AGENCY_CAPABILITY_COMMAND) != 0) {
            result |= libliui::agency::kCapabilityCommand;
        }
        if ((capabilities & LIBLIUI_AGENCY_CAPABILITY_TIME) != 0) {
            result |= libliui::agency::kCapabilityTime;
        }
        if ((capabilities & LIBLIUI_AGENCY_CAPABILITY_RENDER) != 0) {
            result |= libliui::agency::kCapabilityRender;
        }
        return result;
    }

    bool write_all_nb_timeout(int fd, std::string_view text, int timeout_ms) {
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(timeout_ms);
        std::size_t offset = 0;
        while (offset < text.size()) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) return false;
            const int remain = static_cast<int>(
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
            struct pollfd pfd{fd, POLLOUT, 0};
            const int pr = ::poll(&pfd, 1, remain > 0 ? remain : 1);
            if (pr < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            if (pr == 0) return false; // 写超时
            const ssize_t n = ::send(fd, text.data() + offset, text.size() - offset,
                                     MSG_NOSIGNAL | MSG_DONTWAIT);
            if (n > 0) {
                offset += static_cast<std::size_t>(n);
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
            return false;
        }
        return true;
    }


    constexpr std::size_t kServerInputLimit = 1u << 20;
    constexpr std::size_t kServerOutputLimit = 4u << 20;
    // R11：单条响应上限仍为 4MiB，但不再以 4MiB 作为整条连接积压断连阈值。
    constexpr std::size_t kSingleResponseLimit = 4u << 20;
    // 队列背压迟滞高低水位：积压 >=16MiB 暂停该 fd 读取（内核 UDS 背压客户端发送），<=4MiB 恢复。
    constexpr std::size_t kOutHighWater = 16u << 20;
    constexpr std::size_t kOutLowWater = 4u << 20;
    constexpr std::uint32_t kServerDefaultClients = 8;
    constexpr std::uint32_t kServerMaxClients = 128;

    bool append_raw_payload_lines(std::string &out, char *response,
                                  char *notifications) {
        std::string pending;
        bool ok = true;
        if (response != nullptr) {
            pending.append(response);
            pending.push_back('\n');
        }
        if (notifications != nullptr) {
            try {
                const Json array = Json::parse(notifications);
                if (array.is_array()) {
                    for (const Json &notification : array) {
                        pending.append(notification.dump());
                        pending.push_back('\n');
                    }
                } else {
                    ok = false;
                }
            } catch (const std::exception &) {
                ok = false;
            }
        }
        if (response != nullptr) {
            libliui_agency_string_free(response);
        }
        if (notifications != nullptr) {
            libliui_agency_string_free(notifications);
        }
        if (!ok || out.size() > kServerOutputLimit ||
            pending.size() > kServerOutputLimit - out.size()) {
            return false;
        }
        out.append(pending);
        return true;
    }

    std::string output_limit_error_line(std::string_view request_line) {
        Json id = nullptr;
        try {
            const Json request = Json::parse(request_line);
            if (request.is_object() && request.contains("id")) {
                id = request["id"];
            }
        } catch (const std::exception &) {
        }
        std::string line =
            Json{{"jsonrpc", "2.0"},
                 {"id", id},
                 {"error",
                  {{"code", -32002},
                   {"message", "response exceeds server output limit"}}}}
                .dump();
        line.push_back('\n');
        return line;
    }

    void drain_event_fd(int fd) {
        std::uint64_t value = 0;
        while (::read(fd, &value, sizeof(value)) > 0) {
        }
    }

    void wake_server(int fd) {
        const std::uint64_t one = 1;
        const ssize_t written = ::write(fd, &one, sizeof(one));
        (void)written;
    }

    bool remove_stale_socket(const char *path, libliui_result &result) {
        struct stat status {};
        if (::lstat(path, &status) != 0) {
            if (errno == ENOENT) {
                return true;
            }
            result = LIBLIUI_RESULT_PLATFORM;
            return false;
        }
        if (!S_ISSOCK(status.st_mode)) {
            result = LIBLIUI_RESULT_PLATFORM;
            return false;
        }
        struct sockaddr_un address {};
        const std::size_t length = std::strlen(path);
        if (length >= sizeof(address.sun_path)) {
            result = LIBLIUI_RESULT_INVALID_ARGUMENT;
            return false;
        }
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, path, length + 1);
        const int probe = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (probe < 0) {
            result = LIBLIUI_RESULT_PLATFORM;
            return false;
        }
        int connected = 0;
        do {
            connected = ::connect(
                probe,
                reinterpret_cast<const struct sockaddr *>(&address),
                sizeof(address));
        } while (connected != 0 && errno == EINTR);
        const int connect_errno = errno;
        ::close(probe);
        if (connected == 0) {
            result = LIBLIUI_RESULT_INVALID_STATE;
            return false;
        }
        if (connect_errno != ECONNREFUSED && connect_errno != ENOENT) {
            result = LIBLIUI_RESULT_PLATFORM;
            return false;
        }
        if (::unlink(path) != 0 && errno != ENOENT) {
            result = LIBLIUI_RESULT_PLATFORM;
            return false;
        }
        return true;
    }
struct ActionRoute {
    uint64_t token = 0;
    libliui_agency_action_fn handler = nullptr;
    libliui_agency_action_result_fn result_handler = nullptr;
    void *userdata = nullptr;
};
struct CommandRoute {
    uint64_t token = 0;
    libliui_agency_command_fn handler = nullptr;
    libliui_agency_command_result_fn result_handler = nullptr;
    void *userdata = nullptr;
};
struct InputRoute {
    uint64_t token = 0;
    libliui_agency_input_fn handler = nullptr;
    void *userdata = nullptr;
};

} // namespace

namespace {
struct ServerWake {
    std::mutex mu;
    int fd = -1;
};

void notify_world_changed_wake(const std::shared_ptr<ServerWake> &ws) {
    if (!ws) return;
    std::lock_guard<std::mutex> lk(ws->mu);
    if (ws->fd >= 0) {
        const uint64_t one = 1;
        (void)!::write(ws->fd, &one, sizeof(one));
    }
}
} // namespace

struct libliui_agency_world {
    libliui::agency::World model;
    libliui_agency_action_fn action_handler = nullptr;
    libliui_agency_command_fn command_handler = nullptr;
    libliui_agency_input_fn input_handler = nullptr;
    libliui_agency_render_fn render_handler = nullptr;
    libliui_agency_render_ex_fn render_ex_handler = nullptr;
    libliui_agency_desktop_observe_fn desktop_observe_handler = nullptr;
    libliui_agency_desktop_input_fn desktop_input_handler = nullptr;
    void *action_userdata = nullptr;
    void *command_userdata = nullptr;
    void *input_userdata = nullptr;
    void *render_userdata = nullptr;
    void *render_ex_userdata = nullptr;
    void *desktop_observe_userdata = nullptr;
    void *desktop_input_userdata = nullptr;
    libliui_agency_desktop_observe_async_fn desktop_observe_async_handler = nullptr;
    void *desktop_observe_async_userdata = nullptr;
    std::unordered_map<std::string, Json> action_json_cache;
    std::mutex server_wakes_mu;
    std::vector<std::weak_ptr<ServerWake>> server_wakes;
    std::vector<ActionRoute> action_routes;
    std::vector<CommandRoute> command_routes;
    std::vector<InputRoute> input_routes;
    uint64_t next_handler_token = 1;
    std::string last_error;
    std::string handler_error_text;
    libliui_result last_handler_result = LIBLIUI_RESULT_OK;

    explicit libliui_agency_world(libliui::agency::WorldDesc desc)
    : model(std::move(desc)) {}

    void fail(libliui_result result, std::string message) {
        last_error = std::move(message);
        (void)result;
    }
};

static void notify_world_changed(libliui_agency_world *world) {
    if (world == nullptr) return;
    std::lock_guard<std::mutex> lk(world->server_wakes_mu);
    auto &vec = world->server_wakes;
    for (size_t i = 0; i < vec.size();) {
        if (auto ws = vec[i].lock()) {
            notify_world_changed_wake(ws);
            ++i;
        } else {
            vec.erase(vec.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

static bool accept_handler_result(char *json, Json &result,
                                  std::string &error) {
    if (json == nullptr) {
        result = Json::object();
        return true;
    }
    try {
        Json parsed = Json::parse(json);
        std::free(json);
        if (!parsed.is_object()) {
            error = "handler result must be a JSON object";
            return false;
        }
        result = std::move(parsed);
        return true;
    } catch (const std::exception &exception) {
        std::free(json);
        error = std::string("invalid handler result JSON: ") +
                exception.what();
        return false;
    }
}

static void clear_handler_error_state(libliui_agency_world *world) {
    world->handler_error_text.clear();
    world->last_handler_result = LIBLIUI_RESULT_OK;
}

static std::string consume_handler_error(libliui_agency_world *world,
                                         char *err_msg, char *json_buf,
                                         libliui_result code,
                                         const std::string &fallback_text) {
    world->last_handler_result = code;
    std::string reason;
    if (err_msg != nullptr && err_msg[0] != '\0') {
        reason = err_msg;
    } else if (!world->handler_error_text.empty()) {
        reason = world->handler_error_text;
    } else if (json_buf != nullptr && json_buf[0] != '\0') {
        std::string candidate(json_buf);
        if (!candidate.empty() && candidate.front() == '"') {
            try {
                const auto parsed = Json::parse(candidate);
                if (parsed.is_string()) candidate = parsed.get<std::string>();
            } catch (...) {
            }
        }
        if (!candidate.empty() && candidate.front() != '{') {
            reason = candidate;
        }
    }
    std::free(err_msg);
    std::free(json_buf);
    world->handler_error_text.clear();
    return reason.empty() ? fallback_text : reason;
}

static void install_action_dispatcher(libliui_agency_world *world) {
    world->model.set_action_handler(
        [world](std::string_view node, std::string_view action,
                const Json &args, Json &result, std::string &error) -> bool {
            clear_handler_error_state(world);
            const std::string args_text = args.dump();
            const std::string node_text(node);
            const std::string action_text(action);
            for (const ActionRoute &route : world->action_routes) {
                if (route.result_handler != nullptr) {
                    char *json = nullptr;
                    char *err_msg = nullptr;
                    const libliui_result value = route.result_handler(
                        route.userdata, node_text.c_str(),
                        action_text.c_str(), args_text.c_str(), &json, &err_msg);
                    if (value == LIBLIUI_RESULT_UNSUPPORTED) {
                        std::free(json);
                        std::free(err_msg);
                        clear_handler_error_state(world);
                        continue;
                    }
                    if (value != LIBLIUI_RESULT_OK) {
                        error = consume_handler_error(
                            world, err_msg, json, value,
                            "action handler failed: " + result_message(value));
                        return false;
                    }
                    std::free(err_msg);
                    return accept_handler_result(json, result, error);
                }
                if (route.handler == nullptr) {
                    continue;
                }
                const libliui_result value = route.handler(
                    route.userdata, node_text.c_str(), action_text.c_str(),
                    args_text.c_str());
                if (value == LIBLIUI_RESULT_UNSUPPORTED) {
                    clear_handler_error_state(world);
                    continue;
                }
                if (value != LIBLIUI_RESULT_OK) {
                    world->last_handler_result = value;
                    error = !world->handler_error_text.empty()
                                ? world->handler_error_text
                                : ("action handler failed: " + result_message(value));
                    world->handler_error_text.clear();
                    return false;
                }
                world->handler_error_text.clear();
                result = Json::object();
                return true;
            }
            if (world->action_handler != nullptr) {
                const libliui_result value = world->action_handler(
                    world->action_userdata, node_text.c_str(),
                    action_text.c_str(), args_text.c_str());
                if (value != LIBLIUI_RESULT_OK) {
                    world->last_handler_result = value;
                    error = !world->handler_error_text.empty()
                                ? world->handler_error_text
                                : ("action handler failed: " + result_message(value));
                    world->handler_error_text.clear();
                    return false;
                }
                world->handler_error_text.clear();
                result = Json::object();
                return true;
            }
            error = world->action_routes.empty() ? "no action handler"
                                                  : "unsupported action";
            return false;
        });
}

static void install_command_dispatcher(libliui_agency_world *world) {
    world->model.set_command_handler(
        [world](std::string_view name, const Json &args, Json &result,
                std::string &error) -> bool {
            clear_handler_error_state(world);
            const std::string name_text(name);
            const std::string args_text = args.dump();
            for (const CommandRoute &route : world->command_routes) {
                if (route.result_handler != nullptr) {
                    char *json = nullptr;
                    char *err_msg = nullptr;
                    const libliui_result value = route.result_handler(
                        route.userdata, name_text.c_str(),
                        args_text.c_str(), &json, &err_msg);
                    if (value == LIBLIUI_RESULT_UNSUPPORTED) {
                        std::free(json);
                        std::free(err_msg);
                        clear_handler_error_state(world);
                        continue;
                    }
                    if (value != LIBLIUI_RESULT_OK) {
                        error = consume_handler_error(
                            world, err_msg, json, value,
                            "command handler failed: " + result_message(value));
                        return false;
                    }
                    std::free(err_msg);
                    return accept_handler_result(json, result, error);
                }
                if (route.handler == nullptr) {
                    continue;
                }
                const libliui_result value = route.handler(
                    route.userdata, name_text.c_str(), args_text.c_str());
                if (value == LIBLIUI_RESULT_UNSUPPORTED) {
                    clear_handler_error_state(world);
                    continue;
                }
                if (value != LIBLIUI_RESULT_OK) {
                    world->last_handler_result = value;
                    error = !world->handler_error_text.empty()
                                ? world->handler_error_text
                                : ("command handler failed: " + result_message(value));
                    world->handler_error_text.clear();
                    return false;
                }
                world->handler_error_text.clear();
                result = Json::object();
                return true;
            }
            if (world->command_handler != nullptr) {
                const libliui_result value = world->command_handler(
                    world->command_userdata, name_text.c_str(),
                    args_text.c_str());
                if (value != LIBLIUI_RESULT_OK) {
                    world->last_handler_result = value;
                    error = !world->handler_error_text.empty()
                                ? world->handler_error_text
                                : ("command handler failed: " + result_message(value));
                    world->handler_error_text.clear();
                    return false;
                }
                world->handler_error_text.clear();
                result = Json::object();
                return true;
            }
            error = world->command_routes.empty() ? "no command handler"
                                                  : "unsupported command";
            return false;
        });
}

static void install_input_dispatcher(libliui_agency_world *world) {
    world->model.set_input_handler(
        [world](const Json &event, std::string &error) -> bool {
            clear_handler_error_state(world);
            const std::string event_text = event.dump();
            for (const InputRoute &route : world->input_routes) {
                if (route.handler == nullptr) {
                    continue;
                }
                const libliui_result value = route.handler(
                    route.userdata, event_text.c_str());
                if (value == LIBLIUI_RESULT_UNSUPPORTED) {
                    clear_handler_error_state(world);
                    continue;
                }
                if (value != LIBLIUI_RESULT_OK) {
                    world->last_handler_result = value;
                    error = !world->handler_error_text.empty()
                                ? world->handler_error_text
                                : ("input handler failed: " + result_message(value));
                    world->handler_error_text.clear();
                    return false;
                }
                world->handler_error_text.clear();
                return true;
            }
            if (world->input_handler != nullptr) {
                const libliui_result value = world->input_handler(
                    world->input_userdata, event_text.c_str());
                if (value != LIBLIUI_RESULT_OK) {
                    world->last_handler_result = value;
                    error = !world->handler_error_text.empty()
                                ? world->handler_error_text
                                : ("input handler failed: " + result_message(value));
                    world->handler_error_text.clear();
                    return false;
                }
                world->handler_error_text.clear();
                return true;
            }
            error = world->input_routes.empty() ? "no input handler"
                                                : "unsupported input";
            return false;
        });
}

struct libliui_agency_session {
    libliui::agency::Protocol protocol;
    std::string last_error;

    libliui_agency_session(libliui_agency_world &world, std::string id,
                           libliui::agency::Grant grant = {})
    : protocol(world.model, std::move(id), grant) {
        protocol.enable_raw_snapshot();
    }

    void fail(std::string message) {
        last_error = std::move(message);
    }
};

namespace {
    libliui_result create_session(libliui_agency_world *world,
                                  const char *session_id,
                                  libliui::agency::Grant grant,
                                  libliui_agency_session **out) {
        if (out == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        *out = nullptr;
        if (world == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        try {
            const std::string id =
                (session_id == nullptr || session_id[0] == '\0') ? "s-1"
                                                                  : session_id;
            auto *session =
                new (std::nothrow) libliui_agency_session(*world, id, grant);
            if (session == nullptr) {
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
            *out = session;
            return LIBLIUI_RESULT_OK;
        } catch (const std::exception &) {
            return LIBLIUI_RESULT_INTERNAL;
        }
    }
} // namespace

struct libliui_agency_server_client {
    int fd = -1;
    libliui_agency_session *session = nullptr;
    std::uint64_t id = 0;
    std::uint64_t pending_authorization = 0;
    std::int64_t pending_started_ms = 0;
    std::string pending_hello;
    std::string pending_profile;
    std::uint32_t pending_profile_bit = 0;
    std::uint32_t pending_requested_capabilities = 0;
    std::uint32_t pending_offered_capabilities = 0;
    libliui_agency_peer peer{};
    std::string input;
    // R11 AG-02：响应队列与通知队列分离，偏移游标消费取代 output.erase(0, n) O(n^2) 搬移。
    std::deque<std::string> resp_q;
    std::deque<std::string> note_q;
    std::size_t resp_pos = 0;
    std::size_t note_pos = 0;
    std::size_t resp_bytes = 0;
    std::size_t note_bytes = 0;
    bool eof = false;
    bool closing = false;
    bool close_after_flush = false;
    bool read_paused = false;
    bool half_closed_wr = false;
    std::int64_t close_started_ms = 0;
    std::int64_t close_progress_ms = 0;
};

struct PendingAuthorization {
    std::uint64_t client_id = 0;
    std::int64_t created_ms = 0;
    libliui_agency_peer peer{};
    std::string profile;
    std::uint32_t requested_capabilities = 0;
    std::uint32_t offered_capabilities = 0;
    bool delivered = false;
};

struct PendingAuthorizationDecision {
    bool allow = false;
    std::uint32_t capabilities = 0;
};

struct libliui_agency_server {
    libliui_agency_world *world = nullptr;
    std::string socket_path;
    int listen_fd = -1;
    int wake_fd = -1;
    std::shared_ptr<ServerWake> wake_state;
    libliui_agency_fd_watch_fn fd_watch_fn = nullptr;
    void *fd_watch_userdata = nullptr;
    std::map<int, std::uint32_t> reported_fds;
    libliui_agency_grant grant {};
    bool has_grant = false;
    std::uint32_t max_clients = kServerDefaultClients;
    libliui_agency_authorize_fn authorize = nullptr;
    void *authorize_userdata = nullptr;
    bool authorize_at_hello = false;
    std::uint32_t pending_auth_timeout_ms = 60000;
    std::atomic<bool> stop_requested{false};
    std::atomic<bool> disconnect_all_requested{false};
    std::atomic<bool> serving{false};
    bool socket_bound = false;
    std::uint64_t next_session = 1;
    std::uint64_t next_client = 1;
    std::uint64_t next_authorization = 1;
    std::mutex authorization_mutex;
    std::map<std::uint64_t, PendingAuthorization> authorizations;
    std::map<std::uint64_t, PendingAuthorizationDecision>
        authorization_decisions;
    std::mutex client_info_mutex;
    std::vector<libliui_agency_client_info> client_infos;
    std::mutex disconnect_mutex;
    std::set<std::uint64_t> disconnect_requests;
    std::vector<libliui_agency_server_client> clients;
};

namespace {
    void close_server_client(libliui_agency_server *server,
                             libliui_agency_server_client &client) {
        if (server != nullptr && client.pending_authorization != 0) {
            std::lock_guard lock(server->authorization_mutex);
            server->authorizations.erase(client.pending_authorization);
            server->authorization_decisions.erase(
                client.pending_authorization);
            client.pending_authorization = 0;
        }
        if (client.fd >= 0) {
            ::close(client.fd);
            client.fd = -1;
        }
        if (client.session != nullptr) {
            libliui_agency_session_destroy(client.session);
            client.session = nullptr;
        }
    }

    void refresh_client_infos(libliui_agency_server *server) {
        std::vector<libliui_agency_client_info> next;
        next.reserve(server->clients.size());
        for (const libliui_agency_server_client &client : server->clients) {
            libliui_agency_client_info info{};
            info.struct_size =
                static_cast<std::uint32_t>(sizeof(info));
            info.client_id = client.id;
            info.peer = client.peer;
            info.peer.struct_size =
                static_cast<std::uint32_t>(sizeof(info.peer));
            info.state =
                client.session != nullptr
                    ? LIBLIUI_AGENCY_CLIENT_STATE_ACTIVE
                    : LIBLIUI_AGENCY_CLIENT_STATE_PENDING;
            std::string profile;
            if (client.session != nullptr) {
                profile = client.session->protocol.profile();
                info.capabilities =
                    client.session->protocol.capabilities();
            } else {
                profile = client.pending_profile;
                info.capabilities =
                    client.pending_requested_capabilities;
            }
            std::memset(info.profile, 0, sizeof(info.profile));
            std::strncpy(info.profile, profile.c_str(),
                         sizeof(info.profile) - 1);
            next.push_back(info);
        }
        std::lock_guard lock(server->client_info_mutex);
        server->client_infos = std::move(next);
    }

    std::int64_t steady_ms_now() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    bool client_queues_empty(const libliui_agency_server_client &client) {
        return client.resp_q.empty() && client.note_q.empty();
    }

    void queue_resp_line(libliui_agency_server_client &client, std::string line) {
        if (line.empty() || line.back() != '\n') line.push_back('\n');
        client.resp_bytes += line.size();
        client.resp_q.push_back(std::move(line));
    }

    void push_client_error_line(libliui_agency_server_client &client,
                                const Json &id, int code,
                                const std::string &message) {
        std::string out = Json{{"jsonrpc", "2.0"}, {"id", id},
                               {"error", Json{{"code", code}, {"message", message}}}}
                              .dump();
        queue_resp_line(client, std::move(out));
    }

    void push_client_error_reason_line(libliui_agency_server_client &client,
                                       const Json &id, int code,
                                       const std::string &message,
                                       const std::string &reason) {
        std::string out = Json{
            {"jsonrpc", "2.0"},
            {"id", id},
            {"error", Json{{"code", code},
                           {"message", message},
                           {"data", Json{{"reason", reason}}}}}}
            .dump();
        queue_resp_line(client, std::move(out));
    }

    void queue_note_line(libliui_agency_server_client &client, std::string line) {
        if (line.empty() || line.back() != '\n') line.push_back('\n');
        client.note_bytes += line.size();
        client.note_q.push_back(std::move(line));
    }

    bool enqueue_server_payload(libliui_agency_server_client &client,
                                char *response, char *notifications) {
        bool ok = true;
        if (response != nullptr) {
            std::string line(response);
            libliui_agency_string_free(response);
            if (line.size() > kSingleResponseLimit) {
                queue_resp_line(client, output_limit_error_line("response-too-large"));
                // output_limit_error_line 构造时 id=null 对超限也合规，但尽量取原 id 由 process 覆盖
            } else {
                queue_resp_line(client, std::move(line));
            }
        }
        if (notifications != nullptr) {
            libliui_agency_string_free(notifications);
        }
        return ok;
    }

    // 非阻塞单队列写循环：只推进偏移整数不 erase，单次唤醒最多写 8MiB 防单连接独占。
    int flush_one_deque(int fd, std::deque<std::string> &q, std::size_t &pos,
                        std::size_t &bytes, std::int64_t &progress_ms) {
        std::size_t budget = 8u << 20;
        bool progressed = false;
        while (!q.empty() && budget > 0) {
            const std::string &front = q.front();
            const std::size_t remain = front.size() - pos;
            const ssize_t sent = ::send(fd, front.data() + pos, remain,
                                        MSG_NOSIGNAL | MSG_DONTWAIT);
            if (sent > 0) {
                const std::size_t n = static_cast<std::size_t>(sent);
                pos += n;
                bytes = bytes >= n ? bytes - n : 0;
                budget = budget >= n ? budget - n : 0;
                progressed = true;
                if (pos >= front.size()) {
                    q.pop_front();
                    pos = 0;
                }
                continue;
            }
            if (sent < 0 && errno == EINTR) continue;
            if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            return -1; // 硬 I/O 错误（EPIPE/ECONNRESET 等）
        }
        if (progressed) progress_ms = steady_ms_now();
        return q.empty() ? 1 : 0;
    }

    bool flush_server_client(libliui_agency_server_client &client) {
        if (client.fd < 0) return false;
        // close_after_flush：粘滞标志置位后不再追加新帧；丢弃未开始写的订阅积压防堵住已生成响应尾包，
        // 保留队首已部分写出的帧直到最后一字节写完（绝不发半帧）。
        if (client.close_after_flush) {
            if (!client.note_q.empty() && client.note_pos > 0) {
                std::string keep = std::move(client.note_q.front());
                client.note_q.clear();
                client.note_q.push_back(std::move(keep));
                client.note_bytes = client.note_q.front().size();
                client.note_pos = 0;
            } else {
                client.note_q.clear();
                client.note_pos = 0;
                client.note_bytes = 0;
            }
        }
        // 响应队列优先（按帧边界串行写出），响应清空后再写通知队列；已部分写出的帧永远先续写完整。
        if (!client.resp_q.empty()) {
            if (flush_one_deque(client.fd, client.resp_q, client.resp_pos,
                                client.resp_bytes, client.close_progress_ms) < 0) {
                return false;
            }
        } else if (!client.note_q.empty()) {
            if (flush_one_deque(client.fd, client.note_q, client.note_pos,
                                client.note_bytes, client.close_progress_ms) < 0) {
                return false;
            }
        }
        if (client.close_after_flush && client_queues_empty(client) &&
            !client.half_closed_wr) {
            // UDS 优雅半关写：让对端在读完响应后看到干净 EOF 而不是裸 close 触发 RST 丢尾包。
            (void)::shutdown(client.fd, SHUT_WR);
            client.half_closed_wr = true;
        }
        return true;
    }

    void mark_close_after_flush(libliui_agency_server_client &client) {
        if (client.close_after_flush) return;
        client.close_after_flush = true;
        const auto now = steady_ms_now();
        client.close_started_ms = now;
        client.close_progress_ms = now;
        // 关闭临界区后不再接收新入站工作。
        client.input.clear();
    }

    [[maybe_unused]] void append_protocol_error(std::string &out, const Json &id, int code,
                               const std::string &message) {
        out.append(Json{{"jsonrpc", "2.0"},
                        {"id", id},
                        {"error", {{"code", code}, {"message", message}}}}
                       .dump());
        out.push_back('\n');
    }

    Json request_id_from_line(const std::string &line) {
        try {
            const Json request = Json::parse(line);
            if (request.is_object() && request.contains("id")) {
                return request["id"];
            }
        } catch (const std::exception &) {
        }
        return nullptr;
    }

    std::uint32_t capability_bit(std::string_view name) {
        if (name == "observe") {
            return LIBLIUI_AGENCY_CAPABILITY_OBSERVE;
        }
        if (name == "act") {
            return LIBLIUI_AGENCY_CAPABILITY_ACT;
        }
        if (name == "input") {
            return LIBLIUI_AGENCY_CAPABILITY_INPUT;
        }
        if (name == "command") {
            return LIBLIUI_AGENCY_CAPABILITY_COMMAND;
        }
        if (name == "time") {
            return LIBLIUI_AGENCY_CAPABILITY_TIME;
        }
        if (name == "render") {
            return LIBLIUI_AGENCY_CAPABILITY_RENDER;
        }
        return 0;
    }

    struct PendingHelloInfo {
        std::string profile;
        std::uint32_t profile_bit = 0;
        std::uint32_t requested_capabilities = 0;
        std::uint32_t offered_capabilities = 0;
    };

    bool parse_pending_hello(const Json &request,
                             const libliui_agency_grant *offered_grant,
                             bool has_grant, PendingHelloInfo &info,
                             int &error_code, std::string &error) {
        if (!request.is_object() || !request.contains("method") ||
            !request["method"].is_string() ||
            request["method"].get<std::string>() != "session.hello") {
            error_code = -32001;
            error = "session authorization required";
            return false;
        }
        const Json params = request.contains("params") ? request["params"]
                                                       : Json::object();
        if (!params.is_object()) {
            error_code = -32602;
            error = "params must be an object";
            return false;
        }
        if (!params.contains("protocol") || params["protocol"] !=
                                              "libliui-agency/0.3") {
            error_code = -32602;
            error = "unsupported protocol";
            return false;
        }
        if (params.contains("profile") &&
            !params["profile"].is_string()) {
            error_code = -32602;
            error = "profile must be a string";
            return false;
        }
        const std::string wanted_profile =
            params.value("profile", std::string("agent"));
        std::uint32_t profile_bit = 0;
        if (wanted_profile == "agent") {
            profile_bit = LIBLIUI_AGENCY_PROFILE_AGENT;
        } else if (wanted_profile == "at") {
            profile_bit = LIBLIUI_AGENCY_PROFILE_AT;
        } else {
            error_code = -32602;
            error = "unknown profile";
            return false;
        }
        const std::uint32_t profile_agent =
            LIBLIUI_AGENCY_PROFILE_AGENT;
        const std::uint32_t profile_at = LIBLIUI_AGENCY_PROFILE_AT;
        const std::uint32_t all_capabilities =
            LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
            LIBLIUI_AGENCY_CAPABILITY_ACT |
            LIBLIUI_AGENCY_CAPABILITY_INPUT |
            LIBLIUI_AGENCY_CAPABILITY_COMMAND |
            LIBLIUI_AGENCY_CAPABILITY_TIME |
            LIBLIUI_AGENCY_CAPABILITY_RENDER;
        const std::uint32_t offered_profiles =
            has_grant && offered_grant != nullptr
                ? offered_grant->profiles
                : (profile_agent | profile_at);
        if ((offered_profiles & profile_bit) == 0) {
            error_code = -32001;
            error = "profile not granted";
            return false;
        }
        const std::uint32_t offered_capabilities =
            has_grant && offered_grant != nullptr
                ? offered_grant->capabilities
                : all_capabilities;
        const std::uint32_t intrinsic =
            wanted_profile == "agent"
                ? all_capabilities
                : (LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                   LIBLIUI_AGENCY_CAPABILITY_ACT);
        std::uint32_t requested = intrinsic;
        if (params.contains("capabilities")) {
            if (!params["capabilities"].is_array()) {
                error_code = -32602;
                error = "capabilities must be an array";
                return false;
            }
            requested = 0;
            for (const Json &entry : params["capabilities"]) {
                if (!entry.is_string()) {
                    error_code = -32602;
                    error = "capability names must be strings";
                    return false;
                }
                const std::string name = entry.get<std::string>();
                const std::uint32_t bit = capability_bit(name);
                if (bit == 0) {
                    error_code = -32602;
                    error = "unknown capability: " + name;
                    return false;
                }
                requested |= bit;
            }
        }
        info.profile = wanted_profile;
        info.profile_bit = profile_bit;
        info.offered_capabilities = intrinsic & offered_capabilities;
        info.requested_capabilities = requested & info.offered_capabilities;
        return true;
    }

    bool handle_pending_hello(libliui_agency_server *server,
                              libliui_agency_server_client &client,
                              std::string line) {
        if (client.pending_authorization != 0) {
            Json id = request_id_from_line(line);
            std::string method;
            try {
                const Json parsed = Json::parse(line);
                if (parsed.is_object() && parsed.contains("method") &&
                    parsed["method"].is_string()) {
                    method = parsed["method"].get<std::string>();
                }
            } catch (const std::exception &) {
            }
            if (method == "session.hello") {
                push_client_error_reason_line(
                    client, id, -32001,
                    "duplicate session.hello while authorization pending",
                    "duplicate_hello_pending");
                mark_close_after_flush(client);
            } else {
                push_client_error_reason_line(
                    client, id, -32001,
                    "authorization pending: waiting for host decision",
                    "authorization_pending");
            }
            return true;
        }
        Json request;
        try {
            request = Json::parse(line);
        } catch (const std::exception &) {
            push_client_error_line(client, nullptr, -32700,
                                  "parse error");
            client.close_after_flush = true;
            return true;
        }
        const Json id = request_id_from_line(line);
        PendingHelloInfo info;
        int error_code = -32602;
        std::string error;
        if (!parse_pending_hello(request,
                                 server->has_grant ? &server->grant : nullptr,
                                 server->has_grant, info, error_code,
                                 error)) {
            push_client_error_line(client, id, error_code, error);
            client.close_after_flush = true;
            return true;
        }
        const std::uint64_t authorization_id =
            server->next_authorization++;
        {
            std::lock_guard lock(server->authorization_mutex);
            PendingAuthorization pending;
            pending.client_id = client.id;
            pending.created_ms = steady_ms_now();
            pending.peer = client.peer;
            pending.profile = info.profile;
            pending.requested_capabilities = info.requested_capabilities;
            pending.offered_capabilities = info.offered_capabilities;
            server->authorizations.emplace(authorization_id,
                                           std::move(pending));
        }
        client.pending_hello = std::move(line);
        client.pending_profile = info.profile;
        client.pending_profile_bit = info.profile_bit;
        client.pending_requested_capabilities = info.requested_capabilities;
        client.pending_offered_capabilities = info.offered_capabilities;
        client.pending_authorization = authorization_id;
        client.pending_started_ms = steady_ms_now();
        const Json note = Json{
            {"jsonrpc", "2.0"},
            {"method", "session.authorization_pending"},
            {"params", Json{{"request_id", authorization_id},
                            {"timeout_ms", server->pending_auth_timeout_ms}}}};
        queue_note_line(client, note.dump());
        (void)flush_server_client(client);
        return true;
    }

    void expire_pending_authorizations(libliui_agency_server *server) {
        const std::int64_t now = steady_ms_now();
        const std::int64_t ttl = static_cast<std::int64_t>(server->pending_auth_timeout_ms);
        for (libliui_agency_server_client &client : server->clients) {
            if (client.session != nullptr || client.pending_authorization == 0 ||
                client.close_after_flush || client.closing) {
                continue;
            }
            if (ttl <= 0 || now - client.pending_started_ms < ttl) {
                continue;
            }
            const std::uint64_t authorization_id = client.pending_authorization;
            const std::string hello_line = client.pending_hello;
            {
                std::lock_guard lock(server->authorization_mutex);
                server->authorizations.erase(authorization_id);
                server->authorization_decisions.erase(authorization_id);
            }
            client.pending_authorization = 0;
            client.pending_hello.clear();
            client.pending_profile.clear();
            client.pending_profile_bit = 0;
            client.pending_requested_capabilities = 0;
            client.pending_offered_capabilities = 0;
            push_client_error_reason_line(
                client, request_id_from_line(hello_line), -32001,
                "authorization_expired: pending hello authorization timed out",
                "authorization_expired");
            mark_close_after_flush(client);
            (void)flush_server_client(client);
        }
    }

    int pending_auth_ttl_timeout_ms(const libliui_agency_server *server, int current_timeout) {
        const std::int64_t now = steady_ms_now();
        const std::int64_t ttl = static_cast<std::int64_t>(server->pending_auth_timeout_ms);
        int best = current_timeout;
        for (const libliui_agency_server_client &client : server->clients) {
            if (client.session != nullptr || client.pending_authorization == 0 ||
                client.close_after_flush || client.closing) {
                continue;
            }
            std::int64_t remain = ttl - (now - client.pending_started_ms);
            if (remain < 1) remain = 1;
            if (remain > 2147483647LL) remain = 2147483647LL;
            const int r = static_cast<int>(remain);
            if (best < 0 || r < best) best = r;
        }
        return best;
    }

    void apply_pending_authorizations(libliui_agency_server *server) {
        for (libliui_agency_server_client &client : server->clients) {
            if (client.pending_authorization == 0) {
                continue;
            }
            const std::uint64_t authorization_id =
                client.pending_authorization;
            PendingAuthorizationDecision decision;
            bool found = false;
            {
                std::lock_guard lock(server->authorization_mutex);
                const auto decision_it =
                    server->authorization_decisions.find(authorization_id);
                const auto auth_it =
                    server->authorizations.find(authorization_id);
                if (decision_it != server->authorization_decisions.end() &&
                    auth_it != server->authorizations.end()) {
                    decision = decision_it->second;
                    server->authorization_decisions.erase(decision_it);
                    server->authorizations.erase(auth_it);
                    found = true;
                }
            }
            if (!found) {
                continue;
            }
            client.pending_authorization = 0;
            if (!decision.allow) {
                push_client_error_line(client,
                                      request_id_from_line(
                                          client.pending_hello),
                                      -32001, "authorization denied");
                client.close_after_flush = true;
                client.pending_hello.clear();
                client.pending_profile.clear();
                if (!flush_server_client(client)) {
                    client.closing = true;
                } else if (client_queues_empty(client)) {
                    client.closing = true;
                }
                continue;
            }
            libliui_agency_grant approved{};
            approved.struct_size =
                static_cast<std::uint32_t>(sizeof(approved));
            approved.profiles = client.pending_profile_bit;
            approved.capabilities =
                decision.capabilities &
                client.pending_requested_capabilities;
            libliui_agency_session *session = nullptr;
            const std::string session_id =
                "server-" + std::to_string(server->next_session++);
            const libliui_result created =
                libliui_agency_session_create_with_grant(
                    server->world, session_id.c_str(), &approved, &session);
            if (created != LIBLIUI_RESULT_OK || session == nullptr) {
                push_client_error_line(client, nullptr, -32603,
                                      "authorization session creation failed");
                client.close_after_flush = true;
                client.closing = true;
                continue;
            }
            char *response = nullptr;
            char *notifications = nullptr;
            const libliui_result handled =
                libliui_agency_session_handle_json(
                    session, client.pending_hello.c_str(), &response,
                    &notifications);
            if (handled != LIBLIUI_RESULT_OK) {
                libliui_agency_string_free(response);
                libliui_agency_string_free(notifications);
                libliui_agency_session_destroy(session);
                push_client_error_line(client, nullptr, -32603,
                                      "authorization hello failed");
                client.close_after_flush = true;
                client.closing = true;
                continue;
            }
            if (!enqueue_server_payload(client, response, notifications)) {
                libliui_agency_session_destroy(session);
                push_client_error_line(client, nullptr, -32603,
                                      "authorization hello failed");
                client.close_after_flush = true;
                client.closing = true;
                continue;
            }
            client.session = session;
            client.pending_hello.clear();
            client.pending_profile.clear();
            if (!flush_server_client(client)) {
                client.closing = true;
            }
        }
    }

    void push_client_notifications(libliui_agency_server_client &client) {
        if (client.session == nullptr || client.closing || client.close_after_flush ||
            client.half_closed_wr) {
            return;
        }
        // 1. 异步长任务（如 observe.desktop 后台等帧结果）投递进响应队列。
        auto async_lines = client.session->protocol.take_async_response_texts();
        for (auto &l : async_lines) {
            if (l.size() > kSingleResponseLimit + 1) {
                push_client_error_line(client, Json(nullptr), -32002,
                                       "async response exceeds single response limit");
            } else {
                queue_resp_line(client, std::move(l));
            }
        }
        // 2. 订阅通知：peek 不推进游标 -> 成功放入 note_q 出站队列 -> commit 推进游标。
        if (!client.session->protocol.subscribed()) {
            return;
        }
        if (client.resp_bytes + client.note_bytes >= kOutHighWater) {
            return; // 出站积压超高低水位：停止拉取新通知（游标不动，内核背压生效，绝不静默丢）
        }
        auto batch = client.session->protocol.peek_notifications();
        if (!batch.has_items) {
            return;
        }
        for (auto &line : batch.lines) {
            client.note_bytes += line.size();
            client.note_q.push_back(std::move(line));
        }
        client.session->protocol.commit_notifications(batch);
    }

    bool read_client_lines(libliui_agency_server *server,
                           libliui_agency_server_client &client) {
        char buffer[16384];
        for (;;) {
            const ssize_t received =
                ::recv(client.fd, buffer, sizeof(buffer), MSG_DONTWAIT);
            if (received == 0) {
                client.eof = true;
                break;
            }
            if (received < 0) {
                if (errno == EINTR) continue;
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                return false;
            }
            client.input.append(buffer, static_cast<std::size_t>(received));
            if (client.input.size() > kServerInputLimit) {
                return false; // 单入站帧超 1MiB 输入上限
            }
            std::size_t processed = 0;
            for (;;) {
                const std::size_t newline = client.input.find('\n', processed);
                if (newline == std::string::npos) break;
                std::string line = client.input.substr(processed, newline - processed);
                processed = newline + 1;
                bool ok = true;
                // 精确去掉尾部 CR（避免 erase 内容里的 CR）
                if (client.session == nullptr) {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (!line.empty()) ok = handle_pending_hello(server, client, std::move(line));
                } else {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (!line.empty()) {
                        if (client.close_after_flush || client.closing) {
                            ok = true;
                        } else {
                            // 直接走 handle_client_request_line 的解析分支（避免重复去 CR）
                            Json request;
                            try {
                                request = Json::parse(line);
                            } catch (const std::exception &) {
                                push_client_error_line(client, Json(nullptr), -32700, "parse error");
                                ok = true;
                            }
                            if (request.is_null()) {
                                ok = true;
                            } else {
                                const Json id = request.is_object() && request.contains("id")
                                                    ? request["id"] : Json(nullptr);
                                Json response = client.session->protocol.handle(request);
                                std::string raw = client.session->protocol.take_raw_response();
                                if (!raw.empty()) {
                                    if (raw.size() > kSingleResponseLimit) {
                                        push_client_error_line(client, id, -32002,
                                                               "response exceeds single response limit");
                                    } else {
                                        queue_resp_line(client, std::move(raw));
                                    }
                                } else if (!response.is_null() &&
                                           !(response.is_object() && response.empty())) {
                                    std::string rline = response.dump();
                                    if (rline.size() > kSingleResponseLimit) {
                                        push_client_error_line(client, id, -32002,
                                                               "response exceeds single response limit");
                                    } else {
                                        queue_resp_line(client, std::move(rline));
                                    }
                                }
                                if (client.session->protocol.closed()) {
                                    mark_close_after_flush(client);
                                }
                                ok = true;
                            }
                        }
                    }
                }
                if (!ok) return false;
                if (client.pending_authorization != 0 || client.close_after_flush) {
                    break;
                }
                // 单次 recv 批次处理预算：避免超长 pipeline 一次占满主循环（未处理完的行保留在 input）
                if (processed >= 65536) {
                    break;
                }
            }
            if (processed > 0) {
                client.input.erase(0, processed);
            }
            // 每轮立即尝试把已生成响应与通知写入 socket
            if (!flush_server_client(client)) {
                return false;
            }
            if (client.close_after_flush || client.pending_authorization != 0) {
                break; // 停止继续 recv 新请求直到排空/授权完成
            }
        }
        if (client.eof && !client.input.empty() && !client.close_after_flush) {
            std::string tail = std::move(client.input);
            client.input.clear();
            if (client.session != nullptr) {
                if (!tail.empty() && tail.back() == '\r') tail.pop_back();
                if (!tail.empty()) {
                    Json request;
                    try { request = Json::parse(tail); } catch (...) { push_client_error_line(client, Json(nullptr), -32700, "parse error"); }
                    if (!request.is_null()) {
                        const Json id = request.is_object() && request.contains("id") ? request["id"] : Json(nullptr);
                        Json response = client.session->protocol.handle(request);
                        std::string raw = client.session->protocol.take_raw_response();
                        if (!raw.empty()) queue_resp_line(client, std::move(raw));
                        else if (!response.is_null() && !(response.is_object() && response.empty())) queue_resp_line(client, response.dump());
                    }
                }
            }
        }
        if (!flush_server_client(client)) {
            return false;
        }
        if (client.eof && !client.close_after_flush) {
            // 客户端已 EOF：把已生成响应与通知排空后再关闭（close_after_flush 写完响应）
            client.close_after_flush = true;
            const auto now = steady_ms_now();
            client.close_started_ms = now;
            client.close_progress_ms = now;
        }
        if (client.close_after_flush) {
            // EOF 场景保留通知一起 flush（客户端 EOF 自己也会继续读直到收到 EOF），普通关闭标志场景丢弃未写通知见 flush 逻辑
        }
        if (!flush_server_client(client)) {
            return false;
        }
        return true;
    }

    void push_all_clients(libliui_agency_server *server) {
        for (size_t i = 0; i < server->clients.size(); ++i) {
            auto &c = server->clients[i];
            if (c.closing || c.session == nullptr) continue;
            push_client_notifications(c);
            if (!client_queues_empty(c)) {
                if (!flush_server_client(c)) {
                    c.closing = true;
                }
            }
        }
    }

    void sync_fd_listener(libliui_agency_server *server) {
        if (server->fd_watch_fn == nullptr) return;
        std::map<int, std::uint32_t> want;
        want[server->wake_fd] = 1;
        if (server->listen_fd >= 0) want[server->listen_fd] = 1;
        for (const auto &c : server->clients) {
            if (c.fd < 0 || c.closing) continue;
            std::uint32_t ev = 0;
            if (!c.read_paused) ev |= 1; // READ
            if (!client_queues_empty(c)) ev |= 2; // WRITE
            if (c.close_after_flush && c.half_closed_wr) ev |= 1;
            if (ev != 0) want[c.fd] = ev;
        }
        // 先移除消失或关闭的 fd 监听
        for (const auto &kv : server->reported_fds) {
            if (want.find(kv.first) == want.end()) {
                server->fd_watch_fn(server->fd_watch_userdata, kv.first, false, 0);
            }
        }
        // 再同步新增或兴趣位变化的 fd
        for (const auto &kv : want) {
            auto it = server->reported_fds.find(kv.first);
            if (it == server->reported_fds.end() || it->second != kv.second) {
                server->fd_watch_fn(server->fd_watch_userdata, kv.first, true, kv.second);
            }
        }
        server->reported_fds = std::move(want);
    }

    libliui_result server_poll_once(libliui_agency_server *server,
                                    int timeout_ms) {
        if (server->listen_fd < 0 || server->wake_fd < 0) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        if (server->stop_requested.load()) {
            return LIBLIUI_RESULT_OK;
        }
        auto &clients = server->clients;
        if (server->disconnect_all_requested.exchange(false)) {
            for (libliui_agency_server_client &client : clients) {
                close_server_client(server, client);
            }
            clients.clear();
            std::lock_guard lock(server->authorization_mutex);
            server->authorizations.clear();
            server->authorization_decisions.clear();
        }
        std::set<std::uint64_t> disconnect_requests;
        {
            std::lock_guard lock(server->disconnect_mutex);
            disconnect_requests.swap(server->disconnect_requests);
        }
        if (!disconnect_requests.empty()) {
            for (size_t i = 0; i < clients.size();) {
                if (disconnect_requests.contains(clients[i].id)) {
                    close_server_client(server, clients[i]);
                    clients.erase(clients.begin() + static_cast<std::ptrdiff_t>(i));
                } else {
                    ++i;
                }
            }
        }

        std::vector<pollfd> poll_fds;
        poll_fds.push_back(pollfd{.fd = server->wake_fd, .events = POLLIN, .revents = 0});
        poll_fds.push_back(pollfd{.fd = server->listen_fd, .events = POLLIN, .revents = 0});
        bool has_closing_flush = false;
        const size_t poll_client_base = clients.size();
        for (size_t i = 0; i < poll_client_base; ++i) {
            const auto &c = clients[i];
            if (c.closing) continue;
            if (c.close_after_flush) has_closing_flush = true;
            short events = 0;
            if (!c.read_paused && (!c.close_after_flush || c.half_closed_wr)) {
                events |= POLLIN;
            }
            if (!client_queues_empty(c)) {
                events |= POLLOUT;
            }
            if (events != 0) {
                poll_fds.push_back(pollfd{.fd = c.fd, .events = events, .revents = 0});
            } else {
                poll_fds.push_back(pollfd{.fd = -1, .events = 0, .revents = 0});
            }
        }

        expire_pending_authorizations(server);
        int effective_timeout = timeout_ms;
        effective_timeout = pending_auth_ttl_timeout_ms(server, effective_timeout);
        if (has_closing_flush) {
            if (effective_timeout < 0 || effective_timeout > 200) effective_timeout = 200;
        }
        libliui_agency_session *lease_active_session = nullptr;
        for (auto &c : clients) {
            if (!c.closing && c.session != nullptr) {
                lease_active_session = c.session;
                break;
            }
        }
        if (lease_active_session != nullptr) {
            const int next_lease_ms = lease_active_session->protocol.service_leases_tick_ms();
            if (next_lease_ms >= 0 &&
                (effective_timeout < 0 || effective_timeout > next_lease_ms)) {
                effective_timeout = next_lease_ms;
            }
        }
        const int ready = ::poll(poll_fds.data(), poll_fds.size(), effective_timeout);
        if (ready < 0) {
            if (errno == EINTR || errno == EAGAIN) {
                push_all_clients(server);
                sync_fd_listener(server);
                return LIBLIUI_RESULT_OK;
            }
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (lease_active_session != nullptr) {
            lease_active_session->protocol.service_leases_tick();
        }
        const bool wake_fired = (poll_fds[0].revents & POLLIN) != 0;
        if (wake_fired) {
            drain_event_fd(server->wake_fd);
        }
        if (!server->stop_requested.load()) {
            if ((poll_fds[1].revents & POLLIN) != 0) {
                // accept_pending 使用索引 push，poll_fds 在后续遍历按 fd 查找或直接遍历 clients 更稳
                // 这里直接内联 accept drain 逻辑（与原 accept_pending 一致）
                for (;;) {
                    const int fd = ::accept4(server->listen_fd, nullptr, nullptr,
                                              SOCK_NONBLOCK | SOCK_CLOEXEC);
                    if (fd < 0) {
                        if (errno == EINTR) continue;
                        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                        break;
                    }
                    struct ucred credentials {};
                    socklen_t credentials_size = sizeof(credentials);
                    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &credentials,
                                     &credentials_size) != 0 ||
                        credentials_size < sizeof(credentials) ||
                        credentials.uid != ::geteuid()) {
                        ::close(fd);
                        continue;
                    }
                    if (clients.size() >= server->max_clients) {
                        const std::string busy = Json{
                            {"jsonrpc", "2.0"}, {"id", nullptr},
                            {"error", Json{{"code", -32005},
                                           {"message", "server busy: max_clients reached"},
                                           {"data", Json{{"reason", "server_busy"}}}}}}
                            .dump() + "\n";
                        (void)::send(fd, busy.data(), busy.size(), MSG_DONTWAIT);
                        (void)::shutdown(fd, SHUT_WR);
                        ::close(fd);
                        continue;
                    }
                    if (server->authorize != nullptr) {
                        libliui_agency_peer peer{};
                        peer.struct_size = static_cast<std::uint32_t>(sizeof(peer));
                        peer.uid = credentials.uid;
                        peer.pid = credentials.pid;
                        const libliui_agency_grant *requested =
                            server->has_grant ? &server->grant : nullptr;
                        libliui_result decision = LIBLIUI_RESULT_UNSUPPORTED;
                        const std::int64_t auth_t0 = steady_ms_now();
                        try {
                            decision = server->authorize(server->authorize_userdata, &peer, requested);
                        } catch (...) {
                            decision = LIBLIUI_RESULT_INTERNAL;
                        }
                        const std::int64_t auth_ms = steady_ms_now() - auth_t0;
                        if (auth_ms > 20) {
                            std::cerr << "WARN [agency] authorize callback took "
                                      << auth_ms
                                      << "ms (>20ms) on the server driver thread; use AUTHORIZE_AT_HELLO for slow/interactive decisions\n";
                        }
                        if (decision != LIBLIUI_RESULT_OK) {
                            ::close(fd);
                            continue;
                        }
                    }
                    const std::uint64_t client_id = server->next_client++;
                    if (server->authorize_at_hello) {
                        libliui_agency_server_client client;
                        client.fd = fd;
                        client.id = client_id;
                        client.peer.struct_size = static_cast<std::uint32_t>(sizeof(client.peer));
                        client.peer.uid = credentials.uid;
                        client.peer.pid = credentials.pid;
                        clients.push_back(std::move(client));
                        continue;
                    }
                    const std::string session_id = "server-" + std::to_string(server->next_session++);
                    libliui_agency_session *session = nullptr;
                    const libliui_result created =
                        server->has_grant
                            ? libliui_agency_session_create_with_grant(
                                  server->world, session_id.c_str(), &server->grant, &session)
                            : libliui_agency_session_create(server->world, session_id.c_str(), &session);
                    if (created != LIBLIUI_RESULT_OK || session == nullptr) {
                        ::close(fd);
                        continue;
                    }
                    libliui_agency_server_client client;
                    client.fd = fd;
                    client.id = client_id;
                    client.peer.struct_size = static_cast<std::uint32_t>(sizeof(client.peer));
                    client.peer.uid = credentials.uid;
                    client.peer.pid = credentials.pid;
                    client.session = session;
                    clients.push_back(std::move(client));
                }
            }
            // 遍历本次 poll 前的每个 client fd（用 fd 值匹配 clients，避免新 accept 改动下标错位）
            for (size_t pi = 2; pi < poll_fds.size(); ++pi) {
                const int pfd_fd = poll_fds[pi].fd;
                const short revents = poll_fds[pi].revents;
                if (pfd_fd < 0 || revents == 0) continue;
                for (size_t ci = 0; ci < clients.size(); ++ci) {
                    auto &client = clients[ci];
                    if (client.fd != pfd_fd) continue;
                    if ((revents & (POLLERR | POLLNVAL)) != 0) {
                        client.closing = true;
                        break;
                    }
                    if (!client.closing && (revents & (POLLIN | POLLHUP)) != 0) {
                        if (!read_client_lines(server, client)) {
                            client.closing = true;
                        }
                    }
                    if (!client.closing && (revents & POLLOUT) != 0) {
                        if (!flush_server_client(client)) {
                            client.closing = true;
                        }
                    }
                    if (!client.closing && client.close_after_flush) {
                        const std::int64_t now = steady_ms_now();
                        if ((client.half_closed_wr && client.eof) ||
                            now - client.close_progress_ms > 5000 ||
                            now - client.close_started_ms > 15000) {
                            client.closing = true;
                        } else if (client_queues_empty(client) && !client.half_closed_wr) {
                            (void)flush_server_client(client);
                        }
                    }
                    break;
                }
            }
            expire_pending_authorizations(server);
            apply_pending_authorizations(server);
            push_all_clients(server);
            // 高低水位迟滞恢复/暂停读（内核背压）
            for (auto &client : clients) {
                if (client.closing) continue;
                const std::size_t total_out = client.resp_bytes + client.note_bytes;
                if (!client.read_paused && total_out >= kOutHighWater) {
                    client.read_paused = true;
                } else if (client.read_paused && total_out <= kOutLowWater) {
                    client.read_paused = false;
                }
            }
        }

        for (size_t i = 0; i < clients.size();) {
            if (clients[i].closing) {
                close_server_client(server, clients[i]);
                clients.erase(clients.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
        refresh_client_infos(server);
        sync_fd_listener(server);
        return LIBLIUI_RESULT_OK;
    }
} // namespace

extern "C" {

libliui_result libliui_agency_world_create(
    const libliui_agency_world_desc *desc,
    libliui_agency_world **out) {
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    if (desc == nullptr ||
        desc->struct_size < sizeof(libliui_agency_world_desc)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->mode != LIBLIUI_AGENCY_MODE_HEADLESS &&
        desc->mode != LIBLIUI_AGENCY_MODE_LIVE) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        libliui::agency::WorldDesc world_desc;
        world_desc.app_name = desc->app_name == nullptr ? "libliui-app"
                                                        : desc->app_name;
        world_desc.app_version =
            desc->app_version == nullptr ? "0.1" : desc->app_version;
        world_desc.headless = desc->mode == LIBLIUI_AGENCY_MODE_HEADLESS;
        auto *world = new (std::nothrow) libliui_agency_world(world_desc);
        if (world == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *out = world;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

void libliui_agency_world_destroy(libliui_agency_world *world) {
    delete world;
}

const char *libliui_agency_world_last_error(
    const libliui_agency_world *world) {
    if (world == nullptr) {
        return kInvalidWorld;
    }
    return world->last_error.c_str();
}

libliui_result libliui_agency_world_set_node(
    libliui_agency_world *world, const libliui_agency_node_desc *desc) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    constexpr std::size_t kNodeBaseSize =
        offsetof(libliui_agency_node_desc, help_text);
    if (desc == nullptr || desc->struct_size < kNodeBaseSize ||
        desc->id == nullptr || desc->id[0] == '\0') {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "node desc and id are required");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->action_count > 0 && desc->actions == nullptr) {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "actions must not be null when action_count is non-zero");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        libliui::agency::Node node;
        node.id = desc->id;
        node.parent = or_empty(desc->parent);
        node.role = desc->role == nullptr ? "generic" : desc->role;
        node.name = or_empty(desc->name);
        node.description = or_empty(desc->description);
        node.value = or_empty(desc->value);
        for (int i = 0; i < 4; ++i) {
            node.bounds[static_cast<std::size_t>(i)] = desc->bounds[i];
        }
        node.focused = (desc->flags & LIBLIUI_AGENCY_NODE_FOCUSED) != 0;
        node.disabled = (desc->flags & LIBLIUI_AGENCY_NODE_DISABLED) != 0;
        node.focusable = (desc->flags & LIBLIUI_AGENCY_NODE_FOCUSABLE) != 0;
        node.checked = (desc->flags & LIBLIUI_AGENCY_NODE_CHECKED) != 0;
        node.selected = (desc->flags & LIBLIUI_AGENCY_NODE_SELECTED) != 0;
        node.has_text = (desc->flags & LIBLIUI_AGENCY_NODE_HAS_TEXT) != 0 ||
                        (desc->flags & LIBLIUI_AGENCY_NODE_EDITABLE) != 0;
        node.editable = (desc->flags & LIBLIUI_AGENCY_NODE_EDITABLE) != 0;
        node.caret = desc->caret;
        node.anchor = desc->anchor;
        node.focus_visible =
            (desc->flags & LIBLIUI_AGENCY_NODE_FOCUS_VISIBLE) != 0;
        node.active = (desc->flags & LIBLIUI_AGENCY_NODE_ACTIVE) != 0;
        node.host_only =
            (desc->flags & LIBLIUI_AGENCY_NODE_HOST_ONLY) != 0;
        if (desc->struct_size >=
            offsetof(libliui_agency_node_desc, help_text) +
                sizeof(desc->help_text)) {
            node.help_text = or_empty(desc->help_text);
        }
        node.has_numeric =
            (desc->flags & LIBLIUI_AGENCY_NODE_HAS_NUMERIC) != 0;
        if (node.has_numeric) {
            constexpr std::size_t kNumericEnd =
                offsetof(libliui_agency_node_desc, numeric_increment) +
                sizeof(desc->numeric_increment);
            if (desc->struct_size < kNumericEnd) {
                world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "numeric node fields require a full descriptor");
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            node.numeric_value = desc->numeric_value;
            node.numeric_min = desc->numeric_min;
            node.numeric_max = desc->numeric_max;
            node.numeric_increment = desc->numeric_increment;
            if (!std::isfinite(node.numeric_value) ||
                !std::isfinite(node.numeric_min) ||
                !std::isfinite(node.numeric_max) ||
                !std::isfinite(node.numeric_increment) ||
                node.numeric_min > node.numeric_max ||
                node.numeric_increment < 0.0) {
                world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "invalid numeric node semantics");
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        node.actions.reserve(desc->action_count);
        for (std::uint32_t i = 0; i < desc->action_count; ++i) {
            if (desc->actions[i] == nullptr ||
                desc->actions[i][0] == '\0') {
                world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "action names must be non-empty");
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            node.actions.emplace_back(desc->actions[i]);
        }
        if (desc->struct_size >=
            offsetof(libliui_agency_node_desc, action_detail_count) +
                sizeof(desc->action_detail_count)) {
            if (desc->action_detail_count > 0 &&
                desc->action_details == nullptr) {
                world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "action details must not be null when count is non-zero");
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            std::string error;
            node.action_details.reserve(desc->action_detail_count);
            for (std::uint32_t i = 0; i < desc->action_detail_count; ++i) {
                const libliui_agency_action_desc &detail =
                    desc->action_details[i];
                if (detail.struct_size <
                        sizeof(libliui_agency_action_desc) ||
                    detail.name == nullptr || detail.name[0] == '\0') {
                    world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                                "action detail desc and name are required");
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (std::find(node.actions.begin(), node.actions.end(),
                              detail.name) == node.actions.end()) {
                    world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                                "action details must name declared actions");
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const bool duplicate = std::any_of(
                    node.action_details.begin(), node.action_details.end(),
                    [&](const libliui::agency::ActionDetail &existing) {
                        return existing.name == detail.name;
                    });
                if (duplicate) {
                    world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                                "action details must be unique per action");
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                libliui::agency::ActionDetail parsed;
                parsed.name = detail.name;
                parsed.description = or_empty(detail.description);
                const std::string args_key =
                    detail.arguments_json != nullptr ? detail.arguments_json : "";
                auto cit = args_key.empty() ? world->action_json_cache.end()
                                           : world->action_json_cache.find(args_key);
                if (cit != world->action_json_cache.end() && cit->second.is_object()) {
                    parsed.arguments = cit->second;
                } else {
                    const libliui_result args_result = parse_object(
                        detail.arguments_json, parsed.arguments, error,
                        "arguments_json");
                    if (args_result != LIBLIUI_RESULT_OK) {
                        world->fail(args_result, error);
                        return args_result;
                    }
                    if (!args_key.empty()) {
                        if (world->action_json_cache.size() >= 512) {
                            world->action_json_cache.clear();
                        }
                        world->action_json_cache.emplace(args_key, parsed.arguments);
                    }
                }
                if (detail.example_json != nullptr &&
                    detail.example_json[0] != '\0') {
                    const std::string ex_key(detail.example_json);
                    auto eit = world->action_json_cache.find("EX:" + ex_key);
                    if (eit != world->action_json_cache.end()) {
                        parsed.example = eit->second;
                    } else {
                        if (!parse_json(detail.example_json, parsed.example,
                                        error)) {
                            world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT, error);
                            return LIBLIUI_RESULT_INVALID_ARGUMENT;
                        }
                        if (world->action_json_cache.size() < 512) {
                            world->action_json_cache.emplace("EX:" + ex_key, parsed.example);
                        }
                    }
                }
                node.action_details.push_back(std::move(parsed));
            }
        }
        if (desc->struct_size >=
            offsetof(libliui_agency_node_desc, text_rect_count) +
                sizeof(desc->text_rect_count)) {
            if (desc->text_rect_count > 0 && desc->text_rects == nullptr) {
                world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "text rects must not be null when count is non-zero");
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            node.text_rects.reserve(desc->text_rect_count);
            for (std::uint32_t i = 0; i < desc->text_rect_count; ++i) {
                const double *rect = desc->text_rects + (i * 4u);
                if (!std::isfinite(rect[0]) || !std::isfinite(rect[1]) ||
                    !std::isfinite(rect[2]) || !std::isfinite(rect[3]) ||
                    rect[2] < 0.0 || rect[3] < 0.0) {
                    world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                                "invalid text rect geometry");
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                node.text_rects.push_back(
                    {rect[0], rect[1], rect[2], rect[3]});
            }
        }
        world->model.set_node(std::move(node));
        notify_world_changed(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_remove_node(libliui_agency_world *world,
                                                const char *id) {
    if (world == nullptr || id == nullptr || id[0] == '\0') {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        world->model.remove_node(id);
        notify_world_changed(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_remove_nodes_batch(
    libliui_agency_world *world, const char *const *ids, uint32_t count) {
    if (world == nullptr || (count > 0 && ids == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::vector<std::string> id_list;
        id_list.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            if (ids[i] != nullptr && ids[i][0] != '\0') id_list.emplace_back(ids[i]);
        }
        world->model.remove_nodes_batch(id_list);
        notify_world_changed(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

namespace {
struct CAsyncDoneBridge {
    libliui::agency::DesktopObserveDoneFn cpp_done;
};

void LIBLIUI_CALL c_async_done_trampoline(
    void *ctx_ptr, libliui_result code, const char *result_json,
    const char *error_text) {
    std::unique_ptr<CAsyncDoneBridge> ctx(static_cast<CAsyncDoneBridge *>(ctx_ptr));
    if (!ctx) return;
    Json res = Json::object();
    if (result_json != nullptr && result_json[0] != '\0') {
        try {
            res = Json::parse(result_json);
        } catch (...) {
            code = LIBLIUI_RESULT_INTERNAL;
            error_text = "async observe result is not valid JSON";
            res = Json::object();
        }
    }
    auto fn = std::move(ctx->cpp_done);
    ctx.reset();
    if (fn) fn(code, std::move(res), error_text != nullptr ? error_text : "");
}
} // namespace

libliui_result libliui_agency_world_set_desktop_observe_async_handler(
    libliui_agency_world *world,
    libliui_agency_desktop_observe_async_fn fn, void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->desktop_observe_async_handler = fn;
    world->desktop_observe_async_userdata = userdata;
    if (fn == nullptr) {
        world->model.set_desktop_observe_async_handler(nullptr);
        return LIBLIUI_RESULT_OK;
    }
    world->model.set_desktop_observe_async_handler(
        [world](const Json &args, libliui::agency::DesktopObserveDoneFn cpp_done) -> bool {
            auto ctx = std::make_unique<CAsyncDoneBridge>();
            ctx->cpp_done = std::move(cpp_done);
            const std::string args_text = args.dump();
            const bool accepted = world->desktop_observe_async_handler(
                world->desktop_observe_async_userdata, args_text.c_str(),
                &c_async_done_trampoline, ctx.get());
            if (accepted) {
                ctx.release();
                return true;
            }
            return false;
        });
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_add_command(
    libliui_agency_world *world, const libliui_agency_command_desc *desc) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc == nullptr ||
        desc->struct_size < sizeof(libliui_agency_command_desc) ||
        desc->name == nullptr || desc->name[0] == '\0') {
        if (world != nullptr) {
            world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        "command desc and name are required");
        }
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        libliui::agency::Command command;
        command.name = desc->name;
        command.description = or_empty(desc->description);
        std::string error;
        const libliui_result args_result =
            parse_object(desc->arguments_json, command.arguments, error,
                         "arguments_json");
        if (args_result != LIBLIUI_RESULT_OK) {
            world->fail(args_result, error);
            return args_result;
        }
        if (desc->example_json != nullptr && desc->example_json[0] != '\0') {
            if (!parse_json(desc->example_json, command.example, error)) {
                world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT, error);
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        world->model.add_command(std::move(command));
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_emit_event(libliui_agency_world *world,
                                               const char *type,
                                               const char *target,
                                               const char *changes_json) {
    if (world == nullptr || type == nullptr || type[0] == '\0') {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        Json changes;
        std::string error;
        const libliui_result parse_result =
            parse_object(changes_json, changes, error, "changes_json");
        if (parse_result != LIBLIUI_RESULT_OK) {
            world->fail(parse_result, error);
            return parse_result;
        }
        world->model.emit_event(type, or_empty(target), std::move(changes));
        notify_world_changed(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_agency_world_set_error_message(
    libliui_agency_world *world, const char *message) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->handler_error_text = message != nullptr ? message : "";
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_agency_world_invoke_action(libliui_agency_world *world,
                                   const char *node, const char *action,
                                   const char *args_json,
                                   char **out_result_json) {
    if (world == nullptr || node == nullptr || action == nullptr ||
        node[0] == '\0' || action[0] == '\0') {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (out_result_json != nullptr) {
        *out_result_json = nullptr;
    }
    try {
        Json args;
        std::string error;
        const libliui_result parsed =
            parse_object(args_json, args, error, "args");
        if (parsed != LIBLIUI_RESULT_OK) {
            world->fail(parsed, error);
            return parsed;
        }
        Json result;
        std::string model_error;
        if (!world->model.invoke_action(node, action, args, result,
                                        model_error)) {
            world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT, model_error);
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (out_result_json != nullptr) {
            const libliui_result allocated =
                allocate_json(result, out_result_json, error);
            if (allocated != LIBLIUI_RESULT_OK) {
                world->fail(allocated, error);
                return allocated;
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_set_action_handler(
    libliui_agency_world *world, libliui_agency_action_fn handler,
    void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->action_handler = handler;
    world->action_userdata = userdata;
    try {
        install_action_dispatcher(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_add_action_handler(
    libliui_agency_world *world, libliui_agency_action_fn handler,
    void *userdata, uint64_t *out_token) {
    if (world == nullptr || handler == nullptr || out_token == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const uint64_t token = world->next_handler_token++;
        if (world->next_handler_token == 0) {
            world->next_handler_token = 1;
        }
        world->action_routes.push_back(
            ActionRoute{token, handler, nullptr, userdata});
        install_action_dispatcher(world);
        *out_token = token;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_add_action_result_handler(
    libliui_agency_world *world, libliui_agency_action_result_fn handler,
    void *userdata, uint64_t *out_token) {
    if (world == nullptr || handler == nullptr || out_token == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const uint64_t token = world->next_handler_token++;
        if (world->next_handler_token == 0) {
            world->next_handler_token = 1;
        }
        world->action_routes.push_back(
            ActionRoute{token, nullptr, handler, userdata});
        install_action_dispatcher(world);
        *out_token = token;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_remove_action_handler(
    libliui_agency_world *world, uint64_t token) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto it = std::find_if(
        world->action_routes.begin(), world->action_routes.end(),
        [token](const ActionRoute &route) { return route.token == token; });
    if (it == world->action_routes.end()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->action_routes.erase(it);
    try {
        install_action_dispatcher(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_set_render_handler(
    libliui_agency_world *world, libliui_agency_render_fn handler,
    void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->render_handler = handler;
    world->render_userdata = userdata;
    world->render_ex_handler = nullptr;
    world->render_ex_userdata = nullptr;
    try {
        if (handler == nullptr) {
            world->model.set_render_handler(libliui::agency::RenderHandler{});
        } else {
            world->model.set_render_handler(
                [world](const Json &, Json &result,
                        std::string &error) -> bool {
                    if (world->render_handler == nullptr) {
                        error = "no render handler";
                        return false;
                    }
                    char *json = nullptr;
                    const libliui_result value =
                        world->render_handler(world->render_userdata, &json);
                    if (value != LIBLIUI_RESULT_OK) {
                        if (json != nullptr) {
                            std::free(json);
                        }
                        error = value == LIBLIUI_RESULT_INVALID_STATE
                                    ? "render provider is not ready; retry request"
                                    : "render handler failed: " +
                                          result_message(value);
                        return false;
                    }
                    if (json == nullptr) {
                        error = "render handler returned no JSON";
                        return false;
                    }
                    try {
                        Json parsed = Json::parse(json);
                        std::free(json);
                        if (!parsed.is_object()) {
                            error = "render handler must return a JSON object";
                            return false;
                        }
                        result = std::move(parsed);
                        return true;
                    } catch (const std::exception &exception) {
                        std::free(json);
                        error = std::string("invalid render JSON: ") +
                                exception.what();
                        return false;
                    }
                });
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_set_render_handler_ex(
    libliui_agency_world *world, libliui_agency_render_ex_fn handler,
    void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->render_handler = nullptr;
    world->render_userdata = nullptr;
    world->render_ex_handler = handler;
    world->render_ex_userdata = userdata;
    try {
        if (handler == nullptr) {
            world->model.set_render_handler(libliui::agency::RenderHandler{});
        } else {
            world->model.set_render_handler(
                [world](const Json &args, Json &result,
                        std::string &error) -> bool {
                    if (world->render_ex_handler == nullptr) {
                        error = "no render handler";
                        return false;
                    }
                    const std::string params = args.dump();
                    char *json = nullptr;
                    const libliui_result value = world->render_ex_handler(
                        world->render_ex_userdata, params.c_str(), &json);
                    if (value != LIBLIUI_RESULT_OK) {
                        if (json != nullptr) {
                            std::free(json);
                        }
                        error = value == LIBLIUI_RESULT_INVALID_STATE
                                    ? "render provider is not ready; retry request"
                                    : "render handler failed: " +
                                          result_message(value);
                        return false;
                    }
                    if (json == nullptr) {
                        error = "render handler returned no JSON";
                        return false;
                    }
                    try {
                        Json parsed = Json::parse(json);
                        std::free(json);
                        if (!parsed.is_object()) {
                            error = "render handler must return a JSON object";
                            return false;
                        }
                        result = std::move(parsed);
                        return true;
                    } catch (const std::exception &exception) {
                        std::free(json);
                        error = std::string("invalid render JSON: ") +
                                exception.what();
                        return false;
                    }
                });
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_put_blob(
    libliui_agency_world *world, const void *data, size_t size,
    const char *media_type, char **out_id) {
    if (world == nullptr || out_id == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_id = nullptr;
    const std::string id = world->model.put_blob(
        media_type != nullptr ? std::string_view(media_type)
                              : std::string_view(),
        data, size);
    if (id.empty()) {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "blob is empty, too large, or data is null");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    char *copy = static_cast<char *>(std::malloc(id.size() + 1));
    if (copy == nullptr) {
        world->fail(LIBLIUI_RESULT_OUT_OF_MEMORY, "out of memory");
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(copy, id.c_str(), id.size() + 1);
    *out_id = copy;
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_set_desktop_observe_handler(
    libliui_agency_world *world,
    libliui_agency_desktop_observe_fn handler, void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->desktop_observe_handler = handler;
    world->desktop_observe_userdata = userdata;
    try {
        if (handler == nullptr) {
            world->model.set_desktop_observe_handler(
                libliui::agency::DesktopObserveHandler{});
        } else {
            world->model.set_desktop_observe_handler(
                [world](const Json &args, Json &result,
                        std::string &error) -> libliui_result {
                    if (world->desktop_observe_handler == nullptr) {
                        error = "no desktop observe handler";
                        return LIBLIUI_RESULT_INVALID_STATE;
                    }
                    const std::string args_text = args.dump();
                    char *json = nullptr;
                    const libliui_result value =
                        world->desktop_observe_handler(
                            world->desktop_observe_userdata,
                            args_text.c_str(), &json);
                    if (value != LIBLIUI_RESULT_OK) {
                        std::free(json);
                        error = "desktop observe handler failed: " +
                                result_message(value);
                        return value;
                    }
                    return accept_handler_result(json, result, error)
                               ? LIBLIUI_RESULT_OK
                               : LIBLIUI_RESULT_INTERNAL;
                });
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_set_desktop_input_handler(
    libliui_agency_world *world,
    libliui_agency_desktop_input_fn handler, void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->desktop_input_handler = handler;
    world->desktop_input_userdata = userdata;
    try {
        if (handler == nullptr) {
            world->model.set_desktop_input_handler(
                libliui::agency::DesktopInputHandler{});
        } else {
            world->model.set_desktop_input_handler(
                [world](const Json &event, std::string &error) -> bool {
                    if (world->desktop_input_handler == nullptr) {
                        error = "no desktop input handler";
                        return false;
                    }
                    const std::string event_text = event.dump();
                    const libliui_result value =
                        world->desktop_input_handler(
                            world->desktop_input_userdata,
                            event_text.c_str());
                    if (value != LIBLIUI_RESULT_OK) {
                        error = "desktop input handler failed: " +
                                result_message(value);
                        return false;
                    }
                    return true;
                });
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_set_command_handler(
    libliui_agency_world *world, libliui_agency_command_fn handler,
    void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->command_handler = handler;
    world->command_userdata = userdata;
    try {
        install_command_dispatcher(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_add_command_handler(
    libliui_agency_world *world, libliui_agency_command_fn handler,
    void *userdata, uint64_t *out_token) {
    if (world == nullptr || handler == nullptr || out_token == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const uint64_t token = world->next_handler_token++;
        if (world->next_handler_token == 0) {
            world->next_handler_token = 1;
        }
        world->command_routes.push_back(
            CommandRoute{token, handler, nullptr, userdata});
        install_command_dispatcher(world);
        *out_token = token;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_add_command_result_handler(
    libliui_agency_world *world, libliui_agency_command_result_fn handler,
    void *userdata, uint64_t *out_token) {
    if (world == nullptr || handler == nullptr || out_token == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const uint64_t token = world->next_handler_token++;
        if (world->next_handler_token == 0) {
            world->next_handler_token = 1;
        }
        world->command_routes.push_back(
            CommandRoute{token, nullptr, handler, userdata});
        install_command_dispatcher(world);
        *out_token = token;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_remove_command_handler(
    libliui_agency_world *world, uint64_t token) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto it = std::find_if(
        world->command_routes.begin(), world->command_routes.end(),
        [token](const CommandRoute &route) { return route.token == token; });
    if (it == world->command_routes.end()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->command_routes.erase(it);
    try {
        install_command_dispatcher(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_set_input_handler(
    libliui_agency_world *world, libliui_agency_input_fn handler,
    void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->input_handler = handler;
    world->input_userdata = userdata;
    try {
        install_input_dispatcher(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_add_input_handler(
    libliui_agency_world *world, libliui_agency_input_fn handler,
    void *userdata, uint64_t *out_token) {
    if (world == nullptr || handler == nullptr || out_token == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const uint64_t token = world->next_handler_token++;
        if (world->next_handler_token == 0) {
            world->next_handler_token = 1;
        }
        world->input_routes.push_back(
            InputRoute{token, handler, userdata});
        install_input_dispatcher(world);
        *out_token = token;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_remove_input_handler(
    libliui_agency_world *world, uint64_t token) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto it = std::find_if(
        world->input_routes.begin(), world->input_routes.end(),
        [token](const InputRoute &route) { return route.token == token; });
    if (it == world->input_routes.end()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->input_routes.erase(it);
    try {
        install_input_dispatcher(world);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_pause(libliui_agency_world *world) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.pause();
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_resume(libliui_agency_world *world) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.resume();
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_step(libliui_agency_world *world,
                                         double ms) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!std::isfinite(ms) || ms < 0.0) {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "step must be a finite non-negative duration");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.step(ms);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_advance(libliui_agency_world *world,
                                            double elapsed_ms) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!std::isfinite(elapsed_ms) || elapsed_ms < 0.0) {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "advance must be a finite non-negative duration");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.advance(elapsed_ms);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_set_rate(libliui_agency_world *world,
                                             double rate) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!std::isfinite(rate) || rate < 0.0) {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "rate must be a finite non-negative number");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.set_rate(rate);
    return LIBLIUI_RESULT_OK;
}

double libliui_agency_world_time(const libliui_agency_world *world) {
    return world == nullptr ? 0.0 : world->model.time_ms();
}

int libliui_agency_world_is_paused(const libliui_agency_world *world) {
    return world != nullptr && world->model.paused() ? 1 : 0;
}

double libliui_agency_world_rate(const libliui_agency_world *world) {
    return world == nullptr ? 0.0 : world->model.rate();
}

std::uint64_t libliui_agency_world_seq(const libliui_agency_world *world) {
    return world == nullptr ? 0 : world->model.seq();
}

libliui_result libliui_agency_world_snapshot_json(libliui_agency_world *world,
                                                  char **out_json) {
    if (world == nullptr || out_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    try {
        std::string error;
        const std::string &snapshot = world->model.snapshot_dump();
        const libliui_result result =
            allocate_text(snapshot, out_json, error);
        if (result != LIBLIUI_RESULT_OK) {
            world->fail(result, error);
        }
        return result;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_describe_json(libliui_agency_world *world,
                                                  char **out_json) {
    if (world == nullptr || out_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    try {
        std::string error;
        const libliui_result result =
            allocate_json(world->model.describe(), out_json, error);
        if (result != LIBLIUI_RESULT_OK) {
            world->fail(result, error);
        }
        return result;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

void libliui_agency_string_free(char *string) {
    std::free(string);
}

libliui_result libliui_agency_session_create(libliui_agency_world *world,
                                             const char *session_id,
                                             libliui_agency_session **out) {
    return create_session(world, session_id, libliui::agency::Grant{}, out);
}

libliui_result libliui_agency_session_create_with_grant(
    libliui_agency_world *world, const char *session_id,
    const libliui_agency_grant *grant, libliui_agency_session **out) {
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    if (world == nullptr || grant == nullptr ||
        grant->struct_size < sizeof(libliui_agency_grant)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::uint32_t profiles = to_internal_profiles(grant->profiles);
    if (profiles == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui::agency::Grant internal_grant;
    internal_grant.profiles = profiles;
    internal_grant.capabilities =
        to_internal_capabilities(grant->capabilities);
    return create_session(world, session_id, internal_grant, out);
}

void libliui_agency_session_destroy(libliui_agency_session *session) {
    delete session;
}

const char *libliui_agency_session_last_error(
    const libliui_agency_session *session) {
    if (session == nullptr) {
        return kInvalidSession;
    }
    return session->last_error.c_str();
}

libliui_result libliui_agency_session_handle_json(
    libliui_agency_session *session, const char *request_json,
    char **response_json, char **notifications_json) {
    if (session == nullptr || response_json == nullptr ||
        notifications_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *response_json = nullptr;
    *notifications_json = nullptr;
    if (request_json == nullptr) {
        session->fail("request_json is null");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    Json request;
    std::string error;
    if (!parse_json(request_json, request, error)) {
        const Json parse_error = Json{
            {"jsonrpc", "2.0"},
            {"id", nullptr},
            {"error", Json{{"code", -32700}, {"message", "parse error"}}}};
        const libliui_result allocated =
            allocate_json(parse_error, response_json, error);
        if (allocated != LIBLIUI_RESULT_OK) {
            session->fail(error);
        }
        return allocated;
    }
    try {
        const Json response = session->protocol.handle(request);
        const std::string raw = session->protocol.take_raw_response();
        if (!raw.empty()) {
            const libliui_result allocated =
                allocate_text(raw, response_json, error);
            if (allocated != LIBLIUI_RESULT_OK) {
                session->fail(error);
                return allocated;
            }
        } else if (!response.is_null() &&
            !(response.is_object() && response.empty())) {
            const libliui_result allocated =
                allocate_json(response, response_json, error);
            if (allocated != LIBLIUI_RESULT_OK) {
                session->fail(error);
                return allocated;
            }
        }
        const auto notifications = session->protocol.take_notifications();
        if (!notifications.empty()) {
            Json array = Json::array();
            for (const Json &notification : notifications) {
                array.push_back(notification);
            }
            const libliui_result allocated =
                allocate_json(array, notifications_json, error);
            if (allocated != LIBLIUI_RESULT_OK) {
                session->fail(error);
                return allocated;
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        session->fail(exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_session_serve_stdio(
    libliui_agency_session *session) {
    if (session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::string line;
    std::vector<char> buffer(kServerInputLimit + 2);
    for (;;) {
        std::cin.getline(
            buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = std::cin.gcount();
        const bool failed = std::cin.fail();
        const bool eof = std::cin.eof();
        if (failed) {
            std::cin.clear(std::cin.rdstate() & ~std::ios::failbit);
            if (!eof) {
                session->fail("request exceeds server input limit");
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        if (count > 0) {
            line.assign(buffer.data(), static_cast<std::size_t>(count));
            if (line.size() > kServerInputLimit) {
                session->fail("request exceeds server input limit");
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (!line.empty()) {
                char *response = nullptr;
                char *notifications = nullptr;
                const libliui_result handled =
                    libliui_agency_session_handle_json(
                        session, line.c_str(), &response, &notifications);
                if (handled != LIBLIUI_RESULT_OK) {
                    std::cout
                        << "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":"
                           "{\"code\":-32603,\"message\":\"internal "
                           "error\"}}\n";
                    std::cout.flush();
                    std::free(response);
                    std::free(notifications);
                    continue;
                }
                std::string output;
                if (append_raw_payload_lines(
                        output, response, notifications)) {
                    std::cout << output;
                } else {
                    std::cout << output_limit_error_line(line);
                }
                std::cout.flush();
            }
        }
        if (eof) {
            break;
        }
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_session_serve_unix(
    libliui_agency_session *session, const char *socket_path) {
    if (session == nullptr || socket_path == nullptr ||
        socket_path[0] == '\0') {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    struct sockaddr_un address {};
    if (std::strlen(socket_path) >= sizeof(address.sun_path)) {
        session->fail("Unix socket path is too long");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    const int listen_fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listen_fd < 0) {
        session->fail(std::string("socket: ") + std::strerror(errno));
        return LIBLIUI_RESULT_PLATFORM;
    }
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, socket_path,
                std::strlen(socket_path) + 1);
    if (::bind(listen_fd, reinterpret_cast<const struct sockaddr *>(&address),
               sizeof(address)) != 0) {
        session->fail(std::string("bind: ") + std::strerror(errno));
        ::close(listen_fd);
        return LIBLIUI_RESULT_PLATFORM;
    }
    if (::chmod(socket_path, 0600) != 0) {
        session->fail(std::string("chmod: ") + std::strerror(errno));
        ::close(listen_fd);
        ::unlink(socket_path);
        return LIBLIUI_RESULT_PLATFORM;
    }
    if (::listen(listen_fd, 1) != 0) {
        session->fail(std::string("listen: ") + std::strerror(errno));
        ::close(listen_fd);
        ::unlink(socket_path);
        return LIBLIUI_RESULT_PLATFORM;
    }
    const auto accept_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    int client_fd = -1;
    for (;;) {
        const auto now = std::chrono::steady_clock::now();
        const auto remain_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            accept_deadline - now).count();
        if (remain_ms <= 0) {
            session->fail("accept timed out after 15000 ms");
            ::close(listen_fd);
            ::unlink(socket_path);
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        struct pollfd pfd {};
        pfd.fd = listen_fd;
        pfd.events = POLLIN;
        const int pr = ::poll(&pfd, 1, static_cast<int>(remain_ms));
        if (pr < 0 && errno == EINTR) continue;
        if (pr == 0) {
            session->fail("accept timed out after 15000 ms");
            ::close(listen_fd);
            ::unlink(socket_path);
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        client_fd = ::accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC);
        if (client_fd >= 0 || errno != EINTR) break;
    }
    ::close(listen_fd);
    ::unlink(socket_path);
    if (client_fd < 0) {
        session->fail(std::string("accept: ") + std::strerror(errno));
        return LIBLIUI_RESULT_PLATFORM;
    }
    struct ucred credentials {};
    socklen_t credentials_size = sizeof(credentials);
    if (::getsockopt(client_fd, SOL_SOCKET, SO_PEERCRED, &credentials,
                     &credentials_size) != 0 ||
        credentials_size < sizeof(credentials) ||
        credentials.uid != ::geteuid()) {
        session->fail("Unix socket peer UID does not match the host");
        ::close(client_fd);
        return LIBLIUI_RESULT_PLATFORM;
    }
    // R11 AG-06：非阻塞 fd + poll 写超时（不用阻塞 socket + SO_SNDTIMEO，后者短写会返回部分字节数）。
    (void)::fcntl(client_fd, F_SETFL, ::fcntl(client_fd, F_GETFL) | O_NONBLOCK);

    const auto flush_sub_notes = [&]() -> bool {
        auto batch = session->protocol.peek_notifications();
        if (!batch.has_items) return true;
        for (const auto &line : batch.lines) {
            if (!write_all_nb_timeout(client_fd, line, 3000)) return false;
        }
        session->protocol.commit_notifications(batch);
        return true;
    };

    std::string pending;
    char buffer[16384];
    bool ok = true;
    bool input_too_large = false;
    const auto process_line = [&](std::string line) -> bool {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) return true;
        char *response = nullptr;
        char *notifications = nullptr;
        const libliui_result handled = libliui_agency_session_handle_json(
            session, line.c_str(), &response, &notifications);
        if (handled != LIBLIUI_RESULT_OK) {
            static constexpr std::string_view kInternalError =
                "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32603,\"message\":\"internal error\"}}\n";
            const bool wrote = write_all_nb_timeout(client_fd, kInternalError, 3000);
            libliui_agency_string_free(response);
            libliui_agency_string_free(notifications);
            (void)wrote;
            return false;
        }
        std::string output;
        if (append_raw_payload_lines(output, response, notifications)) {
            return write_all_nb_timeout(client_fd, output, 3000);
        }
        return write_all_nb_timeout(client_fd, output_limit_error_line(line), 3000);
    };

    while (ok) {
        struct pollfd pfd{client_fd, POLLIN, 0};
        const int pr = ::poll(&pfd, 1, 20); // 20ms 周期检查订阅推送与非阻塞写
        if (pr < 0) {
            if (errno == EINTR) continue;
            session->fail(std::string("poll: ") + std::strerror(errno));
            ok = false;
            break;
        }
        if (!flush_sub_notes()) {
            ok = false;
            break;
        }
        if (pr == 0) continue; // 无新请求字节，继续推送订阅事件
        if ((pfd.revents & (POLLERR | POLLNVAL)) != 0) break;
        const ssize_t received = ::recv(client_fd, buffer, sizeof(buffer), MSG_DONTWAIT);
        if (received == 0) break; // 对端 EOF
        if (received < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            session->fail(std::string("recv: ") + std::strerror(errno));
            ok = false;
            break;
        }
        pending.append(buffer, static_cast<std::size_t>(received));
        if (pending.size() > kServerInputLimit) {
            session->fail("request exceeds server input limit");
            input_too_large = true;
            ok = false;
            break;
        }
        std::size_t processed = 0;
        for (;;) {
            const std::size_t newline = pending.find('\n', processed);
            if (newline == std::string::npos) break;
            if (!process_line(pending.substr(processed, newline - processed))) {
                ok = false;
                break;
            }
            processed = newline + 1;
            if (!flush_sub_notes()) {
                ok = false;
                break;
            }
        }
        if (ok) pending.erase(0, processed);
    }
    if (ok && !pending.empty()) {
        ok = process_line(std::move(pending));
    }
    ::close(client_fd);
    if (!ok) {
        return input_too_large ? LIBLIUI_RESULT_INVALID_ARGUMENT
                               : LIBLIUI_RESULT_INTERNAL;
    }
    return LIBLIUI_RESULT_OK;
}


libliui_result libliui_agency_server_create(
    libliui_agency_world *world, const libliui_agency_server_desc *desc,
    libliui_agency_server **out_server) {
    if (out_server == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_server = nullptr;
    if (world == nullptr || desc == nullptr ||
        desc->struct_size <
            offsetof(libliui_agency_server_desc, grant) +
                sizeof(desc->grant) ||
        desc->socket_path == nullptr || desc->socket_path[0] == '\0') {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::uint32_t max_clients = 0;
    if (desc->struct_size >=
        offsetof(libliui_agency_server_desc, max_clients) +
            sizeof(desc->max_clients)) {
        max_clients = desc->max_clients;
    }
    if (max_clients == 0) {
        max_clients = kServerDefaultClients;
    }
    if (max_clients > kServerMaxClients) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_agency_authorize_fn authorize = nullptr;
    void *authorize_userdata = nullptr;
    if (desc->struct_size >=
        offsetof(libliui_agency_server_desc, authorize) +
            sizeof(desc->authorize)) {
        authorize = desc->authorize;
        authorize_userdata = desc->authorize_userdata;
    }
    std::uint32_t authorize_flags = 0;
    if (desc->struct_size >=
        offsetof(libliui_agency_server_desc, flags) +
            sizeof(desc->flags)) {
        authorize_flags = desc->flags;
    }
    std::uint32_t pending_auth_timeout_ms = 60000;
    if (desc->struct_size >=
        offsetof(libliui_agency_server_desc, pending_auth_timeout_ms) +
            sizeof(desc->pending_auth_timeout_ms)) {
        if (desc->pending_auth_timeout_ms != 0) {
            pending_auth_timeout_ms = desc->pending_auth_timeout_ms;
        }
    }
    libliui_agency_grant grant {};
    bool has_grant = false;
    if (desc->grant != nullptr) {
        if (desc->grant->struct_size < sizeof(libliui_agency_grant) ||
            to_internal_profiles(desc->grant->profiles) == 0) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        grant = *desc->grant;
        has_grant = true;
    }
    struct sockaddr_un address {};
    const std::size_t path_length = std::strlen(desc->socket_path);
    if (path_length >= sizeof(address.sun_path)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        auto server = std::make_unique<libliui_agency_server>();
        server->world = world;
        server->socket_path = desc->socket_path;
        server->max_clients = max_clients;
        server->authorize = authorize;
        server->authorize_userdata = authorize_userdata;
        server->authorize_at_hello =
            (authorize_flags &
             LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO) != 0;
        server->pending_auth_timeout_ms = pending_auth_timeout_ms;
        server->grant = grant;
        server->has_grant = has_grant;

        {
            const std::string spath = desc->socket_path;
            const std::size_t slash = spath.rfind('/');
            if (slash != std::string::npos && slash > 0) {
                const std::string parent = spath.substr(0, slash);
                struct stat pst {};
                if (::stat(parent.c_str(), &pst) != 0) {
                    if (errno != ENOENT) {
                        return LIBLIUI_RESULT_PLATFORM;
                    }
                    std::error_code fec;
                    std::filesystem::create_directories(parent, fec);
                    if (fec) {
                        return LIBLIUI_RESULT_PLATFORM;
                    }
                    if (::chmod(parent.c_str(), 0700) != 0) {
                        return LIBLIUI_RESULT_PLATFORM;
                    }
                } else if (!S_ISDIR(pst.st_mode)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                } else if (pst.st_uid != ::geteuid() &&
                           (pst.st_mode & S_ISVTX) == 0) {
                    return LIBLIUI_RESULT_PLATFORM;
                }
            }
        }
        libliui_result stale_result = LIBLIUI_RESULT_OK;
        if (!remove_stale_socket(desc->socket_path, stale_result)) {
            return stale_result;
        }
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, desc->socket_path, path_length + 1);
        const int listen_fd =
            ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (listen_fd < 0) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (::bind(listen_fd,
                   reinterpret_cast<const struct sockaddr *>(&address),
                   sizeof(address)) != 0) {
            ::close(listen_fd);
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (::chmod(desc->socket_path, 0600) != 0 ||
            ::listen(listen_fd, static_cast<int>(max_clients)) != 0) {
            ::close(listen_fd);
            ::unlink(desc->socket_path);
            return LIBLIUI_RESULT_PLATFORM;
        }
        const int wake_fd =
            ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (wake_fd < 0) {
            ::close(listen_fd);
            ::unlink(desc->socket_path);
            return LIBLIUI_RESULT_PLATFORM;
        }
        server->listen_fd = listen_fd;
        server->wake_fd = wake_fd;
        server->wake_state = std::make_shared<ServerWake>();
        server->wake_state->fd = wake_fd;
        {
            std::lock_guard<std::mutex> lk(world->server_wakes_mu);
            world->server_wakes.push_back(server->wake_state);
        }
        server->socket_bound = true;
        *out_server = server.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

void libliui_agency_server_destroy(libliui_agency_server *server) {
    if (server == nullptr) {
        return;
    }
    libliui_agency_server_set_fd_listener(server, nullptr, nullptr);
    for (libliui_agency_server_client &client : server->clients) {
        close_server_client(server, client);
    }
    server->clients.clear();
    if (server->listen_fd >= 0) {
        ::close(server->listen_fd);
        server->listen_fd = -1;
    }
    if (server->wake_state) {
        {
            std::lock_guard<std::mutex> lk(server->wake_state->mu);
            server->wake_state->fd = -1;
            if (server->wake_fd >= 0) {
                ::close(server->wake_fd);
                server->wake_fd = -1;
            }
        }
        if (server->world != nullptr) {
            std::lock_guard<std::mutex> lk(server->world->server_wakes_mu);
            auto &vec = server->world->server_wakes;
            vec.erase(std::remove_if(vec.begin(), vec.end(),
                                     [](const std::weak_ptr<ServerWake> &w) { return w.expired(); }),
                      vec.end());
        }
        server->wake_state.reset();
    } else if (server->wake_fd >= 0) {
        ::close(server->wake_fd);
        server->wake_fd = -1;
    }
    if (server->socket_bound) {
        ::unlink(server->socket_path.c_str());
        server->socket_bound = false;
    }
    delete server;
}

void libliui_agency_server_stop(libliui_agency_server *server) {
    if (server == nullptr) {
        return;
    }
    server->stop_requested.store(true);
    if (server->wake_state) {
        notify_world_changed_wake(server->wake_state);
    } else if (server->wake_fd >= 0) {
        wake_server(server->wake_fd);
    }
}

libliui_result libliui_agency_server_serve(libliui_agency_server *server) {
    if (server == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (server->listen_fd < 0 || server->wake_fd < 0) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (server->fd_watch_fn != nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE; // fd listener 模式下由宿主事件循环驱动 poll
    }
    bool expected = false;
    if (!server->serving.compare_exchange_strong(expected, true)) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui_result result = LIBLIUI_RESULT_OK;
    while (!server->stop_requested.load()) {
        result = server_poll_once(server, -1);
        if (result != LIBLIUI_RESULT_OK) {
            break;
        }
    }
    for (libliui_agency_server_client &client : server->clients) {
        close_server_client(server, client);
    }
    server->clients.clear();
    if (server->listen_fd >= 0) {
        ::close(server->listen_fd);
        server->listen_fd = -1;
    }
    if (server->socket_bound) {
        ::unlink(server->socket_path.c_str());
        server->socket_bound = false;
    }
    server->serving.store(false);
    return result;
}

libliui_result libliui_agency_server_poll(libliui_agency_server *server,
                                          int timeout_ms) {
    if (server == nullptr || timeout_ms < 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (server->serving.load()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return server_poll_once(server, timeout_ms);
}

libliui_result libliui_agency_server_set_fd_listener(
    libliui_agency_server *server, libliui_agency_fd_watch_fn fn,
    void *userdata) {
    if (server == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (fn != nullptr && server->serving.load()) {
        return LIBLIUI_RESULT_INVALID_STATE; // 独立 serve 线程运行中不能重复桥接
    }
    if (fn == nullptr) {
        for (const auto &kv : server->reported_fds) {
            if (server->fd_watch_fn != nullptr) {
                server->fd_watch_fn(server->fd_watch_userdata, kv.first, false, 0);
            }
        }
        server->reported_fds.clear();
        server->fd_watch_fn = nullptr;
        server->fd_watch_userdata = nullptr;
        return LIBLIUI_RESULT_OK;
    }
    // 切换监听者时先通知旧监听者取消所有已报告 fd
    for (const auto &kv : server->reported_fds) {
        if (server->fd_watch_fn != nullptr) {
            server->fd_watch_fn(server->fd_watch_userdata, kv.first, false, 0);
        }
    }
    server->reported_fds.clear();
    server->fd_watch_fn = fn;
    server->fd_watch_userdata = userdata;
    sync_fd_listener(server);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_server_flush_notifications(
    libliui_agency_server *server) {
    if (server == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    push_all_clients(server);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_server_disconnect_all(
    libliui_agency_server *server) {
    if (server == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    server->disconnect_all_requested.store(true);
    if (server->wake_fd >= 0) {
        wake_server(server->wake_fd);
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_server_list_clients(
    libliui_agency_server *server, libliui_agency_client_info **out_clients,
    uint32_t *out_count) {
    if (server == nullptr || out_clients == nullptr ||
        out_count == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_clients = nullptr;
    *out_count = 0;
    std::lock_guard lock(server->client_info_mutex);
    if (server->client_infos.empty()) {
        return LIBLIUI_RESULT_OK;
    }
    const std::size_t count = server->client_infos.size();
    if (count > std::numeric_limits<std::uint32_t>::max()) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    auto *array = static_cast<libliui_agency_client_info *>(
        std::malloc(count * sizeof(libliui_agency_client_info)));
    if (array == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(array, server->client_infos.data(),
                count * sizeof(libliui_agency_client_info));
    *out_clients = array;
    *out_count = static_cast<std::uint32_t>(count);
    return LIBLIUI_RESULT_OK;
}

void libliui_agency_client_info_array_destroy(
    libliui_agency_client_info *clients) {
    std::free(clients);
}

libliui_result libliui_agency_server_disconnect_client(
    libliui_agency_server *server, uint64_t client_id) {
    if (server == nullptr || client_id == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    {
        std::lock_guard lock(server->client_info_mutex);
        const bool found = std::ranges::any_of(
            server->client_infos,
            [client_id](const libliui_agency_client_info &info) {
                return info.client_id == client_id;
            });
        if (!found) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
    }
    {
        std::lock_guard lock(server->disconnect_mutex);
        server->disconnect_requests.insert(client_id);
    }
    if (server->wake_fd >= 0) {
        wake_server(server->wake_fd);
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_server_next_authorization(
    libliui_agency_server *server, libliui_agency_authorization **out) {
    if (server == nullptr || out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    std::lock_guard lock(server->authorization_mutex);
    const std::int64_t now_ms = steady_ms_now();
    for (auto &[request_id, pending] : server->authorizations) {
        if (pending.delivered) {
            continue;
        }
        if (server->pending_auth_timeout_ms > 0 &&
            now_ms - pending.created_ms >=
                static_cast<std::int64_t>(server->pending_auth_timeout_ms)) {
            continue;
        }
        auto *authorization = static_cast<libliui_agency_authorization *>(
            std::malloc(sizeof(libliui_agency_authorization)));
        if (authorization == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *authorization = {};
        authorization->struct_size =
            static_cast<std::uint32_t>(sizeof(*authorization));
        authorization->request_id = request_id;
        authorization->peer = pending.peer;
        authorization->peer.struct_size =
            static_cast<std::uint32_t>(sizeof(authorization->peer));
        std::memset(authorization->profile, 0,
                    sizeof(authorization->profile));
        std::strncpy(authorization->profile, pending.profile.c_str(),
                     sizeof(authorization->profile) - 1);
        authorization->requested_capabilities =
            pending.requested_capabilities;
        authorization->offered_capabilities =
            pending.offered_capabilities;
        pending.delivered = true;
        *out = authorization;
        return LIBLIUI_RESULT_OK;
    }
    return LIBLIUI_RESULT_OK;
}

void libliui_agency_authorization_destroy(
    libliui_agency_authorization *authorization) {
    std::free(authorization);
}

libliui_result libliui_agency_server_decide_authorization(
    libliui_agency_server *server, uint64_t request_id,
    libliui_agency_authorization_decision decision, uint32_t capabilities) {
    if (server == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (decision != LIBLIUI_AGENCY_AUTHORIZATION_DENY &&
        decision != LIBLIUI_AGENCY_AUTHORIZATION_ALLOW) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    {
        std::lock_guard lock(server->authorization_mutex);
        const auto pending = server->authorizations.find(request_id);
        if (pending == server->authorizations.end() ||
            server->authorization_decisions.contains(request_id)) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        PendingAuthorizationDecision stored;
        stored.allow =
            decision == LIBLIUI_AGENCY_AUTHORIZATION_ALLOW;
        stored.capabilities =
            stored.allow
                ? capabilities & pending->second.requested_capabilities
                : 0;
        server->authorization_decisions.emplace(request_id, stored);
    }
    if (server->wake_fd >= 0) {
        wake_server(server->wake_fd);
    }
    return LIBLIUI_RESULT_OK;
}
__attribute__((visibility("default"))) const char *
libliui_agency_world_active_caller_session_id(libliui_agency_world *world) {
    if (world == nullptr) return "";
    return world->model.active_caller_session_id.c_str();
}
} // extern "C"
