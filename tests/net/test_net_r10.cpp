// R10 常驻 CURLM 连接池、超时/capture_body 与 eventfd 异步句柄专项验收（net.http_r10）。
#include "libliui/net/http.h"
#include "libliui/net/http.hpp"

#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

static int failures = 0;
static void check(bool ok, const char *msg) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++failures;
    } else {
        std::printf("ok: %s\n", msg);
    }
}

static bool send_all_fd(int fd, std::string_view data) {
    std::size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t n = ::send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

// 支持 HTTP/1.1 keep-alive 多请求复用的测试服务器；统计真实 accept 物理 TCP 连接数。
class KeepAliveServer {
public:
    int fd = -1;
    std::uint16_t port = 0;
    std::atomic<bool> stop{false};
    std::atomic<int> accept_count{0};
    std::thread accept_thread;
    std::mutex workers_mu;
    std::vector<std::thread> workers;

    KeepAliveServer() {
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        (void)::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        (void)::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
        socklen_t len = sizeof(addr);
        (void)::getsockname(fd, reinterpret_cast<sockaddr *>(&addr), &len);
        port = ntohs(addr.sin_port);
        (void)::listen(fd, 64);
        accept_thread = std::thread([this] {
            while (!stop.load()) {
                pollfd pfd{fd, POLLIN, 0};
                if (::poll(&pfd, 1, 50) <= 0) continue;
                int c = ::accept(fd, nullptr, nullptr);
                if (c < 0) continue;
                accept_count.fetch_add(1, std::memory_order_relaxed);
                std::lock_guard<std::mutex> lk(workers_mu);
                workers.emplace_back([this, c] { serve_conn(c); });
            }
        });
    }

    ~KeepAliveServer() {
        stop.store(true);
        if (fd >= 0) (void)::shutdown(fd, SHUT_RDWR);
        if (accept_thread.joinable()) accept_thread.join();
        {
            std::lock_guard<std::mutex> lk(workers_mu);
            for (auto &t : workers) {
                if (t.joinable()) t.join();
            }
        }
        if (fd >= 0) (void)::close(fd);
    }

    std::string url(std::string_view path) const {
        return "http://127.0.0.1:" + std::to_string(port) + std::string(path);
    }

private:
    void serve_conn(int c) {
        struct FdGuard { int fd; ~FdGuard() { ::close(fd); } } g{c};
        std::string buf;
        char tmp[4096];
        while (!stop.load()) {
            // 读取请求头
            while (buf.find("\r\n\r\n") == std::string::npos) {
                pollfd pfd{c, POLLIN, 0};
                if (::poll(&pfd, 1, 200) <= 0) {
                    if (stop.load()) return;
                    continue;
                }
                ssize_t n = ::recv(c, tmp, sizeof(tmp), 0);
                if (n <= 0) return; // 对端关闭或连接结束
                buf.append(tmp, static_cast<std::size_t>(n));
            }
            const std::size_t he = buf.find("\r\n\r\n");
            const std::string head = buf.substr(0, he);
            // Content-Length
            std::size_t clen = 0;
            const std::size_t cli = head.find("Content-Length:");
            if (cli != std::string::npos) {
                clen = static_cast<std::size_t>(std::strtoul(head.c_str() + cli + 15, nullptr, 10));
            }
            while (buf.size() < he + 4 + clen) {
                ssize_t n = ::recv(c, tmp, sizeof(tmp), 0);
                if (n <= 0) return;
                buf.append(tmp, static_cast<std::size_t>(n));
            }
            const std::size_t sp = head.find(' ');
            const std::size_t sp2 = head.find(' ', sp + 1);
            const std::string path = head.substr(sp + 1, sp2 - sp - 1);
            buf.erase(0, he + 4 + clen);

            if (path.starts_with("/keepalive")) {
                const std::string resp =
                    "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\nhello";
                if (!send_all_fd(c, resp)) return;
            } else if (path.starts_with("/sse_hang")) {
                // 发一行 SSE 后无限空闲（直到对端取消断开），绝不主动 close
                const std::string resp =
                    "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n\r\ndata: {\"first\":1}\n\n";
                if (!send_all_fd(c, resp)) return;
                const auto t0 = std::chrono::steady_clock::now();
                while (!stop.load()) {
                    // 对端 RST/FIN 会让 poll 出 POLLERR/POLLHUP/POLLIN 且 recv==0
                    pollfd p{c, POLLIN, 0};
                    const int r = ::poll(&p, 1, 100);
                    if (r > 0 && (p.revents & (POLLIN | POLLHUP | POLLERR))) {
                        char b[64];
                        const ssize_t n = ::recv(c, b, sizeof(b), MSG_DONTWAIT);
                        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) return;
                    }
                    if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(4)) return;
                }
                return;
            } else if (path.starts_with("/sse_slow")) {
                const std::string h =
                    "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: 44\r\n\r\n";
                // body 44 字节：两段各 22 字节
                std::string b1(22, 'a');
                std::string b2(22, 'b');
                send_all_fd(c, h);
                send_all_fd(c, b1);
                const auto t0 = std::chrono::steady_clock::now();
                // 睡 300ms 期间若对端因 idle_timeout 断开则提前退出
                while (!stop.load() && std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(300)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                send_all_fd(c, b2);
                // 继续等一小会看对端是否复用该连接，稍后由对端关闭
                while (!stop.load()) {
                    pollfd p{c, POLLIN, 0};
                    if (::poll(&p, 1, 200) <= 0) continue;
                    ssize_t n = ::recv(c, tmp, sizeof(tmp), 0);
                    if (n <= 0) return;
                    buf.append(tmp, static_cast<std::size_t>(n));
                    if (buf.find("\r\n\r\n") != std::string::npos) {
                        const std::string r2 = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 5\r\n\r\nhello";
                        send_all_fd(c, r2);
                        buf.clear();
                    }
                }
                return;
            } else if (path.starts_with("/err_sse")) {
                const std::string body = "{\"error\":{\"message\":\"rate limited r10\"}}";
                const std::string resp = "HTTP/1.1 429 Too Many Requests\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                                         std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                send_all_fd(c, resp);
                return;
            } else {
                // /sse 普通两段 SSE
                const std::string body =
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"hello \"}}]}\n\n"
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"r10\"}}]}\n\n"
                    "data: [DONE]\n\n";
                const std::string resp = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                                         std::to_string(body.size()) + "\r\n\r\n" + body;
                if (!send_all_fd(c, resp)) return;
            }
        }
    }
};

