// R12 NT-09 异步日志专项测试（core.log_r12）
#include <libliui/core/log.hpp>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

using libliui::log::Level;

static int failures = 0;
static void check(bool ok, const std::string &msg) {
    if (!ok) {
        std::fprintf(stdout, "FAIL: %s\n", msg.c_str());
        std::fflush(stdout);
        ++failures;
    } else {
        std::printf("ok: %s\n", msg.c_str());
        std::fflush(stdout);
    }
}

struct CaptureGuard {
    int saved_fd = -1;
    int pipe_fd[2] = {-1, -1};
    std::thread reader;
    std::mutex mu;
    std::string data;

    CaptureGuard() {
        ::fflush(stderr);
        if (::pipe(pipe_fd) != 0) std::abort();
        saved_fd = ::dup(STDERR_FILENO);
        ::dup2(pipe_fd[1], STDERR_FILENO);
        ::close(pipe_fd[1]);
        pipe_fd[1] = -1;
        reader = std::thread([this] {
            char buf[8192];
            for (;;) {
                ssize_t n = ::read(pipe_fd[0], buf, sizeof(buf));
                if (n <= 0) break;
                std::lock_guard<std::mutex> lk(mu);
                data.append(buf, static_cast<std::size_t>(n));
            }
        });
    }

    std::string stop() {
        libliui::log::flush_async(5000);
        ::fflush(stderr);
        ::dup2(saved_fd, STDERR_FILENO);
        ::close(saved_fd);
        saved_fd = -1;
        if (reader.joinable()) reader.join();
        ::close(pipe_fd[0]);
        pipe_fd[0] = -1;
        std::lock_guard<std::mutex> lk(mu);
        return data;
    }

    ~CaptureGuard() {
        if (saved_fd >= 0) {
            ::dup2(saved_fd, STDERR_FILENO);
            ::close(saved_fd);
        }
        if (pipe_fd[0] >= 0) ::close(pipe_fd[0]);
        if (reader.joinable()) reader.detach();
    }
};

// 自定义格式化计数器：验证未达 min_level 时连 formatter 都不被调用
struct FormatProbe {
    int id = 0;
};
static std::atomic<int> g_format_calls{0};
template <>
struct std::formatter<FormatProbe, char> {
    constexpr auto parse(std::format_parse_context &ctx) { return ctx.begin(); }
    auto format(const FormatProbe &p, std::format_context &ctx) const {
        g_format_calls.fetch_add(1);
        return std::format_to(ctx.out(), "probe{}", p.id);
    }
};

static std::size_t count_occurrences(const std::string &hay, const std::string &needle) {
    std::size_t n = 0, pos = 0;
    while ((pos = hay.find(needle, pos)) != std::string::npos) {
        ++n;
        pos += needle.size();
    }
    return n;
}

