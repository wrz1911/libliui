// Original libliui optional network module; backed by a resident libcurl CURLM reactor.
// See NOTICE.md for the libcurl dependency and license record.

#include "libliui/net/http.h"

#include <curl/curl.h>

#include <sys/eventfd.h>
#include <poll.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <condition_variable>

namespace {

constexpr std::uint32_t default_timeout_ms = 30000;
constexpr std::size_t request_r10_size =
    offsetof(libliui_net_request, connect_timeout_ms);
constexpr std::size_t response_r10_size =
    offsetof(libliui_net_response, namelookup_us);
constexpr std::size_t max_easy_pool = 32;
constexpr std::int64_t active_tick_ms = 5;

std::int64_t steady_now_ms() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

CURLcode global_init_once() {
    static std::once_flag once;
    static CURLcode result = CURLE_OK;
    std::call_once(once, [] {
        result = curl_global_init(CURL_GLOBAL_DEFAULT);
    });
    return result;
}

// CURLSH 锁回调：按 lock data 类型分槽 recursive_mutex（官方推荐模式）。
std::array<std::recursive_mutex, 8> g_share_locks;

void share_lock_cb(CURL *, curl_lock_data data,
                                curl_lock_access, void *) {
    const int idx = (static_cast<int>(data) >= 0 &&
                     static_cast<int>(data) < 8)
                        ? static_cast<int>(data)
                        : 0;
    try {
        g_share_locks[idx].lock();
    } catch (...) {
    }
}

void share_unlock_cb(CURL *, curl_lock_data data, void *) {
    const int idx = (static_cast<int>(data) >= 0 &&
                     static_cast<int>(data) < 8)
                        ? static_cast<int>(data)
                        : 0;
    try {
        g_share_locks[idx].unlock();
    } catch (...) {
    }
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return text != nullptr || length == 0;
}

bool valid_request(const libliui_net_request *request) noexcept {
    return request != nullptr &&
           request->struct_size >= offsetof(libliui_net_request, cancel) &&
           valid_text(request->method, request->method_length) &&
           valid_text(request->url, request->url_length) &&
           valid_text(request->headers, request->headers_length) &&
           (request->body != nullptr || request->body_length == 0);
}

struct CurlList {
    curl_slist *value = nullptr;
    ~CurlList() {
        if (value != nullptr) {
            curl_slist_free_all(value);
        }
    }
    CurlList(const CurlList &) = delete;
    CurlList &operator=(const CurlList &) = delete;
    CurlList() = default;
    CurlList(CurlList &&other) noexcept
        : value(std::exchange(other.value, nullptr)) {}
    CurlList &operator=(CurlList &&other) noexcept {
        if (this != &other) {
            if (value != nullptr) curl_slist_free_all(value);
            value = std::exchange(other.value, nullptr);
        }
        return *this;
    }
};

std::optional<CurlList> build_header_list(std::string_view text) {
    CurlList list;
    while (!text.empty()) {
        const size_t newline = text.find('\n');
        std::string_view line = text.substr(0, newline);
        text = newline == std::string_view::npos
                   ? std::string_view{}
                   : text.substr(newline + 1);
        while (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.empty()) {
            continue;
        }
        std::string copy(line);
        curl_slist *appended = curl_slist_append(list.value, copy.c_str());
        if (appended == nullptr) {
            return std::nullopt;
        }
        list.value = appended;
    }
    // 禁止 Expect: 100-continue（空头覆盖 libcurl 默认行为，R10 计划明确要求）。
    curl_slist *appended = curl_slist_append(list.value, "Expect:");
    if (appended == nullptr) {
        return std::nullopt;
    }
    list.value = appended;
    return list;
}

struct Capture {
    std::string body;
    std::string headers;
    bool oom = false;
    bool non_ok = false;
    bool is_sse = false;
    CURL *easy = nullptr;
};

struct SyncItem {
    uint32_t kind = 1; // 1 = body chunk, 2 = header line
    std::string bytes;
};

struct AsyncItem {
    uint32_t type = 1;
    uint32_t status_code = 0;
    uint32_t result = LIBLIUI_RESULT_OK;
    uint32_t cancelled = 0;
    std::string data;
    uint64_t namelookup_us = 0;
    uint64_t connect_us = 0;
    uint64_t tls_us = 0;
    uint64_t ttfb_us = 0;
    uint64_t num_connects = 0;
    uint64_t total_us = 0;
};

struct Job;

struct AsyncState {
    int efd = -1;
    std::mutex mu;
    std::condition_variable cv;
    std::deque<AsyncItem> queue;
    std::string last_data;
    bool finished = false;
    std::weak_ptr<Job> job_ref;

