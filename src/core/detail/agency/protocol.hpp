#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <functional>
#include <list>
#include <unordered_map>
#include <chrono>
#include <string>
#include <string_view>
#include <vector>

#include "agency/world.hpp"

namespace libliui::agency {

    inline constexpr std::uint32_t kCapabilityObserve = 1u << 0;
    inline constexpr std::uint32_t kCapabilityAct = 1u << 1;
    inline constexpr std::uint32_t kCapabilityInput = 1u << 2;
    inline constexpr std::uint32_t kCapabilityCommand = 1u << 3;
    inline constexpr std::uint32_t kCapabilityTime = 1u << 4;
    inline constexpr std::uint32_t kCapabilityRender = 1u << 5;
    inline constexpr std::uint32_t kCapabilityAll =
        kCapabilityObserve | kCapabilityAct | kCapabilityInput |
        kCapabilityCommand | kCapabilityTime | kCapabilityRender;

    inline constexpr std::uint32_t kProfileAgent = 1u << 0;
    inline constexpr std::uint32_t kProfileAt = 1u << 1;
    inline constexpr std::uint32_t kProfileAll = kProfileAgent | kProfileAt;

    // Host-granted authority for a Session. Development can grant the full
    // mask; runtime hosts create the Session only after user authorization.
    struct Grant {
        std::uint32_t profiles = kProfileAll;
        std::uint32_t capabilities = kCapabilityAll;
    };

    // R11 异步延迟响应邮箱：后台任务仅持有 shared_ptr<AsyncMailbox>，绝不解引用已销毁的 Protocol。
    struct AsyncMailbox {
        std::mutex mu;
        std::vector<std::string> ready_lines; // 已序列化带换行的 JSON-RPC 响应文本
        std::function<void()> wake;
    };

    struct NoticeBatch {
        std::vector<std::string> lines; // 已序列化带换行的通知文本（零二次 parse/dump）
        std::uint64_t target_cursor = 0;
        bool has_items = false;
    };

    // JSON-RPC 2.0 dispatcher for one Agency Session. Transport is deliberately
    // separate: the same handler serves stdio, Unix sockets, and in-process
    // developer tests.
    class Protocol {
    public:
        explicit Protocol(World &world, std::string session_id = "s-1",
                          Grant grant = {});
        ~Protocol();

        // Returns the JSON-RPC response object, or an empty object for a
        // notification (a request without an id).
        Json handle(const Json &request);

        // Notifications queued since observe.subscribe, intended for the
        // transport to write after the current response.
        std::vector<Json> take_notifications();
        // R11 AG-02/AG-03：先 peek 生成通知（不推进游标），由 transport 真正放入出站队列成功后调 commit 推进。
        NoticeBatch peek_notifications() const;
        void commit_notifications(const NoticeBatch &batch);
        std::uint64_t cursor() const { return cursor_; }
        void service_leases_tick();
        int service_leases_tick_ms();

        std::shared_ptr<AsyncMailbox> async_mailbox() const {
            return async_mailbox_;
        }
        std::vector<std::string> take_async_response_texts();

        // Transports that can write pre-serialized JSON text enable this.
        // observe.snapshot then puts the complete JSON-RPC response text
        // into take_raw_response() (and handle() returns a null Json) so the
        // 1 MB snapshot does not have to be copied as a tree and re-dumped
        // on every poll.
        void enable_raw_snapshot() {
            raw_snapshot_enabled_ = true;
        }
        std::string take_raw_response();

        bool subscribed() const {
            return subscribed_;
        }
        bool closed() const {
            return closed_;
        }
        const std::string &profile() const {
            return profile_;
        }
        std::uint32_t capabilities() const {
            return capabilities_;
        }

    private:
        Json error(const Json &id, int code, std::string_view message,
                   Json data = Json()) const;
        Json result(const Json &id, Json value) const;
        bool allowed(std::uint32_t capability) const;
        Json capability_list() const;
        Json denied(const Json &id, std::uint32_t capability = 0) const;
        Json make_action_error(const Json &id, const std::string &reason,
                               const std::string &failure,
                               const std::string &kind,
                               const std::string &name,
                               const std::string &action = {}) const;
        Json lease_error(const Json &id, const std::string &reason,
                         const std::string &message) const;
        Json build_write_result(const Json &id, Json result_obj,
                                std::uint64_t base_seq, bool include_visual_flag,
                                const Json &include_params = Json()) const;

        struct IdemEntry {
            std::string key;
            Json payload;
            std::chrono::steady_clock::time_point created;
        };
        std::list<IdemEntry> idem_lru_;
        std::unordered_map<std::string, std::list<IdemEntry>::iterator> idem_map_;
        static constexpr std::size_t kIdemCapacity = 1024;
        static constexpr auto kIdemTtl = std::chrono::seconds(60);

        bool idem_lookup(const std::string &key, Json &out_payload);
        void idem_store(const std::string &key, const Json &payload);
        std::uint64_t lease_listener_id_ = 0;
        std::shared_ptr<World::LeaseRevokeFn> lease_revoke_cb_;
        std::string current_method_;
        bool sub_full_node_ = false;

        World &world_;
        std::string session_id_;
        Grant grant_;
        std::string profile_;
        std::uint32_t capabilities_ = 0;
        std::uint64_t cursor_ = 0;
        bool initialized_ = false;
        bool subscribed_ = false;
        bool closed_ = false;
        std::string my_lease_token_;
        Json sub_include_;
        bool sub_diff_ = false;
        std::shared_ptr<AsyncMailbox> async_mailbox_ =
            std::make_shared<AsyncMailbox>();
        bool raw_snapshot_enabled_ = false;
        std::string raw_response_;
    };

} // namespace libliui::agency
