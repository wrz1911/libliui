#pragma once

// 景多客户端 RPC 服务端 Hub（ARCH-1 第一批 / ARCH-8 目标 2 协同落地）。
// 从 main.cpp 的 run_rpc_mode 原样抽出的多客户端连接表、writer/reader 线程、
// 有界写队列背压、SO_PEERCRED 同 uid 接入校验与连接退役清理逻辑（独立翻译单元，
// 应用层内部接口，不改任何网络并发行为与公共 C ABI）。

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

namespace jing::rpcserver {

inline constexpr std::size_t kMaxClientQueueBytes = 8u * 1024u * 1024u;
inline constexpr std::size_t kMaxClientQueueLines = 4096;
inline constexpr int kClientWriteTimeoutMs = 30000;
inline constexpr std::size_t kMaxRpcLineBytes = 4u * 1024u * 1024u;
inline constexpr std::size_t kMaxHubEvents = 4096;
inline constexpr int kClientDrainTimeoutMs = 1500;

struct RpcClientConn {
    int read_fd = -1;
    int write_fd = -1;
    int id = 0;
    // Never reused: identity for the session-lock owner (ids/labels are
    // recycled when a client leaves).
    std::uint64_t generation = 0;
    std::string label;
    // 本连接独立的视图会话 id（仅主循环线程读写）：非空时省略 session_id 的读操作回退到它，
    // 不再随其它客户端 session.open 漂移；空表示未初始化（回退初始默认视图）。
    std::string viewing_sid;
    std::atomic<bool> alive{true};
    std::mutex write_mutex;
    std::condition_variable write_cv;
    std::deque<std::shared_ptr<const std::string>> write_queue;
    std::size_t queued_bytes = 0;
    bool writer_closing = false;
    std::atomic<int> write_timeout_ms{kClientWriteTimeoutMs};
    std::atomic<bool> close_reported{false};
    std::atomic<bool> damaged{false};
    std::atomic<std::uint64_t> dropped{0};
    int wake_read_fd = -1;
    int wake_write_fd = -1;
    std::thread reader_thread;
    std::thread writer_thread;
};

struct RpcClientEvent {
    std::shared_ptr<RpcClientConn> client;
    std::string line;
    bool closed = false;
    bool wake = false;
    bool damaged = false;
    // A newly accepted client: replay any pending approval/question
    // request so a window that joined mid-turn still gets the modal.
    bool connected = false;
    // A job to run on the main loop thread (used by background threads
    // such as host.select / session.export to post their completion).
    std::function<void()> task;
};

struct RpcServerHub {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<RpcClientEvent> events;
    std::vector<std::shared_ptr<RpcClientConn>> clients;
    std::vector<int> free_ids;
    int next_id = 1;
    std::uint64_t next_generation = 1;
};

class JingRpcHub {
public:
    JingRpcHub();
    ~JingRpcHub();

    std::shared_ptr<RpcServerHub> state() const { return hub_; }

    static std::string label_for_client(int id);
    std::shared_ptr<RpcClientConn> create_primary_client();
    void start_client_threads(const std::shared_ptr<RpcClientConn> &conn);
    void start_accept(int listen_fd);
    void join_accept();

    void emit_to(const std::shared_ptr<RpcClientConn> &client,
                 const nlohmann::json &value);
    void broadcast(const nlohmann::json &value);
    void retire_client(const std::shared_ptr<RpcClientConn> &conn,
                       bool drain_writes);

    void report_client_closed(const std::shared_ptr<RpcClientConn> &conn,
                              bool damaged);
    void enqueue_line(const std::shared_ptr<RpcClientConn> &conn,
                      std::shared_ptr<const std::string> line, bool droppable);
    void spawn_client_reader(const std::shared_ptr<RpcClientConn> &conn);
    void spawn_client_writer(const std::shared_ptr<RpcClientConn> &conn);

private:
    static bool is_droppable_payload(const nlohmann::json &value);
    static std::shared_ptr<const std::string> make_line(
        const nlohmann::json &value);
    void accept_loop(int listen_fd);

    std::shared_ptr<RpcServerHub> hub_;
    std::shared_ptr<RpcClientConn> primary_;
    std::thread accept_thread_;
};

} // namespace jing::rpcserver
