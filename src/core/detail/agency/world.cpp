#include "agency/world.hpp"
#include <unordered_set>
#include <sys/random.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace libliui::agency {

namespace {

    constexpr std::size_t kMaxBlobBytes = 64u << 20;
    constexpr std::size_t kMaxBlobCount = 32;
    // Bounded public event journal. Terminal frames produce one node.changed
    // event per rendered frame, so an unbounded journal would grow for the
    // lifetime of the process. Older events are folded into journal_base_ and
    // remain reconstructible only through the base state plus retained events.
    constexpr std::size_t kEventJournalBytes = 8u * 1024u * 1024u;
    constexpr std::size_t kEventJournalCount = 32768;

        bool schema_type_matches(const Json &value, std::string_view type) {
            if (type == "object") {
                return value.is_object();
            }
            if (type == "array") {
                return value.is_array();
            }
            if (type == "string") {
                return value.is_string();
            }
            if (type == "boolean") {
                return value.is_boolean();
            }
            if (type == "integer") {
                return value.is_number_integer() || value.is_number_unsigned();
            }
            if (type == "number") {
                return value.is_number();
            }
            if (type == "null") {
                return value.is_null();
            }
            return false;
        }

        std::string schema_path(std::string_view base, std::string_view key) {
            if (base.empty()) {
                return "$." + std::string(key);
            }
            return std::string(base) + "." + std::string(key);
        }

        bool validate_schema(const Json &value, const Json &schema,
                             std::string_view path, std::string &error) {
            if (!schema.is_object()) {
                error = std::string(path) + ": schema must be an object";
                return false;
            }
            if (schema.contains("type")) {
                const Json &type = schema["type"];
                if (!type.is_string() ||
                    !schema_type_matches(value, type.get<std::string>())) {
                    error = std::string(path) + ": expected " +
                            (type.is_string() ? type.get<std::string>()
                                              : std::string("type string"));
                    return false;
                }
            }
            if (schema.contains("enum")) {
                const Json &allowed = schema["enum"];
                if (!allowed.is_array()) {
                    error = std::string(path) + ": enum must be an array";
                    return false;
                }
                bool found = false;
                for (const Json &candidate : allowed) {
                    if (candidate == value) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    error = std::string(path) + ": value is not in enum";
                    return false;
                }
            }
            if (value.is_number()) {
                const double number = value.get<double>();
                if (schema.contains("minimum")) {
                    const Json &bound = schema["minimum"];
                    if (!bound.is_number()) {
                        error = std::string(path) +
                                ": minimum must be a number";
                        return false;
                    }
                    if (number < bound.get<double>()) {
                        error = std::string(path) + ": value is below minimum";
                        return false;
                    }
                }
                if (schema.contains("maximum")) {
                    const Json &bound = schema["maximum"];
                    if (!bound.is_number()) {
                        error = std::string(path) +
                                ": maximum must be a number";
                        return false;
                    }
                    if (number > bound.get<double>()) {
                        error = std::string(path) + ": value is above maximum";
                        return false;
                    }
                }
            }
            if (value.is_object()) {
                if (schema.contains("required")) {
                    const Json &required = schema["required"];
                    if (!required.is_array()) {
                        error = std::string(path) +
                                ": required must be an array";
                        return false;
                    }
                    for (const Json &key : required) {
                        if (!key.is_string()) {
                            error = std::string(path) +
                                    ": required entries must be strings";
                            return false;
                        }
                        if (!value.contains(key.get<std::string>())) {
                            error = std::string(path) + ": missing required " +
                                    key.get<std::string>();
                            return false;
                        }
                    }
                }
                const Json *properties = nullptr;
                if (schema.contains("properties")) {
                    if (!schema["properties"].is_object()) {
                        error = std::string(path) +
                                ": properties must be an object";
                        return false;
                    }
                    properties = &schema["properties"];
                    for (auto it = properties->begin();
                         it != properties->end(); ++it) {
                        if (!value.contains(it.key())) {
                            continue;
                        }
                        if (!validate_schema(
                                value[it.key()], it.value(),
                                schema_path(path, it.key()), error)) {
                            return false;
                        }
                    }
                }
                if (schema.contains("additionalProperties")) {
                    const Json &additional = schema["additionalProperties"];
                    if (!additional.is_boolean()) {
                        error = std::string(path) +
                                ": additionalProperties must be a boolean";
                        return false;
                    }
                    if (!additional.get<bool>()) {
                        for (auto it = value.begin(); it != value.end();
                             ++it) {
                            if (properties == nullptr ||
                                !properties->contains(it.key())) {
                                error = std::string(path) +
                                        ": unexpected property " + it.key();
                                return false;
                            }
                        }
                    }
                }
            }
            if (value.is_array() && schema.contains("items")) {
                const Json &items_schema = schema["items"];
                if (items_schema.is_boolean()) {
                    if (!items_schema.get<bool>() && !value.empty()) {
                        error = std::string(path) + ": array items are not allowed";
                        return false;
                    }
                } else if (items_schema.is_object()) {
                    for (std::size_t i = 0; i < value.size(); ++i) {
                        const std::string item_path =
                            std::string(path) + "[" + std::to_string(i) + "]";
                        if (!validate_schema(value[i], items_schema, item_path, error)) {
                            return false;
                        }
                    }
                } else {
                    error = std::string(path) + ": items schema must be an object";
                    return false;
                }
            }
            return true;
        }

        std::uint64_t json_u64(const Json &object, const char *key,
                               std::uint64_t fallback = 0) {
            if (!object.is_object() || !object.contains(key)) {
                return fallback;
            }
            const Json &value = object[key];
            if (value.is_number_unsigned()) {
                return value.get<std::uint64_t>();
            }
            if (value.is_number_integer()) {
                const std::int64_t signed_value = value.get<std::int64_t>();
                return signed_value < 0
                           ? fallback
                           : static_cast<std::uint64_t>(signed_value);
            }
            return fallback;
        }

