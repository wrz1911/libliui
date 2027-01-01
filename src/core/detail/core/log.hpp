// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <atomic>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

namespace libliui::log {

    enum class Level : uint8_t {
        debug,
        info,
        warn,
        error
    };
    inline std::atomic<Level> min_level{Level::info};

    // R12（NT-09）：内部异步日志统计（不导出公共 C ABI）。
    struct AsyncStats {
        std::uint64_t enqueued = 0;
        std::uint64_t written_journal = 0;
        std::uint64_t written_stderr = 0;
        std::uint64_t dropped_low = 0;              // 队列满时丢弃的 DEBUG/INFO 条数
        std::uint64_t ratelimited = 0;              // 模块令牌桶限流丢弃条数
        std::uint64_t sync_overflow_warn_error = 0; // 队列满时经同步兜底直写的 WARN/ERROR（保证零丢失）
        std::uint64_t journal_errors = 0;
        std::uint64_t suppressed_summary_emitted = 0;
        bool journal_active = false;
        bool consumer_paused = false;
        std::size_t ring_capacity = 0;
        std::size_t ring_used = 0;
    };

    // 线程级关联上下文：进入回合/请求时绑定 session_id / turn_id / request_id，
    // 本线程后续所有日志自动携带这些字段。严禁把 API token/Authorization 放进上下文。
    class ContextScope {
    public:
        ContextScope(std::string_view session_id,
                     std::string_view turn_id = {},
                     std::string_view request_id = {});
        ~ContextScope();
        ContextScope(const ContextScope &) = delete;
        ContextScope &operator=(const ContextScope &) = delete;

    private:
        std::string prev_session_;
        std::string prev_turn_;
        std::string prev_request_;
    };

    void write(Level level, std::string_view msg);
    void write_module(Level level, std::string_view module, std::string_view msg);

    // 显式控制与测试钩子（内部 C++ 符号，CXX_VISIBILITY_PRESET hidden 不导出）
    void flush_async(std::uint32_t timeout_ms = 2000);
    void shutdown_async();
    void configure_async_for_test(bool force_journal, bool pause_consumer,
                                  double rate_per_sec, std::size_t burst);
    AsyncStats async_stats();

    // 模板入口先查 min_level 再 std::format：未达级别零格式化（连参数 format 都不执行）。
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
