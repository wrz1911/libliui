#include "agency/protocol.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <string>
#include <utility>

#include "core/base64.hpp"

namespace libliui::agency {

    namespace {
        constexpr std::string_view kProtocol = "libliui-agency/0.1";

        Json method_list() {
            return Json::array({"session.hello", "describe",
                                "observe.snapshot", "observe.subscribe",
                                "observe.desktop", "act", "input.inject",
                                "input.desktop", "command", "time.control",
                                "render.snapshot", "blob.read", "session.close"});
        }

        std::uint32_t capability_bit(std::string_view name) {
            if (name == "observe") {
                return kCapabilityObserve;
            }
            if (name == "act") {
                return kCapabilityAct;
            }
            if (name == "input") {
                return kCapabilityInput;
            }
            if (name == "command") {
                return kCapabilityCommand;
            }
            if (name == "time") {
                return kCapabilityTime;
            }
            if (name == "render") {
                return kCapabilityRender;
            }
            return 0;
        }
    } // namespace

    Protocol::Protocol(World &world, std::string session_id, Grant grant)
    : world_(world),
      session_id_(std::move(session_id)),
      grant_(grant) {}

    Json Protocol::error(const Json &id, int code, std::string_view message,
                         Json data) const {
        Json out = Json{{"jsonrpc", "2.0"}, {"id", id}, {"error", Json{{"code", code}, {"message", message}}}};
        if (!data.is_null()) {
            out["error"]["data"] = std::move(data);
        }
        return out;
    }