        Node node_from_json(const Json &source) {
            Node node;
            if (!source.is_object()) {
                return node;
            }
            node.id = source.value("id", std::string());
            node.parent = source.value("parent", std::string());
            node.role = source.value("role", std::string("generic"));
            node.name = source.value("name", std::string());
            node.description = source.value("description", std::string());
            node.value = source.value("value", std::string());
            if (source.contains("bounds") && source["bounds"].is_array() &&
                source["bounds"].size() == 4) {
                for (std::size_t i = 0; i < 4; ++i) {
                    const Json &value = source["bounds"][i];
                    node.bounds[i] = value.is_number()
                                         ? value.get<double>()
                                         : 0.0;
                }
            }
            if (source.contains("state") && source["state"].is_object()) {
                const Json &state = source["state"];
                node.focused = state.value("focused", false);
                node.focus_visible =
                    state.value("focus_visible", false);
                node.disabled = state.value("disabled", false);
                node.focusable = state.value("focusable", false);
                node.checked = state.value("checked", false);
                node.selected = state.value("selected", false);
                node.active = state.value("active", false);
            }
            if (source.contains("numeric") &&
                source["numeric"].is_object()) {
                const Json &numeric = source["numeric"];
                node.has_numeric = true;
                node.numeric_value =
                    numeric.value("value", 0.0);
                node.numeric_min = numeric.value("min", 0.0);
                node.numeric_max = numeric.value("max", 1.0);
                node.numeric_increment =
                    numeric.value("increment", 0.01);
            }
            node.help_text =
                source.value("help_text", std::string());
            if (source.contains("actions") &&
                source["actions"].is_array()) {
                for (const Json &action : source["actions"]) {
                    if (action.is_string()) {
                        node.actions.push_back(
                            action.get<std::string>());
                    }
                }
            }
            if (source.contains("action_details") &&
                source["action_details"].is_array()) {
                for (const Json &detail : source["action_details"]) {
                    if (!detail.is_object()) {
                        continue;
                    }
                    ActionDetail parsed;
                    parsed.name =
                        detail.value("name", std::string());
                    if (parsed.name.empty()) {
                        continue;
                    }
                    parsed.description =
                        detail.value("description", std::string());
                    if (detail.contains("arguments") &&
                        detail["arguments"].is_object()) {
                        parsed.arguments = detail["arguments"];
                    }
                    if (detail.contains("example")) {
                        parsed.example = detail["example"];
                    }
                    node.action_details.push_back(std::move(parsed));
                }
            }
            if (source.contains("text") && source["text"].is_object()) {
                const Json &text = source["text"];
                node.has_text = true;
                node.caret = json_u64(text, "caret");
                node.anchor = json_u64(text, "anchor");
                node.editable = text.value("editable", false);
                if (text.contains("rects") && text["rects"].is_array()) {
                    node.text_rects.reserve(text["rects"].size());
                    for (const Json &rect : text["rects"]) {
                        if (!rect.is_array() || rect.size() != 4 ||
                            !rect[0].is_number() || !rect[1].is_number() ||
                            !rect[2].is_number() || !rect[3].is_number()) {
                            continue;
                        }
                        node.text_rects.push_back(
                            {rect[0].get<double>(), rect[1].get<double>(),
                             rect[2].get<double>(), rect[3].get<double>()});
                    }
                }
            }
            if (source.contains("extensions") &&
                source["extensions"].is_object()) {
                node.extensions = source["extensions"];
            }
            return node;
        }

        Command command_from_json(const Json &source) {
            Command command;
            if (!source.is_object()) {
                return command;
            }
            command.name = source.value("name", std::string());
            command.description =
                source.value("description", std::string());
            if (source.contains("arguments") &&
                source["arguments"].is_object()) {
                command.arguments = source["arguments"];
            }
            if (source.contains("example")) {
                command.example = source["example"];
            }
            return command;
        }

