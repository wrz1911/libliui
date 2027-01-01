#pragma once

#include "rpc_messages.hpp"
#include "jing_app_state.hpp"
#include "agent.hpp"
#include "libliui/unix/unix.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include <sys/types.h>

namespace jing::app {

// RemoteSessionLink：通过 `ssh -T HOST libliui_jing --mode rpc`（或本地
// `--mode rpc --serve` 中继）的子进程 stdin/stdout 与远端景实例通信的客户端连接类。
// 每个请求分配递增 `id`，reader 线程解析 JSONL，将 `response` 按 id 分发给阻塞请求者
// 或异步回调，其余事件帧原样回调给宿主；断链仅通知一次 `link_closed`。
class RemoteSessionLink {
public:
    using EventCallback = std::function<void(nlohmann::json)>;

    RemoteSessionLink() = default;
    RemoteSessionLink(const RemoteSessionLink &) = delete;
    RemoteSessionLink &operator=(const RemoteSessionLink &) = delete;
    ~RemoteSessionLink();

    void set_event_callback(EventCallback callback);
    bool start(const std::string &host, std::string &error);
    bool start_local(std::string &error);
    bool spawn(const std::vector<std::string> &argv, std::string &error);
    void stop();
    bool send(const nlohmann::json &command);
    std::optional<nlohmann::json> request(nlohmann::json command,
                                          int timeout_ms = 15000);
    long long send_async(nlohmann::json command);

private:
    void reader_loop();
    void writer_loop();
    bool enqueue_line(std::string line);
    void report_link_closed();

    static constexpr int kSendTimeoutMs = 5000;
    pid_t pid_ = -1;
    std::atomic<int> write_fd_{-1};
    std::atomic<int> read_fd_{-1};
    std::thread reader_;
    std::thread writer_;
    std::mutex write_queue_mu_;
    std::condition_variable write_cv_;
    std::deque<std::string> write_queue_;
    bool writer_stop_ = false;
    EventCallback callback_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> closed_reported_{false};
    std::atomic<bool> read_eof_{false};
    std::mutex write_mutex_;
    std::mutex pending_mutex_;
    std::condition_variable pending_cv_;
    std::map<long long, nlohmann::json> responses_;
    std::set<long long> async_ids_;
    std::atomic<long long> request_id_{0};
};

// SSH 本地端口/UDS 转发隧道子进程 RAII（ssh -N -L socket:remote_socket）。
class SshTunnel {
public:
    SshTunnel() = default;
    ~SshTunnel();
    SshTunnel(const SshTunnel &) = delete;
    SshTunnel &operator=(const SshTunnel &) = delete;

    std::string ensure(const RemoteHostConfig &host);
    void stop();

private:
    std::string socket_path_;
    static bool probe(const std::string &socket);
    pid_t pid_ = -1;
};

jing::ShellRunner make_remote_shell_runner(std::string unix_socket);
jing::ExecHostInfo resolve_exec_host(
    const std::optional<libliui::native::ServiceClient> &unix_client);

} // namespace jing::app
