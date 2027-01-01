#pragma once

#include <array>
#include <chrono>
#include <mutex>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "libliui/core/error.h"

namespace libliui::agency {

    // Ordered JSON keeps snapshots stable across runs and easier to diff in tests.
    using Json = nlohmann::ordered_json;

    // Self-description of one node action: what it does and the JSON schema
    // of its arguments, mirroring Command so an agent can discover custom
    // actions without reading the application.
    struct ActionDetail {
        std::string name;
        std::string description;
        Json arguments = Json::object();
        Json example;

        bool operator==(const ActionDetail &) const = default;
    };

    struct WorldDesc {
        std::string app_name = "libliui-app";
        std::string app_version = "0.1";
        bool headless = true;
    };

    struct Node {
        std::string id;
        std::string parent;
        std::string role = "generic";
        std::string name;
        std::string description;
        std::string value;
        std::array<double, 4> bounds{};
        bool focused = false;
        bool focus_visible = false;
        bool disabled = false;
        bool focusable = false;
        bool checked = false;
        bool selected = false;
        bool active = false;
        bool host_only = false;
        bool has_numeric = false;
        double numeric_value = 0.0;
        double numeric_min = 0.0;
        double numeric_max = 1.0;
        double numeric_increment = 0.01;
        bool has_text = false;
        bool editable = false;
        std::uint64_t caret = 0;
        std::uint64_t anchor = 0;
        std::vector<std::array<double, 4>> text_rects;
        std::string help_text;
        std::vector<std::string> actions;
        std::vector<ActionDetail> action_details;
        Json extensions = Json::object();

        bool operator==(const Node &) const = default;
    };

    struct Command {
        std::string name;
        std::string description;
        Json arguments = Json::object();
        Json example;

        bool operator==(const Command &) const = default;
    };

    struct Event {
        std::uint64_t seq = 0;
        double time_ms = 0.0;
        std::string type;
        std::string target;
        Json changes = Json::object();
        // R11：node.changed 本次变化的顶层字段名（不写入 changes JSON，仅在 diff=true 订阅推送时按需提取）。
        std::vector<std::string> changed_fields;
        // Approximate serialized size used by the bounded event journal.
        std::size_t bytes = 0;
    };

    // Public replay state after the dropped prefix of the bounded event
    // journal has been folded in. Host-only nodes are never journaled.
    struct JournalReplay {
        std::vector<Node> nodes;
        std::vector<Command> commands;
        std::unordered_map<std::string, std::size_t> node_index;
        std::unordered_map<std::string, std::size_t> command_index;
        double time_ms = 0.0;
    };

    // Policy handlers are intentionally supplied by the host application. A
    // handler must mutate World through set_node/emit_event before returning;
    // the protocol engine never reaches into an application's private state.
    using ActionHandler = std::function<bool(std::string_view node,
                                             std::string_view action,
                                             const Json &args, Json &result,
                                             std::string &error)>;
    using CommandHandler = std::function<bool(std::string_view name,
                                              const Json &args, Json &result,
                                              std::string &error)>;
    using InputHandler = std::function<bool(const Json &event,
                                            std::string &error)>;
    using RenderHandler = std::function<bool(const Json &args, Json &result,
                                             std::string &error)>;
    using DesktopObserveHandler = std::function<libliui_result(
        const Json &args, Json &result, std::string &error)>;
    using DesktopObserveDoneFn = std::function<void(libliui_result, Json, std::string)>;
    using DesktopObserveAsyncHandler = std::function<bool(const Json &args, DesktopObserveDoneFn done)>;
    using DesktopInputHandler = std::function<bool(
        const Json &event, std::string &error)>;

    // Internal Agency Core v0. The public C ABI and transports (stdio/Unix
    // socket) wrap this model in later steps; keeping the semantic object free
    // of transport concerns lets screen, AT and Agent all project the same
    // truth.
    class World {
    public:
        std::string active_caller_session_id;
        explicit World(WorldDesc desc = {});

        const std::string &app_name() const {
            return app_name_;
        }
        const std::string &app_version() const {
            return app_version_;
        }
        bool headless() const {
            return headless_;
        }

        std::uint64_t seq() const {
            return seq_;
        }
        double time_ms() const {
            return time_ms_;
        }
        bool paused() const {
            return paused_;
        }
        double rate() const {
            return rate_;
        }

        // Stable semantic node updates. A change increments seq and appends a
        // node.added / node.changed / node.removed event; no-op replacements do
        // not create phantom events.
        bool set_node(Node node);
        bool remove_node(std::string_view id);
        // R11 AG-05：批量删除/批量写入，一次 O(N) 压缩与一次索引重建，消除切会话 O(N^2)。
        std::size_t remove_nodes_batch(const std::vector<std::string> &ids);
        std::size_t set_nodes_batch(std::vector<Node> nodes);

