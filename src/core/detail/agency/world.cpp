#include "agency/world.hpp"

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
        existing = std::move(node);
        node_json_cache_.erase(existing.id);
        snapshot_cache_valid_ = false;
        snapshot_dump_valid_ = false;
        if (emit) {
            emit_event("node.changed", existing.id,
                       {{"node", node_json(existing)}});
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
                              bool include_host_only) {
        const Node *target_node = node(node_id);
        if (target_node == nullptr ||
            (!include_host_only && target_node->host_only)) {
            error = "unknown node: " + std::string(node_id);
            return false;
        }
        if (std::ranges::find(target_node->actions, action) ==
            target_node->actions.end()) {
            error = "unsupported action: " + std::string(action);
            return false;
        }
        if (!action_handler_) {
            error = "no action handler";
            return false;
        }
        if (!action_handler_(node_id, action, args, result, error)) {
            if (error.empty()) {
                error = "action failed";
            }
            return false;
        }
        return true;
    }

    bool World::invoke_command(std::string_view name, const Json &args,
                               Json &result, std::string &error) {
        const Command *descriptor = command(name);
        if (descriptor == nullptr) {
            error = "unknown command: " + std::string(name);
            return false;
        }
        if (!args.is_object()) {
            error = "invalid command arguments: arguments must be an object";
            return false;
        }
        if (!validate_schema(args, descriptor->arguments, "$", error)) {
            error = "invalid command arguments: " + error;
            return false;
        }
        if (!command_handler_) {
            error = "no command handler";
            return false;
        }
        if (!command_handler_(name, args, result, error)) {
            if (error.empty()) {
                error = "command failed";
            }
            return false;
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
        if (ms > 0.0) {
            time_ms_ += ms * rate_;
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