    AsyncState() : efd(::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) {}

    ~AsyncState() {
        if (efd >= 0) {
            (void)::close(efd);
        }
    }

    void push(AsyncItem item, bool is_done) {
        {
            std::lock_guard<std::mutex> lk(mu);
            if (finished) {
                return;
            }
            if (is_done) {
                finished = true;
            }
            queue.push_back(std::move(item));
            if (efd >= 0) {
                const uint64_t one = 1;
                (void)!::write(efd, &one, sizeof(one));
            }
        }
        if (is_done) {
            cv.notify_all();
        }
    }
};

struct Job {
    std::string method;
    std::string url;
    std::string headers_text;
    std::string body_str;
    std::uint32_t timeout_ms = default_timeout_ms;
    std::uint32_t connect_timeout_ms = 0;
    std::uint32_t idle_timeout_ms = 0;
    bool follow_redirects = false;
    bool capture_body = true;
    bool is_stream = false;
    bool is_async = false;

    libliui_net_chunk_fn on_chunk = nullptr;
    void *chunk_userdata = nullptr;
    libliui_net_header_fn on_headers = nullptr;
    void *header_userdata = nullptr;
    libliui_net_cancel_fn cancel_cb = nullptr;
    void *cancel_userdata = nullptr;

    CURL *easy = nullptr;
    CurlList header_list;
    Capture cap;
    std::shared_ptr<AsyncState> async;
    std::atomic<bool> caller_stop{false};
    std::atomic<bool> aborted_by_cancel{false};
    std::atomic<bool> idle_timed_out_flag{false};
    std::atomic<std::int64_t> last_activity_ms{0};

    // 同步模式状态（mu 保护 items/finished）
    std::mutex mu;
    std::condition_variable cv;
    std::deque<SyncItem> items;
    bool finished = false;
    bool in_multi = false;

    // finish 结果（finished=true 前由 reactor 写好）
    libliui_result result = LIBLIUI_RESULT_OK;
    long status_code = 0;
    uint64_t namelookup_us = 0;
    uint64_t connect_us = 0;
    uint64_t tls_us = 0;
    uint64_t ttfb_us = 0;
    uint64_t num_connects = 0;
    uint64_t total_us = 0;
};

class Reactor {
public:
    static Reactor &instance() {
        static Reactor r;
        return r;
    }

    void wakeup() noexcept {
        // 跨线程写 non-blocking eventfd 原子安全，立即唤醒监听 extra_fds 的 curl_multi_poll。
        // 不依赖 libcurl 编译宏 ENABLE_WAKEUP，也不用被 curl_multi_poll 拒绝的负 timeout。
        if (wake_efd_ >= 0) {
            const uint64_t one = 1;
            (void)!::write(wake_efd_, &one, sizeof(one));
        }
    }

    void submit(std::shared_ptr<Job> job) {
        job->last_activity_ms.store(steady_now_ms(), std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lk(inbox_mu_);
            inbox_.push_back(std::move(job));
        }
        wakeup();
    }

private:
    CURLM *multi = nullptr;
    int wake_efd_ = -1;
    CURLSH *share = nullptr;
    std::thread thread_;
    std::atomic<bool> stopping_{false};
    std::mutex inbox_mu_;
    std::deque<std::shared_ptr<Job>> inbox_;

    // 以下成员仅 reactor 线程访问：
    std::vector<CURL *> easy_pool_;
    std::vector<std::shared_ptr<Job>> active_;

