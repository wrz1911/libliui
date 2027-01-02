#include "agency/protocol.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <libliui/core/base64.hpp>

namespace libliui::agency {

    namespace {
        constexpr std::string_view kProtocol = "libliui-agency/0.3";

        // Structured self-description for every LAP method (LAP 0.3).
        Json method_descriptors() {
            Json arr = Json::array();
            auto add = [&](const char *name, const char *desc,
                           const char *schema_raw, Json req_cap,
                           bool lease_req, const char *errors_raw,
                           const char *example_raw) {
                Json m = Json::object();
                m["name"] = name;
                m["description"] = desc;
                m["params_schema"] = Json::parse(schema_raw);
                m["required_capability"] = req_cap;
                m["lease_required"] = lease_req;
                m["errors"] = Json::parse(errors_raw);
                m["example"] = Json::parse(example_raw);
                arr.push_back(std::move(m));
            };
            const Json cap_any = nullptr;
            const Json cap_obs = "observe";
            const Json cap_act = "act";
            const Json cap_input = "input";
            const Json cap_cmd = "command";
            const Json cap_time = "time";
            const Json cap_render = "render";

            add("session.hello",
                "Handshake: negotiate protocol libliui-agency/0.3, profile and capabilities.",
                R"json({"type":"object","required":["protocol"],"properties":{"protocol":{"type":"string","const":"libliui-agency/0.3"},"profile":{"type":"string","enum":["agent","at"]},"capabilities":{"type":"array","items":{"type":"string","enum":["observe","act","input","command","time","render"]}},"features":{"type":"array","items":{"type":"string","enum":["push","lease","diff","blob_chunk"]}}}})json",
                cap_any, false, "[-32602,-32010,-32011]",
                R"json({"protocol":"libliui-agency/0.3","profile":"agent"})json");
            add("session.lease_acquire",
                "Acquire or renew the World write lease; clamps ttl_ms to [1000,120000] and returns actual ttl_ms. Optional wait_ms queues non-blockingly.",
                R"json({"type":"object","properties":{"ttl_ms":{"type":"integer","minimum":0},"wait_ms":{"type":"integer","minimum":0,"maximum":60000},"token":{"type":"string"}}})json",
                cap_any, false, "[-32602,-32003]",
                R"json({"ttl_ms":30000,"wait_ms":0})json");
            add("session.lease_release",
                "Release the write lease held by this Session (idempotent when idle).",
                R"json({"type":"object","properties":{"lease_token":{"type":"string"},"token":{"type":"string"}}})json",
                cap_any, false, "[-32003]", "{}");
            add("describe",
                "Self-description manifest: roles, commands with argument schemas, structured methods with params_schema, profiles.",
                R"json({"type":"object","properties":{"include":{"oneOf":[{"type":"array","items":{"type":"string"}},{"type":"object"}]}}})json",
                cap_obs, false, "[-32602,-32010]", "{}");
            add("observe.snapshot",
                "Full snapshot, or incremental diff when since_seq is supplied (mode=diff or mode=resync_required).",
                R"json({"type":"object","properties":{"include":{"type":"object","properties":{"fields":{"type":"array","items":{"type":"string"}},"node_ids":{"type":"array","items":{"type":"string"}},"prefixes":{"type":"array","items":{"type":"string"}},"roles":{"type":"array","items":{"type":"string"}},"commands":{"type":"boolean"}},"additionalProperties":false},"since_seq":{"type":"integer","minimum":0}},"additionalProperties":false})json",
                cap_obs, false, "[-32602,-32010]", "{}");
            add("observe.subscribe",
                "Subscribe to push notifications; include filters target nodes/fields, diff:true sends compact field diffs.",
                R"json({"type":"object","properties":{"after_seq":{"type":"integer","minimum":0},"diff":{"type":"boolean"},"full_node":{"type":"boolean"},"include":{"type":"object","properties":{"fields":{"type":"array","items":{"type":"string"}},"node_ids":{"type":"array","items":{"type":"string"}},"prefixes":{"type":"array","items":{"type":"string"}},"roles":{"type":"array","items":{"type":"string"}},"commands":{"type":"boolean"}},"additionalProperties":false}}})json",
                cap_obs, false, "[-32602,-32010]", R"json({"diff":true,"include":{"fields":["value"]}})json");
            add("observe.unsubscribe", "Cancel event subscription for this Session (idempotent).",
                R"json({"type":"object","additionalProperties":false})json",
                cap_obs, false, "[-32010]", "{}");
            add("observe.desktop", "Observe desktop capabilities/targets through the host handler.",
                R"json({"type":"object"})json", cap_obs, false, "[-32602,-32001,-32010]", "{}");
            add("act",
                "Invoke a semantic action on a World node. Validates args schema before handler. Returns result plus semantic_changed and inline changes.",
                R"json({"type":"object","required":["node","action"],"properties":{"node":{"type":"string"},"action":{"type":"string"},"args":{"type":"object"},"include":{"type":"object"},"lease_token":{"type":"string"},"lease_epoch":{"type":"integer"},"expected_seq":{"type":"integer"},"idempotency_key":{"type":"string","maxLength":128}}})json",
                cap_act, true, "[-32602,-32001,-32003,-32009,-32010]",
                R"json({"node":"node.id","action":"invoke"})json");
            add("input.inject",
                "Inject raw input event into the application window (physical fallback; prefer act).",
                R"json({"type":"object","required":["event"],"properties":{"event":{"type":"object"},"lease_token":{"type":"string"},"lease_epoch":{"type":"integer"},"expected_seq":{"type":"integer"},"idempotency_key":{"type":"string","maxLength":128}}})json",
                cap_input, true, "[-32602,-32001,-32003,-32009,-32010]",
                R"json({"event":{"type":"key","phase":"press","key":"Escape"}})json");
            add("input.desktop", "Inject global desktop input via host desktop session.",
                R"json({"type":"object","required":["event"],"properties":{"event":{"type":"object"},"lease_token":{"type":"string"},"lease_epoch":{"type":"integer"},"expected_seq":{"type":"integer"}}})json",
                cap_input, true, "[-32602,-32001,-32003,-32009,-32010]",
                R"json({"event":{"type":"key","phase":"press","key":"Escape"}})json");
            add("command",
                "Invoke a named application command listed in describe.commands. Returns result plus semantic_changed and inline changes.",
                R"json({"type":"object","required":["name"],"properties":{"name":{"type":"string"},"args":{"type":"object"},"include":{"type":"object"},"lease_token":{"type":"string"},"lease_epoch":{"type":"integer"},"expected_seq":{"type":"integer"},"idempotency_key":{"type":"string","maxLength":128}}})json",
                cap_cmd, true, "[-32602,-32001,-32003,-32009,-32010]",
                R"json({"name":"command.name","args":{}})json");
            add("time.control",
                "Control World logical clock: pause, resume, step {ms}, set_rate {rate}, or read-only replay {from_seq,limit}.",
                R"json({"type":"object","required":["action"],"properties":{"action":{"type":"string","enum":["pause","resume","step","set_rate","replay"]},"ms":{"type":"number","minimum":0},"rate":{"type":"number","minimum":0},"from_seq":{"type":"integer"},"limit":{"type":"integer","minimum":1,"maximum":200}}})json",
                cap_time, false, "[-32602,-32010]",
                R"json({"action":"step","ms":16})json");
            add("render.snapshot", "Capture a frame snapshot via host render handler (bgra8 or png, inline or artifact).",
                R"json({"type":"object","properties":{"target":{"type":"string"},"format":{"type":"string","enum":["bgra8","png"]},"transport":{"type":"string","enum":["auto","inline","artifact"]}}})json",
                cap_render, false, "[-32000,-32010]",
                R"json({"format":"bgra8","transport":"auto"})json");
            add("blob.read", "Read a stored blob chunk in base64 by blob id.",
                R"json({"type":"object","required":["id"],"properties":{"id":{"type":"string"},"offset":{"type":"integer","minimum":0},"max_bytes":{"type":"integer","minimum":1}}})json",
                cap_render, false, "[-32602,-32010]",
                R"json({"id":"blob-1","offset":0,"max_bytes":2097152})json");
            add("session.close", "Close this Session cleanly and release its lease/subscriptions.",
                R"json({"type":"object"})json", cap_any, false, "[]", "{}");
            return arr;
        }

