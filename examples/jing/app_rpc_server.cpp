#include "app_rpc_server.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace jing::rpcserver {

JingRpcHub::JingRpcHub() : hub_(std::make_shared<RpcServerHub>()) {}

JingRpcHub::~JingRpcHub() {
    if (accept_thread_.joinable()) {
        accept_thread_.detach();
    }
}

std::string JingRpcHub::label_for_client(int id) {
        if (id <= 26) {
            return std::string(1, static_cast<char>('A' + id - 1));
        }
        return "C" + std::to_string(id);
    }

std::shared_ptr<RpcClientConn> JingRpcHub::create_primary_client() {
    auto conn = std::make_shared<RpcClientConn>();
    conn->read_fd = STDIN_FILENO;
    conn->write_fd = STDOUT_FILENO;
    conn->id = 1;
    conn->label = "A";
    conn->generation = 1;
    {
        int wake[2] = {-1, -1};
        if (::pipe2(wake, O_CLOEXEC | O_NONBLOCK) == 0) {
            conn->wake_read_fd = wake[0];
            conn->wake_write_fd = wake[1];
        }
    }
    {
        std::lock_guard lock(hub_->mutex);
        hub_->clients.push_back(conn);
        hub_->next_id = 2;
        hub_->next_generation = 2;
    }
    primary_ = conn;
    return conn;
}

void JingRpcHub::start_client_threads(
    const std::shared_ptr<RpcClientConn> &conn) {
    spawn_client_reader(conn);
    spawn_client_writer(conn);
}

void JingRpcHub::report_client_closed(
    const std::shared_ptr<RpcClientConn> &conn, bool damaged) {
    const auto hub = hub_;

        if (!conn) {
            return;
        }
        if (damaged) {
            conn->damaged.store(true);
        }
        if (conn->close_reported.exchange(true)) {
            return;
        }
        conn->alive.store(false);
        {
            std::lock_guard lock(hub->mutex);
            RpcClientEvent closed;
            closed.client = conn;
            closed.closed = true;
            closed.damaged = damaged;
            hub->events.push_back(std::move(closed));
        }
        hub->cv.notify_all();
    }

void JingRpcHub::enqueue_line(
    const std::shared_ptr<RpcClientConn> &conn,
    std::shared_ptr<const std::string> line, bool droppable) {
    const auto report_client_closed =
        [this](const std::shared_ptr<RpcClientConn> &c, bool d) {
            this->report_client_closed(c, d);
        };

    if (!conn || !line || !conn->alive.load()) {
        return;
    }
    bool overflow = false;
    const std::size_t bytes = line->size();
    {
        std::lock_guard lock(conn->write_mutex);
        if (conn->writer_closing) {
            return;
        }
        if (conn->queued_bytes + bytes > kMaxClientQueueBytes ||
            conn->write_queue.size() >= kMaxClientQueueLines) {
            if (droppable) {
                // NT-08：队列满时优先合并队尾同类相邻 delta 文本，绝不挖洞丢字；
                // 新建 shared_ptr 替换队尾（不原地改广播共享字符串）。
                if (!conn->write_queue.empty()) {
                    const auto back_line = conn->write_queue.back();
                    try {
                        const nlohmann::json new_j = nlohmann::json::parse(*line);
                        const nlohmann::json back_j =
                            nlohmann::json::parse(*back_line);
                        if (is_droppable_payload(new_j) &&
                            is_droppable_payload(back_j) &&
                            new_j.value("event", std::string{}) ==
                                back_j.value("event", std::string{}) &&
                            new_j.contains("text") &&
                            new_j["text"].is_string() &&
                            back_j.contains("text") &&
                            back_j["text"].is_string()) {
                            nlohmann::json merged = back_j;
                            merged["text"] =
                                back_j["text"].get<std::string>() +
                                new_j["text"].get<std::string>();
                            auto merged_line = make_line(merged);
                            const std::size_t new_total =
                                conn->queued_bytes - back_line->size() +
                                merged_line->size();
                            if (new_total <= kMaxClientQueueBytes) {
                                conn->queued_bytes = new_total;
                                conn->write_queue.back() =
                                    std::move(merged_line);
                                conn->write_cv.notify_one();
                                return;
                            }
                        }
                    } catch (...) {
                    }
                }
                conn->dropped.fetch_add(1);
                return;
            }
            overflow = true;
        } else {
            conn->queued_bytes += bytes;
            conn->write_queue.push_back(std::move(line));
        }
    }
    if (overflow) {
        // 关键消息（response/state/approval/非 delta 事件）也放不下：
        // 这个客户端已经落后到无法追回，判死并走正常清理流程。
        report_client_closed(conn, true);
        return;
    }
    conn->write_cv.notify_one();
}