    Reactor() {
        (void)global_init_once();
        multi = curl_multi_init();
        wake_efd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (multi != nullptr) {
            (void)curl_multi_setopt(multi, CURLMOPT_MAXCONNECTS, 64L);
        }
        share = curl_share_init();
        if (share != nullptr) {
            (void)curl_share_setopt(share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
            (void)curl_share_setopt(share, CURLSHOPT_SHARE,
                                    CURL_LOCK_DATA_SSL_SESSION);
            (void)curl_share_setopt(share, CURLSHOPT_LOCKFUNC, share_lock_cb);
            (void)curl_share_setopt(share, CURLSHOPT_UNLOCKFUNC,
                                    share_unlock_cb);
        }
        thread_ = std::thread([this] { run_loop(); });
    }

    ~Reactor() {
        stopping_.store(true);
        wakeup();
        if (thread_.joinable()) {
            thread_.join();
        }
        for (CURL *e : easy_pool_) {
            curl_easy_cleanup(e);
        }
        easy_pool_.clear();
        if (multi != nullptr) {
            curl_multi_cleanup(multi);
            multi = nullptr;
        }
        if (share != nullptr) {
            curl_share_cleanup(share);
            share = nullptr;
        }
        if (wake_efd_ >= 0) {
            (void)::close(wake_efd_);
            wake_efd_ = -1;
        }
    }

    void setup_easy(const std::shared_ptr<Job> &job) {
        CURL *easy = nullptr;
        if (!easy_pool_.empty()) {
            easy = easy_pool_.back();
            easy_pool_.pop_back();
            curl_easy_reset(easy);
        } else {
            easy = curl_easy_init();
        }
        job->easy = easy;
        job->cap = Capture{};
        job->cap.easy = easy;
        job->cap.non_ok = false;

        auto hl = build_header_list(job->headers_text);
        if (hl) {
            job->header_list.value = hl->value;
            hl->value = nullptr;
        }
        // job->header_list 析构时释放 curl_slist；Job 释放时机在 remove_handle 之后。

        const std::uint32_t timeout =
            job->timeout_ms != 0 ? job->timeout_ms : default_timeout_ms;
        const std::uint32_t conn_timeout =
            job->connect_timeout_ms != 0
                ? job->connect_timeout_ms
                : std::min<std::uint32_t>(timeout, 10000u);
        curl_easy_setopt(easy, CURLOPT_URL, job->url.c_str());
        curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(easy, CURLOPT_DNS_CACHE_TIMEOUT, 300L);
        curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS,
                         static_cast<long>(timeout));
        curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS,
                         static_cast<long>(conn_timeout));
        curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION,
                         job->follow_redirects ? 1L : 0L);
        if (job->follow_redirects) {
            curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 5L);
        }
        curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(easy, CURLOPT_TCP_NODELAY, 1L);
        const auto *ver = curl_version_info(CURLVERSION_NOW);
        if (ver != nullptr &&
            (ver->features & CURL_VERSION_HTTP2) != 0) {
            curl_easy_setopt(easy, CURLOPT_HTTP_VERSION,
                             CURL_HTTP_VERSION_2TLS);
        }
        if (share != nullptr) {
            curl_easy_setopt(easy, CURLOPT_SHARE, share);
        }
        // 取消/空闲检查由主循环 5ms tick + 队列阻塞短等完成，关闭 progress 回调省开销。
        curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 1L);
        curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &Reactor::write_body_cb);
        curl_easy_setopt(easy, CURLOPT_WRITEDATA, job.get());
        curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION,
                         &Reactor::write_headers_cb);
        curl_easy_setopt(easy, CURLOPT_HEADERDATA, job.get());
        if (job->header_list.value != nullptr) {
            curl_easy_setopt(easy, CURLOPT_HTTPHEADER,
                             job->header_list.value);
        }
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, job->method.c_str());
        const bool has_body = !job->body_str.empty();
        const bool sends_body = has_body || job->method == "POST" ||
                                job->method == "PUT" || job->method == "PATCH";
        if (sends_body) {
            curl_easy_setopt(easy, CURLOPT_POSTFIELDS,
                             has_body ? job->body_str.data() : "");
            curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE,
                             static_cast<curl_off_t>(job->body_str.size()));
        }
        if (job->method == "HEAD") {
            curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
        }
    }

    static size_t write_body_cb(char *data, size_t size, size_t count,
                                void *userdata) {
        const size_t bytes = size * count;
        auto *job = static_cast<Job *>(userdata);
        Capture &cap = job->cap;
        if (job->caller_stop.load(std::memory_order_relaxed)) {
            return 0;
        }
        job->last_activity_ms.store(steady_now_ms(),
                                    std::memory_order_relaxed);
        long status = 0;
        if (cap.easy != nullptr) {
            if (curl_easy_getinfo(cap.easy, CURLINFO_RESPONSE_CODE, &status) ==
                CURLE_OK) {
                if (status >= 200) {
                    cap.non_ok = (status < 200 || status >= 300);
                }
            }
        }
        const bool want_body = !job->is_stream || job->capture_body ||
                               cap.non_ok || !cap.is_sse;
        if (want_body && bytes != 0) {
            try {
                cap.body.append(data, bytes);
            } catch (...) {
                cap.oom = true;
                return 0;
            }
        }
        // 非 2xx 响应只收完整错误 body，绝不喂流式 chunk / header 流（R4 契约保持）。
        if (job->is_stream && !cap.non_ok && bytes != 0) {
            if (job->is_async) {
                auto as = job->async;
                if (as) {
                    as->push(AsyncItem{1, static_cast<uint32_t>(status),
                                       LIBLIUI_RESULT_OK, 0,
                                       std::string(data, bytes)},
                             false);
                }
            } else {
                {
                    std::lock_guard<std::mutex> lk(job->mu);
                    job->items.push_back(SyncItem{1, std::string(data, bytes)});
                }
                job->cv.notify_all();
            }
        }
        return bytes;
    }

    static size_t write_headers_cb(char *data, size_t size, size_t count,
                                   void *userdata) {
        const size_t bytes = size * count;
        auto *job = static_cast<Job *>(userdata);
        Capture &cap = job->cap;
        if (job->caller_stop.load(std::memory_order_relaxed)) {
            return 0;
        }
        try {
            cap.headers.append(data, bytes);
        } catch (...) {
            cap.oom = true;
            return 0;
        }
        long status = 0;
        if (cap.easy != nullptr &&
            curl_easy_getinfo(cap.easy, CURLINFO_RESPONSE_CODE, &status) ==
                CURLE_OK &&
            status >= 200) {
            cap.non_ok = (status < 200 || status >= 300);
        }
        std::string_view line(data, bytes);
        while (!line.empty() &&
               (line.back() == '\r' || line.back() == '\n')) {
            line.remove_suffix(1);
        }
        // 检测 Content-Type: text/event-stream（大小写不敏感子串匹配）。
        if (line.size() > 13) {
            std::string low;
            low.reserve(line.size());
            for (char ch : line) {
                low.push_back(
                    (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch + 32)
                                             : ch);
            }
            if (low.rfind("content-type:", 0) == 0 &&
                low.find("text/event-stream") != std::string::npos) {
                cap.is_sse = true;
            } else if (low.rfind("content-type:", 0) == 0) {
                cap.is_sse = false;
            }
        }
        if (job->is_stream && !cap.non_ok && !line.empty() &&
            (job->on_headers != nullptr || job->is_async)) {
            std::string copy(line);
            if (job->is_async) {
                auto as = job->async;
                if (as) {
                    as->push(AsyncItem{3, static_cast<uint32_t>(status),
                                       LIBLIUI_RESULT_OK, 0,
                                       std::move(copy)},
                             false);
                }
            } else {
                {
                    std::lock_guard<std::mutex> lk(job->mu);
                    job->items.push_back(SyncItem{2, std::move(copy)});
                }
                job->cv.notify_all();
            }
        }
        return bytes;
    }

    void collect_info(const std::shared_ptr<Job> &job) {
        if (job->easy == nullptr) {
            return;
        }
        long status = 0;
        if (curl_easy_getinfo(job->easy, CURLINFO_RESPONSE_CODE, &status) ==
            CURLE_OK) {
            job->status_code = status;
        }
        curl_off_t v = 0;
        if (curl_easy_getinfo(job->easy, CURLINFO_NAMELOOKUP_TIME_T, &v) ==
            CURLE_OK) {
            job->namelookup_us = v > 0 ? static_cast<uint64_t>(v) : 0;
        }
        v = 0;
        if (curl_easy_getinfo(job->easy, CURLINFO_CONNECT_TIME_T, &v) ==
            CURLE_OK) {
            job->connect_us = v > 0 ? static_cast<uint64_t>(v) : 0;
        }
        v = 0;
        if (curl_easy_getinfo(job->easy, CURLINFO_APPCONNECT_TIME_T, &v) ==
            CURLE_OK) {
            job->tls_us = v > 0 ? static_cast<uint64_t>(v) : 0;
        }
        v = 0;
        if (curl_easy_getinfo(job->easy, CURLINFO_STARTTRANSFER_TIME_T, &v) ==
            CURLE_OK) {
            job->ttfb_us = v > 0 ? static_cast<uint64_t>(v) : 0;
        }
        v = 0;
        if (curl_easy_getinfo(job->easy, CURLINFO_TOTAL_TIME_T, &v) ==
            CURLE_OK) {
            job->total_us = v > 0 ? static_cast<uint64_t>(v) : 0;
        }
        long conns = 0;
        if (curl_easy_getinfo(job->easy, CURLINFO_NUM_CONNECTS, &conns) ==
            CURLE_OK) {
            job->num_connects = conns > 0 ? static_cast<uint64_t>(conns) : 0;
        }
    }

    static libliui_result map_result(const Job &job, CURLcode res) {
        if (job.cap.oom || res == CURLE_OUT_OF_MEMORY) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        if (job.aborted_by_cancel.load(std::memory_order_relaxed)) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (job.idle_timed_out_flag.load(std::memory_order_relaxed)) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (job.caller_stop.load(std::memory_order_relaxed)) {
            // on_chunk / on_headers 主动短路（如 SSE [DONE]）按正常完成返回已收内容。
            return LIBLIUI_RESULT_OK;
        }
        if (res == CURLE_OK) {
            return LIBLIUI_RESULT_OK;
        }
        if (res == CURLE_URL_MALFORMAT) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (res == CURLE_UNSUPPORTED_PROTOCOL) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        return LIBLIUI_RESULT_PLATFORM;
    }

    // 完成回调必须在 remove_handle 之后调用（CURLMSG_DONE 指针在 remove 后失效，因此 res 已先拷贝）。
    void complete_job(const std::shared_ptr<Job> &job, CURLcode res) {
        job->result = map_result(*job, res);
        if (job->in_multi && multi != nullptr && job->easy != nullptr) {
            (void)curl_multi_remove_handle(multi, job->easy);
        }
        job->in_multi = false;

        if (job->easy != nullptr) {
            CURL *e = job->easy;
            curl_easy_reset(e);
            job->easy = nullptr;
            if (easy_pool_.size() < max_easy_pool) {
                easy_pool_.push_back(e);
            } else {
                curl_easy_cleanup(e);
            }
        }
        if (job->header_list.value != nullptr) {
            curl_slist_free_all(job->header_list.value);
            job->header_list.value = nullptr;
        }

        if (job->is_async) {
            auto as = job->async;
            if (as) {
                AsyncItem done;
                done.type = 2;
                done.status_code = static_cast<uint32_t>(job->status_code);
                done.result = static_cast<uint32_t>(job->result);
                done.cancelled =
                    job->aborted_by_cancel.load(std::memory_order_relaxed)
                        ? 1
                        : 0;
                done.namelookup_us = job->namelookup_us;
                done.connect_us = job->connect_us;
                done.tls_us = job->tls_us;
                done.ttfb_us = job->ttfb_us;
                done.num_connects = job->num_connects;
                done.total_us = job->total_us;
                as->push(std::move(done), true);
            }
        } else {
            {
                std::lock_guard<std::mutex> lk(job->mu);
                job->finished = true;
            }
            job->cv.notify_all();
        }
    }

    void run_loop() {
        while (true) {
            if (stopping_.load()) {
                // 进程退出：取消全部在途任务并返回。
                for (auto &job : active_) {
                    collect_info(job);
                    complete_job(job, CURLE_ABORTED_BY_CALLBACK);
                }
                active_.clear();
                std::deque<std::shared_ptr<Job>> rest;
                {
                    std::lock_guard<std::mutex> lk(inbox_mu_);
                    rest.swap(inbox_);
                }
                for (auto &job : rest) {
                    complete_job(job, CURLE_ABORTED_BY_CALLBACK);
                }
                break;
            }

            std::deque<std::shared_ptr<Job>> fresh;
            {
                std::lock_guard<std::mutex> lk(inbox_mu_);
                fresh.swap(inbox_);
            }
            for (const auto &job : fresh) {
                if (job->caller_stop.load(std::memory_order_relaxed)) {
                    complete_job(job, CURLE_ABORTED_BY_CALLBACK);
                    continue;
                }
                setup_easy(job);
                if (job->easy == nullptr) {
                    job->result = LIBLIUI_RESULT_OUT_OF_MEMORY;
                    complete_job(job, CURLE_OUT_OF_MEMORY);
                    continue;
                }
                if (job->header_list.value == nullptr &&
                    !job->headers_text.empty()) {
                    // header 构建失败 OOM 已在 build 返回 nullopt，交由 curl 执行或拒绝。
                }
                if (curl_multi_add_handle(multi, job->easy) != CURLM_OK) {
                    complete_job(job, CURLE_FAILED_INIT);
                    continue;
                }
                job->in_multi = true;
                active_.push_back(job);
            }

            int running = 0;
            (void)curl_multi_perform(multi, &running);

            int msgs_left = 0;
            while (CURLMsg *msg = curl_multi_info_read(multi, &msgs_left)) {
                if (msg->msg != CURLMSG_DONE) {
                    continue;
                }
                CURL *easy = msg->easy_handle;
                const CURLcode res = msg->data.result;
                for (size_t i = 0; i < active_.size(); ++i) {
                    if (active_[i]->easy == easy) {
                        auto job = active_[i];
                        active_.erase(active_.begin() +
                                      static_cast<std::ptrdiff_t>(i));
                        collect_info(job);
                        complete_job(job, res);
                        break;
                    }
                }
            }

            const std::int64_t now = steady_now_ms();
            for (size_t i = 0; i < active_.size();) {
                auto job = active_[i];
                bool stop_it =
                    job->caller_stop.load(std::memory_order_relaxed);
                if (!stop_it && job->idle_timeout_ms > 0 &&
                    now - job->last_activity_ms.load(
                              std::memory_order_relaxed) >=
                        static_cast<std::int64_t>(job->idle_timeout_ms)) {
                    job->idle_timed_out_flag.store(true,
                                                  std::memory_order_relaxed);
                    job->caller_stop.store(true, std::memory_order_relaxed);
                    stop_it = true;
                }
                if (!stop_it && job->is_async &&
                    job->cancel_cb != nullptr) {
                    bool cb = false;
                    try {
                        cb = job->cancel_cb(job->cancel_userdata);
                    } catch (...) {
                        cb = true;
                    }
                    if (cb) {
                        job->aborted_by_cancel.store(true,
                                                    std::memory_order_relaxed);
                        job->caller_stop.store(true,
                                              std::memory_order_relaxed);
                        stop_it = true;
                    }
                }
                if (stop_it) {
                    active_.erase(active_.begin() +
                                  static_cast<std::ptrdiff_t>(i));
                    collect_info(job);
                    complete_job(job, CURLE_ABORTED_BY_CALLBACK);
                    continue;
                }
                ++i;
            }

            // 有活跃任务时短 tick（5ms）保证取消/超时 <10ms；空闲时睡 10s 直到 eventfd 立即唤醒（零忙转）。
            curl_waitfd extra{static_cast<curl_socket_t>(wake_efd_), CURL_WAIT_POLLIN, 0};
            const long poll_timeout = active_.empty() ? 10000L : 5L;
            int numfds = 0;
            const CURLMcode pmc = curl_multi_poll(
                multi, &extra, 1, poll_timeout, &numfds);
            if (extra.revents & CURL_WAIT_POLLIN) {
                uint64_t v = 0;
                while (::read(wake_efd_, &v, sizeof(v)) == sizeof(v)) {
                }
            }
            if (pmc != CURLM_OK) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(5));
            }
        }
    }
};