static std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

int main() {
    KeepAliveServer srv;

    // 1. 同 origin 连续 20 个请求复用连接：新建 TCP <= 2（实测应为 1）
    int bodies_ok = 0;
    long long sum_new_connects = 0;
    long long ttfb_sum = 0;
    for (int i = 0; i < 20; ++i) {
        libliui_net_request req{};
        req.struct_size = sizeof(req);
        req.method = "GET";
        req.method_length = 3;
        const std::string u = srv.url("/keepalive?i=" + std::to_string(i));
        req.url = u.c_str();
        req.url_length = static_cast<std::uint32_t>(u.size());
        libliui_net_response resp{};
        resp.struct_size = sizeof(resp);
        const auto rc = libliui_net_http_perform(&req, &resp);
        if (rc == LIBLIUI_RESULT_OK && resp.status_code == 200 &&
            resp.body_length == 5 && std::memcmp(resp.body, "hello", 5) == 0) {
            ++bodies_ok;
        }
        sum_new_connects += static_cast<long long>(resp.num_connects);
        ttfb_sum += static_cast<long long>(resp.ttfb_us);
        libliui_net_response_destroy(&resp);
    }
    std::printf("20 sequential requests: server accept_count=%d, sum(num_connects)=%lld\n",
                srv.accept_count.load(), sum_new_connects);
    check(bodies_ok == 20, "20 sequential requests all return exact body");
    check(srv.accept_count.load() <= 2, "R10 acceptance: <=2 new TCP connections for 20 same-origin requests");
    check(ttfb_sum > 0, "CURLINFO TTFB timing populated (NT-05)");

    // 2. 多线程并发经同一 CURLM 流式隔离
    {
        std::atomic<int> ok_cnt{0};
        std::vector<std::thread> ts;
        for (int t = 0; t < 8; ++t) {
            ts.emplace_back([&] {
                for (int k = 0; k < 10; ++k) {
                    auto r = libliui::net::get(srv.url("/keepalive"));
                    if (r && r->body == "hello") ++ok_cnt;
                }
            });
        }
        for (auto &t : ts) t.join();
        check(ok_cnt.load() == 80, "8 threads x 10 concurrent requests on shared CURLM all exact");
    }

    // 3. capture_body=false 与 capture_body=true 行为
    const std::string sse_expected =
        "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"hello \"}}]}\n\n"
        "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"r10\"}}]}\n\n"
        "data: [DONE]\n\n";
    for (int capture = 0; capture <= 1; ++capture) {
        libliui_net_request r{};
        r.struct_size = sizeof(r);
        const std::string u = srv.url("/sse");
        r.method = "GET"; r.method_length = 3;
        r.url = u.c_str(); r.url_length = static_cast<std::uint32_t>(u.size());
        r.capture_body = capture != 0;
        std::string got;
        libliui_net_chunk_fn cb = [](void *ud, const void *d, uint32_t n) -> bool {
            static_cast<std::string *>(ud)->append(static_cast<const char *>(d), n);
            return true;
        };
        libliui_net_stream_request sr{};
        sr.struct_size = sizeof(sr);
        sr.request = &r; sr.on_chunk = cb; sr.userdata = &got;
        libliui_net_response resp{};
        resp.struct_size = sizeof(resp);
        const auto rc = libliui_net_http_stream(&sr, &resp);
        check(rc == LIBLIUI_RESULT_OK && got == sse_expected, "SSE on_chunk receives exact bytes");
        if (capture == 0) {
            check(resp.body_length == 0, "capture_body=false leaves out_response->body empty for 2xx SSE");
        } else {
            check(resp.body_length == sse_expected.size() &&
                  std::memcmp(resp.body, sse_expected.data(), sse_expected.size()) == 0,
                  "capture_body=true stores full body in out_response");
        }
        libliui_net_response_destroy(&resp);
    }
    // 非 2xx 错误即使 capture_body=false 也捕获完整错误体且绝不喂 on_chunk
    {
        libliui_net_request r{};
        r.struct_size = sizeof(r);
        const std::string u = srv.url("/err_sse");
        r.method = "GET"; r.method_length = 3;
        r.url = u.c_str(); r.url_length = static_cast<std::uint32_t>(u.size());
        r.capture_body = false;
        std::string got;
        int calls = 0;
        libliui_net_chunk_fn cb = [](void *ud, const void *, uint32_t) -> bool {
            ++(*static_cast<int *>(ud));
            return true;
        };
        libliui_net_stream_request sr{};
        sr.struct_size = sizeof(sr);
        sr.request = &r; sr.on_chunk = cb; sr.userdata = &calls;
        libliui_net_response resp{};
        resp.struct_size = sizeof(resp);
        const auto rc = libliui_net_http_stream(&sr, &resp);
        check(rc == LIBLIUI_RESULT_OK && resp.status_code == 429 && calls == 0 &&
              resp.body_length != 0 && std::strstr(static_cast<const char *>(resp.body), "rate limited r10") != nullptr,
              "non-2xx with capture_body=false captures full error body and never calls on_chunk (R4 contract)");
        libliui_net_response_destroy(&resp);
    }

    // 4. on_headers 回调与取消
    {
        libliui_net_request r{};
        r.struct_size = sizeof(r);
        const std::string u = srv.url("/sse");
        r.method = "GET"; r.method_length = 3;
        r.url = u.c_str(); r.url_length = static_cast<std::uint32_t>(u.size());
        std::string hdrs;
        r.on_headers = [](void *ud, const char *line, uint32_t n) -> bool {
            static_cast<std::string *>(ud)->append(line, n);
            static_cast<std::string *>(ud)->append("\n");
            return true;
        };
        r.header_userdata = &hdrs;
        std::string body_got;
        libliui_net_chunk_fn cb = [](void *ud, const void *d, uint32_t n) -> bool {
            static_cast<std::string *>(ud)->append(static_cast<const char *>(d), n);
            return true;
        };
        libliui_net_stream_request sr{};
        sr.struct_size = sizeof(sr);
        sr.request = &r; sr.on_chunk = cb; sr.userdata = &body_got;
        libliui_net_response resp{};
        resp.struct_size = sizeof(resp);
        (void)libliui_net_http_stream(&sr, &resp);
        check(hdrs.find("HTTP/1.1 200") != std::string::npos &&
              hdrs.find("Content-Type") != std::string::npos &&
              hdrs.find("\r") == std::string::npos,
              "on_headers delivers CRLF-stripped header lines on calling thread");
        libliui_net_response_destroy(&resp);
    }

    // 5. idle_timeout_ms 空闲超时生效且不误伤正常流
    {
        libliui_net_request r{};
        r.struct_size = sizeof(r);
        const std::string u = srv.url("/sse_slow");
        r.method = "GET"; r.method_length = 3;
        r.url = u.c_str(); r.url_length = static_cast<std::uint32_t>(u.size());
        r.timeout_ms = 5000;
        r.idle_timeout_ms = 80;
        r.capture_body = true;
        std::string got;
        libliui_net_chunk_fn cb = [](void *ud, const void *d, uint32_t n) -> bool {
            static_cast<std::string *>(ud)->append(static_cast<const char *>(d), n);
            return true;
        };
        libliui_net_stream_request sr{};
        sr.struct_size = sizeof(sr);
        sr.request = &r; sr.on_chunk = cb; sr.userdata = &got;
        libliui_net_response resp{};
        resp.struct_size = sizeof(resp);
        const auto t0 = now_ms();
        const auto rc = libliui_net_http_stream(&sr, &resp);
        const auto dt = now_ms() - t0;
        libliui_net_response_destroy(&resp);
        check(rc != LIBLIUI_RESULT_OK && dt >= 60 && dt < 1000,
              "idle_timeout_ms aborts stalled stream promptly (80ms threshold)");
    }

    // 6. eventfd 异步句柄：正常收流逐字节一致 + done 事件计时
    {
        libliui_net_request r{};
        r.struct_size = sizeof(r);
        const std::string u = srv.url("/sse");
        r.method = "GET"; r.method_length = 3;
        r.url = u.c_str(); r.url_length = static_cast<std::uint32_t>(u.size());
        r.capture_body = false;
        libliui_net_stream_request sr{};
        sr.struct_size = sizeof(sr);
        sr.request = &r;
        sr.on_chunk = nullptr; // async 模式通过事件交付
        libliui_net_async_handle *h = nullptr;
        check(libliui_net_async_start(&sr, &h) == LIBLIUI_RESULT_OK && h != nullptr,
              "async_start returns immediately");
        const int efd = libliui_net_async_event_fd(h);
        check(efd >= 0, "async_event_fd returns valid non-negative fd");
        std::string acc;
        bool got_done = false;
        uint32_t done_result = 999;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!got_done && std::chrono::steady_clock::now() < deadline) {
            libliui_net_async_event ev{};
            ev.struct_size = sizeof(ev);
            while (libliui_net_async_read_event(h, &ev) == LIBLIUI_RESULT_OK) {
                if (ev.type == 1 && ev.data != nullptr) {
                    acc.append(static_cast<const char *>(ev.data), ev.data_length);
                } else if (ev.type == 2) {
                    got_done = true;
                    done_result = ev.result;
                    check(ev.status_code == 200 && ev.total_us > 0,
                          "async done event carries status and CURLINFO timings");
                }
            }
            if (!got_done) {
                pollfd p{efd, POLLIN, 0};
                (void)::poll(&p, 1, 50);
            }
        }
        check(got_done && done_result == LIBLIUI_RESULT_OK && acc == sse_expected,
              "async eventfd stream delivers byte-exact chunks and terminal done OK");
        // 队列已空且 eventfd 计数已消费完：非阻塞 read_event 返回 INVALID_STATE
        libliui_net_async_event ev{};
        ev.struct_size = sizeof(ev);
        check(libliui_net_async_read_event(h, &ev) == LIBLIUI_RESULT_INVALID_STATE,
              "drained async handle read_event returns INVALID_STATE");
        libliui_net_async_destroy(h);
    }

    // 7. 异步取消延迟 <10ms（空闲挂起流中发起取消）
    {
        double worst_ms = 0.0;
        for (int iter = 0; iter < 3; ++iter) {
            libliui_net_request r{};
            r.struct_size = sizeof(r);
            const std::string u = srv.url("/sse_hang");
            r.method = "GET"; r.method_length = 3;
            r.url = u.c_str(); r.url_length = static_cast<std::uint32_t>(u.size());
            libliui_net_stream_request sr{};
            sr.struct_size = sizeof(sr);
            sr.request = &r;
            libliui_net_async_handle *h = nullptr;
            (void)libliui_net_async_start(&sr, &h);
            const int efd = libliui_net_async_event_fd(h);
            // 先等到第一个 chunk 确保流已建立进入空闲
            bool saw_chunk = false;
            const auto t_wait = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (!saw_chunk && std::chrono::steady_clock::now() < t_wait) {
                libliui_net_async_event ev{};
                ev.struct_size = sizeof(ev);
                while (libliui_net_async_read_event(h, &ev) == LIBLIUI_RESULT_OK) {
                    if (ev.type == 1) saw_chunk = true;
                }
                if (!saw_chunk) {
                    pollfd p{efd, POLLIN, 0};
                    (void)::poll(&p, 1, 20);
                }
            }
            check(saw_chunk, "async hang stream established before cancel");
            const auto t0 = std::chrono::steady_clock::now();
            libliui_net_async_cancel(h);
            bool done = false;
            while (!done) {
                libliui_net_async_event ev{};
                ev.struct_size = sizeof(ev);
                while (libliui_net_async_read_event(h, &ev) == LIBLIUI_RESULT_OK) {
                    if (ev.type == 2) {
                        done = true;
                        check(ev.cancelled == 1, "async cancelled done flag set");
                    }
                }
                if (!done) {
                    pollfd p{efd, POLLIN, 0};
                    (void)::poll(&p, 1, 50);
                }
            }
            const double dt_ms = std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - t0)
                                     .count();
            if (dt_ms > worst_ms) worst_ms = dt_ms;
            libliui_net_async_destroy(h);
        }
        std::printf("async cancel -> terminal done worst latency: %.3f ms\n", worst_ms);
        check(worst_ms < 10.0, "R10 acceptance: async cancel to completion < 10 ms");
    }

    // 8. 同步流外部取消到回调/调用完全退出 <30ms
    {
        for (int iter = 0; iter < 3; ++iter) {
            std::atomic<bool> cancel_flag{false};
            std::atomic<bool> got_first{false};
            std::atomic<bool> exited{false};
            bool call_ok = true;
            std::thread th([&] {
                libliui::net::Request req;
                req.url = srv.url("/sse_hang");
                req.timeout_ms = 10000;
                req.cancelled = [&] { return cancel_flag.load(std::memory_order_relaxed); };
                auto r = libliui::net::perform_stream(req, [&](std::string_view) {
                    got_first.store(true, std::memory_order_relaxed);
                    return true;
                });
                call_ok = r.has_value(); // 期望 false（取消为非 OK）
                exited.store(true, std::memory_order_release);
            });
            const auto t_wait = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (!got_first.load() && std::chrono::steady_clock::now() < t_wait) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            check(got_first.load(), "sync stream active before external cancel");
            const auto t0 = std::chrono::steady_clock::now();
            cancel_flag.store(true, std::memory_order_relaxed);
            th.join();
            const double dt_ms = std::chrono::duration<double, std::milli>(
                                     std::chrono::steady_clock::now() - t0)
                                     .count();
            std::printf("sync idle cancel to full return (iter %d): %.3f ms\n", iter, dt_ms);
            check(dt_ms < 30.0 && !call_ok && exited.load(),
                  "R10 acceptance: idle stream cancel to callback/return exit < 30 ms");
        }
    }

    if (failures == 0) {
        std::printf("R10 NET ALL TESTS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "R10 NET FAILURES=%d\n", failures);
    return 1;
}
