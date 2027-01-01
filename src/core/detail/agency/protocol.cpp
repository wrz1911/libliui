#include "agency/protocol.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <set>
#include <unordered_set>
#include <string>
#include <utility>

#include "core/base64.hpp"

namespace libliui::agency {

    namespace {
        constexpr std::string_view kProtocol = "libliui-agency/0.2";

        Json method_list() {
            return Json::array({"session.hello", "session.lease_acquire",
                                "session.lease_release", "describe",
                                "observe.snapshot", "observe.subscribe",
                                "observe.unsubscribe", "observe.desktop",
                                "act", "input.inject", "input.desktop",
                                "command", "time.control",
                                "render.snapshot", "blob.read", "session.close"});
        }

        constexpr std::size_t kMaxNoticesPerBatch = 256;
        constexpr std::size_t kMaxNoticeBatchBytes = 1u << 20;

        bool is_protocol_feature(std::string_view f) {
            return f == "push" || f == "lease" || f == "diff" || f == "blob_chunk";
        }

        Json protocol_features() {
            return Json::array({"push", "lease", "diff", "blob_chunk"});
        }

        // 将字段白名单应用到单个 node JSON（始终保留 id）。
        Json filter_node_fields(const Json &node_json, const Json &fields) {
            if (!fields.is_array() || !node_json.is_object()) return node_json;
            Json out = Json::object();
            out["id"] = node_json.value("id", Json());
            for (const auto &f : fields) {
                if (f.is_string()) {
                    const std::string k = f.get<std::string>();
                    if (node_json.contains(k)) out[k] = node_json[k];
                }
            }
            return out;
        }

        Json extract_include_fields(const Json &include) {
            if (include.is_array()) return include;
            if (include.is_object() && include.contains("fields") &&
                include["fields"].is_array()) return include["fields"];
            return Json();
        }

        void apply_snapshot_include(Json &snap, const Json &include) {
            if (!include.is_object() && !include.is_array()) return;
            const Json fields = extract_include_fields(include);
            Json keep_ids = Json();
            Json prefixes = Json();
            if (include.is_object()) {
                if (include.contains("node_ids")) keep_ids = include["node_ids"];
                if (include.contains("prefixes")) prefixes = include["prefixes"];
            }
            const auto id_selected = [&](const std::string &nid) -> bool {
                bool any = false;
                if (keep_ids.is_array()) {
                    any = true;
                    for (const auto &v : keep_ids) {
                        if (v.is_string() && v.get<std::string>() == nid) return true;
                    }
                }
                if (prefixes.is_array()) {
                    any = true;
                    for (const auto &v : prefixes) {
                        if (v.is_string()) {
                            const std::string p = v.get<std::string>();
                            if (nid.rfind(p, 0) == 0) return true;
                        }
                    }
                }
                return !any; // 未设置过滤条件则全部保留
            };
            if (snap.contains("nodes") && snap["nodes"].is_array()) {
                Json filtered = Json::array();
                for (const auto &n : snap["nodes"]) {
                    const std::string nid = n.value("id", std::string());
                    if (!id_selected(nid)) continue;
                    filtered.push_back(fields.is_array() ? filter_node_fields(n, fields) : n);
                }
                snap["nodes"] = std::move(filtered);
            }
            if (include.is_object() && include.contains("commands") &&
                include["commands"] == false) {
                snap["commands"] = Json::array();
            }
        }

        Json filter_changes_for_sub(const Json &changes, const Json &include) {
            if (!changes.is_object()) return changes;
            const Json fields = extract_include_fields(include);
            if (fields.is_array() && changes.contains("node") && changes["node"].is_object()) {
                Json c = changes;
                c["node"] = filter_node_fields(c["node"], fields);
                return c;
            }
            return changes;
        }

