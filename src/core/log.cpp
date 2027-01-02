// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "log_impl.hpp"
#include <libliui/core/log.h>

#include <systemd/sd-daemon.h>
#include <systemd/sd-id128.h>
#include <systemd/sd-journal.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <thread>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace libliui::log {
namespace {

constexpr std::size_t kRingCapacity = 8192; // 2^13，Vyukov 有界 MPMC 环形队列容量
constexpr std::size_t kBatchMax = 64;
constexpr std::size_t kBucketCount = 128;
constexpr std::size_t kMessageCap = 1024; // 单条日志正文最大字节数（超长截断，防 OOM 单条膨胀）
using Clock = std::chrono::steady_clock;

struct Record {
    std::int64_t epoch_ms = 0;
    Level level = Level::info;
    std::uint16_t msg_len = 0;
    char module[32] = {};
    char session_id[40] = {};
    char turn_id[48] = {};
    char request_id[64] = {};
    char message[kMessageCap] = {};
};

// Dmitry Vyukov 有界 MPMC 队列（多生产者 CAS 抢 enqueue_pos，单消费者顺序出队）。
// 每个 cell 用 sequence 序号建立 acquire/release happens-before，TSan 可完整验证无数据竞争。
struct Cell {
    std::atomic<std::size_t> sequence{0};
    Record rec{};
};

void copy_bounded(char *dst, std::size_t cap, std::string_view src) {
    if (cap == 0) return;
    const std::size_t n = std::min(src.size(), cap - 1);
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::uint64_t fnv1a(std::string_view s) {
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : s) {
        h ^= static_cast<std::uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

struct Bucket {
    std::mutex mu;
    bool used = false;
    std::uint64_t hash = 0;
    char name[32] = {};
    double tokens = 0.0;
    std::chrono::steady_clock::time_point last{};
    std::uint64_t suppressed = 0;
};

struct AsyncLogger {
    using Clock = std::chrono::steady_clock;

    std::unique_ptr<Cell[]> cells;
    std::atomic<std::size_t> enqueue_pos{0};
    std::atomic<std::size_t> dequeue_pos{0};
    std::atomic<std::size_t> count_approx{0};

    std::mutex cv_mu;
    std::condition_variable cv;
    std::atomic<bool> stopping{false};
    std::atomic<bool> consumer_paused{false};
    std::thread worker;

    std::array<Bucket, kBucketCount> buckets;
    std::atomic<double> rate_per_sec{20.0};
    std::atomic<std::size_t> burst{60};

    std::mutex out_mu; // 保护 stderr 输出与 journal 模式标志切换

    std::atomic<std::uint64_t> enqueued{0};
    std::atomic<std::uint64_t> written_journal{0};
    std::atomic<std::uint64_t> written_stderr{0};
    std::atomic<std::uint64_t> dropped_low{0};
    std::atomic<std::uint64_t> ratelimited{0};
    std::atomic<std::uint64_t> sync_overflow_warn_error{0};
    std::atomic<std::uint64_t> journal_errors{0};
    std::atomic<std::uint64_t> suppressed_summary_emitted{0};
    std::atomic<bool> journal_active{false};
    std::atomic<bool> started{false};
    std::atomic<bool> emitting{false};
    std::atomic<bool> stopped{false};

    AsyncLogger() {
        cells.reset(new Cell[kRingCapacity]);
        for (std::size_t i = 0; i < kRingCapacity; ++i) {
            cells[i].sequence.store(i, std::memory_order_relaxed);
        }
        double rate = 20.0;
        std::size_t burst_sz = 60;
        if (const char *r = std::getenv("LIBLIUI_LOG_RATE_PER_SEC")) {
            const double v = std::atof(r);
            if (v >= 0.0 && v < 1e7) rate = v;
        }
        if (const char *b = std::getenv("LIBLIUI_LOG_BURST")) {
            const long v = std::atol(b);
            if (v >= 0 && v < 1000000) burst_sz = static_cast<std::size_t>(v);
        }
        rate_per_sec.store(rate, std::memory_order_relaxed);
        burst.store(burst_sz, std::memory_order_relaxed);

        bool want_journal = false;
        if (const char *j = std::getenv("LIBLIUI_LOG_JOURNAL")) {
            want_journal = std::string_view(j) == "1" || std::string_view(j) == "true";
        } else {
            // systemd 官方 JOURNAL_STREAM 约定：仅当 stdout/stderr 直连 journal socket 时
            // systemd 设置 JOURNAL_STREAM；交互 shell / pipe 启动默认批量 stderr，避免刷屏系统 journal。
            struct stat st_err{};
            const bool stderr_is_sock =
                ::fstat(STDERR_FILENO, &st_err) == 0 && S_ISSOCK(st_err.st_mode);
            want_journal = sd_booted() > 0 &&
                           std::getenv("JOURNAL_STREAM") != nullptr &&
                           stderr_is_sock &&
                           ::access("/run/systemd/journal/socket", W_OK) == 0;
        }
        journal_active.store(want_journal, std::memory_order_relaxed);

        worker = std::thread([this] { run_consumer(); });
        started.store(true, std::memory_order_relaxed);
    }

    ~AsyncLogger() { shutdown(); }

    bool try_enqueue(const Record &rec) {
        std::size_t pos = enqueue_pos.load(std::memory_order_relaxed);
        for (;;) {
            Cell &cell = cells[pos & (kRingCapacity - 1)];
            const std::size_t seq = cell.sequence.load(std::memory_order_acquire);
            const auto dif = static_cast<std::intptr_t>(seq) -
                             static_cast<std::intptr_t>(pos);
            if (dif == 0) {
                if (enqueue_pos.compare_exchange_weak(pos, pos + 1,
                                                      std::memory_order_relaxed)) {
                    cell.rec = rec;
                    cell.sequence.store(pos + 1, std::memory_order_release);
                    return true;
                }
            } else if (dif < 0) {
                return false; // 队列满
            } else {
                pos = enqueue_pos.load(std::memory_order_relaxed);
            }
        }
    }

    bool try_dequeue_one(Record &out) {
        const std::size_t pos = dequeue_pos.load(std::memory_order_relaxed);
        Cell &cell = cells[pos & (kRingCapacity - 1)];
        const std::size_t seq = cell.sequence.load(std::memory_order_acquire);
        if (static_cast<std::intptr_t>(seq) - static_cast<std::intptr_t>(pos + 1) != 0) {
            return false;
        }
        out = cell.rec;
        cell.sequence.store(pos + kRingCapacity, std::memory_order_release);
        dequeue_pos.store(pos + 1, std::memory_order_relaxed);
        count_approx.fetch_sub(1, std::memory_order_relaxed);
        return true;
    }

    // 返回 >0 表示允许并附带此前被限流的条数；0 表示本次被限流丢弃。
    std::uint64_t allow_bucket(std::string_view module, Level level) {
        const double rate = rate_per_sec.load(std::memory_order_relaxed);
        if (rate <= 0.0 || level == Level::error) {
            return 1; // ERROR 永不被令牌桶吞掉
        }
        const std::size_t burst_sz = burst.load(std::memory_order_relaxed);
        const std::uint64_t h = fnv1a(module);
        const auto now = Clock::now();
        for (std::size_t probe = 0; probe < 8; ++probe) {
            Bucket &b = buckets[(h + probe) % kBucketCount];
            std::lock_guard<std::mutex> lk(b.mu);
            if (!b.used || b.hash == h) {
                if (!b.used) {
                    b.used = true;
                    b.hash = h;
                    copy_bounded(b.name, sizeof(b.name), module);
                    b.tokens = static_cast<double>(burst_sz);
                    b.last = now;
                }
                const double elapsed =
                    std::chrono::duration<double>(now - b.last).count();
                if (elapsed > 0.0) {
                    b.tokens = std::min(static_cast<double>(burst_sz),
                                        b.tokens + elapsed * rate);
                    b.last = now;
                }
                if (b.tokens >= 1.0) {
                    b.tokens -= 1.0;
                    const std::uint64_t sup = b.suppressed;
                    b.suppressed = 0;
                    return 1 + sup; // 1 + 被省略条数编码返回；sup==0 表示纯放行
                }
                b.suppressed += 1;
                ratelimited.fetch_add(1, std::memory_order_relaxed);
                return 0;
            }
        }
        return 1; // 桶槽极端哈希冲突时放行，不影响正确性
    }

    static void append_stderr_line(std::string &line, const Record &rec) {
        static constexpr std::array tags = {"DEBUG", "INFO", "WARN", "ERROR"};
        const std::time_t secs = static_cast<std::time_t>(rec.epoch_ms / 1000);
        std::tm tm_v{};
        ::localtime_r(&secs, &tm_v);
        char ts[40];
        const int n = std::snprintf(ts, sizeof(ts), "%04d-%02d-%02d %02d:%02d:%02d.%03d ",
                                    tm_v.tm_year + 1900, tm_v.tm_mon + 1, tm_v.tm_mday,
                                    tm_v.tm_hour, tm_v.tm_min, tm_v.tm_sec,
                                    static_cast<int>(rec.epoch_ms % 1000));
        if (n > 0) line.append(ts, static_cast<std::size_t>(n));
        line += tags[static_cast<int>(rec.level)];
        line += " [";
        line += rec.module;
        line += "] ";
        if (rec.session_id[0] != '\0') {
            line += "sid=";
            line += rec.session_id;
            line += " ";
        }
        if (rec.turn_id[0] != '\0') {
            line += "turn=";
            line += rec.turn_id;
            line += " ";
        }
        if (rec.request_id[0] != '\0') {
            line += "req=";
            line += rec.request_id;
            line += " ";
        }
        line.append(rec.message, rec.msg_len);
        line.push_back('\n');
    }

    void write_stderr_batch(const std::vector<Record> &batch) {
        if (batch.empty()) return;
        std::string buf;
        buf.reserve(batch.size() * 160);
        for (const auto &r : batch) {
            append_stderr_line(buf, r);
        }
        std::lock_guard<std::mutex> lk(out_mu);
        std::fwrite(buf.data(), 1, buf.size(), stderr);
        std::fflush(stderr);
        written_stderr.fetch_add(batch.size(), std::memory_order_relaxed);
    }

    void write_stderr_one_sync(const Record &r) {
        std::vector<Record> one(1, r);
        write_stderr_batch(one);
    }

    bool write_journal_batch(const std::vector<Record> &batch) {
        static const sd_id128_t kMessageId = SD_ID128_MAKE(
            7f, 3c, 91, 2a, 5b, 8e, 4d, 60, 9a, 11, 2c, 7d, 8e, 4f, 6a, 30);
        for (const auto &r : batch) {
            int prio = 6;
            switch (r.level) {
                case Level::debug: prio = 7; break;
                case Level::info: prio = 6; break;
                case Level::warn: prio = 4; break;
                case Level::error: prio = 3; break;
            }
            char priostr[4] = {};
            std::snprintf(priostr, sizeof(priostr), "%d", prio);
            char msgid_buf[64];
            std::snprintf(msgid_buf, sizeof(msgid_buf),
                          "MESSAGE_ID=" SD_ID128_FORMAT_STR,
                          SD_ID128_FORMAT_VAL(kMessageId));

            std::string msg_field = "MESSAGE=";
            msg_field.append(r.message, r.msg_len);

            std::string mod_field = "JING_MODULE=";
            mod_field += r.module;
            std::string sid_field = "SESSION_ID=";
            sid_field += r.session_id;
            std::string turn_field = "TURN_ID=";
            turn_field += r.turn_id;
            std::string req_field = "REQUEST_ID=";
            req_field += r.request_id;

            const std::string priofield = std::string("PRIORITY=") + priostr;
            std::vector<struct iovec> iov;
            auto add_str = [&](const char *s, std::size_t len) {
                iov.push_back(iovec{const_cast<char *>(s), len});
            };
            add_str(msg_field.data(), msg_field.size());
            add_str(priofield.data(), priofield.size());
            add_str(msgid_buf, std::strlen(msgid_buf));
            add_str(mod_field.data(), mod_field.size());
            if (r.session_id[0] != '\0') add_str(sid_field.data(), sid_field.size());
            if (r.turn_id[0] != '\0') add_str(turn_field.data(), turn_field.size());
            if (r.request_id[0] != '\0') add_str(req_field.data(), req_field.size());

            const int rc = sd_journal_sendv(iov.data(), static_cast<int>(iov.size()));
            if (rc < 0) {
                journal_errors.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            written_journal.fetch_add(1, std::memory_order_relaxed);
        }
        return true;
    }

    void emit_batch(const std::vector<Record> &batch) {
        if (batch.empty()) return;
        emitting.store(true, std::memory_order_release);
        if (journal_active.load(std::memory_order_relaxed)) {
            if (write_journal_batch(batch)) {
                emitting.store(false, std::memory_order_release);
                return;
            }
            // journal 写失败自动退化批量 stderr（下批起走 stderr）
            journal_active.store(false, std::memory_order_relaxed);
        }
        write_stderr_batch(batch);
        emitting.store(false, std::memory_order_release);
    }

    void run_consumer() {
        std::vector<Record> batch;
        batch.reserve(kBatchMax);
        while (true) {
            if (stopping.load(std::memory_order_acquire)) {
                // 排空剩余队列
                batch.clear();
                Record r;
                while (try_dequeue_one(r)) {
                    batch.push_back(r);
                    if (batch.size() >= kBatchMax) {
                        emit_batch(batch);
                        batch.clear();
                    }
                }
                emit_batch(batch);
                return;
            }
            if (consumer_paused.load(std::memory_order_relaxed)) {
                std::unique_lock<std::mutex> lk(cv_mu);
                cv.wait_for(lk, std::chrono::milliseconds(5));
                continue;
            }
            batch.clear();
            Record r;
            while (batch.size() < kBatchMax && try_dequeue_one(r)) {
                batch.push_back(r);
            }
            if (!batch.empty()) {
                emit_batch(batch);
            } else {
                std::unique_lock<std::mutex> lk(cv_mu);
                cv.wait_for(lk, std::chrono::milliseconds(10), [&] {
                    return stopping.load(std::memory_order_relaxed) ||
                           count_approx.load(std::memory_order_relaxed) > 0;
                });
            }
        }
    }

    void shutdown() {
        if (stopped.exchange(true, std::memory_order_acq_rel)) return;
        if (stopping.exchange(true, std::memory_order_acq_rel)) return;
        consumer_paused.store(false, std::memory_order_relaxed);
        cv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
    }
};

AsyncLogger &logger() {
    // 故意泄漏堆对象：进程退出阶段其它静态析构仍可能打日志，绝不析构内部锁/CV/缓冲。
    static AsyncLogger *inst = [] {
        auto *p = new AsyncLogger();
        std::atexit([] { logger().shutdown(); });
        return p;
    }();
    return *inst;
}

struct TlsContext {
    std::string session_id;
    std::string turn_id;
    std::string request_id;
};
thread_local TlsContext t_ctx;

} // namespace

std::atomic<Level> min_level{Level::info};

ContextScope::ContextScope(std::string_view session_id,
                           std::string_view turn_id,
                           std::string_view request_id)
    : prev_session_(t_ctx.session_id),
      prev_turn_(t_ctx.turn_id),
      prev_request_(t_ctx.request_id) {
    if (!session_id.empty()) t_ctx.session_id.assign(session_id.data(), session_id.size());
    if (!turn_id.empty()) t_ctx.turn_id.assign(turn_id.data(), turn_id.size());
    if (!request_id.empty()) t_ctx.request_id.assign(request_id.data(), request_id.size());
}

ContextScope::~ContextScope() {
    t_ctx.session_id = std::move(prev_session_);
    t_ctx.turn_id = std::move(prev_turn_);
    t_ctx.request_id = std::move(prev_request_);
}

void write(Level level, std::string_view msg) {
    write_module(level, "core", msg);
}

void write_module(Level level, std::string_view module, std::string_view msg) {
    auto &lg = logger();
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();

    // 令牌桶限流（限流被丢的在下次放行尾部汇总省略条数）
    const double rate = lg.rate_per_sec.load(std::memory_order_relaxed);
    std::uint64_t allow_ret = 1;
    if (rate > 0.0 && level != Level::error) {
        // allow_bucket 内部返回 0 表示丢弃；返回 >=1 表示放行（1 表示无省略）
        allow_ret = lg.allow_bucket(module, level);
        if (allow_ret == 0) return;
    }

    Record rec;
    rec.epoch_ms = now_ms;
    rec.level = level;
    copy_bounded(rec.module, sizeof(rec.module), module);
    copy_bounded(rec.session_id, sizeof(rec.session_id), t_ctx.session_id);
    copy_bounded(rec.turn_id, sizeof(rec.turn_id), t_ctx.turn_id);
    copy_bounded(rec.request_id, sizeof(rec.request_id), t_ctx.request_id);

    std::string full_msg;
    if (allow_ret > 1) {
        full_msg.reserve(msg.size() + 40);
        full_msg.assign(msg.data(), msg.size());
        char extra[48];
        std::snprintf(extra, sizeof(extra), " (rate-limited omitted: %llu)",
                      static_cast<unsigned long long>(allow_ret - 1));
        full_msg += extra;
        lg.suppressed_summary_emitted.fetch_add(1, std::memory_order_relaxed);
    } else {
        full_msg.assign(msg.data(), msg.size());
    }
    rec.msg_len = static_cast<std::uint16_t>(std::min(full_msg.size(), kMessageCap - 1));
    std::memcpy(rec.message, full_msg.data(), rec.msg_len);
    rec.message[rec.msg_len] = '\0';

    if (lg.try_enqueue(rec)) {
        lg.enqueued.fetch_add(1, std::memory_order_relaxed);
        const std::size_t prev = lg.count_approx.fetch_add(1, std::memory_order_relaxed);
        if (prev == 0) {
            lg.cv.notify_one();
        }
        return;
    }

    // 队列已满：DEBUG/INFO 直接丢弃计数（保 WARN/ERROR 优先）；WARN/ERROR 短等腾槽后仍满走同步兜底直写保证零丢失。
    if (level == Level::debug) {
        lg.dropped_low.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const auto deadline = Clock::now() + std::chrono::milliseconds(2);
    while (Clock::now() < deadline) {
        std::this_thread::yield();
        if (lg.try_enqueue(rec)) {
            lg.enqueued.fetch_add(1, std::memory_order_relaxed);
            lg.count_approx.fetch_add(1, std::memory_order_relaxed);
            lg.cv.notify_one();
            return;
        }
    }
    // 消费者停摆/极端洪峰兜底：WARN/ERROR 绝不丢弃，直接同步写 stderr 保底
    lg.write_stderr_one_sync(rec);
    lg.sync_overflow_warn_error.fetch_add(1, std::memory_order_relaxed);
}

void flush_async(std::uint32_t timeout_ms) {
    auto &lg = logger();
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
    for (;;) {
        if (lg.count_approx.load(std::memory_order_acquire) == 0 &&
            !lg.emitting.load(std::memory_order_acquire) &&
            !lg.consumer_paused.load(std::memory_order_relaxed)) {
            // 再次确认状态稳定，确保最后一批 fwrite 已离开消费者线程
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if (lg.count_approx.load(std::memory_order_acquire) == 0 &&
                !lg.emitting.load(std::memory_order_acquire)) {
                return;
            }
        }
        if (Clock::now() >= deadline) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void shutdown_async() {
    logger().shutdown();
}

void configure_async_for_test(bool force_journal, bool pause_consumer,
                              double rate_per_sec, std::size_t burst_sz) {
    auto &lg = logger();
    // 先等待旧积压排空再切换模式，保证测试断言确定性
    const auto deadline = Clock::now() + std::chrono::milliseconds(2000);
    while (lg.count_approx.load(std::memory_order_acquire) > 0 && Clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    {
        std::lock_guard<std::mutex> lk(lg.out_mu);
        lg.journal_active.store(force_journal, std::memory_order_relaxed);
    }
    lg.consumer_paused.store(pause_consumer, std::memory_order_relaxed);
    lg.rate_per_sec.store(rate_per_sec, std::memory_order_relaxed);
    lg.burst.store(burst_sz, std::memory_order_relaxed);
    lg.cv.notify_all();
}

AsyncStats async_stats() {
    auto &lg = logger();
    AsyncStats s;
    s.enqueued = lg.enqueued.load(std::memory_order_relaxed);
    s.written_journal = lg.written_journal.load(std::memory_order_relaxed);
    s.written_stderr = lg.written_stderr.load(std::memory_order_relaxed);
    s.dropped_low = lg.dropped_low.load(std::memory_order_relaxed);
    s.ratelimited = lg.ratelimited.load(std::memory_order_relaxed);
    s.sync_overflow_warn_error = lg.sync_overflow_warn_error.load(std::memory_order_relaxed);
    s.journal_errors = lg.journal_errors.load(std::memory_order_relaxed);
    s.suppressed_summary_emitted = lg.suppressed_summary_emitted.load(std::memory_order_relaxed);
    s.journal_active = lg.journal_active.load(std::memory_order_relaxed);
    s.consumer_paused = lg.consumer_paused.load(std::memory_order_relaxed);
    s.ring_capacity = kRingCapacity;
    s.ring_used = lg.count_approx.load(std::memory_order_relaxed);
    return s;
}

} // namespace libliui::log


extern "C" {

libliui_result libliui_log_write_message(int level, const char *module,
                                         const char *message, size_t message_len) {
    if (level < LIBLIUI_LOG_LEVEL_DEBUG || level > LIBLIUI_LOG_LEVEL_ERROR ||
        (message == nullptr && message_len != 0)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto lvl = static_cast<libliui::log::Level>(level);
    try {
        if (module != nullptr && module[0] != '\0') {
            libliui::log::write_module(lvl, module,
                                       std::string_view(message != nullptr ? message : "", message_len));
        } else {
            libliui::log::write(lvl, std::string_view(message != nullptr ? message : "", message_len));
        }
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    return LIBLIUI_RESULT_OK;
}

int libliui_log_min_level_get(void) {
    return static_cast<int>(libliui::log::min_level.load(std::memory_order_relaxed));
}

libliui_result libliui_log_min_level_set(int level) {
    if (level < LIBLIUI_LOG_LEVEL_DEBUG || level > LIBLIUI_LOG_LEVEL_ERROR) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui::log::min_level.store(static_cast<libliui::log::Level>(level), std::memory_order_relaxed);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_log_flush(uint32_t timeout_ms) {
    libliui::log::flush_async(timeout_ms);
    return LIBLIUI_RESULT_OK;
}

void libliui_log_shutdown(void) {
    libliui::log::shutdown_async();
}

void libliui_log_configure_async_for_test(bool force_journal, bool pause_consumer,
                                          double rate_per_sec, size_t burst) {
    libliui::log::configure_async_for_test(force_journal, pause_consumer, rate_per_sec, burst);
}

libliui_result libliui_log_async_stats_get(libliui_log_async_stats *out_stats) {
    if (out_stats == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto s = libliui::log::async_stats();
    libliui_log_async_stats out{};
    out.enqueued = s.enqueued;
    out.written_journal = s.written_journal;
    out.written_stderr = s.written_stderr;
    out.dropped_low = s.dropped_low;
    out.ratelimited = s.ratelimited;
    out.sync_overflow_warn_error = s.sync_overflow_warn_error;
    out.journal_errors = s.journal_errors;
    out.suppressed_summary_emitted = s.suppressed_summary_emitted;
    out.journal_active = s.journal_active;
    out.consumer_paused = s.consumer_paused;
    out.ring_capacity = s.ring_capacity;
    out.ring_used = s.ring_used;
    *out_stats = out;
    return LIBLIUI_RESULT_OK;
}

void *libliui_log_context_enter(const char *session_id, size_t session_len,
                                const char *turn_id, size_t turn_len,
                                const char *request_id, size_t request_len) {
    try {
        auto *heap_scope = new libliui::log::ContextScope(
            session_id != nullptr ? std::string_view(session_id, session_len) : std::string_view{},
            turn_id != nullptr ? std::string_view(turn_id, turn_len) : std::string_view{},
            request_id != nullptr ? std::string_view(request_id, request_len) : std::string_view{});
        return heap_scope;
    } catch (...) {
        return nullptr;
    }
}

void libliui_log_context_leave(void *handle) {
    delete static_cast<libliui::log::ContextScope *>(handle);
}

} // extern "C"
