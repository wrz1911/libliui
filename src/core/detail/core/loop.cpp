#include "core/loop.hpp"

#include <poll.h>
#include <sys/eventfd.h>
#include <systemd/sd-event.h>
#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <system_error>
#include <utility>

#include <libliui/core/log.hpp>

namespace libliui {

struct Loop::Watch {
    sd_event_source *source = nullptr;
    FdHandler handler;
};

struct Loop::Timer {
    Loop *loop = nullptr;
    TimerId id = 0;
    sd_event_source *source = nullptr;
    std::function<void()> fn;
};

namespace {

std::uint64_t read_wakeup_or_eagain(int fd) noexcept {
    constexpr std::uint64_t zero = 0;
    (void)zero;
    for (;;) {
        std::uint64_t value = 0;
        const ssize_t n = ::read(fd, &value, sizeof(value));
        if (n == static_cast<ssize_t>(sizeof(value))) {
            return value;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return 0;
    }
}

} // namespace

Loop::Loop() {
    const int rc = sd_event_new(&event_);
    if (rc < 0) {
        event_ = nullptr;
        throw std::system_error(-rc, std::generic_category(), "libliui: sd_event_new");
    }

    wake_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wake_fd_ < 0) {
        const int error = errno;
        sd_event_unref(event_);
        event_ = nullptr;
        throw std::system_error(error, std::generic_category(), "libliui: eventfd");
    }

