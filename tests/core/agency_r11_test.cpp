// R11 Agency 0.2 推送/背压/租约/异步/批量索引专项验收（agency.r11）。
#include "libliui/agency/agency.h"
#include "agency/protocol.hpp"
#include "agency/world.hpp"

#include <nlohmann/json.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

static int failures = 0;
static void check(bool ok, const std::string &msg) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", msg.c_str());
        ++failures;
    } else {
        std::printf("ok: %s\n", msg.c_str());
    }
}

static double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - t0).count();
}

struct Client {
    int fd = -1;
    std::string inbuf;
    std::vector<nlohmann::json> pending;
    long long next_id = 1;

    explicit Client(const std::string &path, bool blocking = true) {
        fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        struct sockaddr_un a {};
        a.sun_family = AF_UNIX;
        std::strncpy(a.sun_path, path.c_str(), sizeof(a.sun_path) - 1);
        (void)connect(fd, reinterpret_cast<struct sockaddr *>(&a), sizeof(a));
        if (blocking) {
            struct timeval tv{10, 0};
            (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        }
    }
    ~Client() { if (fd >= 0) ::close(fd); }
    void close() { if (fd >= 0) { ::close(fd); fd = -1; } }

    bool send_json(const nlohmann::json &j) {
        std::string line = j.dump() + "\n";
        std::size_t off = 0;
        while (off < line.size()) {
            ssize_t n = ::send(fd, line.data() + off, line.size() - off, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            off += static_cast<std::size_t>(n);
        }
        return true;
    }

    // 非阻塞收一批可读字节并切行入 pending；timeout_ms 内等到至少一条或超时
    bool read_some(int timeout_ms) {
        struct pollfd pfd{fd, POLLIN, 0};
        const int r = ::poll(&pfd, 1, timeout_ms);
        if (r <= 0) return false;
        char buf[65536];
        ssize_t n = ::recv(fd, buf, sizeof(buf), MSG_DONTWAIT);
        if (n <= 0) return false;
        inbuf.append(buf, static_cast<std::size_t>(n));
        std::size_t pos = 0;
        while (true) {
            std::size_t nl = inbuf.find('\n', pos);
            if (nl == std::string::npos) break;
            std::string line = inbuf.substr(pos, nl - pos);
            pos = nl + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) {
                try { pending.push_back(nlohmann::json::parse(line)); } catch (...) {}
            }
        }
        if (pos > 0) inbuf.erase(0, pos);
        return true;
    }

    // 读直到 predicate(pending) 满足并返回匹配元素；超时返回空 json object
    nlohmann::json wait_for(std::function<bool(const nlohmann::json &)> pred, int timeout_ms) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (true) {
            for (auto it = pending.begin(); it != pending.end(); ++it) {
                if (pred(*it)) {
                    nlohmann::json out = std::move(*it);
                    pending.erase(it);
                    return out;
                }
            }
            const double rem = std::chrono::duration<double, std::milli>(
                deadline - std::chrono::steady_clock::now()).count();
            if (rem <= 0) return nlohmann::json();
            (void)read_some(static_cast<int>(std::min<double>(rem, 100.0)));
        }
    }

    nlohmann::json rpc(const std::string &method, const nlohmann::json &params = nlohmann::json::object()) {
        const long long id = next_id++;
        nlohmann::json req = {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}};
        if (!params.is_null()) req["params"] = params;
        send_json(req);
        return wait_for([&](const nlohmann::json &v) {
            return v.is_object() && v.value("id", nlohmann::json()) == nlohmann::json(id);
        }, 10000);
    }

    bool hello(const char *ver = "libliui-agency/0.2") {
        auto r = rpc("session.hello", {{"protocol", ver}, {"profile", "agent"}});
        return r.contains("result") && r["result"].value("protocol", std::string()) == "libliui-agency/0.2";
    }
};

static std::string temp_sock(const char *tag) {
    return std::string("/tmp/r11-") + tag + "-" + std::to_string(::getpid()) + ".sock";
}

