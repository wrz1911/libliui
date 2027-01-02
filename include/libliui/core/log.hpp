#pragma once
// Public C++ inline wrapper over liblibliui_log C ABI. Do not pass secrets/tokens.

#include <atomic>
#include <format>
#include <string_view>
#include <utility>

#include "libliui/core/log.h"

namespace libliui::log {

enum class Level : std::uint8_t {
    debug = LIBLIUI_LOG_LEVEL_DEBUG,
    info = LIBLIUI_LOG_LEVEL_INFO,
    warn = LIBLIUI_LOG_LEVEL_WARN,
    error = LIBLIUI_LOG_LEVEL_ERROR,
};

using AsyncStats = libliui_log_async_stats;

struct MinLevelProxy {
    Level load(std::memory_order = std::memory_order_seq_cst) const noexcept {
        return static_cast<Level>(libliui_log_min_level_get());
    }
    void store(Level value,
               std::memory_order = std::memory_order_seq_cst) const noexcept {
        (void)libliui_log_min_level_set(static_cast<int>(value));
    }
    MinLevelProxy &operator=(Level value) noexcept {
        store(value);
        return *this;
    }
};

inline MinLevelProxy min_level{};

class ContextScope {
public:
    ContextScope(std::string_view session_id, std::string_view turn_id = {},
                 std::string_view request_id = {}) noexcept
        : handle_(libliui_log_context_enter(
              session_id.data(), session_id.size(), turn_id.data(),
              turn_id.size(), request_id.data(), request_id.size())) {}
    ~ContextScope() { libliui_log_context_leave(handle_); }
    ContextScope(const ContextScope &) = delete;
    ContextScope &operator=(const ContextScope &) = delete;

private:
    void *handle_ = nullptr;
};

inline void write(Level level, std::string_view msg) noexcept {
    (void)libliui_log_write_message(static_cast<int>(level), "core", msg.data(),
                                    msg.size());
}

inline void write_module(Level level, std::string_view module,
                         std::string_view msg) noexcept {
    (void)libliui_log_write_message(static_cast<int>(level), module.data(),
                                    msg.data(), msg.size());
}

inline void flush_async(std::uint32_t timeout_ms = 2000) noexcept {
    (void)libliui_log_flush(timeout_ms);
}

inline void shutdown_async() noexcept {
    libliui_log_shutdown();
}

inline void configure_async_for_test(bool force_journal, bool pause_consumer,
                                     double rate_per_sec,
                                     std::size_t burst) noexcept {
    libliui_log_configure_async_for_test(force_journal, pause_consumer,
                                         rate_per_sec, burst);
}

inline AsyncStats async_stats() noexcept {
    libliui_log_async_stats out{};
    (void)libliui_log_async_stats_get(&out);
    return out;
}

// Format only when the minimum level allows; below min_level zero format runs.
template <class... A>
void debug_mod(std::string_view module, std::format_string<A...> f, A &&...a) {
    if (min_level.load(std::memory_order_relaxed) <= Level::debug) {
        write_module(Level::debug, module, std::format(f, std::forward<A>(a)...));
    }
}
template <class... A>
void info_mod(std::string_view module, std::format_string<A...> f, A &&...a) {
    if (min_level.load(std::memory_order_relaxed) <= Level::info) {
        write_module(Level::info, module, std::format(f, std::forward<A>(a)...));
    }
}
template <class... A>
void warn_mod(std::string_view module, std::format_string<A...> f, A &&...a) {
    if (min_level.load(std::memory_order_relaxed) <= Level::warn) {
        write_module(Level::warn, module, std::format(f, std::forward<A>(a)...));
    }
}
template <class... A>
void error_mod(std::string_view module, std::format_string<A...> f, A &&...a) {
    if (min_level.load(std::memory_order_relaxed) <= Level::error) {
        write_module(Level::error, module, std::format(f, std::forward<A>(a)...));
    }
}

template <class... A>
void debug(std::format_string<A...> f, A &&...a) {
    debug_mod("core", f, std::forward<A>(a)...);
}
template <class... A>
void info(std::format_string<A...> f, A &&...a) {
    info_mod("core", f, std::forward<A>(a)...);
}
template <class... A>
void warn(std::format_string<A...> f, A &&...a) {
    warn_mod("core", f, std::forward<A>(a)...);
}
template <class... A>
void error(std::format_string<A...> f, A &&...a) {
    error_mod("core", f, std::forward<A>(a)...);
}

} // namespace libliui::log