        constexpr std::size_t kMaxNoticesPerBatch = 256;
        constexpr std::size_t kMaxNoticeBatchBytes = 1u << 20;

        bool is_protocol_feature(std::string_view f) {
            return f == "push" || f == "lease" || f == "diff" || f == "blob_chunk";
        }

        Json protocol_features() {
            return Json::array({"push", "lease", "diff", "blob_chunk"});
        }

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

        bool is_string_in_array(const Json &arr, const std::string &val) {
            if (!arr.is_array()) return false;
            for (const auto &v : arr) {
                if (v.is_string() && v.get<std::string>() == val) return true;
            }
            return false;
        }

        bool has_str_array_item(const Json &obj, const char *key) {
            return obj.is_object() && obj.contains(key) && obj[key].is_array() &&
                   !obj[key].empty();
        }

        // Filter snapshot nodes by node_ids/prefixes/roles while keeping parent
        // references resolvable (ancestors of kept nodes are also included).
        void apply_snapshot_include(Json &snap, const Json &include) {
            if (!include.is_object() && !include.is_array()) return;
            const Json fields = extract_include_fields(include);
            Json keep_ids = Json();
            Json prefixes = Json();
            Json roles = Json();
            if (include.is_object()) {
                if (include.contains("node_ids")) keep_ids = include["node_ids"];
                if (include.contains("prefixes")) prefixes = include["prefixes"];
                if (include.contains("roles")) roles = include["roles"];
            }
            const bool any_filter = has_str_array_item(include, "node_ids") ||
                                    has_str_array_item(include, "prefixes") ||
                                    has_str_array_item(include, "roles");
            const auto id_selected = [&](const Json &node) -> bool {
                if (!any_filter) return true;
                const std::string nid = node.value("id", std::string());
                if (has_str_array_item(include, "node_ids") && is_string_in_array(keep_ids, nid)) return true;
                if (has_str_array_item(include, "prefixes")) {
                    for (const auto &p : prefixes) {
                        if (p.is_string() && nid.rfind(p.get<std::string>(), 0) == 0) return true;
                    }
                }
                if (has_str_array_item(include, "roles")) {
                    const std::string r = node.value("role", std::string());
                    if (is_string_in_array(roles, r)) return true;
                }
                return false;
            };
            if (snap.contains("nodes") && snap["nodes"].is_array()) {
                std::vector<bool> keep(snap["nodes"].size(), false);
                std::unordered_map<std::string, std::size_t> pos_by_id;
                const auto &src = snap["nodes"];
                for (std::size_t i = 0; i < src.size(); ++i) {
                    if (src[i].is_object()) {
                        pos_by_id[src[i].value("id", std::string())] = i;
                    }
                }
                for (std::size_t i = 0; i < src.size(); ++i) {
                    if (src[i].is_object() && id_selected(src[i])) {
                        keep[i] = true;
                        // Include ancestor chain so parent references stay valid.
                        std::string cur_parent = src[i].value("parent", std::string());
                        std::size_t guard = 0;
                        while (!cur_parent.empty() && guard++ < 256) {
                            auto it = pos_by_id.find(cur_parent);
                            if (it == pos_by_id.end() || keep[it->second]) break;
                            keep[it->second] = true;
                            cur_parent = src[it->second].value("parent", std::string());
                        }
                    }
                }
                Json filtered = Json::array();
                for (std::size_t i = 0; i < src.size(); ++i) {
                    if (keep[i]) {
                        Json item = fields.is_array() ? filter_node_fields(src[i], fields) : src[i];
                        if (item.is_object() && any_filter &&
                            src[i].contains("parent") &&
                            !item.contains("parent")) {
                            item["parent"] = src[i]["parent"];
                        }
                        filtered.push_back(std::move(item));
                    }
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
                c["node"] = filter_node_fields(changes["node"], fields);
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
            std::set<std::string> allow_keys;
            if (fields.is_array()) {
                for (const auto &f : fields) {
                    if (f.is_string()) allow_keys.insert(f.get<std::string>());
                }
            }
            for (const auto &k : event.changed_fields) {
                if (!allow_keys.empty() && allow_keys.find(k) == allow_keys.end()) continue;
                if (node_j.contains(k)) out[k] = node_j[k];
            }
            return out;
        }

        bool sub_event_matches_include(const Event &event, const Json &include) {
            if (!include.is_object()) return true;
            const std::string &tid = event.target;
            if (has_str_array_item(include, "node_ids") || has_str_array_item(include, "prefixes")) {
                bool matched = false;
                if (is_string_in_array(include["node_ids"], tid)) matched = true;
                if (!matched && include.contains("prefixes") && include["prefixes"].is_array()) {
                    for (const auto &p : include["prefixes"]) {
                        if (p.is_string() && tid.rfind(p.get<std::string>(), 0) == 0) {
                            matched = true;
                            break;
                        }
                    }
                }
                if (!matched) return false;
            }
            if (has_str_array_item(include, "roles") &&
                (event.type == "node.changed" || event.type == "node.added") &&
                event.changes.is_object() && event.changes.contains("node") &&
                event.changes["node"].is_object()) {
                const std::string role = event.changes["node"].value("role", std::string());
                if (!is_string_in_array(include["roles"], role)) return false;
            }
            return true;
        }

        std::uint32_t capability_bit(std::string_view name) {
            if (name == "observe") return kCapabilityObserve;
            if (name == "act") return kCapabilityAct;
            if (name == "input") return kCapabilityInput;
            if (name == "command") return kCapabilityCommand;
            if (name == "time") return kCapabilityTime;
            if (name == "render") return kCapabilityRender;
            return 0;
        }

        std::string capability_name_for_bit(std::uint32_t bit) {
            switch (bit) {
                case kCapabilityObserve: return "observe";
                case kCapabilityAct: return "act";
                case kCapabilityInput: return "input";
                case kCapabilityCommand: return "command";
                case kCapabilityTime: return "time";
                case kCapabilityRender: return "render";
                default: return "";
            }
        }

        std::uint32_t required_capability_for_method(const std::string &method) {
            if (method == "act") return kCapabilityAct;
            if (method == "command") return kCapabilityCommand;
            if (method == "input.inject" || method == "input.desktop") return kCapabilityInput;
            if (method == "time.control") return kCapabilityTime;
            if (method == "render.snapshot" || method == "blob.read") return kCapabilityRender;
            if (method == "describe" || method.rfind("observe.", 0) == 0) return kCapabilityObserve;
            return 0;
        }

        bool is_valid_u64(const Json &v, std::uint64_t &out) {
            if (v.is_number_unsigned()) {
                out = v.get<std::uint64_t>();
                return true;
            }
            if (v.is_number_integer()) {
                const auto s = v.get<std::int64_t>();
                if (s < 0) return false;
                out = static_cast<std::uint64_t>(s);
                return true;
            }
            return false;
        }

        // Collect per-target merged changes and removed ids for (base_seq, current_seq].
        void collect_changes_since(const std::deque<Event> &events,
                                   std::uint64_t base_seq,
                                   const Json &include,
                                   Json &out_changes,
                                   Json *out_removed_ids) {
            const Json fields = extract_include_fields(include);
            std::vector<std::string> order;
            std::unordered_map<std::string, std::size_t> index_of;
            std::vector<Json> entries;
            std::vector<bool> is_removed;
            if (out_removed_ids != nullptr) *out_removed_ids = Json::array();

            for (const Event &event : events) {
                if (event.seq <= base_seq) continue;
                if (event.type != "node.changed" && event.type != "node.added" &&
                    event.type != "node.removed") {
                    // Non-node event: include with its event type and changes payload.
                    Json fields_obj = event.changes.is_object() ? event.changes : Json{{"value", event.changes}};
                    Json entry = Json{{"target", event.target}, {"type", event.type}, {"fields", fields_obj}};
                    order.push_back("__nonnode__" + std::to_string(event.seq));
                    entries.push_back(std::move(entry));
                    is_removed.push_back(false);
                    continue;
                }
                const std::string &tid = event.target;
                auto it = index_of.find(tid);
                std::size_t idx = 0;
                if (it == index_of.end()) {
                    idx = entries.size();
                    index_of[tid] = idx;
                    order.push_back(tid);
                    entries.push_back(Json{{"target", tid}, {"type", event.type}, {"fields", Json::object()}});
                    is_removed.push_back(false);
                } else {
                    idx = it->second;
                }
                is_removed[idx] = (event.type == "node.removed");
                entries[idx]["type"] = event.type;
                Json &fobj = entries[idx]["fields"];
                if (!fobj.is_object()) fobj = Json::object();
                if (event.type == "node.removed") {
                    fobj = Json{{"removed", true}};
                    if (out_removed_ids != nullptr && !is_string_in_array(*out_removed_ids, tid)) {
                        out_removed_ids->push_back(tid);
                    }
                } else if (event.changes.is_object() && event.changes.contains("node") &&
                           event.changes["node"].is_object()) {
                    const Json &node_j = event.changes["node"];
                    if (!event.changed_fields.empty()) {
                        for (const auto &k : event.changed_fields) {
                            if (fields.is_array() && !is_string_in_array(fields, k)) continue;
                            if (node_j.contains(k)) fobj[k] = node_j[k];
                        }
                    } else {
                        for (auto it2 = node_j.begin(); it2 != node_j.end(); ++it2) {
                            if (it2.key() == "id" || it2.key() == "parent") continue;
                            if (fields.is_array() && !is_string_in_array(fields, it2.key())) continue;
                            fobj[it2.key()] = it2.value();
                        }
                    }
                } else if (event.changes.is_object()) {
                    for (auto it2 = event.changes.begin(); it2 != event.changes.end(); ++it2) {
                        if (fields.is_array() && !is_string_in_array(fields, it2.key())) continue;
                        fobj[it2.key()] = it2.value();
                    }
                }
            }
            out_changes = Json::array();
            for (std::size_t i = 0; i < entries.size(); ++i) {
                // Skip intermediate entries whose only diff was superseded by removed? Keep removed record.
                (void)is_removed;
                out_changes.push_back(std::move(entries[i]));
            }
        }

        bool is_allowed_snapshot_include_key(const std::string &k) {
            return k == "fields" || k == "node_ids" || k == "prefixes" ||
                   k == "roles" || k == "commands";
        }
    } // namespace

    Protocol::Protocol(World &world, std::string session_id, Grant grant)
    : world_(world),
      session_id_(std::move(session_id)),
      grant_(grant) {
        auto cb = std::make_shared<World::LeaseRevokeFn>(
            [sid_copy = session_id_, mailbox = async_mailbox_](
                const std::string &old_session, const std::string &reason,
                const std::string &new_holder, std::uint64_t new_epoch) {
                if (old_session != sid_copy || mailbox == nullptr) return;
                Json params = {{"reason", reason},
                               {"new_holder", new_holder},
                               {"lease_epoch", new_epoch}};
                Json msg = {{"jsonrpc", "2.0"}, {"method", "lease.revoked"}, {"params", std::move(params)}};
                std::string line = msg.dump();
                line.push_back('\n');
                std::function<void()> wake_fn;
                {
                    std::lock_guard<std::mutex> lk(mailbox->mu);
                    mailbox->ready_lines.push_back(std::move(line));
                    wake_fn = mailbox->wake;
                }
                if (wake_fn) wake_fn();
            });
        lease_revoke_cb_ = cb;
        lease_listener_id_ = world_.add_lease_revoke_listener(cb);
    }

    Protocol::~Protocol() {
        {
            std::lock_guard<std::mutex> lk(async_mailbox_->mu);
            async_mailbox_->wake = nullptr;
        }
        if (lease_listener_id_ != 0) {
            world_.remove_lease_revoke_listener(lease_listener_id_);
            lease_listener_id_ = 0;
        }
        lease_revoke_cb_.reset();
        if (!session_id_.empty()) {
            world_.release_lease_for_session(session_id_);
        }
    }

    void Protocol::service_leases_tick() {
        world_.service_leases();
    }

    int Protocol::service_leases_tick_ms() {
        world_.service_leases();
        return world_.lease_next_timer_ms();
    }

    std::vector<std::string> Protocol::take_async_response_texts() {
        std::vector<std::string> out;
        std::lock_guard<std::mutex> lk(async_mailbox_->mu);
        out.swap(async_mailbox_->ready_lines);
        return out;
    }

    Json Protocol::error(const Json &id, int code, std::string_view message,
                         Json data) const {
        Json d = data.is_object() ? std::move(data) : Json::object();
        if (!d.contains("retryable")) {
            bool retryable = (code == -32003 || code == -32009);
            if (code == -32000 && message.find("not ready") != std::string_view::npos) {
                retryable = true;
            }
            d["retryable"] = retryable;
        }
        if (!d.contains("hint")) {
            std::string hint;
            switch (code) {
                case -32700: hint = "Send one well-formed JSON object per line"; break;
                case -32600: hint = "Use JSON-RPC 2.0 with string method and object params"; break;
                case -32601: hint = "Call describe to list supported method names"; break;
                case -32602: hint = "Check field names and types against describe params_schema or node action_details.arguments"; break;
                case -32000: hint = "Inspect message; retry only if the condition is transient (e.g. frame not ready)"; break;
                case -32001: hint = "Inspect error.data.reason and message, then adjust node/action/args before retrying"; break;
                case -32002: hint = "Shrink request or response using include filters or smaller max_bytes"; break;
                case -32003: hint = "Call session.lease_acquire (optionally with wait_ms) to obtain a valid lease_token and lease_epoch, then retry"; break;
                case -32009: hint = "Re-read current_seq and retry with updated expected_seq (or drop stale write)"; break;
                case -32010: hint = "Check required_capability in error.data; request that capability in session.hello or host grant"; break;
                case -32011: hint = "Follow session lifecycle: session.hello once, do not reuse a closed session"; break;
                default: hint = "Inspect error.message and error.data"; break;
            }
            d["hint"] = hint;
        }
        Json out = Json{{"jsonrpc", "2.0"}, {"id", id},
                        {"error", Json{{"code", code}, {"message", message}, {"data", std::move(d)}}}};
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
        if ((capabilities_ & kCapabilityObserve) != 0) out.push_back("observe");
        if ((capabilities_ & kCapabilityAct) != 0) out.push_back("act");
        if ((capabilities_ & kCapabilityInput) != 0) out.push_back("input");
        if ((capabilities_ & kCapabilityCommand) != 0) out.push_back("command");
        if ((capabilities_ & kCapabilityTime) != 0) out.push_back("time");
        if ((capabilities_ & kCapabilityRender) != 0) out.push_back("render");
        return out;
    }

    Json Protocol::denied(const Json &id, std::uint32_t capability) const {
        const std::uint32_t cap = capability != 0 ? capability : required_capability_for_method(current_method_);
        const std::string cap_name = capability_name_for_bit(cap);
        Json d = {{"reason", "capability_denied"},
                  {"session_capabilities", capability_list()},
                  {"retryable", false}};
        if (!cap_name.empty()) {
            d["required_capability"] = cap_name;
            d["hint"] = "Capability '" + cap_name + "' not granted in this session. Request it in session.hello capabilities or check host Grant.";
        } else {
            d["hint"] = "Capability not granted for this method. Check session.hello capabilities and Grant.";
        }
        return error(id, -32010, "capability not granted", std::move(d));
    }

    Json Protocol::lease_error(const Json &id, const std::string &reason,
                               const std::string &message) const {
        std::string holder;
        std::uint64_t epoch = 0;
        std::uint32_t rem_ms = 0;
        world_.lease_current_info(holder, epoch, rem_ms);
        const bool retryable = (reason == "lease_held" || reason == "lease_wait_timeout");
        Json d = {{"reason", reason},
                  {"current_seq", world_.seq()},
                  {"remaining_ttl_ms", rem_ms},
                  {"retryable", retryable}};
        if (!holder.empty()) {
            d["holder_session_id"] = holder;
        }
        if (reason == "stale_lease") {
            d["hint"] = "Stale or incomplete lease credentials. Call session.lease_acquire again and pass both lease_token and lease_epoch (or omit both).";
        } else if (reason == "lease_wait_timeout") {
            d["hint"] = "Lease was not released within wait_ms. Retry later or acquire without wait_ms when free.";
        }
        return error(id, -32003, message, std::move(d));
    }

    Json Protocol::make_action_error(const Json &id, const std::string &reason,
                                     const std::string &failure,
                                     const std::string &kind,
                                     const std::string &name,
                                     const std::string &action) const {
        if (reason == "schema_invalid") {
            Json d = {{"field", "args"},
                      {"expected", "arguments matching declared params_schema / action_details.arguments"},
                      {"reason", "schema_invalid"},
                      {"message", failure}};
            if (kind == "command") d["command"] = name;
            else {
                d["node"] = name;
                if (!action.empty()) d["action"] = action;
            }
            return error(id, -32602, failure, std::move(d));
        }
        Json d = {{"reason", reason},
                  {"message", failure},
                  {"retryable", reason == "node_not_found"}};
        if (kind == "command") {
            d["command"] = name;
            if (reason == "command_not_found") {
                d["hint"] = "Command not found. Pick a registered name from describe.commands.";
            }
        } else {
            d["node"] = name;
            if (!action.empty()) d["action"] = action;
            if (reason == "node_not_found") {
                d["hint"] = "Node id is not in the current World. Call observe.snapshot to list current node ids.";
            } else if (reason == "action_unsupported") {
                d["hint"] = "Action not declared on this node. Use one of node.actions or node.action_details names.";
            }
        }
        return error(id, -32001, failure, std::move(d));
    }

    Json Protocol::build_write_result(const Json &id, Json result_obj,
                                      std::uint64_t base_seq, bool include_visual_flag,
                                      const Json &include_spec) const {
        Json changes = Json::array();
        collect_changes_since(world_.events(), base_seq, include_spec, changes, nullptr);
        const bool semantic_changed = !changes.empty();
        Json payload = {{"result", std::move(result_obj)},
                        {"seq", world_.seq()},
                        {"time", world_.time_ms()},
                        {"semantic_changed", semantic_changed},
                        {"changes", std::move(changes)},
                        {"visual_pending", include_visual_flag && semantic_changed}};
        return result(id, std::move(payload));
    }

    bool Protocol::idem_lookup(const std::string &key, Json &out_payload) {
        auto it = idem_map_.find(key);
        if (it == idem_map_.end()) return false;
        const auto now = std::chrono::steady_clock::now();
        if (now - it->second->created > kIdemTtl) {
            idem_lru_.erase(it->second);
            idem_map_.erase(it);
            return false;
        }
        out_payload = it->second->payload;
        idem_lru_.splice(idem_lru_.end(), idem_lru_, it->second);
        return true;
    }

    void Protocol::idem_store(const std::string &key, const Json &payload) {
        auto it = idem_map_.find(key);
        if (it != idem_map_.end()) {
            idem_lru_.erase(it->second);
            idem_map_.erase(it);
        }
        idem_lru_.push_back(IdemEntry{key, payload, std::chrono::steady_clock::now()});
        idem_map_[key] = std::prev(idem_lru_.end());
        while (idem_lru_.size() > kIdemCapacity) {
            idem_map_.erase(idem_lru_.front().key);
            idem_lru_.pop_front();
        }
    }

    std::string Protocol::take_raw_response() {
        return std::exchange(raw_response_, std::string());
    }

    Json Protocol::handle(const Json &request) {
        struct ActiveCallerGuard {
            World &w;
            std::string prev;
            ActiveCallerGuard(World &w_, const std::string &sid)
                : w(w_), prev(w_.active_caller_session_id) {
                w.active_caller_session_id = sid;
            }
            ~ActiveCallerGuard() { w.active_caller_session_id = std::move(prev); }
        } active_caller_guard(world_, session_id_);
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
        current_method_ = method;
        world_.service_leases();
        const Json params =
            request.contains("params") && !request["params"].is_null()
                ? request["params"] : Json::object();
        if (!params.is_object()) {
            return has_id ? error(id, -32602, "params must be an object",
                                  Json{{"field", "params"}, {"expected", "object"}}) : Json();
        }
        if (closed_ && method != "session.close") {
            return has_id ? error(id, -32011, "session closed",
                                  Json{{"reason", "session_closed"}}) : Json();
        }
        if (!initialized_ && method != "session.hello" &&
            method != "session.close") {
            return has_id ? error(id, -32011, "session not initialized",
                                  Json{{"reason", "not_initialized"}}) : Json();
        }
        try {
            if (method == "session.hello") {
                if (!params.contains("protocol") ||
                    !params["protocol"].is_string() ||
                    params["protocol"] != kProtocol) {
                    Json got = params.value("protocol", Json());
                    return has_id ? error(id, -32602, "unsupported protocol",
                                          Json{{"field", "protocol"},
                                               {"expected", std::string(kProtocol)},
                                               {"received", got},
                                               {"reason", "protocol_mismatch"}}) : Json();
                }
                if (params.contains("features")) {
                    if (!params["features"].is_array()) {
                        return has_id ? error(id, -32602, "features must be an array",
                                              Json{{"field", "features"}}) : Json();
                    }
                    for (const auto &fe : params["features"]) {
                        if (!fe.is_string() || !is_protocol_feature(fe.get<std::string>())) {
                            return has_id ? error(id, -32602, "unsupported protocol feature",
                                                  Json{{"field", "features"},
                                                       {"received", fe}}) : Json();
                        }
                    }
                }
                const std::string wanted_profile =
                    params.value("profile", std::string("agent"));
                if (wanted_profile != "agent" && wanted_profile != "at") {
                    return has_id ? error(id, -32602, "unknown profile",
                                          Json{{"field", "profile"},
                                               {"expected", Json::array({"agent", "at"})}}) : Json();
                }
                if (initialized_) {
                    return has_id ? error(id, -32011, "session already initialized",
                                          Json{{"reason", "already_initialized"}}) : Json();
                }
                const std::uint32_t profile_mask =
                    wanted_profile == "agent" ? kProfileAgent : kProfileAt;
                if ((grant_.profiles & profile_mask) == 0) {
                    return has_id ? error(id, -32010, "profile not granted",
                                          Json{{"reason", "profile_not_granted"},
                                               {"requested_profile", wanted_profile},
                                               {"retryable", false}}) : Json();
                }
                profile_ = wanted_profile;
                const std::uint32_t intrinsic =
                    profile_ == "agent"
                        ? kCapabilityAll
                        : (kCapabilityObserve | kCapabilityAct);
                std::uint32_t requested = intrinsic;
                if (params.contains("capabilities")) {
                    if (!params["capabilities"].is_array()) {
                        return has_id ? error(id, -32602, "capabilities must be an array",
                                              Json{{"field", "capabilities"}}) : Json();
                    }
                    requested = 0;
                    for (const Json &entry : params["capabilities"]) {
                        if (!entry.is_string()) {
                            return has_id ? error(id, -32602, "capability names must be strings",
                                                  Json{{"field", "capabilities"}}) : Json();
                        }
                        const std::string name = entry.get<std::string>();
                        const std::uint32_t bit = capability_bit(name);
                        if (bit == 0) {
                            return has_id ? error(id, -32602, "unknown capability: " + name,
                                                  Json{{"field", "capabilities"},
                                                       {"unknown_capability", name}}) : Json();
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
                                         {"mode", world_.headless() ? "headless" : "live"},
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
                        return has_id ? error(id, -32602, "ttl_ms must be integer",
                                              Json{{"field", "ttl_ms"}, {"expected", "integer >= 0"}}) : Json();
                    }
                    const auto v = params["ttl_ms"].get<std::int64_t>();
                    if (v < 0) {
                        return has_id ? error(id, -32602, "ttl_ms must be non-negative",
                                              Json{{"field", "ttl_ms"}, {"expected", "integer >= 0"}}) : Json();
                    }
                    // Clamp huge TTL to protocol maximum inside World and return actual ttl_ms.
                    ttl_ms = v > 120000 ? 120000u : static_cast<std::uint32_t>(v);
                }
                std::uint32_t wait_ms = 0;
                if (params.contains("wait_ms")) {
                    if (!params["wait_ms"].is_number_integer()) {
                        return has_id ? error(id, -32602, "wait_ms must be integer",
                                              Json{{"field", "wait_ms"}}) : Json();
                    }
                    const auto wv = params["wait_ms"].get<std::int64_t>();
                    if (wv < 0 || wv > 60000) {
                        return has_id ? error(id, -32602, "wait_ms must be between 0 and 60000",
                                              Json{{"field", "wait_ms"}, {"expected", "[0,60000]"}}) : Json();
                    }
                    wait_ms = static_cast<std::uint32_t>(wv);
                }
                std::string presented = my_lease_token_;
                if (params.contains("token") && params["token"].is_string()) {
                    presented = params["token"].get<std::string>();
                }
                World::LeaseGrantResult immediate;
                auto mailbox = async_mailbox_;
                const Json async_id = has_id ? id : Json();
                auto done_fn = [mailbox, async_id, has_id](const World::LeaseGrantResult &res) {
                    if (!has_id || mailbox == nullptr) return;
                    Json msg;
                    if (res.granted) {
                        msg = {{"jsonrpc", "2.0"}, {"id", async_id},
                               {"result", {{"token", res.token}, {"lease_token", res.token},
                                           {"lease_epoch", res.epoch}, {"ttl_ms", res.ttl_ms},
                                           {"expires_in_ms", res.ttl_ms}, {"waited_ms", res.waited_ms}}}};
                    } else {
                        Json data = {{"reason", res.error_reason.empty() ? "lease_held" : res.error_reason},
                                     {"retryable", res.error_reason != "session_closed"}};
                        if (res.remaining_ttl_ms > 0) data["remaining_ttl_ms"] = res.remaining_ttl_ms;
                        if (!res.holder_session.empty()) data["holder_session_id"] = res.holder_session;
                        data["hint"] = res.error_reason == "lease_wait_timeout"
                                           ? "Lease was not released within wait_ms; retry later"
                                           : "Re-acquire lease via session.lease_acquire";
                        msg = {{"jsonrpc", "2.0"}, {"id", async_id},
                               {"error", {{"code", -32003},
                                          {"message", res.error.empty() ? "lease acquire failed" : res.error},
                                          {"data", std::move(data)}}}};
                    }
                    std::string line = msg.dump();
                    line.push_back('\n');
                    std::function<void()> wake_fn;
                    {
                        std::lock_guard<std::mutex> lk(mailbox->mu);
                        mailbox->ready_lines.push_back(std::move(line));
                        wake_fn = mailbox->wake;
                    }
                    if (wake_fn) wake_fn();
                };
                world_.lease_acquire_or_defer(session_id_, presented, ttl_ms, wait_ms,
                                              std::move(done_fn), immediate);
                if (immediate.deferred) {
                    // Async takeover: response arrives via async mailbox.
                    return has_id ? Json::object() : Json();
                }
                if (immediate.granted) {
                    my_lease_token_ = immediate.token;
                    return has_id ? result(id, Json{
                                               {"token", immediate.token},
                                               {"lease_token", immediate.token},
                                               {"lease_epoch", immediate.epoch},
                                               {"ttl_ms", immediate.ttl_ms},
                                               {"expires_in_ms", immediate.ttl_ms},
                                               {"waited_ms", immediate.waited_ms}}) : Json();
                }
                return has_id ? lease_error(id,
                                            immediate.error_reason.empty() ? "lease_held" : immediate.error_reason,
                                            immediate.error) : Json();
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
                    return has_id ? lease_error(id, "lease_release_failed", lerr) : Json();
                }
                my_lease_token_.clear();
                return has_id ? result(id, Json{{"result", Json{{"released", true}}},
                                                {"released", true},
                                                {"seq", world_.seq()},
                                                {"time", world_.time_ms()}}) : Json();
            }

            // Write gate: check capability FIRST, then lease credentials/fencing and expected_seq.
            const bool is_write_method =
                method == "act" || method == "input.inject" ||
                method == "input.desktop" || method == "command" ||
                (method == "time.control" &&
                 params.value("action", std::string()) != "replay");
            if (is_write_method) {
                const std::uint32_t wcap = required_capability_for_method(method);
                if (wcap != 0 && !allowed(wcap)) {
                    return has_id ? denied(id, wcap) : Json();
                }
            }
            if (is_write_method) {
                // Fencing (docs/AGENCY-PROTOCOL.md): presence of ANY lease credential key (lease_token/token or
                // lease_epoch) requires BOTH token and epoch matching the current active lease.
                const bool has_tok_key = params.contains("lease_token") || params.contains("token");
                const bool has_epoch_key = params.contains("lease_epoch");
                if (has_tok_key || has_epoch_key) {
                    std::string tok;
                    if (params.contains("lease_token") && params["lease_token"].is_string()) {
                        tok = params["lease_token"].get<std::string>();
                    } else if (params.contains("token") && params["token"].is_string()) {
                        tok = params["token"].get<std::string>();
                    }
                    std::uint64_t ep = 0;
                    const bool ep_ok = has_epoch_key && is_valid_u64(params["lease_epoch"], ep);
                    if (tok.empty() || !ep_ok ||
                        !world_.lease_matches_token_epoch(tok, ep)) {
                        return has_id ? lease_error(id, "stale_lease",
                                                    "stale, expired or incomplete lease credentials") : Json();
                    }
                } else if (!world_.lease_allows(session_id_, "")) {
                    return has_id ? lease_error(id, "lease_held",
                                                "write lease required (held by another client)") : Json();
                }
                if (params.contains("expected_seq") && !params["expected_seq"].is_null()) {
                    std::uint64_t expected = 0;
                    if (!is_valid_u64(params["expected_seq"], expected)) {
                        return has_id ? error(id, -32602, "expected_seq must be a non-negative integer",
                                              Json{{"field", "expected_seq"}}) : Json();
                    }
                    const std::uint64_t cur_seq = world_.seq();
                    if (expected != cur_seq) {
                        return has_id ? error(id, -32009, "expected_seq mismatch",
                                              Json{{"expected_seq", expected},
                                                   {"current_seq", cur_seq},
                                                   {"retryable", true},
                                                   {"hint", "Retry with expected_seq equal to current_seq after checking current state"}}) : Json();
                    }
                }
            }

            // Idempotency-key helpers (act/command/input.inject)
            std::string idem_key;
            const bool uses_idem = (method == "act" || method == "command" || method == "input.inject");
            if (uses_idem && params.contains("idempotency_key") && !params["idempotency_key"].is_null()) {
                if (!params["idempotency_key"].is_string() ||
                    params["idempotency_key"].get<std::string>().empty() ||
                    params["idempotency_key"].get<std::string>().size() > 128) {
                    return has_id ? error(id, -32602, "idempotency_key must be a non-empty string of <=128 chars",
                                          Json{{"field", "idempotency_key"}, {"maxLength", 128}}) : Json();
                }
                idem_key = params["idempotency_key"].get<std::string>();
                Json cached;
                if (idem_lookup(idem_key, cached)) {
                    if (cached.is_object()) cached["deduplicated"] = true;
                    return has_id ? result(id, std::move(cached)) : Json();
                }
            }

            if (method == "describe") {
                if (!allowed(kCapabilityObserve)) {
                    return has_id ? denied(id, kCapabilityObserve) : Json();
                }
                Json manifest = world_.describe(false);
                manifest["protocol"] = kProtocol;
                manifest["methods"] = method_descriptors();
                manifest["profiles"] = Json::array({"at", "agent"});
                if (params.contains("include") && !params["include"].is_null()) {
                    const Json &inc = params["include"];
                    if (inc.is_array()) {
                        std::set<std::string> keep;
                        keep.insert("protocol");
                        for (const auto &v : inc) {
                            if (v.is_string()) keep.insert(v.get<std::string>());
                        }
                        Json filtered = Json::object();
                        for (auto it = manifest.begin(); it != manifest.end(); ++it) {
                            if (keep.count(it.key())) filtered[it.key()] = it.value();
                        }
                        manifest = std::move(filtered);
                    } else if (inc.is_object()) {
                        if (inc.contains("methods") && inc["methods"].is_array()) {
                            Json only = Json::array();
                            for (const auto &m : manifest["methods"]) {
                                if (is_string_in_array(inc["methods"], m.value("name", std::string()))) {
                                    only.push_back(m);
                                }
                            }
                            manifest["methods"] = std::move(only);
                        }
                        if (inc.contains("fields") && inc["fields"].is_array()) {
                            Json filtered = Json::object();
                            for (const auto &f : inc["fields"]) {
                                if (f.is_string() && manifest.contains(f.get<std::string>())) {
                                    filtered[f.get<std::string>()] = manifest[f.get<std::string>()];
                                }
                            }
                            filtered["protocol"] = kProtocol;
                            manifest = std::move(filtered);
                        }
                    } else {
                        return has_id ? error(id, -32602, "describe include must be array or object") : Json();
                    }
                }
                return has_id ? result(id, std::move(manifest)) : Json();
            }
            if (method == "observe.snapshot") {
                if (!allowed(kCapabilityObserve)) {
                    return has_id ? denied(id, kCapabilityObserve) : Json();
                }
                // Strict parameter keys (L2): only include and since_seq allowed.
                static const std::set<std::string> kAllowedKeys = {"include", "since_seq"};
                Json unknown_keys = Json::array();
                std::string first_unknown;
                for (auto it = params.begin(); it != params.end(); ++it) {
                    if (!kAllowedKeys.count(it.key())) {
                        unknown_keys.push_back(it.key());
                        if (first_unknown.empty()) first_unknown = it.key();
                    }
                }
                if (!unknown_keys.empty()) {
                    return has_id ? error(id, -32602, "unknown observe.snapshot parameter: " + first_unknown,
                                          Json{{"field", first_unknown},
                                               {"unknown_keys", unknown_keys},
                                               {"supported_keys", Json::array({"include", "since_seq"})},
                                               {"reason", "unknown_parameter"}}) : Json();
                }
                if (params.contains("include") && !params["include"].is_null()) {
                    const Json &inc = params["include"];
                    if (!inc.is_object() && !inc.is_array()) {
                        return has_id ? error(id, -32602, "include must be object or field array",
                                              Json{{"field", "include"}}) : Json();
                    }
                    if (inc.is_object()) {
                        Json bad_keys = Json::array();
                        std::string first_bad;
                        for (auto it = inc.begin(); it != inc.end(); ++it) {
                            if (!is_allowed_snapshot_include_key(it.key())) {
                                bad_keys.push_back(it.key());
                                if (first_bad.empty()) first_bad = it.key();
                            }
                        }
                        if (!bad_keys.empty()) {
                            return has_id ? error(id, -32602, "unknown include key: " + first_bad,
                                                  Json{{"field", "include." + first_bad},
                                                       {"unknown_keys", bad_keys},
                                                       {"supported_keys", Json::array({"fields", "node_ids", "prefixes", "roles", "commands"})},
                                                       {"reason", "unknown_parameter"}}) : Json();
                        }
                    }
                }
                if (params.contains("since_seq")) {
                    std::uint64_t base_seq = 0;
                    if (!is_valid_u64(params["since_seq"], base_seq)) {
                        return has_id ? error(id, -32602, "since_seq must be a non-negative integer",
                                              Json{{"field", "since_seq"}, {"expected", "integer >= 0"}}) : Json();
                    }
                    const std::uint64_t cur_seq = world_.seq();
                    const std::uint64_t oldest = world_.oldest_event_seq();
                    const bool crossed = !world_.events().empty() && base_seq + 1 < oldest;
                    if (crossed) {
                        return has_id ? result(id, Json{
                                                  {"mode", "resync_required"},
                                                  {"reason", "journal_compacted"},
                                                  {"base_seq", base_seq},
                                                  {"seq", cur_seq},
                                                  {"oldest_seq", oldest}}) : Json();
                    }
                    Json changes = Json::array();
                    Json removed_ids = Json::array();
                    collect_changes_since(world_.events(), base_seq,
                                          params.contains("include") ? params["include"] : Json(),
                                          changes, &removed_ids);
                    return has_id ? result(id, Json{
                                              {"mode", "diff"},
                                              {"base_seq", base_seq},
                                              {"seq", cur_seq},
                                              {"changes", std::move(changes)},
                                              {"removed_ids", std::move(removed_ids)},
                                              {"time", world_.time_ms()}}) : Json();
                }
                if (params.contains("include") && !params["include"].is_null()) {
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
                    return has_id ? denied(id, kCapabilityObserve) : Json();
                }
                if (params.contains("diff") && !params["diff"].is_boolean()) {
                    return has_id ? error(id, -32602, "diff must be boolean", Json{{"field", "diff"}}) : Json();
                }
                if (params.contains("full_node") && !params["full_node"].is_boolean()) {
                    return has_id ? error(id, -32602, "full_node must be boolean", Json{{"field", "full_node"}}) : Json();
                }
                sub_include_ = Json();
                sub_diff_ = params.value("diff", false);
                sub_full_node_ = params.value("full_node", false);
                if (params.contains("include") && !params["include"].is_null()) {
                    const Json &inc = params["include"];
                    if (!inc.is_object() && !inc.is_array()) {
                        return has_id ? error(id, -32602, "include must be object or field array") : Json();
                    }
                    if (inc.is_object()) {
                        for (auto it = inc.begin(); it != inc.end(); ++it) {
                            if (!is_allowed_snapshot_include_key(it.key())) {
                                return has_id ? error(id, -32602, "unknown include key: " + it.key(),
                                                      Json{{"field", "include." + it.key()}}) : Json();
                            }
                        }
                    }
                    sub_include_ = inc;
                }
                if (params.contains("after_seq") && !params["after_seq"].is_null()) {
                    std::uint64_t after_seq = 0;
                    if (!is_valid_u64(params["after_seq"], after_seq)) {
                        return has_id ? error(id, -32602, "after_seq must be a non-negative integer",
                                              Json{{"field", "after_seq"}}) : Json();
                    }
                    cursor_ = after_seq;
                } else {
                    cursor_ = world_.seq();
                }
                subscribed_ = true;
                return has_id ? result(id,
                                       Json{{"subscribed", true},
                                            {"seq", cursor_}}) : Json();
            }
            if (method == "observe.unsubscribe") {
                subscribed_ = false;
                return has_id ? result(id, Json{{"result", Json{{"subscribed", false}}},
                                                {"subscribed", false},
                                                {"seq", world_.seq()},
                                                {"time", world_.time_ms()}}) : Json();
            }
            if (method == "observe.desktop") {
                if (!allowed(kCapabilityObserve)) {
                    return has_id ? denied(id, kCapabilityObserve) : Json();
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
                                        eb["data"] = Json{
                                            {"reason", code == LIBLIUI_RESULT_INVALID_ARGUMENT ? "invalid_argument" : "handler_error"},
                                            {"retryable", false},
                                            {"hint", "Inspect observe error message and parameters"}
                                        };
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
                        return has_id ? Json::object() : Json();
                    }
                }
                Json observation;
                std::string failure;
                const libliui_result observed = world_.observe_desktop(
                    params, observation, failure);
                if (observed != LIBLIUI_RESULT_OK) {
                    const int code =
                        observed == LIBLIUI_RESULT_INVALID_ARGUMENT ? -32602 : -32001;
                    return has_id ? error(id, code, failure) : Json();
                }
                return has_id ? result(id, std::move(observation)) : Json();
            }
            if (method == "act") {
                if (!allowed(kCapabilityAct)) {
                    return has_id ? denied(id, kCapabilityAct) : Json();
                }
                if (!params.contains("node") || !params["node"].is_string() ||
                    !params.contains("action") || !params["action"].is_string()) {
                    return has_id ? error(id, -32602,
                                          "node and action are required strings",
                                          Json{{"field", (!params.contains("node") || !params["node"].is_string()) ? "node" : "action"},
                                               {"expected", "string node id and string action (wrap action parameters in args object)"},
                                               {"supported_keys", Json::array({"node", "action", "args", "include"})}}) : Json();
                }
                const std::string node = params["node"].get<std::string>();
                const std::string action = params["action"].get<std::string>();
                if (node.empty() || action.empty()) {
                    return has_id ? error(id, -32602,
                                          "node and action must be non-empty",
                                          Json{{"field", node.empty() ? "node" : "action"}}) : Json();
                }
                const Json args =
                    params.contains("args") ? params["args"] : Json::object();
                if (!args.is_object()) {
                    return has_id ? error(id, -32602, "args must be an object",
                                          Json{{"field", "args"}, {"expected", "object"}}) : Json();
                }
                const std::uint64_t base_seq = world_.seq();
                Json action_result = Json::object();
                std::string failure;
                std::string reason;
                if (!world_.invoke_action(node, action, args, action_result,
                                          failure, false, &reason)) {
                    return has_id ? make_action_error(id, reason, failure, "action", node, action) : Json();
                }
                Json full = build_write_result(Json(), std::move(action_result), base_seq,
                                               !world_.headless(),
                                               params.contains("include") ? params["include"] : Json());
                Json payload = full["result"];
                if (!idem_key.empty()) idem_store(idem_key, payload);
                return has_id ? result(id, std::move(payload)) : Json();
            }
            if (method == "input.inject") {
                if (!allowed(kCapabilityInput)) {
                    return has_id ? denied(id, kCapabilityInput) : Json();
                }
                if (!params.contains("event") ||
                    !params["event"].is_object()) {
                    return has_id ? error(id, -32602, "event is required and must be an object",
                                          Json{{"field", "event"}, {"expected", "object"}}) : Json();
                }
                std::string failure;
                if (!world_.inject_input(params["event"], failure)) {
                    return has_id ? error(id, -32001, failure,
                                          Json{{"reason", "handler_error"}, {"message", failure}}) : Json();
                }
                Json payload = {{"result", Json{{"accepted", true}}},
                                {"accepted", true},
                                {"seq", world_.seq()},
                                {"time", world_.time_ms()}};
                if (!idem_key.empty()) idem_store(idem_key, payload);
                return has_id ? result(id, std::move(payload)) : Json();
            }
            if (method == "input.desktop") {
                if (!allowed(kCapabilityInput)) {
                    return has_id ? denied(id, kCapabilityInput) : Json();
                }
                if (!params.contains("event") ||
                    !params["event"].is_object()) {
                    return has_id ? error(id, -32602, "event is required and must be an object",
                                          Json{{"field", "event"}}) : Json();
                }
                std::string failure;
                if (!world_.input_desktop(params["event"], failure)) {
                    return has_id ? error(id, -32001, failure,
                                          Json{{"reason", "handler_error"}, {"message", failure}}) : Json();
                }
                return has_id ? result(id, Json{{"result", Json{{"accepted", true}}},
                                                {"accepted", true},
                                                {"seq", world_.seq()},
                                                {"time", world_.time_ms()}}) : Json();
            }
            if (method == "command") {
                if (!allowed(kCapabilityCommand)) {
                    return has_id ? denied(id, kCapabilityCommand) : Json();
                }
                if (!params.contains("name") || !params["name"].is_string() ||
                    params["name"].get<std::string>().empty()) {
                    return has_id ? error(id, -32602, "name is required and must be non-empty string",
                                          Json{{"field", "name"}, {"expected", "string"}}) : Json();
                }
                const std::string name = params["name"].get<std::string>();
                const Json args =
                    params.contains("args") ? params["args"] : Json::object();
                if (!args.is_object()) {
                    return has_id ? error(id, -32602, "args must be an object",
                                          Json{{"field", "args"}, {"expected", "object"}}) : Json();
                }
                const std::uint64_t base_seq = world_.seq();
                Json command_result = Json::object();
                std::string failure;
                std::string reason;
                if (!world_.invoke_command(name, args, command_result, failure, &reason)) {
                    return has_id ? make_action_error(id, reason, failure, "command", name) : Json();
                }
                Json full = build_write_result(Json(), std::move(command_result), base_seq,
                                               !world_.headless(),
                                               params.contains("include") ? params["include"] : Json());
                Json payload = full["result"];
                if (!idem_key.empty()) idem_store(idem_key, payload);
                return has_id ? result(id, std::move(payload)) : Json();
            }
            if (method == "time.control") {
                if (!allowed(kCapabilityTime)) {
                    return has_id ? denied(id, kCapabilityTime) : Json();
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
                                               "step ms must be finite and non-negative",
                                               Json{{"field", "ms"}}) : Json();
                        }
                        world_.step(ms);
                    } else if (params.contains("frames")) {
                        return has_id
                                   ? error(id, -32602,
                                           "frames is not supported; pass ms in milliseconds",
                                           Json{{"field", "frames"},
                                                {"expected", "use parameter ms (number)"},
                                                {"reason", "unsupported_parameter"}}) : Json();
                    } else {
                        return has_id ? error(id, -32602, "step requires ms",
                                              Json{{"field", "ms"}, {"expected", "number >= 0"}}) : Json();
                    }
                } else if (action == "set_rate") {
                    if (!params.contains("rate") ||
                        !params["rate"].is_number()) {
                        return has_id ? error(id, -32602, "set_rate requires rate",
                                              Json{{"field", "rate"}}) : Json();
                    }
                    const double rate = params["rate"].get<double>();
                    if (!std::isfinite(rate) || rate < 0.0) {
                        return has_id ? error(id, -32602, "rate must be finite and non-negative",
                                              Json{{"field", "rate"}}) : Json();
                    }
                    world_.set_rate(rate);
                } else if (action == "replay") {
                    const auto read_u64 =
                        [](const Json &value, std::uint64_t &out) {
                            return is_valid_u64(value, out);
                        };
                    std::uint64_t from_seq = 0;
                    if (params.contains("from_seq") &&
                        !read_u64(params["from_seq"], from_seq)) {
                        return has_id ? error(id, -32602, "from_seq must be a non-negative integer",
                                              Json{{"field", "from_seq"}}) : Json();
                    }
                    std::uint64_t limit = 20;
                    if (params.contains("limit") &&
                        (!read_u64(params["limit"], limit) ||
                         limit == 0 || limit > 200)) {
                        return has_id ? error(id, -32602, "limit must be between 1 and 200",
                                              Json{{"field", "limit"}}) : Json();
                    }
                    std::uint64_t to_seq = 0;
                    const bool has_to = params.contains("to_seq");
                    if (has_to && !read_u64(params["to_seq"], to_seq)) {
                        return has_id ? error(id, -32602, "to_seq must be a non-negative integer",
                                              Json{{"field", "to_seq"}}) : Json();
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
                    Json response = Json{{"result", Json::object()},
                                         {"time", world_.time_ms()},
                                         {"paused", world_.paused()},
                                         {"rate", world_.rate()},
                                         {"seq", world_.seq()}};
                    response["replay"] = std::move(replay);
                    return has_id ? result(id, std::move(response)) : Json();
                } else {
                    return has_id
                               ? error(id, -32602, "unknown time action",
                                       Json{{"field", "action"},
                                            {"expected", Json::array({"pause", "resume", "step", "set_rate", "replay"})},
                                            {"received", action},
                                            {"reason", "unknown_action"}}) : Json();
                }
                // Clock actions emit time.changed into journal and advance seq.
                world_.emit_event("time.changed", "clock",
                                  Json{{"action", action},
                                       {"time", world_.time_ms()},
                                       {"paused", world_.paused()},
                                       {"rate", world_.rate()}});
                return has_id
                           ? result(id,
                                    Json{{"result", Json{{"time", world_.time_ms()},
                                                         {"paused", world_.paused()},
                                                         {"rate", world_.rate()}}},
                                         {"time", world_.time_ms()},
                                         {"paused", world_.paused()},
                                         {"rate", world_.rate()},
                                         {"seq", world_.seq()}}) : Json();
            }
            if (method == "render.snapshot") {
                if (!allowed(kCapabilityRender)) {
                    return has_id ? denied(id, kCapabilityRender) : Json();
                }
                Json snapshot;
                std::string render_error;
                if (!world_.render_snapshot(params, snapshot, render_error)) {
                    const std::string msg = render_error.empty() ? "render failed" : render_error;
                    return has_id
                               ? error(id, -32000, msg,
                                       Json{{"reason", msg.find("not ready") != std::string::npos ? "not_ready" : "render_failed"}})
                               : Json();
                }
                return has_id ? result(id, std::move(snapshot)) : Json();
            }
            if (method == "blob.read") {
                if (!allowed(kCapabilityRender)) {
                    return has_id ? denied(id, kCapabilityRender) : Json();
                }
                if (!params.contains("id") || !params["id"].is_string()) {
                    return has_id ? error(id, -32602, "id (blob id string) is required",
                                          Json{{"field", "id"}, {"expected", "string"}}) : Json();
                }
                const std::string blob_id = params["id"].get<std::string>();
                const auto non_negative = [](const Json &value, std::uint64_t &out) {
                    return is_valid_u64(value, out);
                };
                std::uint64_t offset = 0;
                if (params.contains("offset") && !non_negative(params["offset"], offset)) {
                    return has_id ? error(id, -32602, "offset must be a non-negative integer",
                                          Json{{"field", "offset"}}) : Json();
                }
                std::uint64_t max_bytes = 1u << 20;
                if (params.contains("max_bytes") && !non_negative(params["max_bytes"], max_bytes)) {
                    return has_id ? error(id, -32602, "max_bytes must be a positive integer",
                                          Json{{"field", "max_bytes"}}) : Json();
                }
                if (max_bytes == 0) {
                    return has_id ? error(id, -32602, "max_bytes must be positive",
                                          Json{{"field", "max_bytes"}}) : Json();
                }
                max_bytes = std::min<std::uint64_t>(max_bytes, 2u << 20);
                std::vector<std::uint8_t> bytes;
                std::size_t total = 0;
                std::string media_type;
                std::string failure;
                if (!world_.read_blob(blob_id, static_cast<std::size_t>(offset),
                                      static_cast<std::size_t>(max_bytes),
                                      bytes, total, media_type, failure)) {
                    return has_id ? error(id, -32602, failure, Json{{"field", "id"}, {"blob_id", blob_id}}) : Json();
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
                                         {"data_base64", encoded}}) : Json();
            }
            if (method == "session.close") {
                closed_ = true;
                return has_id ? result(id, Json{{"result", Json{{"closed", true}}},
                                                {"closed", true},
                                                {"seq", world_.seq()},
                                                {"time", world_.time_ms()}}) : Json();
            }
            return has_id ? error(id, -32601, "method not found",
                                  Json{{"method", method}, {"hint", "Call describe to see methods list"}}) : Json();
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
            // Respect batch limits BEFORE processing/advancing past this event.
            if (batch.lines.size() >= kMaxNoticesPerBatch ||
                (batch.has_items && batch_bytes >= kMaxNoticeBatchBytes)) {
                break;
            }
            // Node/field/target filtering skips emission while advancing cursor.
            const bool is_node_event = (event.type == "node.changed" ||
                                        event.type == "node.added" ||
                                        event.type == "node.removed");
            if (is_node_event && !sub_event_matches_include(event, sub_include_)) {
                local_cursor = event.seq;
                batch.target_cursor = local_cursor;
                continue;
            }

            Json params = Json{{"seq", event.seq},
                               {"time", event.time_ms},
                               {"type", event.type},
                               {"target", event.target}};
            if (sub_diff_ && event.type == "node.changed") {
                params["diff"] = build_diff_object(event, sub_include_);
                if (sub_full_node_) {
                    params["changes"] = filter_changes_for_sub(event.changes, sub_include_);
                }
            } else {
                if (event.type == "node.changed" || event.type == "node.added") {
                    params["changes"] = filter_changes_for_sub(event.changes, sub_include_);
                } else {
                    params["changes"] = event.changes;
                }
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
        batch.target_cursor = local_cursor;
        return batch;
    }

    void Protocol::commit_notifications(const NoticeBatch &batch) {
        // Advance cursor even when all events in this range were filtered out.
        if (batch.target_cursor > cursor_) {
            cursor_ = batch.target_cursor;
        }
    }

    std::vector<Json> Protocol::take_notifications() {
        std::vector<Json> out;
        const NoticeBatch batch = peek_notifications();
        commit_notifications(batch);
        for (const auto &line : batch.lines) {
            try {
                out.push_back(Json::parse(line));
            } catch (...) {
            }
        }
        return out;
    }

} // namespace libliui::agency