int main() {
    // ================= 1. 0.1 与不支持特性握手明确拒绝（Protocol 直调与 socket server 两层） =================
    {
        libliui::agency::World w;
        libliui::agency::Protocol p(w);
        auto r_old = p.handle(nlohmann::json{{"jsonrpc","2.0"},{"id",1},{"method","session.hello"},{"params",{{"protocol","libliui-agency/0.1"}}}});
        check(r_old.contains("error") && r_old["error"]["code"] == -32602,
              "Protocol directly rejects libliui-agency/0.1 handshake");
        auto r_badf = p.handle(nlohmann::json{{"jsonrpc","2.0"},{"id",2},{"method","session.hello"},{"params",{{"protocol","libliui-agency/0.2"},{"features",nlohmann::json::array({"quantum_teleport"})}}}});
        check(r_badf.contains("error"), "Protocol rejects unsupported protocol features array");
    }

    {
        const std::string path = temp_sock("hello");
        ::unlink(path.c_str());
        libliui_agency_world_desc wd{};
        wd.struct_size = sizeof(wd); wd.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
        libliui_agency_world *w = nullptr;
        libliui_agency_world_create(&wd, &w);
        libliui_agency_server_desc sd{};
        sd.struct_size = sizeof(sd); sd.socket_path = path.c_str(); sd.max_clients = 16;
        libliui_agency_server *srv = nullptr;
        libliui_agency_server_create(w, &sd, &srv);

        std::atomic<bool> run{true};
        std::thread t([&] {
            while (run.load()) {
                libliui_agency_server_poll(srv, 10);
            }
        });

        Client c1(path);
        auto r1 = c1.rpc("session.hello", {{"protocol", "libliui-agency/0.1"}, {"profile", "agent"}});
        check(r1.contains("error") && r1["error"]["code"].get<int>() == -32602,
              "socket server rejects 0.1 handshake with explicit -32602 error");

        Client c2(path);
        auto r2 = c2.rpc("session.hello", {{"protocol", "libliui-agency/0.2"}, {"features", nlohmann::json::array({"unknown_feature"})}});
        check(r2.contains("error"), "socket server rejects unknown protocol feature bit");

        Client c3(path);
        check(c3.hello(), "socket server accepts 0.2 hello");

        run.store(false);
        t.join();
        libliui_agency_server_destroy(srv);
        libliui_agency_world_destroy(w);
        ::unlink(path.c_str());
    }

    // ================= 2. 纯订阅不发请求 50ms 内收到主动推送（server_serve 独立线程 + 跨 socket 触发） =================
    {
        const std::string path = temp_sock("push");
        ::unlink(path.c_str());
        libliui_agency_world_desc wd{};
        wd.struct_size = sizeof(wd); wd.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
        libliui_agency_world *w = nullptr;
        libliui_agency_world_create(&wd, &w);
        libliui::agency::Command cmd;
        cmd.name = "bump";
        cmd.arguments = nlohmann::json::object();
        libliui_agency_command_desc cd{};
        cd.struct_size = sizeof(cd); cd.name = "bump"; cd.arguments_json = "{}";
        libliui_agency_world_add_command(w, &cd);
        libliui_agency_world_set_command_handler(w,
            [](void *ud, const char *, const char *) -> libliui_result {
                auto *world = static_cast<libliui_agency_world *>(ud);
                libliui_agency_node_desc nd{};
                nd.struct_size = sizeof(nd); nd.id = "bump.node"; nd.value = "changed";
                // 每次写入新值确保产生 node.changed 事件
                static int counter = 0;
                const std::string v = "v" + std::to_string(++counter);
                nd.value = v.c_str();
                libliui_agency_world_set_node(world, &nd);
                return LIBLIUI_RESULT_OK;
            }, w);

        libliui_agency_server_desc sd{};
        sd.struct_size = sizeof(sd); sd.socket_path = path.c_str(); sd.max_clients = 16;
        libliui_agency_server *srv = nullptr;
        libliui_agency_server_create(w, &sd, &srv);

        std::atomic<bool> started{false};
        std::thread serve_thread([&] {
            started.store(true);
            libliui_agency_server_serve(srv);
        });
        while (!started.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        Client a(path), b(path);
        check(a.hello() && b.hello(), "push clients A/B hello ok");
        auto sub = a.rpc("observe.subscribe", nlohmann::json::object());
        check(sub.contains("result") && sub["result"].value("subscribed", false), "client A subscribed");

        // A 从此完全不发任何请求！B 发 command 改 World 后计时 A 收到主动 observe.event 的延迟。
        double worst_push_ms = 0.0;
        for (int round = 0; round < 5; ++round) {
            a.pending.clear();
            // 先发一个小延迟空等排空旧通知（读非阻塞把已有通知读走丢弃）
            while (a.read_some(1)) {}
            const auto t0 = std::chrono::steady_clock::now();
            b.send_json({{"jsonrpc","2.0"},{"id",900+round},{"method","command"},{"params",{{"name","bump"},{"args",nlohmann::json::object()}}}});
            // 注意：计时从 B 发出到 A 收到推送（保守把 B 网络传输也算在内，更严苛）
            auto ev = a.wait_for([](const nlohmann::json &v) {
                return v.is_object() && v.value("method", std::string()) == "observe.event";
            }, 2000);
            const double dt = ms_since(t0);
            if (dt > worst_push_ms) worst_push_ms = dt;
            check(!ev.is_null(), "A received spontaneous observe.event without sending any request");
        }
        std::printf("R11 push latency worst (B send -> A event, no poll request from A): %.3f ms\n", worst_push_ms);
        check(worst_push_ms < 50.0, "R11 acceptance: pure subscription push within 50ms");

        libliui_agency_server_stop(srv);
        serve_thread.join();
        libliui_agency_server_destroy(srv);
        libliui_agency_world_destroy(w);
        ::unlink(path.c_str());
    }

    // ================= 3. 大 pipeline（>4MiB 累计响应）积压不丢响应不断连 + 慢订阅不静默漂移 =================
    {
        const std::string path = temp_sock("backp");
        ::unlink(path.c_str());
        libliui_agency_world_desc wd{};
        wd.struct_size = sizeof(wd); wd.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
        libliui_agency_world *w = nullptr;
        libliui_agency_world_create(&wd, &w);
        // 放 100 个大节点（每个 value ~2KB）让一份 snapshot 约 200KB；80 条 pipeline 总响应 ~16MB >> 4MiB。
        for (int i = 0; i < 100; ++i) {
            libliui_agency_node_desc nd{};
            nd.struct_size = sizeof(nd);
            std::string id = "big.node." + std::to_string(i);
            std::string val(2048, static_cast<char>('a' + (i % 26)));
            nd.id = id.c_str(); nd.value = val.c_str();
            libliui_agency_world_set_node(w, &nd);
        }
        // 高频变更命令（服务端单线程内一次循环 2500 次 set_node 产生超 journal 字节上限的增量事件）
        libliui_agency_command_desc cd{};
        cd.struct_size = sizeof(cd); cd.name = "burst"; cd.arguments_json = "{}";
        libliui_agency_world_add_command(w, &cd);
        libliui_agency_world_set_command_handler(w,
            [](void *ud, const char *, const char *) -> libliui_result {
                auto *world = static_cast<libliui_agency_world *>(ud);
                libliui_agency_node_desc nd{};
                nd.struct_size = sizeof(nd); nd.id = "burst.node";
                std::string v;
                for (int i = 0; i < 2500; ++i) {
                    v = std::string(512, 'x') + std::to_string(i);
                    nd.value = v.c_str();
                    libliui_agency_world_set_node(world, &nd);
                }
                return LIBLIUI_RESULT_OK;
            }, w);

        libliui_agency_server_desc sd{};
        sd.struct_size = sizeof(sd); sd.socket_path = path.c_str(); sd.max_clients = 16;
        libliui_agency_server *srv = nullptr;
        libliui_agency_server_create(w, &sd, &srv);
        std::atomic<bool> started{false};
        std::thread st([&] { started.store(true); libliui_agency_server_serve(srv); });
        while (!started.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        // 3a. 80 条 pipeline 请求（累计响应 ~16MiB）客户端先不读让服务端积压超过 4MiB 再慢慢读
        {
            Client c(path);
            check(c.hello(), "pipeline client hello ok");
            std::set<int> expected_ids;
            std::string burst;
            for (int i = 0; i < 80; ++i) {
                int id = 1000 + i;
                expected_ids.insert(id);
                nlohmann::json req = {{"jsonrpc","2.0"},{"id",id},{"method","observe.snapshot"},{"params",nlohmann::json::object()}};
                burst += req.dump() + "\n";
            }
            // 一次性发送全部 pipeline 字节（若服务端暂停 recv 内核背压生效，分块带阻塞写完，总超时充足）
            std::size_t off = 0;
            while (off < burst.size()) {
                ssize_t n = ::send(c.fd, burst.data() + off, burst.size() - off, MSG_NOSIGNAL);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) break;
                off += static_cast<std::size_t>(n);
            }
            // 先静默不读 400ms，让服务端队列积压（旧实现超 4MiB 直接关连接丢响应）
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            std::set<int> got_ids;
            bool saw_error_32002 = false;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (got_ids.size() < expected_ids.size() &&
                   std::chrono::steady_clock::now() < deadline) {
                c.read_some(200);
                for (auto it = c.pending.begin(); it != c.pending.end();) {
                    if (it->is_object() && it->contains("id") && (*it)["id"].is_number_integer()) {
                        const int rid = (*it)["id"].get<int>();
                        if (expected_ids.count(rid) > 0 && got_ids.insert(rid).second) {
                            if (it->contains("error")) saw_error_32002 = true;
                            it = c.pending.erase(it);
                            continue;
                        }
                    }
                    ++it;
                }
            }
            check(got_ids.size() == expected_ids.size() && !saw_error_32002,
                  "R11 acceptance: 80 pipelined snapshot responses (>4MiB aggregate, 400ms backlog) all delivered without dropping connection");
            auto after = c.rpc("describe", nlohmann::json::object());
            check(after.contains("result"),
                  "connection still healthy after >4MiB backlog pipeline (no 4MiB hard close)");
        }

        // 3b. 慢订阅者积压事件日志被裁剪后恢复读取：任何 seq 跳号必须先有 events.dropped 告知
        {
            Client slow(path);
            slow.hello();
            int small_rcv = 32768;
            (void)setsockopt(slow.fd, SOL_SOCKET, SO_RCVBUF, &small_rcv, sizeof(small_rcv));
            slow.rpc("observe.subscribe", nlohmann::json::object());
            // 先暂停慢端 recv 消费（TCP/UDS 缓冲满 -> note_q 达高水位暂停拉取 -> 游标停住），再连发多次 burst 把游标后旧事件挤出 8MiB journal。
            Client b(path); b.hello();
            for (int round = 0; round < 8; ++round) {
                b.rpc("command", nlohmann::json{{"name", "burst"}});
            }

            std::vector<nlohmann::json> all_ev;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
            while (std::chrono::steady_clock::now() < deadline && all_ev.size() < 20000) {
                slow.read_some(100);
                for (auto &v : slow.pending) {
                    if (v.value("method", std::string()) == "observe.event") all_ev.push_back(v);
                }
                slow.pending.clear();
            }
            // 慢端流量模型验证：维护单调性，一旦出现 seq 跳号，必须刚刚见过 events.dropped 且其 from_seq/to_seq 与跳号区间吻合。
            bool had_dropped = false;
            std::uint64_t expected_next = 0;
            bool mismatch_unreported = false;
            bool seen_dropped_notice = false;
            for (const auto &ev : all_ev) {
                const auto &p = ev["params"];
                const std::string type = p.value("type", std::string());
                const std::uint64_t seq = p.value("seq", std::uint64_t{0});
                if (type == "events.dropped") {
                    seen_dropped_notice = true;
                    had_dropped = true;
                    // dropped 的 from_seq 应等于我们期望的下一条 seq
                    const std::uint64_t from_s = p["changes"].value("from_seq", std::uint64_t{0});
                    if (expected_next != 0 && from_s != expected_next) {
                        mismatch_unreported = true;
                    }
                    expected_next = p["changes"].value("to_seq", seq) + 1;
                    continue;
                }
                if (expected_next != 0 && seq != expected_next) {
                    // 只有恰好接在 events.dropped 后且 seq >= expected_next 才算合法（dropped 覆盖了跳号区间）
                    if (!had_dropped || seq <= expected_next) mismatch_unreported = true;
                }
                expected_next = seq + 1;
                had_dropped = false;
            }
            std::printf("R11 slow subscriber: events read=%zu, saw_dropped=%d, unreported_gap=%d\n",
                        all_ev.size(), (int)seen_dropped_notice, (int)mismatch_unreported);
            check(!all_ev.empty() && !mismatch_unreported,
                  "R11 acceptance: slow subscriber never experiences silent sequence drift without explicit events.dropped");
            std::printf("R11 overflow resync notice triggered: saw_dropped=%d\n", (int)seen_dropped_notice);
        }

        libliui_agency_server_stop(srv);
        st.join();
        libliui_agency_server_destroy(srv);
        libliui_agency_world_destroy(w);
        ::unlink(path.c_str());
    }

    // ================= 4. 写租约 + expected_seq + 断连自动释放 =================
    {
        const std::string path = temp_sock("lease");
        ::unlink(path.c_str());
        libliui_agency_world_desc wd{};
        wd.struct_size = sizeof(wd); wd.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
        libliui_agency_world *w = nullptr;
        libliui_agency_world_create(&wd, &w);
        int cmd_calls = 0;
        libliui_agency_command_desc cd{};
        cd.struct_size = sizeof(cd); cd.name = "probe_write"; cd.arguments_json = "{}";
        libliui_agency_world_add_command(w, &cd);
        libliui_agency_world_set_command_handler(w,
            [](void *ud, const char *, const char *) -> libliui_result {
                ++(*static_cast<int *>(ud));
                return LIBLIUI_RESULT_OK;
            }, &cmd_calls);

        libliui_agency_server_desc sd{};
        sd.struct_size = sizeof(sd); sd.socket_path = path.c_str(); sd.max_clients = 16;
        libliui_agency_server *srv = nullptr;
        libliui_agency_server_create(w, &sd, &srv);
        std::atomic<bool> started{false};
        std::thread st([&] { started.store(true); libliui_agency_server_serve(srv); });
        while (!started.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        Client a(path), b(path);
        a.hello(); b.hello();
        auto la = a.rpc("session.lease_acquire", {{"ttl_ms", 30000}});
        check(la.contains("result") && la["result"].contains("lease_token"),
              "client A acquires write lease token");
        const std::string tok = la["result"].value("lease_token", std::string());

        // 无租约第二客户端 B 写被拒，且 handler 未执行
        auto rb = b.rpc("command", {{"name", "probe_write"}});
        check(rb.contains("error") && cmd_calls == 0,
              "R11 acceptance: second client WITHOUT lease is rejected and write not executed");

        // A 自己写成功
        auto ra = a.rpc("command", {{"name", "probe_write"}});
        check(ra.contains("result") && cmd_calls == 1, "lease holder A writes normally");

        // expected_seq 乐观并发：错误 seq 被拒、正确 seq 通过
        const std::uint64_t cur_seq = libliui_agency_world_seq(w);
        auto rbad = a.rpc("command", {{"name", "probe_write"}, {"expected_seq", cur_seq + 99}});
        check(rbad.contains("error") && cmd_calls == 1, "stale expected_seq rejected without executing write");
        auto rgood = a.rpc("command", {{"name", "probe_write"}, {"expected_seq", cur_seq}});
        check(rgood.contains("result") && cmd_calls == 2, "matching expected_seq write succeeds");

        // A 释放后 B 可写
        a.rpc("session.lease_release", {{"token", tok}});
        auto rb2 = b.rpc("command", {{"name", "probe_write"}});
        check(rb2.contains("result") && cmd_calls == 3, "after lease_release second client B can write");

        // A 重新 acquire 后直接断开 socket：断连自动释放，B 随后能拿到租约
        auto la2 = a.rpc("session.lease_acquire", {{"ttl_ms", 60000}});
        check(la2.contains("result"), "A re-acquires lease before abrupt disconnect");
        a.close(); // 模拟客户端突然断开（不 release）
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        auto lb = b.rpc("session.lease_acquire", {{"ttl_ms", 30000}});
        check(lb.contains("result") && lb["result"].contains("lease_token"),
              "lease is auto-released on owner socket disconnect");

        libliui_agency_server_stop(srv);
        st.join();
        libliui_agency_server_destroy(srv);
        libliui_agency_world_destroy(w);
        ::unlink(path.c_str());
    }

    // ================= 5. 批量 remove_nodes_batch O(N) 与索引正确性 + include/diff =================
    {
        libliui::agency::World w1, w2;
        std::vector<std::string> remove_ids;
        for (int i = 0; i < 3000; ++i) {
            libliui::agency::Node n;
            n.id = "node." + std::to_string(i);
            n.value = std::to_string(i);
            w1.set_node(n);
            w2.set_node(n);
            if (i % 2 == 0 || i < 1500) remove_ids.push_back(n.id);
        }
        const auto t0 = std::chrono::steady_clock::now();
        for (const auto &id : remove_ids) w1.remove_node(id);
        const double t_seq = ms_since(t0);

        const auto t1 = std::chrono::steady_clock::now();
        const std::size_t removed = w2.remove_nodes_batch(remove_ids);
        const double t_batch = ms_since(t1);

        std::printf("R11 remove timing: single-by-single=%.3f ms, batch=%.3f ms (ratio=%.1fx), removed=%zu\n",
                    t_seq, t_batch, t_seq / (t_batch > 0.0001 ? t_batch : 0.0001), removed);
        bool index_ok = true;
        std::size_t expected_left = 0;
        for (int i = 0; i < 3000; ++i) {
            const bool should_exist = !(i % 2 == 0 || i < 1500);
            const bool exists = (w2.node("node." + std::to_string(i)) != nullptr);
            if (exists != should_exist) index_ok = false;
            if (should_exist) ++expected_left;
        }
        check(removed == remove_ids.size() && index_ok && w2.node("node.1999") != nullptr,
              "remove_nodes_batch preserves exact remaining nodes and O(1) index lookups");
        check(t_batch < t_seq, "remove_nodes_batch is faster than repeated O(N) single removals");
        (void)expected_left;
    }

    // 5b. include 过滤与 diff=true 订阅字段 diff（直接用 Protocol 测）
    {
        libliui::agency::World w;
        libliui::agency::Node n; n.id = "n1"; n.value = "v1"; n.name = "name1";
        w.set_node(n);
        libliui::agency::Protocol p(w);
        p.handle(nlohmann::json{{"jsonrpc","2.0"},{"id",1},{"method","session.hello"},{"params",{{"protocol","libliui-agency/0.2"}}}});
        auto s1 = p.handle(nlohmann::json{{"jsonrpc","2.0"},{"id",2},{"method","observe.snapshot"},
                                          {"params",{{"include",{{"fields",nlohmann::json::array({"value"})}}}}}});
        bool fields_ok = false;
        if (s1.contains("result")) {
            for (const auto &nd : s1["result"]["nodes"]) {
                if (nd.value("id", std::string()) == "n1") {
                    fields_ok = nd.contains("value") && !nd.contains("bounds") && nd.size() == 2;
                }
            }
        }
        check(fields_ok, "observe.snapshot include.fields filters node fields down to whitelist + id");

        p.handle(nlohmann::json{{"jsonrpc","2.0"},{"id",3},{"method","observe.subscribe"},
                                {"params",{{"diff",true},{"include",{{"fields",nlohmann::json::array({"value"})}}}}}});
        n = w.node("n1") ? *w.node("n1") : n;
        n.value = "v2-changed"; n.name = "name2-changed";
        w.set_node(n);
        auto batch = p.peek_notifications();
        bool diff_ok = false;
        for (const auto &l : batch.lines) {
            auto j = nlohmann::json::parse(l);
            if (j.value("method", std::string()) == "observe.event") {
                const auto &pr = j["params"];
                if (pr.contains("diff")) {
                    diff_ok = pr["diff"].contains("value") &&
                              !pr["diff"].contains("name"); // name 被 include.fields 过滤掉
                }
            }
        }
        check(diff_ok, "diff=true subscription emits field diff filtered by include.fields");
    }

    // ================= 6. 大 after_seq 长等待（后台异步等帧）期间 UI 帧循环不冻结 =================
    {
        const std::string path = temp_sock("asyncobs");
        ::unlink(path.c_str());
        libliui_agency_world_desc wd{};
        wd.struct_size = sizeof(wd); wd.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
        libliui_agency_world *w = nullptr;
        libliui_agency_world_create(&wd, &w);
        libliui_agency_node_desc nd{};
        nd.struct_size = sizeof(nd); nd.id = "ui.node"; nd.value = "frame";
        libliui_agency_world_set_node(w, &nd);

        // 模拟「后台 CV 等帧」：800ms 后才完成观察返回 result（真实 sleep 在独立线程，不在 server/UI 线程）
        libliui_agency_world_set_desktop_observe_async_handler(
            w,
            [](void *, const char *, libliui_agency_async_done_fn done, void *done_ud) -> bool {
                std::thread([done, done_ud]() {
                    std::this_thread::sleep_for(std::chrono::milliseconds(800));
                    done(done_ud, LIBLIUI_RESULT_OK, "{\"observed\":true,\"after_wait\":true}", nullptr);
                }).detach();
                return true;
            }, nullptr);

        libliui_agency_server_desc sd{};
        sd.struct_size = sizeof(sd); sd.socket_path = path.c_str(); sd.max_clients = 16;
        libliui_agency_server *srv = nullptr;
        libliui_agency_server_create(w, &sd, &srv);

        // 模拟 UI 主循环（单线程）：用 poll 驱动 server_poll(0)，每转一圈代表绘制一帧并计数。
        std::atomic<bool> ui_run{true};
        std::atomic<long long> ui_frames{0};
        std::thread ui_thread([&] {
            while (ui_run.load()) {
                libliui_agency_server_poll(srv, 2);
                ui_frames.fetch_add(1, std::memory_order_relaxed);
            }
        });

        Client a(path), b(path);
        a.hello(); b.hello();
        // A 发一个大 after_seq 的观察（后台模拟等帧 800ms）
        a.send_json({{"jsonrpc","2.0"},{"id",777},{"method","observe.desktop"},
                     {"params",{{"after_seq",99999999},{"timeout_ms",800}}}});
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        const long long frames0 = ui_frames.load();

        // A 挂起等待期间：B 连续发 20 个请求，测每个响应延迟并检查帧计数持续增长
        double max_b_rtt_ms = 0.0;
        int b_ok = 0;
        for (int i = 0; i < 20; ++i) {
            const auto t0 = std::chrono::steady_clock::now();
            b.send_json({{"jsonrpc","2.0"},{"id",5000+i},{"method","describe"},{"params",nlohmann::json::object()}});
            auto r = b.wait_for([i](const nlohmann::json &v) {
                return v.is_object() && v.value("id", 0) == 5000 + i;
            }, 1000);
            const double rtt = ms_since(t0);
            if (rtt > max_b_rtt_ms) max_b_rtt_ms = rtt;
            if (r.contains("result")) ++b_ok;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const long long frames_during = ui_frames.load() - frames0;
        std::printf("R11 async observe: UI loop frames during 300ms+ window=%lld, B requests ok=%d/20 max RTT=%.3f ms\n",
                    frames_during, b_ok, max_b_rtt_ms);

        // A 最终收到 id=777 的异步结果（未被丢弃、未被串到 B）
        auto ar = a.wait_for([](const nlohmann::json &v) {
            return v.is_object() && v.value("id", 0) == 777;
        }, 2000);
        check(frames_during >= 30 && b_ok == 20 && max_b_rtt_ms < 100.0,
              "R11 acceptance: UI/event loop keeps running at high rate and serves other clients during long after_seq observe");
        check(ar.contains("result") && ar["result"].value("observed", false),
              "async observe response arrives later with exact original request id");

        ui_run.store(false);
        ui_thread.join();
        libliui_agency_server_destroy(srv);
        libliui_agency_world_destroy(w);
        ::unlink(path.c_str());
    }

    if (failures == 0) {
        std::printf("R11 AGENCY ALL TESTS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "R11 AGENCY FAILURES=%d\n", failures);
    return 1;
}
