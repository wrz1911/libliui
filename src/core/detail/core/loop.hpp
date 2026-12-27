#pragma once

#include <sys/epoll.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

struct sd_event;
struct sd_event_source;

namespace libliui {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// Single-threaded sd-event loop. Everything except post()/quit() must run on
// the loop thread. This is the internal Linux runtime used by the Wayland and
// graphics layers; the public C ABI owns a higher-level application object.
class Loop {
public:
    using FdHandler = std::function<void(uint32_t events)>;
    using TimerId = std::uint64_t;

    Loop();
    ~Loop();
    Loop(const Loop &) = delete;
    Loop &operator=(const Loop &) = delete;

    void watch(int fd, uint32_t events, FdHandler handler);
    [[nodiscard]] bool has_watch(int fd) const;
    [[nodiscard]] bool add_watch(int fd, uint32_t events, FdHandler handler);
    void modify_watch(int fd, uint32_t events);
    void unwatch(int fd);

    TimerId at(Clock::time_point when, std::function<void()> fn);
    TimerId after(Clock::duration delay, std::function<void()> fn) {
        return at(Clock::now() + delay, std::move(fn));
    }
    void cancel(TimerId id);

    void post(std::function<void()> fn);
    void defer(std::function<void()> fn);

    // Wayland needs the canonical prepare_read -> wait -> read/cancel sequence.
    // before() runs immediately before sd_event_wait(); after() runs immediately
    // afterwards, before any sd_event source is dispatched.
    struct PollHook {
        int fd = -1;
        std::function<void()> before;
        std::function<void(bool readable)> after;
    };
    void set_poll_hook(PollHook hook);
    void set_poll_hook_write(bool want_write);

    // Internal: attach other sd-event users (for example sd-bus) to this loop.
    sd_event *native_handle() const noexcept {
        return event_;
    }

    void run();
    void quit();

private:
    struct Watch;
    struct Timer;

    static int on_wakeup(sd_event_source *, int fd, uint32_t events, void *userdata);
    static int on_io(sd_event_source *, int fd, uint32_t events, void *userdata);
    static int on_timer(sd_event_source *, std::uint64_t usec, void *userdata);
    static int on_poll_hook(sd_event_source *, int fd, uint32_t events, void *userdata);

    void drain_wakeup();
    void process_posts();
    void process_deferred();
    void install_poll_hook();
    void remove_poll_hook();

    sd_event *event_ = nullptr;
    int wake_fd_ = -1;
    sd_event_source *wake_source_ = nullptr;
    std::mutex post_mutex_;
    std::deque<std::function<void()>> posts_;
    std::vector<std::function<void()>> deferred_;
    std::unordered_map<int, std::unique_ptr<Watch>> watches_;
    std::unordered_map<TimerId, std::unique_ptr<Timer>> timers_;
    TimerId next_timer_ = 1;
    PollHook hook_;
    sd_event_source *hook_source_ = nullptr;
    bool hook_write_ = false;
    std::atomic<bool> quit_requested_{false};
};

} // namespace libliui