bool JingRpcHub::is_droppable_payload(const nlohmann::json &value) {
        if (value.value("type", std::string()) != "event") {
            return false;
        }
        const std::string name = value.value("event", std::string());
        return name == "assistant_delta" || name == "reasoning_delta" ||
               name == "tool_call_delta";
    }

std::shared_ptr<const std::string> JingRpcHub::make_line(
    const nlohmann::json &value) {
    return std::make_shared<const std::string>(
        value.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) +
        "\n");
}

void JingRpcHub::emit_to(const std::shared_ptr<RpcClientConn> &client,
                         const nlohmann::json &value) {
        if (!client) {
            return;
        }
        enqueue_line(client, make_line(value),
                     is_droppable_payload(value));
    }

void JingRpcHub::broadcast(const nlohmann::json &value) {
    const auto hub = hub_;

    // 广播：所有客户端共享同一份已编码的行缓冲（shared_ptr），
    // 每个客户端队列只加一个引用，不再各拷贝一份大字符串。
    auto line = make_line(value);
    const bool droppable = is_droppable_payload(value);
    std::vector<std::shared_ptr<RpcClientConn>> snapshot;
    {
        std::lock_guard lock(hub->mutex);
        snapshot = hub->clients;
    }
    for (const auto &client : snapshot) {
        if (client) {
            enqueue_line(client, line, droppable);
        }
    }
}

void JingRpcHub::spawn_client_reader(
    const std::shared_ptr<RpcClientConn> &conn) {
    const auto hub = hub_;
    const auto report_client_closed =
        [this](const std::shared_ptr<RpcClientConn> &c, bool d) {
            this->report_client_closed(c, d);
        };

    conn->reader_thread =
        std::thread([hub, conn, report_client_closed]() {
            std::string buffer;
            char chunk[8192];
            bool overflow = false;
            for (;;) {
                // The fd may be non-blocking (shared with the writer):
                // wait for readability first and tolerate EAGAIN instead
                // of mistaking it for a closed connection. The wake pipe
                // lets retire_client stop a reader blocked on stdin/a
                // pipe (close()/shutdown() cannot interrupt poll()).
                pollfd pfds[2] = {{conn->read_fd, POLLIN, 0},
                                  {conn->wake_read_fd, POLLIN, 0}};
                const int ready = ::poll(pfds, 2, -1);
                if (ready < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    break;
                }
                if (pfds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
                    break;
                }
                if (pfds[0].revents & (POLLERR | POLLNVAL)) {
                    break;
                }
                if (!(pfds[0].revents & (POLLIN | POLLHUP))) {
                    continue;
                }
                const ssize_t n =
                    ::read(conn->read_fd, chunk, sizeof(chunk));
                if (n > 0) {
                    buffer.append(chunk, static_cast<std::size_t>(n));
                    std::size_t position = 0;
                    while ((position = buffer.find('\n')) !=
                           std::string::npos) {
                        if (position > kMaxRpcLineBytes) {
                            overflow = true;
                            break;
                        }
                        std::string line =
                            buffer.substr(0, position);
                        buffer.erase(0, position + 1);
                        if (!line.empty() && line.back() == '\r') {
                            line.pop_back();
                        }
                        {
                            std::lock_guard lock(hub->mutex);
                            if (hub->events.size() >= kMaxHubEvents) {
                                // 主循环处理不过来 + 客户端狂发命令：
                                // 断开这条连接而不是无限堆事件。
                                overflow = true;
                                break;
                            }
                            hub->events.push_back(RpcClientEvent{
                                conn, std::move(line), false, false,
                                false});
                        }
                        hub->cv.notify_all();
                    }
                    if (overflow) {
                        break;
                    }
                    if (buffer.size() > kMaxRpcLineBytes) {
                        // 一行没有换行就超限：直接断开该客户端，避免
                        // 无界缓冲撑爆 server。
                        overflow = true;
                        break;
                    }
                    continue;
                }
                if (n < 0 && (errno == EINTR || errno == EAGAIN ||
                              errno == EWOULDBLOCK)) {
                    continue;
                }
                break;
            }
            if (!overflow && !buffer.empty()) {
                bool queue_full = false;
                {
                    std::lock_guard lock(hub->mutex);
                    if (hub->events.size() >= kMaxHubEvents) {
                        queue_full = true;
                    } else {
                        hub->events.push_back(RpcClientEvent{
                            conn, std::move(buffer), false, false,
                            false});
                    }
                }
                if (queue_full) {
                    overflow = true;
                } else {
                    hub->cv.notify_all();
                }
            }
            report_client_closed(conn, overflow);
        });
}