        void apply_journal_event(JournalReplay &state, const Event &event) {
            state.time_ms = event.time_ms;
            if (event.type == "node.added" ||
                event.type == "node.changed") {
                if (!event.changes.is_object() ||
                    !event.changes.contains("node")) {
                    return;
                }
                Node node = node_from_json(event.changes["node"]);
                if (node.id.empty()) {
                    return;
                }
                const auto found = state.node_index.find(node.id);
                if (found == state.node_index.end()) {
                    state.nodes.push_back(std::move(node));
                    state.node_index.emplace(state.nodes.back().id,
                                             state.nodes.size() - 1);
                } else {
                    state.nodes[found->second] = std::move(node);
                }
            } else if (event.type == "node.removed") {
                const auto found = state.node_index.find(event.target);
                if (found != state.node_index.end()) {
                    const std::size_t index = found->second;
                    state.nodes.erase(state.nodes.begin() +
                                      static_cast<std::ptrdiff_t>(index));
                    state.node_index.erase(found);
                    for (std::size_t shifted = index;
                         shifted < state.nodes.size(); ++shifted) {
                        state.node_index[state.nodes[shifted].id] = shifted;
                    }
                }
            } else if (event.type == "command.added" ||
                       event.type == "command.changed") {
                if (!event.changes.is_object() ||
                    !event.changes.contains("command")) {
                    return;
                }
                Command command =
                    command_from_json(event.changes["command"]);
                if (command.name.empty()) {
                    return;
                }
                const auto found = state.command_index.find(command.name);
                if (found == state.command_index.end()) {
                    state.commands.push_back(std::move(command));
                    state.command_index.emplace(state.commands.back().name,
                                                state.commands.size() - 1);
                } else {
                    state.commands[found->second] = std::move(command);
                }
            }
        }

    } // namespace

    World::World(WorldDesc desc)
    : app_name_(std::move(desc.app_name)),
      app_version_(std::move(desc.app_version)),
      headless_(desc.headless),
      paused_(desc.headless) {}

    Json World::node_json(const Node &node) const {
        Json out = Json::object();
        out["id"] = node.id;
        if (!node.parent.empty()) {
            out["parent"] = node.parent;
        }
        out["role"] = node.role;
        out["name"] = node.name;
        out["description"] = node.description;
        out["value"] = node.value;
        out["bounds"] = Json::array({node.bounds[0], node.bounds[1],
                                     node.bounds[2], node.bounds[3]});
        out["state"] = Json{{"focused", node.focused},
                            {"focus_visible", node.focus_visible},
                            {"disabled", node.disabled},
                            {"focusable", node.focusable},
                            {"checked", node.checked},
                            {"selected", node.selected},
                            {"active", node.active}};
        if (node.has_numeric) {
            out["numeric"] = Json{{"value", node.numeric_value},
                                  {"min", node.numeric_min},
                                  {"max", node.numeric_max},
                                  {"increment", node.numeric_increment}};
        }
        if (!node.help_text.empty()) {
            out["help_text"] = node.help_text;
        }
        out["actions"] = node.actions;
        if (!node.action_details.empty()) {
            out["action_details"] = Json::array();
            for (const auto &detail : node.action_details) {
                Json entry = Json::object();
                entry["name"] = detail.name;
                if (!detail.description.empty()) {
                    entry["description"] = detail.description;
                }
                entry["arguments"] = detail.arguments;
                if (!detail.example.is_null()) {
                    entry["example"] = detail.example;
                }
                out["action_details"].push_back(std::move(entry));
            }
        }
        if (node.has_text) {
            out["text"] = Json{{"caret", node.caret},
                               {"anchor", node.anchor},
                               {"editable", node.editable}};
            if (!node.text_rects.empty()) {
                out["text"]["rects"] = Json::array();
                for (const auto &rect : node.text_rects) {
                    out["text"]["rects"].push_back(
                        Json{rect[0], rect[1], rect[2], rect[3]});
                }
            }
        }
        out["extensions"] = node.extensions;
        return out;
    }

    const Json &World::node_json_cached(const Node &node) const {
        const auto found = node_json_cache_.find(node.id);
        if (found != node_json_cache_.end()) {
            return found->second;
        }
        return node_json_cache_.emplace(node.id, node_json(node))
            .first->second;
    }

    Json World::command_json(const Command &command) const {
        Json out = Json::object();
        out["name"] = command.name;
        out["description"] = command.description;
        out["arguments"] = command.arguments;
        if (!command.example.is_null()) {
            out["example"] = command.example;
        }
        return out;
    }

    bool World::set_node(Node node) {
        if (node.id.empty()) {
            return false;
        }
        const auto found = node_index_.find(node.id);
        if (found == node_index_.end()) {
            const bool emit = !node.host_only;
            nodes_.push_back(std::move(node));
            try {
                node_index_.emplace(nodes_.back().id, nodes_.size() - 1);
            } catch (...) {
                nodes_.pop_back();
                throw;
            }
            node_json_cache_.erase(nodes_.back().id);
            // Host-only nodes do not emit events (and therefore do not bump
            // seq), but host-side snapshots (AT-SPI) still must see them.
            snapshot_cache_valid_ = false;
            snapshot_dump_valid_ = false;
            if (emit) {
                emit_event("node.added", nodes_.back().id,
                           {{"node", node_json(nodes_.back())}});
            }
            return true;
        }
        Node &existing = nodes_[found->second];
        if (existing == node) {
            return false;
        }
        const bool emit = !node.host_only;
        const Json old_json = emit ? node_json(existing) : Json();
        existing = std::move(node);
        node_json_cache_.erase(existing.id);
        snapshot_cache_valid_ = false;
        snapshot_dump_valid_ = false;
        if (emit) {
            const Json new_json = node_json(existing);
            std::vector<std::string> changed_keys;
            for (auto it = new_json.begin(); it != new_json.end(); ++it) {
                if (it.key() == "id") continue;
                if (!old_json.contains(it.key()) || old_json[it.key()] != it.value()) {
                    changed_keys.push_back(it.key());
                }
            }
            emit_event("node.changed", existing.id, {{"node", new_json}});
            if (!events_.empty()) {
                events_.back().changed_fields = std::move(changed_keys);
            }
        }
        return true;
    }

    bool World::remove_node(std::string_view id) {
        const auto found = node_index_.find(std::string{id});
        if (found == node_index_.end()) {
            return false;
        }
        const std::size_t index = found->second;
        const Node &existing = nodes_[index];
        const std::string removed_id = existing.id;
        const bool emit = !existing.host_only;
        node_json_cache_.erase(removed_id);
        snapshot_cache_valid_ = false;
        snapshot_dump_valid_ = false;
        nodes_.erase(nodes_.begin() + static_cast<std::ptrdiff_t>(index));
        node_index_.erase(found);
        for (std::size_t shifted = index; shifted < nodes_.size(); ++shifted) {
            node_index_[nodes_[shifted].id] = shifted;
        }
        if (emit) {
            emit_event("node.removed", removed_id);
        }
        return true;
    }

    std::size_t World::remove_nodes_batch(const std::vector<std::string> &ids) {
        if (ids.empty() || nodes_.empty()) return 0;
        std::unordered_set<std::string> to_remove(ids.begin(), ids.end());
        std::vector<std::string> removed_public;
        std::size_t write_idx = 0;
        for (std::size_t read_idx = 0; read_idx < nodes_.size(); ++read_idx) {
            Node &n = nodes_[read_idx];
            if (to_remove.find(n.id) != to_remove.end()) {
                node_json_cache_.erase(n.id);
                if (!n.host_only) removed_public.push_back(n.id);
                continue;
            }
            if (write_idx != read_idx) {
                nodes_[write_idx] = std::move(n);
            }
            ++write_idx;
        }
        const std::size_t actual_removed = nodes_.size() - write_idx;
        nodes_.resize(write_idx);
        // 只重建一次索引（O(N)）
        node_index_.clear();
        node_index_.reserve(nodes_.size());
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            node_index_[nodes_[i].id] = i;
        }
        snapshot_cache_valid_ = false;
        snapshot_dump_valid_ = false;
        for (const auto &rid : removed_public) {
            emit_event("node.removed", rid);
        }
        return actual_removed;
    }

    std::size_t World::set_nodes_batch(std::vector<Node> batch) {
        std::size_t changed = 0;
        nodes_.reserve(nodes_.size() + batch.size());
        for (auto &n : batch) {
            if (set_node(std::move(n))) ++changed;
        }
        return changed;
    }

    const Node *World::node(std::string_view id) const {
        const auto found = node_index_.find(std::string{id});
        return found == node_index_.end() ? nullptr : &nodes_[found->second];
    }

    bool World::add_command(Command command) {
        if (command.name.empty()) {
            return false;
        }
        auto it = std::ranges::find_if(
            commands_, [&](const Command &existing) {
                return existing.name == command.name;
            });
        if (it == commands_.end()) {
            commands_.push_back(command);
            emit_event("command.added", command.name,
                       {{"command", command_json(command)}});
            return true;
        }
        if (*it == command) {
            return false;
        }
        *it = std::move(command);
        emit_event("command.changed", it->name,
                   {{"command", command_json(*it)}});
        return true;
    }

    const Command *World::command(std::string_view name) const {
        const auto it = std::ranges::find_if(
            commands_, [&](const Command &existing) {
                return existing.name == name;
            });
        return it == commands_.end() ? nullptr : &*it;
    }

    namespace {
        std::string make_lease_token_hex() {
            unsigned char buf[16];
            const ssize_t n = ::getrandom(buf, sizeof(buf), 0);
            if (n != static_cast<ssize_t>(sizeof(buf))) {
                for (unsigned char &b : buf) b = static_cast<unsigned char>(std::rand() & 0xFF);
            }
            static constexpr char kHex[] = "0123456789abcdef";
            std::string out;
            out.reserve(32);
            for (unsigned char b : buf) {
                out.push_back(kHex[b >> 4]);
                out.push_back(kHex[b & 0xF]);
            }
            return out;
        }
    } // namespace

    namespace {
        constexpr std::uint32_t clamp_lease_ttl(std::uint32_t requested) {
            return std::min<std::uint32_t>(
                std::max<std::uint32_t>(requested == 0 ? 30000u : requested, 1000u),
                120000u);
        }
    } // namespace

    void World::run_lease_callbacks(std::vector<std::function<void()>> &callbacks) {
        for (auto &fn : callbacks) {
            if (!fn) continue;
            try {
                fn();
            } catch (...) {
            }
        }
        callbacks.clear();
    }

    void World::collect_revoke_locked(const std::string &old_session,
                                      const std::string &reason,
                                      const std::string &new_holder,
                                      std::uint64_t new_epoch,
                                      std::vector<std::function<void()>> &callbacks) {
        if (old_session.empty()) return;
        for (auto it = lease_listeners_.begin(); it != lease_listeners_.end();) {
            auto sp = it->second.lock();
            if (!sp) {
                it = lease_listeners_.erase(it);
                continue;
            }
            ++it;
            callbacks.push_back([sp, old_session, reason, new_holder, new_epoch]() {
                try {
                    (*sp)(old_session, reason, new_holder, new_epoch);
                } catch (...) {
                }
            });
        }
    }

    void World::expire_if_needed_locked(std::vector<std::function<void()>> &callbacks) {
        if (lease_session_.empty()) return;
        const auto now = std::chrono::steady_clock::now();
        if (now < lease_expiry_) return;
        const std::string old_session = lease_session_;
        lease_session_.clear();
        lease_token_.clear();
        lease_expiry_ = {};
        collect_revoke_locked(old_session, "expired", "", lease_epoch_, callbacks);
    }

    void World::drain_lease_waiters_locked(std::vector<std::function<void()>> &callbacks) {
        const auto now = std::chrono::steady_clock::now();
        for (auto it = lease_waiters_.begin(); it != lease_waiters_.end();) {
            if (now >= it->deadline) {
                LeaseGrantResult res;
                res.granted = false;
                res.error_reason = "lease_wait_timeout";
                res.error = "lease_acquire wait_ms deadline exceeded";
                auto done_fn = std::move(it->done);
                callbacks.push_back([done_fn, res]() {
                    if (done_fn) done_fn(res);
                });
                it = lease_waiters_.erase(it);
            } else {
                ++it;
            }
        }
        while (!lease_waiters_.empty()) {
            const auto now2 = std::chrono::steady_clock::now();
            const bool active = !lease_session_.empty() && now2 < lease_expiry_;
            const LeaseWaiter &head = lease_waiters_.front();
            if (active && lease_session_ != head.session_id) {
                if (lease_token_.empty() || head.presented_token.empty() ||
                    head.presented_token != lease_token_) {
                    break;
                }
            }
            LeaseWaiter w = std::move(lease_waiters_.front());
            lease_waiters_.pop_front();
            if (lease_session_.empty() || !active) {
                lease_session_ = w.session_id;
                lease_token_ = make_lease_token_hex();
                ++lease_epoch_;
            } else if (lease_token_.empty()) {
                lease_token_ = make_lease_token_hex();
            }
            const std::uint32_t real_ttl = clamp_lease_ttl(w.ttl_ms);
            lease_expiry_ = now2 + std::chrono::milliseconds(real_ttl);
            LeaseGrantResult res;
            res.granted = true;
            res.token = lease_token_;
            res.epoch = lease_epoch_;
            res.ttl_ms = real_ttl;
            res.waited_ms = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(now2 - w.enqueued_at).count());
            auto done_fn = std::move(w.done);
            callbacks.push_back([done_fn, res]() {
                if (done_fn) done_fn(res);
            });
        }
    }

    bool World::lease_acquire(const std::string &session_id,
                              const std::string &presented_token,
                              std::uint32_t ttl_ms, std::string &out_token,
                              std::uint64_t &out_epoch, std::string &error,
                              std::uint32_t *out_real_ttl_ms) {
        if (session_id.empty()) {
            error = "session id required";
            return false;
        }
        const std::uint32_t ttl = clamp_lease_ttl(ttl_ms);
        std::vector<std::function<void()>> callbacks;
        {
            std::lock_guard<std::mutex> lk(lease_mu_);
            expire_if_needed_locked(callbacks);
            drain_lease_waiters_locked(callbacks);
            const auto now = std::chrono::steady_clock::now();
            const bool active = !lease_session_.empty() && now < lease_expiry_;
            bool ok_now = false;
            if (active) {
                if (lease_session_ == session_id) {
                    if (lease_token_.empty()) lease_token_ = make_lease_token_hex();
                    ok_now = true;
                } else if (!presented_token.empty() && presented_token == lease_token_) {
                    ok_now = true;
                } else {
                    error = "write lease held by another session";
                }
            } else {
                lease_session_ = session_id;
                lease_token_ = make_lease_token_hex();
                ++lease_epoch_;
                ok_now = true;
            }
            if (ok_now) {
                lease_expiry_ = now + std::chrono::milliseconds(ttl);
                out_token = lease_token_;
                out_epoch = lease_epoch_;
            }
        }
        run_lease_callbacks(callbacks);
        if (!error.empty()) return false;
        if (out_real_ttl_ms != nullptr) *out_real_ttl_ms = ttl;
        return true;
    }

    bool World::lease_acquire_or_defer(const std::string &session_id,
                                       const std::string &presented_token,
                                       std::uint32_t ttl_ms, std::uint32_t wait_ms,
                                       LeaseDoneFn done, LeaseGrantResult &immediate) {
        if (session_id.empty()) {
            immediate.error = "session id required";
            immediate.error_reason = "invalid_session";
            return true;
        }
        const std::uint32_t ttl = clamp_lease_ttl(ttl_ms);
        const std::uint32_t wait_clamped = std::min<std::uint32_t>(wait_ms, 60000u);
        std::vector<std::function<void()>> callbacks;
        bool deferred = false;
        {
            std::lock_guard<std::mutex> lk(lease_mu_);
            expire_if_needed_locked(callbacks);
            drain_lease_waiters_locked(callbacks);
            const auto now = std::chrono::steady_clock::now();
            const bool active = !lease_session_.empty() && now < lease_expiry_;
            const bool can_now = !active || lease_session_ == session_id ||
                                 (!presented_token.empty() && presented_token == lease_token_);
            if (can_now) {
                if (!active) {
                    lease_session_ = session_id;
                    lease_token_ = make_lease_token_hex();
                    ++lease_epoch_;
                } else if (lease_token_.empty()) {
                    lease_token_ = make_lease_token_hex();
                }
                lease_expiry_ = now + std::chrono::milliseconds(ttl);
                immediate.granted = true;
                immediate.token = lease_token_;
                immediate.epoch = lease_epoch_;
                immediate.ttl_ms = ttl;
                immediate.waited_ms = 0;
            } else if (wait_clamped > 0) {
                LeaseWaiter w;
                w.session_id = session_id;
                w.presented_token = presented_token;
                w.ttl_ms = ttl;
                w.done = std::move(done);
                w.enqueued_at = now;
                w.deadline = now + std::chrono::milliseconds(wait_clamped);
                lease_waiters_.push_back(std::move(w));
                deferred = true;
            } else {
                immediate.granted = false;
                immediate.error = "write lease held by another session";
                immediate.error_reason = "lease_held";
                immediate.holder_session = lease_session_;
                if (lease_expiry_ > now) {
                    immediate.remaining_ttl_ms = static_cast<std::uint32_t>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(lease_expiry_ - now).count());
                }
            }
        }
        run_lease_callbacks(callbacks);
        immediate.deferred = deferred;
        return true;
    }

    bool World::lease_release(const std::string &session_id,
                              const std::string &token,
                              std::string &error) {
        std::vector<std::function<void()>> callbacks;
        bool ok = true;
        {
            std::lock_guard<std::mutex> lk(lease_mu_);
            expire_if_needed_locked(callbacks);
            if (!lease_session_.empty()) {
                if (lease_session_ != session_id) {
                    error = "lease belongs to another session";
                    ok = false;
                } else if (!token.empty() && !lease_token_.empty() && token != lease_token_) {
                    error = "lease token mismatch";
                    ok = false;
                } else {
                    const std::string old_session = lease_session_;
                    lease_session_.clear();
                    lease_token_.clear();
                    lease_expiry_ = {};
                    collect_revoke_locked(old_session, "released", "", lease_epoch_, callbacks);
                    drain_lease_waiters_locked(callbacks);
                }
            } else {
                drain_lease_waiters_locked(callbacks);
            }
        }
        run_lease_callbacks(callbacks);
        return ok;
    }

    bool World::lease_allows(const std::string &session_id,
                             const std::string &token) {
        std::vector<std::function<void()>> callbacks;
        bool allowed_flag = true;
        {
            std::lock_guard<std::mutex> lk(lease_mu_);
            expire_if_needed_locked(callbacks);
            if (lease_session_.empty()) {
                allowed_flag = true;
            } else if (lease_session_ == session_id) {
                allowed_flag = true;
            } else if (!token.empty() && token == lease_token_) {
                allowed_flag = true;
            } else {
                allowed_flag = false;
            }
        }
        run_lease_callbacks(callbacks);
        return allowed_flag;
    }

    bool World::lease_current_info(std::string &holder_session, std::uint64_t &epoch,
                                   std::uint32_t &remaining_ttl_ms) {
        std::vector<std::function<void()>> callbacks;
        bool active_flag = false;
        {
            std::lock_guard<std::mutex> lk(lease_mu_);
            expire_if_needed_locked(callbacks);
            const auto now = std::chrono::steady_clock::now();
            active_flag = !lease_session_.empty() && now < lease_expiry_;
            if (active_flag) {
                holder_session = lease_session_;
                epoch = lease_epoch_;
                remaining_ttl_ms = static_cast<std::uint32_t>(
                    std::max<std::int64_t>(1, std::chrono::duration_cast<std::chrono::milliseconds>(lease_expiry_ - now).count()));
            } else {
                holder_session.clear();
                epoch = lease_epoch_;
                remaining_ttl_ms = 0;
            }
        }
        run_lease_callbacks(callbacks);
        return active_flag;
    }

    bool World::lease_matches_token_epoch(const std::string &token, std::uint64_t epoch) {
        std::vector<std::function<void()>> callbacks;
        bool match = false;
        {
            std::lock_guard<std::mutex> lk(lease_mu_);
            expire_if_needed_locked(callbacks);
            const auto now = std::chrono::steady_clock::now();
            match = !lease_session_.empty() && now < lease_expiry_ &&
                    !token.empty() && token == lease_token_ && epoch == lease_epoch_;
        }
        run_lease_callbacks(callbacks);
        return match;
    }

    void World::service_leases() {
        std::vector<std::function<void()>> callbacks;
        {
            std::lock_guard<std::mutex> lk(lease_mu_);
            expire_if_needed_locked(callbacks);
            drain_lease_waiters_locked(callbacks);
        }
        run_lease_callbacks(callbacks);
    }

    int World::lease_next_timer_ms() {
        std::lock_guard<std::mutex> lk(lease_mu_);
        const auto now = std::chrono::steady_clock::now();
        auto min_tp = lease_expiry_;
        bool has_timer = !lease_session_.empty() && min_tp.time_since_epoch().count() > 0;
        for (const auto &w : lease_waiters_) {
            if (!has_timer || w.deadline < min_tp) {
                min_tp = w.deadline;
                has_timer = true;
            }
        }
        if (!has_timer) return -1;
        const auto diff_ms = std::chrono::duration_cast<std::chrono::milliseconds>(min_tp - now).count();
        if (diff_ms <= 0) return 0;
        return static_cast<int>(std::min<std::int64_t>(diff_ms, 1000));
    }

    std::uint64_t World::add_lease_revoke_listener(std::weak_ptr<LeaseRevokeFn> listener) {
        std::lock_guard<std::mutex> lk(lease_mu_);
        const std::uint64_t id = next_lease_listener_id_++;
        lease_listeners_[id] = std::move(listener);
        return id;
    }

    void World::remove_lease_revoke_listener(std::uint64_t id) {
        std::lock_guard<std::mutex> lk(lease_mu_);
        lease_listeners_.erase(id);
    }

    void World::release_lease_for_session(const std::string &session_id) {
        std::vector<std::function<void()>> callbacks;
        {
            std::lock_guard<std::mutex> lk(lease_mu_);
            if (lease_session_ == session_id) {
                const std::string old_session = lease_session_;
                lease_session_.clear();
                lease_token_.clear();
                lease_expiry_ = {};
                collect_revoke_locked(old_session, "session_closed", "", lease_epoch_, callbacks);
            }
            for (auto it = lease_waiters_.begin(); it != lease_waiters_.end();) {
                if (it->session_id == session_id) {
                    LeaseGrantResult res;
                    res.granted = false;
                    res.error_reason = "session_closed";
                    res.error = "session closed before lease was granted";
                    auto done_fn = std::move(it->done);
                    callbacks.push_back([done_fn, res]() {
                        if (done_fn) done_fn(res);
                    });
                    it = lease_waiters_.erase(it);
                } else {
                    ++it;
                }
            }
            drain_lease_waiters_locked(callbacks);
        }
        run_lease_callbacks(callbacks);
    }

    std::uint64_t World::oldest_event_seq() const {
        return events_.empty() ? seq_ + 1 : events_.front().seq;
    }

    std::uint64_t World::emit_event(std::string_view type,
                                    std::string_view target, Json changes) {
        Event event;
        event.seq = ++seq_;
        event.time_ms = time_ms_;
        event.type = std::string(type);
        event.target = std::string(target);
        event.changes = std::move(changes);
        event.bytes = event.type.size() + event.target.size() +
                      event.changes.dump().size() + 64;
        journal_bytes_ += event.bytes;
        events_.push_back(std::move(event));
        while (events_.size() > 1 &&
               (journal_bytes_ > kEventJournalBytes ||
                events_.size() > kEventJournalCount)) {
            const Event &oldest = events_.front();
            apply_journal_event(journal_base_, oldest);
            journal_bytes_ = journal_bytes_ >= oldest.bytes
                                 ? journal_bytes_ - oldest.bytes
                                 : 0;
            events_.pop_front();
        }
        return seq_;
    }

    bool World::invoke_action(std::string_view node_id,
                              std::string_view action, const Json &args,
                              Json &result, std::string &error,
                              bool include_host_only,
                              std::string *out_reason) {
        auto fail = [&](const char *reason) {
            if (out_reason != nullptr) *out_reason = reason;
            return false;
        };
        const Node *target_node = node(node_id);
        if (target_node == nullptr ||
            (!include_host_only && target_node->host_only)) {
            error = "unknown node: " + std::string(node_id);
            return fail("node_not_found");
        }
        if (std::ranges::find(target_node->actions, action) ==
            target_node->actions.end()) {
            error = "unsupported action: " + std::string(action);
            return fail("action_unsupported");
        }
        // LAP 0.3: pre-validate arguments against action_details schema BEFORE
        // invoking any handler so malformed calls never run side effects.
        for (const ActionDetail &detail : target_node->action_details) {
            if (detail.name != action) continue;
            if (detail.arguments.is_object()) {
                std::string schema_error;
                if (!validate_schema(args, detail.arguments, "$", schema_error)) {
                    error = "invalid action arguments: " + schema_error;
                    return fail("schema_invalid");
                }
            }
            break;
        }
        if (!action_handler_) {
            error = "no action handler";
            return fail("handler_error");
        }
        if (!action_handler_(node_id, action, args, result, error)) {
            if (error.empty()) {
                error = "action failed";
            }
            return fail("handler_error");
        }
        return true;
    }

    bool World::invoke_command(std::string_view name, const Json &args,
                               Json &result, std::string &error,
                               std::string *out_reason) {
        auto fail = [&](const char *reason) {
            if (out_reason != nullptr) *out_reason = reason;
            return false;
        };
        const Command *descriptor = command(name);
        if (descriptor == nullptr) {
            error = "unknown command: " + std::string(name);
            return fail("command_not_found");
        }
        if (!args.is_object()) {
            error = "invalid command arguments: arguments must be an object";
            return fail("schema_invalid");
        }
        if (descriptor->arguments.is_object() &&
            !validate_schema(args, descriptor->arguments, "$", error)) {
            error = "invalid command arguments: " + error;
            return fail("schema_invalid");
        }
        if (!command_handler_) {
            error = "no command handler";
            return fail("handler_error");
        }
        if (!command_handler_(name, args, result, error)) {
            if (error.empty()) {
                error = "command failed";
            }
            return fail("handler_error");
        }
        return true;
    }

    bool World::render_snapshot(const Json &args, Json &result,
                                std::string &error) {
        if (!render_handler_) {
            error = "renderer is not attached to this world";
            return false;
        }
        if (!render_handler_(args, result, error)) {
            if (error.empty()) {
                error = "render failed";
            }
            return false;
        }
        if (!result.is_object()) {
            error = "render handler must return a JSON object";
            return false;
        }
        return true;
    }

    std::string World::put_blob(std::string_view media_type,
                                const void *data, std::size_t size) {
        if (data == nullptr || size == 0 || size > kMaxBlobBytes) {
            return {};
        }
        while (!blobs_.empty() &&
               (blobs_.size() >= kMaxBlobCount ||
                blob_bytes_ > kMaxBlobBytes - size)) {
            blob_bytes_ -= blobs_.front().data.size();
            blobs_.erase(blobs_.begin());
        }
        Blob blob;
        blob.id = "blob-" + std::to_string(++blob_serial_);
        blob.media_type = media_type.empty()
                              ? std::string("application/octet-stream")
                              : std::string(media_type);
        const auto *bytes = static_cast<const std::uint8_t *>(data);
        blob.data.assign(bytes, bytes + size);
        blob_bytes_ += blob.data.size();
        std::string id = blob.id;
        blobs_.push_back(std::move(blob));
        return id;
    }

    bool World::read_blob(std::string_view id, std::size_t offset,
                          std::size_t max_bytes,
                          std::vector<std::uint8_t> &out, std::size_t &total,
                          std::string &media_type,
                          std::string &error) const {
        const auto it = std::ranges::find_if(
            blobs_, [id](const Blob &blob) { return blob.id == id; });
        if (it == blobs_.end()) {
            error = "unknown blob: " + std::string(id);
            return false;
        }
        if (offset > it->data.size()) {
            error = "blob offset is out of range";
            return false;
        }
        if (max_bytes == 0) {
            error = "blob read max_bytes must be positive";
            return false;
        }
        total = it->data.size();
        media_type = it->media_type;
        const std::size_t count =
            std::min(max_bytes, total - offset);
        out.assign(it->data.begin() + static_cast<std::ptrdiff_t>(offset),
                   it->data.begin() +
                       static_cast<std::ptrdiff_t>(offset + count));
        return true;
    }

    libliui_result World::observe_desktop(const Json &args, Json &result,
                                          std::string &error) {
        if (!desktop_observe_handler_) {
            error = "desktop observe provider is not attached to this world";
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        const libliui_result result_code =
            desktop_observe_handler_(args, result, error);
        if (result_code != LIBLIUI_RESULT_OK) {
            if (error.empty()) {
                error = "desktop observe failed";
            }
            return result_code;
        }
        if (!result.is_object()) {
            error = "desktop observe handler must return a JSON object";
            return LIBLIUI_RESULT_INTERNAL;
        }
        return LIBLIUI_RESULT_OK;
    }

    bool World::input_desktop(const Json &event, std::string &error) {
        if (!desktop_input_handler_) {
            error = "desktop input provider is not attached to this world";
            return false;
        }
        if (!desktop_input_handler_(event, error)) {
            if (error.empty()) {
                error = "desktop input rejected";
            }
            return false;
        }
        return true;
    }

    bool World::inject_input(const Json &event, std::string &error) {
        if (!input_handler_) {
            error = "no input handler";
            return false;
        }
        if (!input_handler_(event, error)) {
            if (error.empty()) {
                error = "input rejected";
            }
            return false;
        }
        return true;
    }

    void World::set_rate(double rate) {
        rate_ = std::max(0.0, rate);
    }

    void World::advance(double elapsed_ms) {
        if (!paused_ && elapsed_ms > 0.0) {
            time_ms_ += elapsed_ms * rate_;
        }
    }

    void World::step(double ms) {
        // Explicit step advances by exactly ms regardless of rate (rate only scales continuous advance()).
        if (ms > 0.0) {
            time_ms_ += ms;
        }
    }

    const Json &World::snapshot_cached(bool include_host_only) const {
        if (snapshot_cache_valid_ && snapshot_cache_seq_ == seq_ &&
            snapshot_cache_host_only_ == include_host_only) {
            if (snapshot_cache_time_ms_ != time_ms_) {
                snapshot_cache_["time"] = time_ms_;
                snapshot_cache_time_ms_ = time_ms_;
            }
            return snapshot_cache_;
        }
        // Build children once; previously every node scanned the full node
        // list, making observe.snapshot quadratic in node count.
        std::unordered_map<std::string, std::vector<std::string>> children;
        children.reserve(nodes_.size());
        for (const Node &node : nodes_) {
            if (node.parent.empty() ||
                (!include_host_only && node.host_only)) {
                continue;
            }
            children[node.parent].push_back(node.id);
        }
        Json nodes = Json::array();
        std::string window;
        std::string focus;
        for (const Node &node : nodes_) {
            if (!include_host_only && node.host_only) {
                continue;
            }
            if (window.empty() && node.parent.empty()) {
                window = node.id;
            }
            if (focus.empty() && node.focused) {
                focus = node.id;
            }
            Json out = node_json_cached(node);
            Json child_ids = Json::array();
            const auto found = children.find(node.id);
            if (found != children.end()) {
                for (const std::string &child : found->second) {
                    child_ids.push_back(child);
                }
            }
            out["children"] = std::move(child_ids);
            nodes.push_back(std::move(out));
        }
        Json out = Json::object();
        out["seq"] = seq_;
        out["time"] = time_ms_;
        out["mode"] = headless_ ? "headless" : "live";
        if (!window.empty()) {
            out["window"] = window;
        }
        if (!focus.empty()) {
            out["focus"] = focus;
        }
        out["nodes"] = std::move(nodes);
        Json command_list = Json::array();
        for (const Command &command : commands_) {
            command_list.push_back(command_json(command));
        }
        out["commands"] = std::move(command_list);
        snapshot_cache_ = std::move(out);
        snapshot_cache_seq_ = seq_;
        snapshot_cache_time_ms_ = time_ms_;
        snapshot_cache_host_only_ = include_host_only;
        snapshot_cache_valid_ = true;
        return snapshot_cache_;
    }

    Json World::snapshot(bool include_host_only) const {
        return snapshot_cached(include_host_only);
    }

    const std::string &World::snapshot_dump(bool include_host_only) const {
        // Refreshes the cached tree first (no copy on a hit).
        (void)snapshot_cached(include_host_only);
        if (snapshot_dump_valid_ && snapshot_dump_seq_ == seq_ &&
            snapshot_dump_host_only_ == include_host_only &&
            snapshot_dump_time_span_valid_) {
            if (snapshot_dump_time_ms_ != time_ms_) {
                const std::string time = Json(time_ms_).dump();
                snapshot_dump_cache_.replace(
                    snapshot_dump_time_begin_,
                    snapshot_dump_time_end_ - snapshot_dump_time_begin_,
                    time);
                snapshot_dump_time_end_ =
                    snapshot_dump_time_begin_ + time.size();
                snapshot_dump_time_ms_ = time_ms_;
            }
            return snapshot_dump_cache_;
        }
        snapshot_dump_cache_ = snapshot_cache_.dump();
        snapshot_dump_seq_ = seq_;
        snapshot_dump_time_ms_ = time_ms_;
        snapshot_dump_host_only_ = include_host_only;
        snapshot_dump_valid_ = true;
        snapshot_dump_time_span_valid_ = false;
        const std::size_t marker = snapshot_dump_cache_.find("\"time\":");
        if (marker != std::string::npos) {
            const std::size_t begin = marker + 7;
            const std::size_t end = snapshot_dump_cache_.find(',', begin);
            if (end != std::string::npos && end >= begin) {
                snapshot_dump_time_begin_ = begin;
                snapshot_dump_time_end_ = end;
                snapshot_dump_time_span_valid_ = true;
            }
        }
        return snapshot_dump_cache_;
    }

    Json World::snapshot_at(std::uint64_t target_seq) const {
        JournalReplay state = journal_base_;
        for (const Event &event : events_) {
            if (event.seq > target_seq) {
                break;
            }
            apply_journal_event(state, event);
        }

        Json nodes_json = Json::array();
        std::unordered_map<std::string, std::vector<std::string>> children;
        children.reserve(state.nodes.size());
        for (const Node &node : state.nodes) {
            if (!node.parent.empty()) {
                children[node.parent].push_back(node.id);
            }
        }
        std::string window;
        std::string focus;
        for (const Node &node : state.nodes) {
            if (window.empty() && node.parent.empty()) {
                window = node.id;
            }
            if (focus.empty() && node.focused) {
                focus = node.id;
            }
            Json out = node_json(node);
            Json child_ids = Json::array();
            const auto found = children.find(node.id);
            if (found != children.end()) {
                for (const std::string &child : found->second) {
                    child_ids.push_back(child);
                }
            }
            out["children"] = std::move(child_ids);
            nodes_json.push_back(std::move(out));
        }
        Json out = Json::object();
        out["seq"] = target_seq;
        out["time"] = state.time_ms;
        out["mode"] = headless_ ? "headless" : "live";
        if (!window.empty()) {
            out["window"] = window;
        }
        if (!focus.empty()) {
            out["focus"] = focus;
        }
        out["nodes"] = std::move(nodes_json);
        Json command_list = Json::array();
        for (const Command &command : state.commands) {
            command_list.push_back(command_json(command));
        }
        out["commands"] = std::move(command_list);
        return out;
    }

    Json World::describe(bool include_host_only) const {
        std::set<std::string> roles;
        for (const Node &node : nodes_) {
            if (!include_host_only && node.host_only) {
                continue;
            }
            roles.insert(node.role);
        }
        Json role_list = Json::array();
        for (const std::string &role : roles) {
            role_list.push_back(role);
        }
        Json command_list = Json::array();
        for (const Command &command : commands_) {
            command_list.push_back(command_json(command));
        }
        return Json{{"app", Json{{"name", app_name_}, {"version", app_version_}}},
                    {"mode", headless_ ? "headless" : "live"},
                    {"roles", std::move(role_list)},
                    {"commands", std::move(command_list)}};
    }

} // namespace libliui::agency