    Json Protocol::result(const Json &id, Json value) const {
        return Json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(value)}};
    }

    bool Protocol::allowed(std::uint32_t capability) const {
        return initialized_ && (capabilities_ & capability) != 0;
    }

    Json Protocol::capability_list() const {
        Json out = Json::array();
        if ((capabilities_ & kCapabilityObserve) != 0) {
            out.push_back("observe");
        }
        if ((capabilities_ & kCapabilityAct) != 0) {
            out.push_back("act");
        }
        if ((capabilities_ & kCapabilityInput) != 0) {
            out.push_back("input");
        }
        if ((capabilities_ & kCapabilityCommand) != 0) {
            out.push_back("command");
        }
        if ((capabilities_ & kCapabilityTime) != 0) {
            out.push_back("time");
        }
        if ((capabilities_ & kCapabilityRender) != 0) {
            out.push_back("render");
        }
        return out;
    }

    Json Protocol::denied(const Json &id) const {
        return error(id, -32001, "capability not granted");
    }

    std::string Protocol::take_raw_response() {
        return std::exchange(raw_response_, std::string());
    }

    Json Protocol::handle(const Json &request) {
        raw_response_.clear();
        if (!request.is_object()) {
            return error(Json(), -32600, "invalid request");
        }
        const bool has_id = request.contains("id");
        const Json id = has_id ? request["id"] : Json();
        if (!request.contains("method") || !request["method"].is_string()) {
            return has_id ? error(id, -32600, "missing method")
                          : error(Json(), -32600, "missing method");
        }
        const std::string &method = request["method"].get_ref<const std::string &>();
        const Json params =
            request.contains("params") ? request["params"] : Json::object();
        if (!params.is_object()) {
            return has_id ? error(id, -32602, "params must be an object")
                          : Json();
        }
        if (closed_ && method != "session.close") {
            return has_id ? error(id, -32001, "session closed") : Json();
        }
        if (!initialized_ && method != "session.hello" &&
            method != "session.close") {
            return has_id ? error(id, -32001, "session not initialized")
                          : Json();
        }
        try {
            if (method == "session.hello") {
                if (!params.contains("protocol") ||
                    params["protocol"] != kProtocol) {
                    return has_id
                               ? error(id, -32602, "unsupported protocol")
                               : Json();
                }
                const std::string wanted_profile =
                    params.value("profile", std::string("agent"));
                if (wanted_profile != "agent" && wanted_profile != "at") {
                    return has_id ? error(id, -32602, "unknown profile") : Json();
                }
                if (initialized_) {
                    return has_id ? error(id, -32001, "session already initialized")
                                  : Json();
                }
                const std::uint32_t profile_mask =
                    wanted_profile == "agent" ? kProfileAgent : kProfileAt;
                if ((grant_.profiles & profile_mask) == 0) {
                    return has_id ? error(id, -32001, "profile not granted")
                                  : Json();
                }
                profile_ = wanted_profile;
                const std::uint32_t intrinsic =
                    profile_ == "agent"
                        ? kCapabilityAll
                        : (kCapabilityObserve | kCapabilityAct);
                std::uint32_t requested = intrinsic;
                if (params.contains("capabilities")) {
                    if (!params["capabilities"].is_array()) {
                        return has_id
                                   ? error(id, -32602,
                                           "capabilities must be an array")
                                   : Json();
                    }
                    requested = 0;
                    for (const Json &entry : params["capabilities"]) {
                        if (!entry.is_string()) {
                            return has_id
                                       ? error(id, -32602,
                                               "capability names must be strings")
                                       : Json();
                        }
                        const std::string name = entry.get<std::string>();
                        const std::uint32_t bit = capability_bit(name);
                        if (bit == 0) {
                            return has_id
                                       ? error(id, -32602,
                                               "unknown capability: " + name)
                                       : Json();
                        }
                        requested |= bit;
                    }
                }
                capabilities_ = intrinsic & grant_.capabilities & requested;
                initialized_ = true;
                return has_id
                           ? result(id,
                                    Json{{"protocol", kProtocol},
                                         {"session", session_id_},
                                         {"mode", world_.headless() ? "headless"
                                                                    : "live"},
                                         {"profile", profile_},
                                         {"capabilities", capability_list()},
                                         {"app",
                                          Json{{"name", world_.app_name()},
                                               {"version", world_.app_version()}}}})
                           : Json();
            }
            if (method == "describe") {
                if (!allowed(kCapabilityObserve)) {
                    return has_id ? denied(id) : Json();
                }
                Json manifest = world_.describe(false);
                manifest["protocol"] = kProtocol;
                manifest["methods"] = method_list();
                manifest["profiles"] = Json::array({"at", "agent"});
                return has_id ? result(id, std::move(manifest)) : Json();
            }
            if (method == "observe.snapshot") {
                if (!allowed(kCapabilityObserve)) {
                    return has_id ? denied(id) : Json();
                }
                if (has_id && raw_snapshot_enabled_) {
                    const std::string &snapshot = world_.snapshot_dump(false);
                    std::string raw;
                    raw.reserve(snapshot.size() + 48);
                    raw += "{\"jsonrpc\":\"2.0\",\"id\":";
                    raw += id.dump();
                    raw += ",\"result\":";
                    raw += snapshot;
                    raw += '}';
                    raw_response_ = std::move(raw);
                    return Json();
                }
                return has_id ? result(id, world_.snapshot(false)) : Json();
            }
            if (method == "observe.subscribe") {
                if (!allowed(kCapabilityObserve)) {
                    return has_id ? denied(id) : Json();
                }
                subscribed_ = true;
                cursor_ = world_.seq();
                return has_id ? result(id,
                                       Json{{"subscribed", true},
                                            {"seq", cursor_}})
                              : Json();
            }
            if (method == "observe.desktop") {
                if (!allowed(kCapabilityObserve)) {
                    return has_id ? denied(id) : Json();
                }
                Json observation;
                std::string failure;
                const libliui_result observed = world_.observe_desktop(
                    params, observation, failure);
                if (observed != LIBLIUI_RESULT_OK) {
                    const int code =
                        observed == LIBLIUI_RESULT_INVALID_ARGUMENT
                            ? -32602
                            : -32001;
                    return has_id
                               ? error(id, code, failure)
                               : Json();
                }
                return has_id ? result(id, std::move(observation)) : Json();
            }
            if (method == "act") {
                if (!allowed(kCapabilityAct)) {
                    return has_id ? denied(id) : Json();
                }
                const std::string node = params.value("node", std::string());
                const std::string action =
                    params.value("action", std::string());
                if (node.empty() || action.empty()) {
                    return has_id ? error(id, -32602,
                                          "node and action are required")
                                  : Json();
                }
                const Json args =
                    params.contains("args") ? params["args"] : Json::object();
                if (!args.is_object()) {
                    return has_id ? error(id, -32602, "args must be an object")
                                  : Json();
                }
                Json action_result = Json::object();
                std::string failure;
                if (!world_.invoke_action(node, action, args, action_result,
                                          failure, false)) {
                    return has_id
                               ? error(id, -32001, failure,
                                       Json{{"node", node},
                                            {"action", action}})
                               : Json();
                }
                return has_id
                           ? result(id,
                                    Json{{"result", std::move(action_result)},
                                         {"seq", world_.seq()},
                                         {"time", world_.time_ms()}})
                           : Json();
            }
            if (method == "input.inject") {
                if (!allowed(kCapabilityInput)) {
                    return has_id ? denied(id) : Json();
                }
                if (!params.contains("event") ||
                    !params["event"].is_object()) {
                    return has_id ? error(id, -32602, "event is required")
                                  : Json();
                }
                std::string failure;
                if (!world_.inject_input(params["event"], failure)) {
                    return has_id
                               ? error(id, -32001, failure)
                               : Json();
                }
                return has_id ? result(id,
                                       Json{{"accepted", true},
                                            {"seq", world_.seq()},
                                            {"time", world_.time_ms()}})
                              : Json();
            }
            if (method == "input.desktop") {
                if (!allowed(kCapabilityInput)) {
                    return has_id ? denied(id) : Json();
                }
                if (!params.contains("event") ||
                    !params["event"].is_object()) {
                    return has_id ? error(id, -32602, "event is required")
                                  : Json();
                }
                std::string failure;
                if (!world_.input_desktop(params["event"], failure)) {
                    return has_id
                               ? error(id, -32001, failure)
                               : Json();
                }
                return has_id ? result(id, Json{{"accepted", true}}) : Json();
            }
            if (method == "command") {
                if (!allowed(kCapabilityCommand)) {
                    return has_id ? denied(id) : Json();
                }
                const std::string name = params.value("name", std::string());
                if (name.empty()) {
                    return has_id ? error(id, -32602, "name is required")
                                  : Json();
                }
                const Json args =
                    params.contains("args") ? params["args"] : Json::object();
                if (!args.is_object()) {
                    return has_id ? error(id, -32602, "args must be an object")
                                  : Json();
                }
                Json command_result = Json::object();
                std::string failure;
                if (!world_.invoke_command(name, args, command_result, failure)) {
                    return has_id
                               ? error(id, -32001, failure,
                                       Json{{"command", name}})
                               : Json();
                }
                return has_id
                           ? result(id,
                                    Json{{"result", std::move(command_result)},
                                         {"seq", world_.seq()},
                                         {"time", world_.time_ms()}})
                           : Json();
            }
            if (method == "time.control") {
                if (!allowed(kCapabilityTime)) {
                    return has_id ? denied(id) : Json();
                }
                const std::string action =
                    params.value("action", std::string());
                if (action == "pause") {
                    world_.pause();
                } else if (action == "resume") {
                    world_.resume();
                } else if (action == "step") {
                    if (params.contains("ms") && params["ms"].is_number()) {
                        const double ms = params["ms"].get<double>();
                        if (!std::isfinite(ms) || ms < 0.0) {
                            return has_id
                                       ? error(id, -32602,
                                               "step ms must be finite and "
                                               "non-negative")
                                       : Json();
                        }
                        world_.step(ms);
                    } else if (params.contains("frames")) {
                        return has_id
                                   ? error(id, -32001,
                                           "frames require a renderer/fps clock")
                                   : Json();
                    } else {
                        return has_id ? error(id, -32602, "step requires ms")
                                      : Json();
                    }
                } else if (action == "set_rate") {
                    if (!params.contains("rate") ||
                        !params["rate"].is_number()) {
                        return has_id ? error(id, -32602,
                                              "set_rate requires rate")
                                      : Json();
                    }
                    const double rate = params["rate"].get<double>();
                    if (!std::isfinite(rate) || rate < 0.0) {
                        return has_id
                                   ? error(id, -32602,
                                           "rate must be finite and non-negative")
                                   : Json();
                    }
                    world_.set_rate(rate);
                } else if (action == "replay") {
                    const auto read_u64 =
                        [](const Json &value, std::uint64_t &out) {
                            if (value.is_number_unsigned()) {
                                out = value.get<std::uint64_t>();
                                return true;
                            }
                            if (value.is_number_integer()) {
                                const std::int64_t signed_value =
                                    value.get<std::int64_t>();
                                if (signed_value < 0) {
                                    return false;
                                }
                                out = static_cast<std::uint64_t>(
                                    signed_value);
                                return true;
                            }
                            return false;
                        };
                    std::uint64_t from_seq = 0;
                    if (params.contains("from_seq") &&
                        !read_u64(params["from_seq"], from_seq)) {
                        return has_id
                                   ? error(id, -32602,
                                           "from_seq must be a non-negative "
                                           "integer")
                                   : Json();
                    }
                    std::uint64_t limit = 20;
                    if (params.contains("limit") &&
                        (!read_u64(params["limit"], limit) ||
                         limit == 0 || limit > 200)) {
                        return has_id
                                   ? error(id, -32602,
                                           "limit must be between 1 and 200")
                                   : Json();
                    }
                    std::uint64_t to_seq = 0;
                    const bool has_to = params.contains("to_seq");
                    if (has_to && !read_u64(params["to_seq"], to_seq)) {
                        return has_id
                                   ? error(id, -32602,
                                           "to_seq must be a non-negative "
                                           "integer")
                                   : Json();
                    }
                    Json replay_events = Json::array();
                    std::uint64_t last_seq = 0;
                    std::uint64_t next_seq = 0;
                    bool has_more = false;
                    for (const Event &event : world_.events()) {
                        if (event.seq < from_seq) {
                            continue;
                        }
                        if (has_to && event.seq > to_seq) {
                            break;
                        }
                        if (replay_events.size() >= limit) {
                            has_more = true;
                            next_seq = event.seq;
                            break;
                        }
                        replay_events.push_back(
                            Json{{"seq", event.seq},
                                 {"time", event.time_ms},
                                 {"type", event.type},
                                 {"target", event.target},
                                 {"changes", event.changes}});
                        last_seq = event.seq;
                    }
                    Json replay = Json::object();
                    replay["from_seq"] = from_seq;
                    const std::uint64_t oldest = world_.oldest_event_seq();
                    const bool truncated = oldest > 1 && from_seq < oldest;
                    replay["truncated"] = truncated;
                    replay["oldest_seq"] = oldest;
                    replay["events"] = std::move(replay_events);
                    replay["has_more"] = has_more;
                    if (last_seq != 0) {
                        replay["last_seq"] = last_seq;
                        if (has_more) {
                            replay["next_seq"] = next_seq;
                        }
                        replay["snapshot"] =
                            world_.snapshot_at(last_seq);
                    }
                    Json response = Json{{"time", world_.time_ms()},
                                         {"paused", world_.paused()},
                                         {"rate", world_.rate()},
                                         {"seq", world_.seq()}};
                    response["replay"] = std::move(replay);
                    return has_id ? result(id, std::move(response))
                                  : Json();
                } else {
                    return has_id
                               ? error(id, -32001, "unknown time action")
                               : Json();
                }
                return has_id
                           ? result(id,
                                    Json{{"time", world_.time_ms()},
                                         {"paused", world_.paused()},
                                         {"rate", world_.rate()},
                                         {"seq", world_.seq()}})
                           : Json();
            }
            if (method == "render.snapshot") {
                if (!allowed(kCapabilityRender)) {
                    return has_id ? denied(id) : Json();
                }
                Json snapshot;
                std::string render_error;
                if (!world_.render_snapshot(params, snapshot, render_error)) {
                    return has_id
                               ? error(id, -32000, render_error.empty()
                                                       ? "render failed"
                                                       : std::move(render_error))
                               : Json();
                }
                return has_id ? result(id, std::move(snapshot)) : Json();
            }
            if (method == "blob.read") {
                if (!allowed(kCapabilityRender)) {
                    return has_id ? denied(id) : Json();
                }
                if (!params.contains("id") || !params["id"].is_string()) {
                    return has_id ? error(id, -32602, "id is required")
                                  : Json();
                }
                const std::string id = params["id"].get<std::string>();
                const auto non_negative = [](const Json &value,
                                             std::uint64_t &out) {
                    if (value.is_number_unsigned()) {
                        out = value.get<std::uint64_t>();
                        return true;
                    }
                    if (value.is_number_integer()) {
                        const auto number = value.get<std::int64_t>();
                        if (number < 0) {
                            return false;
                        }
                        out = static_cast<std::uint64_t>(number);
                        return true;
                    }
                    return false;
                };
                std::uint64_t offset = 0;
                if (params.contains("offset") &&
                    !non_negative(params["offset"], offset)) {
                    return has_id ? error(id, -32602,
                                          "offset must be a non-negative integer")
                                  : Json();
                }
                std::uint64_t max_bytes = 1u << 20;
                if (params.contains("max_bytes") &&
                    !non_negative(params["max_bytes"], max_bytes)) {
                    return has_id ? error(id, -32602,
                                          "max_bytes must be a positive integer")
                                  : Json();
                }
                if (max_bytes == 0) {
                    return has_id ? error(id, -32602,
                                          "max_bytes must be positive")
                                  : Json();
                }
                max_bytes = std::min<std::uint64_t>(max_bytes, 2u << 20);
                std::vector<std::uint8_t> bytes;
                std::size_t total = 0;
                std::string media_type;
                std::string failure;
                if (!world_.read_blob(id, static_cast<std::size_t>(offset),
                                      static_cast<std::size_t>(max_bytes),
                                      bytes, total, media_type, failure)) {
                    return has_id ? error(id, -32602, failure) : Json();
                }
                const std::string encoded = libliui::base64::encode(
                    std::string_view(reinterpret_cast<const char *>(bytes.data()),
                                     bytes.size()));
                return has_id
                           ? result(id,
                                    Json{{"id", id},
                                         {"offset", offset},
                                         {"size", bytes.size()},
                                         {"total", total},
                                         {"media_type", media_type},
                                         {"data_base64", encoded}})
                           : Json();
            }
            if (method == "session.close") {
                closed_ = true;
                return has_id ? result(id, Json{{"closed", true}}) : Json();
            }
            return has_id ? error(id, -32601, "method not found") : Json();
        } catch (const std::exception &exception) {
            return has_id ? error(id, -32602, exception.what()) : Json();
        }
    }

    std::vector<Json> Protocol::take_notifications() {
        std::vector<Json> out;
        if (!subscribed_ || closed_) {
            return out;
        }
        // The bounded event journal may have dropped events the subscriber has
        // not seen yet. Tell it explicitly before the still-retained events so
        // it can resynchronize from observe.snapshot instead of silently
        // missing intermediate changes.
        const std::uint64_t oldest = world_.oldest_event_seq();
        if (oldest > 1 && cursor_ + 1 < oldest) {
            out.push_back(
                Json{{"jsonrpc", "2.0"},
                     {"method", "observe.event"},
                     {"params",
                      Json{{"seq", oldest - 1},
                           {"time", world_.time_ms()},
                           {"type", "events.dropped"},
                           {"target", ""},
                           {"changes",
                            Json{{"from_seq", cursor_ + 1},
                                 {"to_seq", oldest - 1}}}}}});
            cursor_ = oldest - 1;
        }
        for (const Event &event : world_.events()) {
            if (event.seq <= cursor_) {
                continue;
            }
            out.push_back(
                Json{{"jsonrpc", "2.0"},
                     {"method", "observe.event"},
                     {"params", Json{{"seq", event.seq},
                                     {"time", event.time_ms},
                                     {"type", event.type},
                                     {"target", event.target},
                                     {"changes", event.changes}}}});
            cursor_ = event.seq;
        }
        return out;
    }

} // namespace libliui::agency