void JingRpcHub::spawn_client_writer(
    const std::shared_ptr<RpcClientConn> &conn) {
    const auto report_client_closed =
        [this](const std::shared_ptr<RpcClientConn> &c, bool d) {
            this->report_client_closed(c, d);
        };

    conn->writer_thread =
        std::thread([report_client_closed, conn]() {
            const int fd = conn->write_fd;
            if (fd >= 0) {
                const int flags = ::fcntl(fd, F_GETFL, 0);
                if (flags >= 0) {
                    // Non-blocking so a full socket buffer turns into
                    // EAGAIN (poll + timeout) instead of a blocking
                    // write that could never be interrupted.
                    (void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
                }
            }
            const auto write_line = [&conn](int target,
                                            const std::string &text)
                -> bool {
                std::size_t offset = 0;
                while (offset < text.size()) {
                    pollfd pfd{};
                    pfd.fd = target;
                    pfd.events = POLLOUT;
                    const int ready = ::poll(
                        &pfd, 1, conn->write_timeout_ms.load());
                    if (ready == 0) {
                        return false;
                    }
                    if (ready < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        return false;
                    }
                    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                        return false;
                    }
                    const ssize_t n =
                        ::write(target, text.data() + offset,
                                text.size() - offset);
                    if (n > 0) {
                        offset += static_cast<std::size_t>(n);
                        continue;
                    }
                    if (n < 0 && (errno == EINTR || errno == EAGAIN ||
                                  errno == EWOULDBLOCK)) {
                        continue;
                    }
                    return false;
                }
                return true;
            };
            bool failed = false;
            for (;;) {
                std::string batch;
                {
                    std::unique_lock lock(conn->write_mutex);
                    conn->write_cv.wait(lock, [&] {
                        return conn->writer_closing ||
                               !conn->write_queue.empty();
                    });
                    if (conn->write_queue.empty() &&
                        conn->writer_closing) {
                        break;
                    }
                    std::size_t popped = 0;
                    while (!conn->write_queue.empty() && popped < 64) {
                        auto item = std::move(conn->write_queue.front());
                        conn->write_queue.pop_front();
                        if (item && !item->empty()) {
                            batch.append(*item);
                            conn->queued_bytes -= item->size();
                            ++popped;
                            if (batch.size() >= 256 * 1024) {
                                break;
                            }
                        }
                    }
                }
                if (batch.empty()) {
                    continue;
                }
                // NT-08：批量拼接一次写出（内部自带短写/EAGAIN 循环），减少逐行 syscall。
                if (!write_line(conn->write_fd, batch)) {
                    failed = true;
                    break;
                }
            }
            if (failed) {
                const int failed_fd = conn->write_fd;
                if (failed_fd > STDERR_FILENO) {
                    (void)::shutdown(failed_fd, SHUT_RDWR);
                }
                report_client_closed(conn, true);
            }
        });
}