std::shared_ptr<Job> make_job_from_public(
    const libliui_net_request *request, bool is_stream,
    libliui_net_chunk_fn on_chunk, void *chunk_userdata) {
    auto job = std::make_shared<Job>();
    job->method = request->method_length != 0
                      ? std::string(request->method, request->method_length)
                      : std::string("GET");
    job->url.assign(request->url, request->url_length);
    if (request->headers_length != 0) {
        job->headers_text.assign(request->headers, request->headers_length);
    }
    if (request->body_length != 0) {
        job->body_str.assign(static_cast<const char *>(request->body),
                             request->body_length);
    }
    job->timeout_ms = request->timeout_ms;
    job->follow_redirects = request->follow_redirects;
    job->is_stream = is_stream;
    job->on_chunk = on_chunk;
    job->chunk_userdata = chunk_userdata;

    const bool has_r10 =
        request->struct_size >= request_r10_size;
    if (has_r10) {
        job->connect_timeout_ms = request->connect_timeout_ms;
        job->idle_timeout_ms = request->idle_timeout_ms;
        // 非流式 perform 始终捕获 body；流式按 capture_body 字段。
        job->capture_body = is_stream ? request->capture_body : true;
        job->on_headers = request->on_headers;
        job->header_userdata = request->header_userdata;
    } else {
        job->capture_body = true;
    }
    if (request->struct_size >= request_r10_size) {
        job->cancel_cb = request->cancel;
        job->cancel_userdata = request->cancel_userdata;
    }
    return job;
}