        Json build_diff_object(const Event &event, const Json &include) {
            Json out = Json::object();
            if (!event.changes.is_object() || !event.changes.contains("node") ||
                !event.changes["node"].is_object()) {
                return out;
            }
            const Json &node_j = event.changes["node"];
            const Json fields = extract_include_fields(include);
            const std::set<std::string> allow_keys =
                [&]() {
                    std::set<std::string> s;
                    if (fields.is_array()) {
                        for (const auto &f : fields) {
                            if (f.is_string()) s.insert(f.get<std::string>());
                        }
                    }
                    return s;
                }();
            for (const auto &k : event.changed_fields) {
                if (!allow_keys.empty() && allow_keys.find(k) == allow_keys.end()) continue;
                if (node_j.contains(k)) out[k] = node_j[k];
            }
            return out;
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

    Protocol::~Protocol() {
        {
            std::lock_guard<std::mutex> lk(async_mailbox_->mu);
            async_mailbox_->wake = nullptr;
        }
        if (!my_lease_token_.empty() || !session_id_.empty()) {
            world_.release_lease_for_session(session_id_);
        }
    }

    std::vector<std::string> Protocol::take_async_response_texts() {
        std::vector<std::string> out;
        std::lock_guard<std::mutex> lk(async_mailbox_->mu);
        out.swap(async_mailbox_->ready_lines);
        return out;
    }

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
                if (params.contains("features")) {
                    if (!params["features"].is_array()) {
                        return has_id ? error(id, -32602, "features must be an array") : Json();
                    }
                    for (const auto &fe : params["features"]) {
                        if (!fe.is_string() || !is_protocol_feature(fe.get<std::string>())) {
                            return has_id ? error(id, -32602, "unsupported protocol feature") : Json();
                        }
                    }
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
                                    Json{{"protocol", kProtocol}, {"features", protocol_features()},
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
            if (method == "session.lease_acquire") {
                std::uint32_t ttl_ms = 30000;
                if (params.contains("ttl_ms")) {
                    if (!params["ttl_ms"].is_number_integer()) {
                        return has_id ? error(id, -32602, "ttl_ms must be integer") : Json();
                    }
                    const auto v = params["ttl_ms"].get<std::int64_t>();
                    if (v < 0 || v > 120000) {
                        return has_id ? error(id, -32602, "ttl_ms out of range") : Json();
                    }
                    ttl_ms = static_cast<std::uint32_t>(v);
                }
                std::string presented = my_lease_token_;
                if (params.contains("token") && params["token"].is_string()) {
                    presented = params["token"].get<std::string>();
                }
                std::string out_token, lerr;
                std::uint64_t out_epoch = 0;
                if (!world_.lease_acquire(session_id_, presented, ttl_ms,
                                          out_token, out_epoch, lerr)) {
                    return has_id ? error(id, -32003, lerr) : Json();
                }
                my_lease_token_ = out_token;
                return has_id ? result(id, Json{
                                           {"token", out_token},
                                           {"lease_token", out_token},
                                           {"lease_epoch", out_epoch},
                                           {"ttl_ms", ttl_ms},
                                           {"expires_in_ms", ttl_ms}}) : Json();
            }
            if (method == "session.lease_release") {
                std::string tok = my_lease_token_;
                if (params.contains("token") && params["token"].is_string()) {
                    tok = params["token"].get<std::string>();
                } else if (params.contains("lease_token") && params["lease_token"].is_string()) {
                    tok = params["lease_token"].get<std::string>();
                }
                std::string lerr;
                if (!world_.lease_release(session_id_, tok, lerr)) {
                    return has_id ? error(id, -32003, lerr) : Json();
                }
                my_lease_token_.clear();
                return has_id ? result(id, Json{{"released", true}}) : Json();
            }
            // 写操作门禁：写租约校验 + 可选 expected_seq 乐观并发检查（在 invoke 前同一同步上下文完成）。
            const bool is_write_method =
                method == "act" || method == "input.inject" ||
                method == "input.desktop" || method == "command" ||
                (method == "time.control" &&
                 params.value("action", std::string()) != "replay");
            if (is_write_method) {
                std::string req_tok;
                if (params.contains("lease_token") && params["lease_token"].is_string()) {
                    req_tok = params["lease_token"].get<std::string>();
                } else if (params.contains("token") && params["token"].is_string()) {
                    req_tok = params["token"].get<std::string>();
                }
                if (!world_.lease_allows(session_id_, req_tok)) {
                    return has_id ? error(id, -32003,
                                          "write lease required (held by another client)",
                                          Json{{"seq", world_.seq()}}) : Json();
                }
                if (params.contains("expected_seq") && !params["expected_seq"].is_null()) {
                    const auto &es = params["expected_seq"];
                    if (!es.is_number_integer() && !es.is_number_unsigned()) {
                        return has_id ? error(id, -32602, "expected_seq must be a non-negative integer") : Json();
                    }
                    std::uint64_t expected = 0;
                    if (es.is_number_unsigned()) {
                        expected = es.get<std::uint64_t>();
                    } else {
                        const auto sv = es.get<std::int64_t>();
                        if (sv < 0) return has_id ? error(id, -32602, "expected_seq must be non-negative") : Json();
                        expected = static_cast<std::uint64_t>(sv);
                    }
                    const std::uint64_t cur_seq = world_.seq();
                    if (expected != cur_seq) {
                        return has_id ? error(id, -32009, "expected_seq mismatch",
                                              Json{{"expected_seq", expected},
                                                   {"current_seq", cur_seq}}) : Json();
                    }
                }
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
                if (params.contains("include") && !params["include"].is_null()) {
                    if (!params["include"].is_object() && !params["include"].is_array()) {
                        return has_id ? error(id, -32602, "include must be object or field array") : Json();
                    }
                    Json snap = world_.snapshot(false);
                    apply_snapshot_include(snap, params["include"]);
                    return has_id ? result(id, std::move(snap)) : Json();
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
                sub_include_ = Json();
                sub_diff_ = params.value("diff", false);
                if (params.contains("include") && (params["include"].is_object() || params["include"].is_array())) {
                    sub_include_ = params["include"];
                }
                if (params.contains("after_seq") && params["after_seq"].is_number_integer() &&
                    params["after_seq"].get<std::int64_t>() >= 0) {
                    cursor_ = static_cast<std::uint64_t>(params["after_seq"].get<std::int64_t>());
                } else {
                    cursor_ = world_.seq();
                }
                subscribed_ = true;
                return has_id ? result(id,
                                       Json{{"subscribed", true},
                                            {"seq", cursor_}})
                              : Json();
            }
            if (method == "observe.unsubscribe") {
                subscribed_ = false;
                return has_id ? result(id, Json{{"subscribed", false}}) : Json();
            }
            if (method == "observe.desktop") {
                if (!allowed(kCapabilityObserve)) {
                    return has_id ? denied(id) : Json();
                }
                if (world_.has_desktop_observe_async_handler()) {
                    const Json req_id = has_id ? id : Json();
                    auto mailbox = async_mailbox_;
                    const bool accepted = world_.invoke_desktop_observe_async(
                        params,
                        [mailbox, req_id](libliui_result code, Json res, std::string err) {
                            if (mailbox == nullptr) return;
                            std::function<void()> wake_fn;
                            {
                                std::lock_guard<std::mutex> lk(mailbox->mu);
                                if (!req_id.is_null()) {
                                    Json msg;
                                    if (code == LIBLIUI_RESULT_OK) {
                                        msg = Json{{"jsonrpc", "2.0"}, {"id", req_id}, {"result", std::move(res)}};
                                    } else {
                                        Json eb = Json::object();
                                        eb["code"] = code == LIBLIUI_RESULT_INVALID_ARGUMENT ? -32602 : -32001;
                                        eb["message"] = err.empty() ? "observe failed" : err;
                                        msg = Json::object();
                                        msg["jsonrpc"] = "2.0";
                                        msg["id"] = req_id;
                                        msg["error"] = eb;
                                    }
                                    std::string line = msg.dump();
                                    line.push_back('\n');
                                    mailbox->ready_lines.push_back(std::move(line));
                                }
                                wake_fn = mailbox->wake;
                            }
                            if (wake_fn) wake_fn();
                        });
                    if (accepted) {
                        // 已异步接管：本次 handle 不立即产生响应（返回空对象由传输层跳过）。
                        return has_id ? Json::object() : Json();
                    }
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
                    return has_id ? error(id, -32602, "blob_id is required")
                                  : Json();
                }
                const std::string blob_id = params["id"].get<std::string>();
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
                if (!world_.read_blob(blob_id, static_cast<std::size_t>(offset),
                                      static_cast<std::size_t>(max_bytes),
                                      bytes, total, media_type, failure)) {
                    return has_id ? error(id, -32602, failure) : Json();
                }
                const std::string encoded = libliui::base64::encode(
                    std::string_view(reinterpret_cast<const char *>(bytes.data()),
                                     bytes.size()));
                return has_id
                           ? result(id,
                                    Json{{"id", blob_id},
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

    NoticeBatch Protocol::peek_notifications() const {
        NoticeBatch batch;
        if (!subscribed_ || closed_) {
            return batch;
        }
        std::uint64_t local_cursor = cursor_;
        std::size_t batch_bytes = 0;
        const std::uint64_t oldest = world_.oldest_event_seq();
        if (oldest > 1 && local_cursor + 1 < oldest) {
            // 事件日志已裁剪掉游标前的增量：按协议既有 events.dropped 事件格式通知客户端重同步。
            Json ch = Json::object();
            ch["from_seq"] = local_cursor + 1;
            ch["to_seq"] = oldest - 1;
            ch["snapshot_required"] = true;
            Json dp = Json::object();
            dp["seq"] = oldest - 1;
            dp["time"] = world_.time_ms();
            dp["type"] = "events.dropped";
            dp["target"] = "";
            dp["changes"] = ch;
            Json dropped = Json::object();
            dropped["jsonrpc"] = "2.0";
            dropped["method"] = "observe.event";
            dropped["params"] = dp;
            std::string line = dropped.dump();
            line.push_back('\n');
            batch_bytes += line.size();
            batch.lines.push_back(std::move(line));
            local_cursor = oldest - 1;
            batch.target_cursor = local_cursor;
            batch.has_items = true;
        }
        for (const Event &event : world_.events()) {
            if (event.seq <= local_cursor) {
                continue;
            }
            if (batch.lines.size() >= kMaxNoticesPerBatch ||
                (batch.has_items && batch_bytes >= kMaxNoticeBatchBytes)) {
                break;
            }
            Json params = Json{{"seq", event.seq},
                               {"time", event.time_ms},
                               {"type", event.type},
                               {"target", event.target}};
            if (event.type == "node.changed" || event.type == "node.added") {
                params["changes"] = filter_changes_for_sub(event.changes, sub_include_);
            } else {
                params["changes"] = event.changes;
            }
            if (sub_diff_ && event.type == "node.changed") {
                params["diff"] = build_diff_object(event, sub_include_);
            }
            Json notice = Json{{"jsonrpc", "2.0"},
                               {"method", "observe.event"},
                               {"params", std::move(params)}};
            std::string line = notice.dump();
            line.push_back('\n');
            batch_bytes += line.size();
            local_cursor = event.seq;
            batch.target_cursor = local_cursor;
            batch.has_items = true;
            batch.lines.push_back(std::move(line));
        }
        return batch;
    }

    void Protocol::commit_notifications(const NoticeBatch &batch) {
        if (batch.has_items && batch.target_cursor > cursor_) {
            cursor_ = batch.target_cursor;
        }
    }

    std::vector<Json> Protocol::take_notifications() {
        std::vector<Json> out;
        const NoticeBatch batch = peek_notifications();
        if (!batch.has_items) return out;
        for (const auto &line : batch.lines) {
            try {
                out.push_back(Json::parse(line));
            } catch (...) {
            }
        }
        commit_notifications(batch);
        return out;
    }

} // namespace libliui::agency