void JingRpcHub::accept_loop(int listen_fd) {
    std::size_t max_clients = 64;
    if (const char *env_max = std::getenv("JING_RPC_MAX_CLIENTS")) {
        const long parsed = std::strtol(env_max, nullptr, 10);
        if (parsed >= 1 && parsed <= 4096) {
            max_clients = static_cast<std::size_t>(parsed);
        }
    }
    const auto hub = hub_;
    auto label_for_client = [](int id) -> std::string {
        return JingRpcHub::label_for_client(id);
    };
    auto spawn_client_reader = [this](
                                  const std::shared_ptr<RpcClientConn> &c) {
        this->spawn_client_reader(c);
    };
    auto spawn_client_writer = [this](
                                  const std::shared_ptr<RpcClientConn> &c) {
        this->spawn_client_writer(c);
    };

        for (;;) {
            const int fd =
                ::accept4(listen_fd, nullptr, nullptr, SOCK_CLOEXEC);
            if (fd < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            ucred credentials{};
            socklen_t length = sizeof(credentials);
            if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED,
                             &credentials, &length) != 0 ||
                credentials.uid != ::geteuid()) {
                ::close(fd);
                continue;
            }
            auto conn = std::make_shared<RpcClientConn>();
            conn->read_fd = fd;
            conn->write_fd = fd;
            {
                int wake[2] = {-1, -1};
                if (::pipe2(wake, O_CLOEXEC | O_NONBLOCK) == 0) {
                    conn->wake_read_fd = wake[0];
                    conn->wake_write_fd = wake[1];
                }
            }
            bool rejected_full = false;
            {
                std::lock_guard lock(hub->mutex);
                if (hub->clients.size() >= max_clients) {
                    rejected_full = true;
                } else {
                    // 复用已离开客户端的编号，避免重连次数多了标签一路
                    // 涨到 C27；没有空闲编号时才取下一个。
                    int new_id = 0;
                    if (!hub->free_ids.empty()) {
                        const auto smallest = std::min_element(
                            hub->free_ids.begin(), hub->free_ids.end());
                        new_id = *smallest;
                        hub->free_ids.erase(smallest);
                    } else {
                        new_id = hub->next_id++;
                    }
                    conn->id = new_id;
                    conn->label = label_for_client(new_id);
                    conn->generation = hub->next_generation++;
                    hub->clients.push_back(conn);
                }
            }
            if (rejected_full) {
                // 尚未启动 reader/writer 线程，也无其它引用持有 conn/fd，直接关 fd 防资源耗尽。
                if (conn->wake_read_fd >= 0) {
                    ::close(conn->wake_read_fd);
                }
                if (conn->wake_write_fd >= 0) {
                    ::close(conn->wake_write_fd);
                }
                ::close(fd);
                continue;
            }
            spawn_client_reader(conn);
            spawn_client_writer(conn);
            {
                std::lock_guard lock(hub->mutex);
                RpcClientEvent connected;
                connected.connected = true;
                connected.client = conn;
                hub->events.push_back(std::move(connected));
                RpcClientEvent wake;
                wake.wake = true;
                hub->events.push_back(std::move(wake));
            }
            hub->cv.notify_all();
        }
    }

void JingRpcHub::start_accept(int listen_fd) {
    accept_thread_ = std::thread(&JingRpcHub::accept_loop, this, listen_fd);
}

void JingRpcHub::join_accept() {
    if (accept_thread_.joinable()) {
        accept_thread_.join();
    }
}

void JingRpcHub::retire_client(
    const std::shared_ptr<RpcClientConn> &conn, bool drain_writes) {
    const auto hub = hub_;
    const auto &primary_client = primary_;

    if (!conn) {
        return;
    }
    conn->alive.store(false);
    conn->close_reported.store(true);
    {
        std::lock_guard lock(hub->mutex);
        auto &list = hub->clients;
        list.erase(std::remove(list.begin(), list.end(), conn),
                   list.end());
        if (conn->id > 0 &&
            std::find(hub->free_ids.begin(), hub->free_ids.end(),
                      conn->id) == hub->free_ids.end()) {
            hub->free_ids.push_back(conn->id);
        }
    }
    if (conn->wake_write_fd >= 0) {
        const char byte = 'w';
        (void)::write(conn->wake_write_fd, &byte, 1);
    }
    if (!drain_writes && conn != primary_client &&
        conn->write_fd > STDERR_FILENO) {
        // 叫醒可能阻塞在 poll 里的 writer；对端已经没了，队列丢弃。
        (void)::shutdown(conn->write_fd, SHUT_RDWR);
    }
    if (drain_writes) {
        // shutdown 的排空只给很短的写超时：对端不读的时候不能把
        // 主循环 join 卡 30 秒（响应一般只有几百字节，正常瞬间写完）。
        conn->write_timeout_ms.store(kClientDrainTimeoutMs);
    }
    {
        std::lock_guard lock(conn->write_mutex);
        if (!drain_writes) {
            conn->write_queue.clear();
            conn->queued_bytes = 0;
        }
        conn->writer_closing = true;
    }
    conn->write_cv.notify_all();
    if (conn->reader_thread.joinable() &&
        conn->reader_thread.get_id() != std::this_thread::get_id()) {
        conn->reader_thread.join();
    }
    if (conn->writer_thread.joinable() &&
        conn->writer_thread.get_id() != std::this_thread::get_id()) {
        conn->writer_thread.join();
    }
    if (conn->wake_read_fd >= 0) {
        (void)::close(conn->wake_read_fd);
        conn->wake_read_fd = -1;
    }
    if (conn->wake_write_fd >= 0) {
        (void)::close(conn->wake_write_fd);
        conn->wake_write_fd = -1;
    }
    if (conn != primary_client) {
        if (conn->write_fd > STDERR_FILENO) {
            (void)::close(conn->write_fd);
        }
        conn->write_fd = -1;
        conn->read_fd = -1;
    }
}

} // namespace jing::rpcserver