        // R11 AG-06 写租约（全 session 共享状态存于 World；token + TTL + fencing epoch）：
        bool lease_acquire(const std::string &session_id, const std::string &presented_token,
                           std::uint32_t ttl_ms, std::string &out_token,
                           std::uint64_t &out_epoch, std::string &error,
                           std::uint32_t *out_real_ttl_ms = nullptr);
        bool lease_release(const std::string &session_id, const std::string &token,
                           std::string &error);
        bool lease_allows(const std::string &session_id, const std::string &token);
        void release_lease_for_session(const std::string &session_id);

        // LAP 0.3 lease coordination, fencing and asynchronous wait support.
        struct LeaseGrantResult {
            bool granted = false;
            bool deferred = false;
            std::string token;
            std::uint64_t epoch = 0;
            std::uint32_t ttl_ms = 0;
            std::uint64_t waited_ms = 0;
            std::string error;
            std::string error_reason;
            std::uint32_t remaining_ttl_ms = 0;
            std::string holder_session;
        };
        using LeaseDoneFn = std::function<void(const LeaseGrantResult &result)>;
        using LeaseRevokeFn = std::function<void(
            const std::string &old_session, const std::string &reason,
            const std::string &new_holder, std::uint64_t new_epoch)>;

        bool lease_acquire_or_defer(const std::string &session_id,
                                    const std::string &presented_token,
                                    std::uint32_t ttl_ms, std::uint32_t wait_ms,
                                    LeaseDoneFn done, LeaseGrantResult &immediate);
        bool lease_current_info(std::string &holder_session, std::uint64_t &epoch,
                                std::uint32_t &remaining_ttl_ms);
        bool lease_matches_token_epoch(const std::string &token, std::uint64_t epoch);
        void service_leases();
        int lease_next_timer_ms();
        std::uint64_t add_lease_revoke_listener(std::weak_ptr<LeaseRevokeFn> listener);
        void remove_lease_revoke_listener(std::uint64_t id);
        // Read-only by construction: every mutation goes through set_node so
        // the event sequence and all projections stay coherent.
        const Node *node(std::string_view id) const;

        bool add_command(Command command);
        const Command *command(std::string_view name) const;
        const std::vector<Command> &commands() const {
            return commands_;
        }
        const std::deque<Event> &events() const {
            return events_;
        }
        // Lowest event sequence still retained in the bounded journal; when
        // no event has been recorded this is seq() + 1. After the journal is
        // trimmed this is greater than 1 and older events are no longer
        // available for replay or subscription catch-up.
        std::uint64_t oldest_event_seq() const;

        // Hosts can publish events that are not node snapshots (commands,
        // input, application-specific notices).
        std::uint64_t emit_event(std::string_view type,
                                 std::string_view target, Json changes = {});

        bool invoke_action(std::string_view node, std::string_view action,
                           const Json &args, Json &result, std::string &error,
                           bool include_host_only = true,
                           std::string *out_reason = nullptr);
        bool invoke_command(std::string_view name, const Json &args,
                            Json &result, std::string &error,
                            std::string *out_reason = nullptr);
        bool inject_input(const Json &event, std::string &error);
        bool render_snapshot(const Json &args, Json &result,
                             std::string &error);
        std::string put_blob(std::string_view media_type, const void *data,
                             std::size_t size);
        bool read_blob(std::string_view id, std::size_t offset,
                       std::size_t max_bytes, std::vector<std::uint8_t> &out,
                       std::size_t &total, std::string &media_type,
                       std::string &error) const;
        libliui_result observe_desktop(const Json &args, Json &result,
                                       std::string &error);
        bool input_desktop(const Json &event, std::string &error);

        void set_action_handler(ActionHandler handler) {
            action_handler_ = std::move(handler);
        }
        void set_command_handler(CommandHandler handler) {
            command_handler_ = std::move(handler);
        }
        void set_input_handler(InputHandler handler) {
            input_handler_ = std::move(handler);
        }
        void set_render_handler(RenderHandler handler) {
            render_handler_ = std::move(handler);
        }
        void set_desktop_observe_handler(DesktopObserveHandler handler) {
            desktop_observe_handler_ = std::move(handler);
        }
        void set_desktop_observe_async_handler(DesktopObserveAsyncHandler handler) {
            desktop_observe_async_handler_ = std::move(handler);
        }
        bool has_desktop_observe_async_handler() const {
            return static_cast<bool>(desktop_observe_async_handler_);
        }
        bool invoke_desktop_observe_async(const Json &args, DesktopObserveDoneFn done) {
            if (!desktop_observe_async_handler_) return false;
            return desktop_observe_async_handler_(args, std::move(done));
        }
        void set_desktop_input_handler(DesktopInputHandler handler) {
            desktop_input_handler_ = std::move(handler);
        }

