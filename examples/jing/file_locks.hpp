#pragma once
// 跨进程 flock RAII（进程内按路径引用计数共享同一已加锁 fd，避免同进程不同 open 的 OFD 互斥自死锁；
// 跨进程各自独立 open 文件描述经 flock(LOCK_EX|LOCK_NB) 互斥。fd 带 O_CLOEXEC 防泄漏给子进程）。
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

namespace jing::detail {

struct FlockState {
    int fd = -1;
    pid_t owner_pid = 0;
    std::string path;
    ~FlockState() {
        if (fd >= 0) {
            (void)::close(fd);
        }
    }
};

class FlockGuard {
public:
    FlockGuard() = default;
    FlockGuard(const std::filesystem::path &lock_path, int timeout_ms = 15000,
               bool *acquired_out = nullptr) {
        if (acquired_out != nullptr) *acquired_out = false;
        if (lock_path.empty()) return;
        const std::string key =
            std::filesystem::absolute(lock_path).lexically_normal().string();
        std::shared_ptr<FlockState> state;
        {
            std::lock_guard<std::mutex> lk(registry_mutex());
            auto &weak = registry()[key];
            if (auto existing = weak.lock(); existing && existing->owner_pid == ::getpid()) {
                // 同进程已持有该锁：复用同一 fd（flock 以 open file description 为单位），直接共享不阻塞。
                state = std::move(existing);
            }
        }
        if (state) {
            shared_ = std::move(state);
            if (acquired_out != nullptr) *acquired_out = true;
            return;
        }

        std::error_code ec;
        if (!lock_path.parent_path().empty()) {
            std::filesystem::create_directories(lock_path.parent_path(), ec);
        }
        const int fd = ::open(key.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        if (fd < 0) return;
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms < 0 ? 0 : timeout_ms);
        bool locked = false;
        for (;;) {
            if (::flock(fd, LOCK_EX | LOCK_NB) == 0) {
                locked = true;
                break;
            }
            const int err = errno;
            if (err != EWOULDBLOCK && err != EAGAIN && err != EINTR) break;
            if (timeout_ms == 0 || std::chrono::steady_clock::now() >= deadline) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (!locked) {
            (void)::close(fd);
            return;
        }
        auto fresh = std::make_shared<FlockState>();
        fresh->fd = fd;
        fresh->owner_pid = ::getpid();
        fresh->path = key;
        {
            std::lock_guard<std::mutex> lk(registry_mutex());
            auto &slot = registry()[key];
            if (auto existing = slot.lock(); existing && existing->owner_pid == ::getpid()) {
                // 极罕见并发同进程同时抢到：复用先注册的并释放多余的（注意 flock 同文件独立 OFD 都锁定的情况：
                // 后 open 的 fd 在 LOCK_EX|LOCK_NB 下若锁已被占用不会成功，所以这里不会发生冲突）
                state = existing;
            } else {
                slot = fresh;
                state = fresh;
            }
        }
        shared_ = std::move(state);
        if (acquired_out != nullptr) *acquired_out = (shared_ != nullptr);
    }

    explicit operator bool() const noexcept { return shared_ != nullptr; }
    void reset() { shared_.reset(); }

private:
    std::shared_ptr<FlockState> shared_;
    static std::mutex &registry_mutex() {
        static std::mutex m;
        return m;
    }
    static std::map<std::string, std::weak_ptr<FlockState>> &registry() {
        static std::map<std::string, std::weak_ptr<FlockState>> m;
        return m;
    }
};

inline std::filesystem::path git_repo_flock_path(const std::filesystem::path &repo) {
    return repo.parent_path() / (repo.filename().string() + ".lock");
}

// 全局 blob 移动互斥锁：冷归档/thaw 的 hot<->cold blob 搬移与状态一致性快照互斥，保证同一时刻引用不悬空。
inline std::mutex &blob_move_mutex() {
    static std::mutex m;
    return m;
}

} // namespace jing::detail