int main() {
    // 确保测试进程不受外部 JOURNAL_STREAM 影响（测试自己显式控制 journal 模式）
    ::unsetenv("JOURNAL_STREAM");
    auto min_prev = libliui::log::min_level.load();

    // 1. 未达级别零格式化
    libliui::log::min_level.store(Level::info);
    libliui::log::configure_async_for_test(false, false, 0.0, 0);
    g_format_calls.store(0);
    {
        CaptureGuard cap;
        for (int i = 0; i < 100; ++i) {
            libliui::log::debug_mod("probe", "val={}", FormatProbe{i});
        }
        libliui::log::info_mod("probe", "VISIBLE_MIN_LEVEL_CHECK");
        const std::string out = cap.stop();
        check(g_format_calls.load() == 0, "below min_level does zero format calls");
        check(out.find("VISIBLE_MIN_LEVEL_CHECK") != std::string::npos, "info at min_level is emitted");
        check(out.find("probe[") == std::string::npos, "debug below min_level produces zero stderr lines");
    }

    // 2. 非 systemd 退化批量 stderr + ContextScope 字段
    libliui::log::min_level.store(Level::debug);
    libliui::log::configure_async_for_test(false, false, 0.0, 0);
    {
        CaptureGuard cap;
        {
            libliui::log::ContextScope ctx("sess-abc-123", "turn-77", "req-xyz-9");
            libliui::log::info_mod("jing.agent", "structured field probe");
            {
                libliui::log::ContextScope inner("sess-inner", "", "");
                libliui::log::warn_mod("jing.net", "inner ctx warn");
            }
            libliui::log::info_mod("jing.agent", "outer restored check");
        }
        const std::string out = cap.stop();
        check(out.find("sid=sess-abc-123 turn=turn-77 req=req-xyz-9 structured field probe") != std::string::npos,
              "ContextScope attaches session_id/turn_id/request_id to stderr line");
        check(out.find("sid=sess-inner turn=turn-77 req=req-xyz-9 inner ctx warn") != std::string::npos,
              "nested ContextScope keeps outer turn/request ids and restores on exit");
        check(out.find("sid=sess-abc-123 turn=turn-77 req=req-xyz-9 outer restored check") != std::string::npos,
              "ContextScope restores outer session_id on destruction");
        check(libliui::log::async_stats().journal_active == false, "non-systemd defaults to stderr (journal inactive)");
    }

    // 3. 模块令牌桶限流（ERROR 永不限流）
    libliui::log::configure_async_for_test(false, false, 1.0, 2); // 速率 1/s 突发 2
    {
        CaptureGuard cap;
        for (int i = 0; i < 20; ++i) {
            libliui::log::info_mod("rl_mod", "rl-msg-{}", i);
            libliui::log::error_mod("rl_mod", "err-keep-{}", i);
        }
        libliui::log::info_mod("rl_mod_other", "separate-bucket-check");
        const std::string out = cap.stop();
        const std::size_t rl_info = count_occurrences(out, "] rl-msg-");
        const std::size_t rl_err = count_occurrences(out, "] err-keep-");
        check(rl_info == 2, "module token bucket allows burst=2 then drops rest (got " + std::to_string(rl_info) + ")");
        check(rl_err == 20, "ERROR bypasses token bucket limiter");
        check(out.find("separate-bucket-check") != std::string::npos, "token buckets are isolated per module");
        check(libliui::log::async_stats().ratelimited >= 18, "ratelimited counter tracks dropped messages");
    }
    libliui::log::configure_async_for_test(false, false, 0.0, 0);

    // 4. 队列满保 WARN/ERROR 弃 DEBUG（暂停消费者灌满 8192 槽）
    {
        libliui::log::configure_async_for_test(false, true, 0.0, 0); // 暂停消费者
        CaptureGuard cap;
        for (int i = 0; i < 8192; ++i) {
            libliui::log::info_mod("flood", "FILL_SLOT_{}", i); // 填满环形队列
        }
        for (int i = 0; i < 500; ++i) {
            libliui::log::debug_mod("flood", "DEBUG_MUST_DROP_{}", i);
        }
        const auto s_full = libliui::log::async_stats();
        for (int i = 0; i < 200; ++i) {
            if (i % 2 == 0) libliui::log::warn_mod("flood", "WARN_MUST_KEEP_{}", i);
            else libliui::log::error_mod("flood", "ERROR_MUST_KEEP_{}", i);
        }
        libliui::log::configure_async_for_test(false, false, 0.0, 0); // 恢复消费并排空
        const std::string out = cap.stop();
        // 所有 200 条 WARN/ERROR 必须出现（队列腾槽或同步兜底直写），一条都不能少
        std::size_t warn_err_seen = 0;
        for (int i = 0; i < 200; ++i) {
            const std::string tag = (i % 2 == 0 ? "WARN_MUST_KEEP_" : "ERROR_MUST_KEEP_") + std::to_string(i);
            if (out.find(tag) != std::string::npos) ++warn_err_seen;
        }
        const std::size_t debug_seen = count_occurrences(out, "DEBUG_MUST_DROP_");
        check(warn_err_seen == 200, "queue full preserves 100% WARN/ERROR (got " + std::to_string(warn_err_seen) + "/200)");
        check(debug_seen == 0, "queue full drops overflowing DEBUG (emitted=" + std::to_string(debug_seen) + ")");
        check(s_full.ring_used >= 8192 - 16, "ring reached full capacity before burst");
        std::printf("R12 queue-full stats: sync_overflow_warn_error=%llu, dropped_low_delta=%llu\n",
                    static_cast<unsigned long long>(libliui::log::async_stats().sync_overflow_warn_error),
                    static_cast<unsigned long long>(s_full.dropped_low));
    }

    // 5. 8 线程 MPSC 并发洪峰：8 万条 INFO 零丢失零重复
    libliui::log::configure_async_for_test(false, false, 0.0, 0);
    {
        CaptureGuard cap;
        constexpr int kThreads = 8;
        constexpr int kPerThread = 10000;
        std::vector<std::thread> ths;
        std::atomic<bool> go{false};
        for (int t = 0; t < kThreads; ++t) {
            ths.emplace_back([t, &go] {
                while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
                for (int i = 0; i < kPerThread; ++i) {
                    libliui::log::info_mod("mpsc", "MPSC_ID {} {}", t, i);
                }
            });
        }
        go.store(true, std::memory_order_release);
        for (auto &th : ths) th.join();
        const auto s_before_stop = libliui::log::async_stats();
        const std::string out = cap.stop();
        std::printf("MPSC diag before_stop: enqueued=%llu written_stderr=%llu dropped_low=%llu ratelimited=%llu sync_over=%llu ring_used=%zu out_bytes=%zu\n",
                    (unsigned long long)s_before_stop.enqueued, (unsigned long long)s_before_stop.written_stderr,
                    (unsigned long long)s_before_stop.dropped_low, (unsigned long long)s_before_stop.ratelimited,
                    (unsigned long long)s_before_stop.sync_overflow_warn_error, s_before_stop.ring_used, out.size());
        std::set<std::pair<int, int>> uniq;
        std::size_t pos = 0;
        while ((pos = out.find("MPSC_ID ", pos)) != std::string::npos) {
            int a = -1, b = -1;
            if (std::sscanf(out.c_str() + pos, "MPSC_ID %d %d", &a, &b) == 2) {
                uniq.insert({a, b});
            }
            pos += 7;
        }
        const std::size_t total_mpsc_lines = count_occurrences(out, "MPSC_ID ");
        std::printf("MPSC total line occurrences (non-dedup) = %zu, uniq = %zu, out_bytes = %zu\n", total_mpsc_lines, uniq.size(), out.size());
        check(total_mpsc_lines == static_cast<std::size_t>(kThreads * kPerThread), "MPSC total emitted lines == 80000 (no duplicate emission)");
        check(uniq.size() == static_cast<std::size_t>(kThreads * kPerThread),
              "MPSC 8 threads x 10000 messages: zero loss zero duplicate (uniq=" + std::to_string(uniq.size()) + ")");
    }

    // 6. sd_journal_sendv 真实通路验证（写一条带字段消息进系统 journal 并用 journalctl 回读核验）
    {
        libliui::log::configure_async_for_test(true, false, 0.0, 0);
        const std::string marker = "R12_JOURNAL_PROBE_" + std::to_string(::getpid());
        {
            libliui::log::ContextScope ctx("sid-journal-test-1", "turn-journal-2", "req-journal-3");
            libliui::log::info_mod("r12_journal_check", "{}", marker);
        }
        libliui::log::flush_async(3000);
        const auto st_j = libliui::log::async_stats();
        // 切回 stderr 模式避免后续测试写 journal
        libliui::log::configure_async_for_test(false, false, 0.0, 0);

        bool verified = false;
        std::string detail;
        if (st_j.journal_active) {
            std::string cmd = "journalctl --no-pager -n 500 -o json --since \"-60 seconds\" 2>/dev/null";
            FILE *p = ::popen(cmd.c_str(), "r");
            std::string raw;
            if (p) {
                char buf[4096];
                while (std::fgets(buf, sizeof(buf), p)) raw += buf;
                ::pclose(p);
            }
            // 在含 marker 的 JSON 行里核对 4 个结构化字段
            std::size_t lpos = 0;
            while ((lpos = raw.find(marker, lpos)) != std::string::npos) {
                const std::size_t line_start = raw.rfind('\n', lpos);
                const std::size_t begin = line_start == std::string::npos ? 0 : line_start + 1;
                const std::size_t line_end = raw.find('\n', lpos);
                const std::string line = raw.substr(begin, line_end - begin);
                if (line.find("\"JING_MODULE\":\"r12_journal_check\"") != std::string::npos &&
                    line.find("\"SESSION_ID\":\"sid-journal-test-1\"") != std::string::npos &&
                    line.find("\"TURN_ID\":\"turn-journal-2\"") != std::string::npos &&
                    line.find("\"REQUEST_ID\":\"req-journal-3\"") != std::string::npos) {
                    verified = true;
                    break;
                }
                lpos += marker.size();
            }
            detail = verified ? "journalctl verified all 4 structured fields" : "journalctl could not read entry back (permission or journald flush lag)";
        } else {
            detail = "journal socket unavailable; journal_active=false";
        }
        std::printf("R12 journal check: active=%d written_journal=%llu errors=%llu -> %s\n",
                    (int)st_j.journal_active,
                    (unsigned long long)st_j.written_journal,
                    (unsigned long long)st_j.journal_errors, detail.c_str());
        check(st_j.journal_active && verified,
              "sd_journal_sendv delivers MESSAGE/JING_MODULE/SESSION_ID/TURN_ID/REQUEST_ID fields to journald");
    }

    libliui::log::min_level.store(min_prev);
    libliui::log::configure_async_for_test(false, false, 0.0, 0);
    if (failures != 0) {
        std::printf("core.log_r12 FAILED (%d)\n", failures);
        return 1;
    }
    std::printf("core.log_r12 ALL PASSED\n");
    return 0;
}