        // Time control. live worlds advance via advance(); headless worlds are
        // typically paused and advanced by step().
        void pause() {
            paused_ = true;
        }
        void resume() {
            paused_ = false;
        }
        void set_rate(double rate);
        void advance(double elapsed_ms);
        void step(double ms);

        Json snapshot(bool include_host_only = true) const;
        // Serialized snapshot(include_host_only), cached alongside the JSON
        // tree: transports write it directly into the JSON-RPC envelope
        // instead of copying and dumping ~1 MB on every poll.
        const std::string &snapshot_dump(bool include_host_only = true) const;
        // Reconstruct the public World state at an event sequence from the
        // event journal. Host-only nodes are absent because their events are
        // not journaled. This is read-only: the live World is not rewound.
        Json snapshot_at(std::uint64_t seq) const;
        Json describe(bool include_host_only = true) const;

    private:
        Json node_json(const Node &node) const;
        const Json &node_json_cached(const Node &node) const;
        Json command_json(const Command &command) const;
        const Json &snapshot_cached(bool include_host_only) const;

        std::string app_name_;
        std::string app_version_;
        bool headless_ = true;
        std::uint64_t seq_ = 0;
        double time_ms_ = 0.0;
        // observe.snapshot is polled repeatedly while nothing changes (a
        // 1 MB JSON snapshot with a thousand full-text log nodes). The
        // serialized snapshot only depends on the mutation sequence, the
        // world clock, and whether host-only nodes are included, so it is
        // rebuilt only when one of those changes.
        mutable Json snapshot_cache_;
        mutable std::uint64_t snapshot_cache_seq_ = 0;
        mutable double snapshot_cache_time_ms_ = 0.0;
        mutable bool snapshot_cache_host_only_ = false;
        mutable bool snapshot_cache_valid_ = false;
        mutable std::string snapshot_dump_cache_;
        mutable std::uint64_t snapshot_dump_seq_ = 0;
        mutable double snapshot_dump_time_ms_ = 0.0;
        mutable bool snapshot_dump_host_only_ = false;
        mutable bool snapshot_dump_valid_ = false;
        mutable std::size_t snapshot_dump_time_begin_ = 0;
        mutable std::size_t snapshot_dump_time_end_ = 0;
        mutable bool snapshot_dump_time_span_valid_ = false;
        mutable std::unordered_map<std::string, Json> node_json_cache_;
        bool paused_ = true;
        double rate_ = 1.0;
        std::vector<Node> nodes_;
        std::mutex lease_mu_;
        std::string lease_session_;
        std::string lease_token_;
        std::uint64_t lease_epoch_ = 0;
        std::chrono::steady_clock::time_point lease_expiry_{};
        struct LeaseWaiter {
            std::string session_id;
            std::string presented_token;
            std::uint32_t ttl_ms = 30000;
            LeaseDoneFn done;
            std::chrono::steady_clock::time_point deadline;
            std::chrono::steady_clock::time_point enqueued_at;
        };
        std::deque<LeaseWaiter> lease_waiters_;
        std::unordered_map<std::uint64_t, std::weak_ptr<LeaseRevokeFn>> lease_listeners_;
        std::uint64_t next_lease_listener_id_ = 1;
        void expire_if_needed_locked(std::vector<std::function<void()>> &callbacks);
        void drain_lease_waiters_locked(std::vector<std::function<void()>> &callbacks);
        void collect_revoke_locked(const std::string &old_session,
                                   const std::string &reason,
                                   const std::string &new_holder,
                                   std::uint64_t new_epoch,
                                   std::vector<std::function<void()>> &callbacks);
        static void run_lease_callbacks(std::vector<std::function<void()>> &callbacks);
        DesktopObserveAsyncHandler desktop_observe_async_handler_;
        // Secondary lookup index: set_node/sync and node() must not scan the
        // whole node list for every update. Erasure still refreshes the
        // shifted suffix because snapshots keep the insertion order.
        std::unordered_map<std::string, std::size_t> node_index_;
        std::vector<Command> commands_;
        std::deque<Event> events_;
        JournalReplay journal_base_;
        std::size_t journal_bytes_ = 0;
        struct Blob {
            std::string id;
            std::string media_type;
            std::vector<std::uint8_t> data;
        };
        std::vector<Blob> blobs_;
        std::size_t blob_bytes_ = 0;
        std::uint64_t blob_serial_ = 0;

        ActionHandler action_handler_;
        CommandHandler command_handler_;
        InputHandler input_handler_;
        RenderHandler render_handler_;
        DesktopObserveHandler desktop_observe_handler_;
        DesktopInputHandler desktop_input_handler_;
    };

} // namespace libliui::agency