libliui_result run_sync_job(const std::shared_ptr<Job> &job,
                            libliui_net_response *out_response) {
    Reactor::instance().submit(job);
    bool stop_callbacks = false;
    for (;;) {
        std::deque<SyncItem> batch;
        {
            std::unique_lock<std::mutex> lk(job->mu);
            if (!job->finished && job->items.empty()) {
                (void)job->cv.wait_for(
                    lk, std::chrono::milliseconds(active_tick_ms), [&] {
                        return job->finished || !job->items.empty();
                    });
            }
            if (!job->finished && job->items.empty() && !stop_callbacks) {
                lk.unlock();
                // 5ms 间隔检查用户取消谓词（在调用线程执行，绝不在 reactor 线程执行用户代码）。
                if (job->cancel_cb != nullptr) {
                    bool want_cancel = false;
                    try {
                        want_cancel = job->cancel_cb(job->cancel_userdata);
                    } catch (...) {
                        want_cancel = true;
                    }
                    if (want_cancel) {
                        stop_callbacks = true;
                        job->aborted_by_cancel.store(
                            true, std::memory_order_relaxed);
                        job->caller_stop.store(true,
                                              std::memory_order_relaxed);
                        Reactor::instance().wakeup();
                    }
                }
                continue;
            }
            batch.swap(job->items);
        }

        for (const auto &item : batch) {
            if (stop_callbacks) {
                break;
            }
            bool ok = true;
            if (item.kind == 1 && job->on_chunk != nullptr) {
                try {
                    ok = job->on_chunk(
                        job->chunk_userdata, item.bytes.data(),
                        static_cast<std::uint32_t>(item.bytes.size()));
                } catch (...) {
                    ok = false;
                }
            } else if (item.kind == 2 && job->on_headers != nullptr) {
                try {
                    ok = job->on_headers(
                        job->header_userdata, item.bytes.data(),
                        static_cast<std::uint32_t>(item.bytes.size()));
                } catch (...) {
                    ok = false;
                }
            }
            if (!ok) {
                stop_callbacks = true;
                job->caller_stop.store(true, std::memory_order_relaxed);
                Reactor::instance().wakeup();
            }
        }

        {
            std::lock_guard<std::mutex> lk(job->mu);
            if (job->finished &&
                (stop_callbacks || job->items.empty())) {
                break;
            }
        }
    }

    // job->finished == true 后 reactor 不再触碰 job 的任何字段；本函数持有 shared_ptr 直到拷贝完成。
    libliui_result result = job->result;
    if (result != LIBLIUI_RESULT_OK) {
        out_response->status_code = static_cast<std::uint32_t>(job->status_code);
        if (out_response->struct_size >= response_r10_size) {
            out_response->namelookup_us = job->namelookup_us;
            out_response->connect_us = job->connect_us;
            out_response->tls_us = job->tls_us;
            out_response->ttfb_us = job->ttfb_us;
            out_response->num_connects = job->num_connects;
            out_response->total_us = job->total_us;
        }
        return result;
    }
    if (job->cap.body.size() >
            std::numeric_limits<std::uint32_t>::max() ||
        job->cap.headers.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    void *body = std::malloc(job->cap.body.size() + 1);
    void *response_headers = std::malloc(job->cap.headers.size() + 1);
    if (body == nullptr || response_headers == nullptr) {
        std::free(body);
        std::free(response_headers);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(body, job->cap.body.data(), job->cap.body.size());
    static_cast<char *>(body)[job->cap.body.size()] = '\0';
    std::memcpy(response_headers, job->cap.headers.data(),
                job->cap.headers.size());
    static_cast<char *>(response_headers)[job->cap.headers.size()] = '\0';

    out_response->status_code = static_cast<std::uint32_t>(job->status_code);
    out_response->body = body;
    out_response->body_length =
        static_cast<std::uint32_t>(job->cap.body.size());
    out_response->headers = response_headers;
    out_response->headers_length =
        static_cast<std::uint32_t>(job->cap.headers.size());
    if (out_response->struct_size >= response_r10_size) {
        out_response->namelookup_us = job->namelookup_us;
        out_response->connect_us = job->connect_us;
        out_response->tls_us = job->tls_us;
        out_response->ttfb_us = job->ttfb_us;
        out_response->num_connects = job->num_connects;
        out_response->total_us = job->total_us;
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result perform_http(const libliui_net_request *request,
                            libliui_net_response *out_response,
                            bool is_stream,
                            libliui_net_chunk_fn on_chunk,
                            void *chunk_userdata) {
    if (out_response == nullptr ||
        out_response->struct_size < response_r10_size ||
        !valid_request(request) || request->url == nullptr ||
        request->url_length == 0 ||
        (is_stream && on_chunk == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_response->status_code = 0;
    out_response->body = nullptr;
    out_response->body_length = 0;
    out_response->headers = nullptr;
    out_response->headers_length = 0;
    if (global_init_once() != CURLE_OK) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    try {
        auto job = make_job_from_public(request, is_stream, on_chunk,
                                        chunk_userdata);
        if (job->header_list.value == nullptr && request->headers_length != 0) {
            // 构建检查在 setup_easy 进行；这里预检内存无需额外做事。
        }
        return run_sync_job(job, out_response);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

} // namespace

struct libliui_net_async_handle {
    std::shared_ptr<AsyncState> state;
};

extern "C" const char *
libliui_net_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported network operation";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "network/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal network error";
    }
    return "unknown network error";
}

extern "C" libliui_result
libliui_net_http_perform(const libliui_net_request *request,
                         libliui_net_response *out_response) {
    return perform_http(request, out_response, false, nullptr, nullptr);
}

extern "C" libliui_result
libliui_net_http_stream(const libliui_net_stream_request *request,
                        libliui_net_response *out_response) {
    if (request == nullptr ||
        request->struct_size < sizeof(*request) ||
        request->request == nullptr || request->on_chunk == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return perform_http(request->request, out_response, true,
                        request->on_chunk, request->userdata);
}

extern "C" void
libliui_net_response_destroy(libliui_net_response *response) {
    if (response == nullptr) {
        return;
    }
    std::free(response->body);
    std::free(response->headers);
    response->body = nullptr;
    response->body_length = 0;
    response->headers = nullptr;
    response->headers_length = 0;
    response->status_code = 0;
    if (response->struct_size >= response_r10_size) {
        response->namelookup_us = 0;
        response->connect_us = 0;
        response->tls_us = 0;
        response->ttfb_us = 0;
        response->num_connects = 0;
        response->total_us = 0;
    }
}

extern "C" libliui_result
libliui_net_async_start(const libliui_net_stream_request *request,
                        libliui_net_async_handle **out_handle) {
    if (out_handle == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handle = nullptr;
    if (request == nullptr ||
        request->struct_size < sizeof(*request) ||
        request->request == nullptr ||
        !valid_request(request->request) ||
        request->request->url == nullptr ||
        request->request->url_length == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (global_init_once() != CURLE_OK) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    try {
        auto state = std::make_shared<AsyncState>();
        if (state->efd < 0) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        auto job = make_job_from_public(request->request, true, nullptr,
                                        nullptr);
        job->is_async = true;
        job->async = state;
        state->job_ref = job;
        auto handle = std::make_unique<libliui_net_async_handle>();
        handle->state = state;
        Reactor::instance().submit(job);
        *out_handle = handle.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" int
libliui_net_async_event_fd(libliui_net_async_handle *handle) {
    if (handle == nullptr || !handle->state) {
        return -1;
    }
    return handle->state->efd;
}

extern "C" libliui_result
libliui_net_async_read_event(libliui_net_async_handle *handle,
                             libliui_net_async_event *out_event) {
    if (handle == nullptr || !handle->state || out_event == nullptr ||
        out_event->struct_size < sizeof(*out_event)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    auto st = handle->state;
    AsyncItem item;
    {
        std::lock_guard<std::mutex> lk(st->mu);
        if (st->queue.empty()) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        item = std::move(st->queue.front());
        st->queue.pop_front();
        if (st->efd >= 0) {
            uint64_t val = 0;
            (void)::read(st->efd, &val, sizeof(val));
        }
        st->last_data = std::move(item.data);
    }
    out_event->type = item.type;
    out_event->status_code = item.status_code;
    out_event->data_length =
        static_cast<uint32_t>(st->last_data.size());
    out_event->cancelled = item.cancelled;
    out_event->result = item.result;
    out_event->data = st->last_data.data();
    out_event->namelookup_us = item.namelookup_us;
    out_event->connect_us = item.connect_us;
    out_event->tls_us = item.tls_us;
    out_event->ttfb_us = item.ttfb_us;
    out_event->num_connects = item.num_connects;
    out_event->total_us = item.total_us;
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_net_async_cancel(libliui_net_async_handle *handle) {
    if (handle == nullptr || !handle->state) {
        return;
    }
    auto st = handle->state;
    std::shared_ptr<Job> job = st->job_ref.lock();
    if (job) {
        job->aborted_by_cancel.store(true, std::memory_order_relaxed);
        job->caller_stop.store(true, std::memory_order_relaxed);
        Reactor::instance().wakeup();
    }
}

extern "C" void
libliui_net_async_destroy(libliui_net_async_handle *handle) {
    if (handle == nullptr) {
        return;
    }
    libliui_net_async_cancel(handle);
    auto st = handle->state;
    if (st) {
        std::unique_lock<std::mutex> lk(st->mu);
        // 等待 reactor 从 CURLM remove_handle 并投递 done 终态事件（正常 <5ms）。
        (void)st->cv.wait_for(lk, std::chrono::milliseconds(2000),
                              [&] { return st->finished; });
    }
    delete handle;
}