    const int add_rc = sd_event_add_io(event_, &wake_source_, wake_fd_, EPOLLIN, on_wakeup, this);
    if (add_rc < 0) {
        ::close(wake_fd_);
        wake_fd_ = -1;
        sd_event_unref(event_);
        event_ = nullptr;
        throw std::system_error(-add_rc, std::generic_category(), "libliui: sd_event_add_io (wakeup)");
    }
}

Loop::~Loop() {
    // The public/graphics layers must remove their hooks and watches before
    // the loop dies. Clean up any remaining references here so a destructor
    // during teardown does not leave sd-event sources dangling.
    remove_poll_hook();
    for (auto &[fd, watch] : watches_) {
        if (watch->source != nullptr) {
            sd_event_source_unref(watch->source);
            watch->source = nullptr;
        }
    }
    watches_.clear();
    for (auto &[id, timer] : timers_) {
        if (timer->source != nullptr) {
            sd_event_source_unref(timer->source);
            timer->source = nullptr;
        }
    }
    timers_.clear();
    if (wake_source_ != nullptr) {
        sd_event_source_unref(wake_source_);
        wake_source_ = nullptr;
    }
    if (wake_fd_ >= 0) {
        ::close(wake_fd_);
        wake_fd_ = -1;
    }
    if (event_ != nullptr) {
        sd_event_unref(event_);
        event_ = nullptr;
    }
}

void Loop::watch(int fd, uint32_t events, FdHandler handler) {
    if (fd < 0 || !handler) {
        log::error("libliui: watch called with invalid fd or empty handler");
        return;
    }
    unwatch(fd);
    (void)add_watch(fd, events, std::move(handler));
}

bool Loop::has_watch(int fd) const {
    return watches_.find(fd) != watches_.end();
}

bool Loop::add_watch(int fd, uint32_t events, FdHandler handler) {
    if (fd < 0 || !handler) {
        log::error("libliui: add_watch called with invalid fd or empty handler");
        return false;
    }
    if (watches_.find(fd) != watches_.end()) {
        log::error("libliui: add_watch for already watched fd {}", fd);
        return false;
    }
    auto watch = std::make_unique<Watch>();
    watch->handler = std::move(handler);
    const int rc = sd_event_add_io(event_, &watch->source, fd, events, on_io, this);
    if (rc < 0) {
        log::error("libliui: sd_event_add_io(fd={}) failed: {}", fd, -rc);
        return false;
    }
    watches_.emplace(fd, std::move(watch));
    return true;
}

void Loop::modify_watch(int fd, uint32_t events) {
    const auto it = watches_.find(fd);
    if (it == watches_.end()) {
        log::error("libliui: modify_watch for unknown fd {}", fd);
        return;
    }
    const int rc = sd_event_source_set_io_events(it->second->source, events);
    if (rc < 0) {
        log::error("libliui: sd_event_source_set_io_events(fd={}) failed: {}", fd, -rc);
    }
}

void Loop::unwatch(int fd) {
    const auto it = watches_.find(fd);
    if (it == watches_.end()) {
        return;
    }
    if (it->second->source != nullptr) {
        sd_event_source_unref(it->second->source);
        it->second->source = nullptr;
    }
    watches_.erase(it);
}

Loop::TimerId Loop::at(Clock::time_point when, std::function<void()> fn) {
    const Clock::time_point now = Clock::now();
    const auto delta = when > now ? when - now : Clock::duration::zero();

    std::uint64_t event_now = 0;
    const int now_rc = sd_event_now(event_, CLOCK_MONOTONIC, &event_now);
    if (now_rc < 0) {
        log::error("libliui: sd_event_now failed: {}", -now_rc);
        return 0;
    }
    const auto delay_us = std::chrono::duration_cast<std::chrono::microseconds>(delta).count();
    const std::uint64_t fire_at = event_now + static_cast<std::uint64_t>(delay_us);

    auto timer = std::make_unique<Timer>();
    timer->loop = this;
    timer->id = next_timer_++;
    timer->fn = std::move(fn);
    const TimerId id = timer->id;

    // accuracy=0 selects sd-event's default slack (currently 250 ms), which
    // delays 16 ms polling/input timers by an order of magnitude. Keep the
    // slack at 1 ms so terminal input and LAP polling stay responsive.
    constexpr std::uint64_t kTimerAccuracyUs = 1000;
    const int rc = sd_event_add_time(event_, &timer->source, CLOCK_MONOTONIC,
                                     fire_at, kTimerAccuracyUs, on_timer,
                                     timer.get());
    if (rc < 0) {
        log::error("libliui: sd_event_add_time failed: {}", -rc);
        return 0;
    }
    timers_.emplace(id, std::move(timer));
    return id;
}

void Loop::cancel(TimerId id) {
    const auto it = timers_.find(id);
    if (it == timers_.end()) {
        return;
    }
    if (it->second->source != nullptr) {
        sd_event_source_unref(it->second->source);
        it->second->source = nullptr;
    }
    timers_.erase(it);
}

void Loop::post(std::function<void()> fn) {
    if (!fn) {
        return;
    }
    {
        std::lock_guard lock(post_mutex_);
        posts_.push_back(std::move(fn));
    }
    const std::uint64_t one = 1;
    for (;;) {
        const ssize_t n = ::write(wake_fd_, &one, sizeof(one));
        if (n == static_cast<ssize_t>(sizeof(one))) {
            break;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        // If the counter is already saturated the loop is already marked
        // readable; there is nothing else to do.
        break;
    }
}

void Loop::defer(std::function<void()> fn) {
    if (fn) {
        deferred_.push_back(std::move(fn));
    }
}

void Loop::set_poll_hook(PollHook hook) {
    remove_poll_hook();
    hook_ = std::move(hook);
    hook_write_ = false;
    if (hook_.fd >= 0) {
        install_poll_hook();
    }
}

void Loop::set_poll_hook_write(bool want_write) {
    if (hook_source_ == nullptr || hook_.fd < 0) {
        return;
    }
    if (hook_write_ == want_write) {
        return;
    }
    hook_write_ = want_write;
    const uint32_t events = EPOLLIN | (want_write ? EPOLLOUT : 0);
    const int rc = sd_event_source_set_io_events(hook_source_, events);
    if (rc < 0) {
        log::error("libliui: sd_event_source_set_io_events(wayland) failed: {}", -rc);
    }
}

void Loop::remove_poll_hook() {
    if (hook_source_ != nullptr) {
        sd_event_source_unref(hook_source_);
        hook_source_ = nullptr;
    }
    hook_ = PollHook{};
    hook_write_ = false;
}

void Loop::install_poll_hook() {
    const int rc = sd_event_add_io(event_, &hook_source_, hook_.fd, EPOLLIN, on_poll_hook, this);
    if (rc < 0) {
        hook_source_ = nullptr;
        throw std::system_error(-rc, std::generic_category(), "libliui: sd_event_add_io (wayland)");
    }
}

void Loop::run() {
    while (!quit_requested_.load(std::memory_order_acquire)) {
        process_deferred();
        if (quit_requested_.load(std::memory_order_acquire)) {
            break;
        }

        const int prepared = sd_event_prepare(event_);
        if (prepared < 0) {
            log::error("libliui: sd_event_prepare failed: {}", -prepared);
            break;
        }

        if (prepared > 0) {
            const int dispatched = sd_event_dispatch(event_);
            if (dispatched < 0) {
                log::error("libliui: sd_event_dispatch failed: {}", -dispatched);
                break;
            }
            continue;
        }

        if (hook_.fd >= 0 && hook_.before) {
            hook_.before();
        }

        const int waited = sd_event_wait(event_, UINT64_MAX);
        if (waited < 0) {
            if (hook_.fd >= 0 && hook_.after) {
                hook_.after(false);
            }
            log::error("libliui: sd_event_wait failed: {}", -waited);
            break;
        }

        if (hook_.fd >= 0 && hook_.after) {
            bool readable = false;
            if (waited > 0) {
                pollfd pfd{};
                pfd.fd = hook_.fd;
                pfd.events = POLLIN;
                const int ready = ::poll(&pfd, 1, 0);
                readable = ready > 0 && (pfd.revents & POLLIN) != 0;
            }
            hook_.after(readable);
        }

        if (waited > 0) {
            const int dispatched = sd_event_dispatch(event_);
            if (dispatched < 0) {
                log::error("libliui: sd_event_dispatch failed: {}", -dispatched);
                break;
            }
        }
    }
}

void Loop::quit() {
    quit_requested_.store(true, std::memory_order_release);
    const std::uint64_t one = 1;
    for (;;) {
        const ssize_t n = ::write(wake_fd_, &one, sizeof(one));
        if (n == static_cast<ssize_t>(sizeof(one))) {
            break;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
}

void Loop::process_posts() {
    std::deque<std::function<void()>> batch;
    bool more = false;
    {
        std::lock_guard lock(post_mutex_);
        constexpr std::size_t kMaxBatchTasks = 512;
        std::size_t n = 0;
        while (!posts_.empty() && n < kMaxBatchTasks) {
            batch.push_back(std::move(posts_.front()));
            posts_.pop_front();
            ++n;
        }
        more = !posts_.empty();
    }
    for (auto &fn : batch) {
        fn();
    }
    if (more) {
        const std::uint64_t one = 1;
        (void)!::write(wake_fd_, &one, sizeof(one));
    }
}

void Loop::process_deferred() {
    while (!deferred_.empty()) {
        std::vector<std::function<void()>> batch;
        batch.swap(deferred_);
        for (auto &fn : batch) {
            fn();
        }
    }
}

void Loop::drain_wakeup() {
    (void)read_wakeup_or_eagain(wake_fd_);
}

int Loop::on_wakeup(sd_event_source *, int, uint32_t, void *userdata) {
    auto *loop = static_cast<Loop *>(userdata);
    loop->drain_wakeup();
    loop->process_posts();
    return 0;
}

int Loop::on_io(sd_event_source *, int fd, uint32_t events, void *userdata) {
    auto *loop = static_cast<Loop *>(userdata);
    const auto it = loop->watches_.find(fd);
    if (it == loop->watches_.end()) {
        return 0;
    }
    // Copy the callback so it may safely unwatch itself while running.
    const FdHandler handler = it->second->handler;
    handler(events);
    return 0;
}

int Loop::on_timer(sd_event_source *, std::uint64_t, void *userdata) {
    auto *timer = static_cast<Timer *>(userdata);
    Loop *loop = timer->loop;
    const auto it = loop->timers_.find(timer->id);
    if (it == loop->timers_.end() || it->second.get() != timer) {
        return 0;
    }

    std::unique_ptr<Timer> owned = std::move(it->second);
    loop->timers_.erase(it);
    if (owned->source != nullptr) {
        sd_event_source_unref(owned->source);
        owned->source = nullptr;
    }
    if (owned->fn) {
        auto fn = std::move(owned->fn);
        fn();
    }
    return 0;
}

int Loop::on_poll_hook(sd_event_source *, int, uint32_t, void *) {
    // The loop's run() already performed the prepare_read/read/cancel and
    // dispatch-pending work around sd_event_wait(). This source only exists so
    // sd-event wakes for the Wayland display fd and keeps epoll registration
    // state consistent.
    return 0;
}

} // namespace libliui
