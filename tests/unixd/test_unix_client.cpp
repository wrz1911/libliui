#include <chrono>
#include "../../src/unix/wire_protocol.hpp"
#include <poll.h>
#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

#include "libliui/unix/file.hpp"
#include "libliui/unix/unix.hpp"

int main(int argc, char **argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <socket>\n", argv[0]);
        return 2;
    }
    using namespace libliui::native;
    auto client = ServiceClient::connect(argv[1]);
    if (!client) {
        std::fprintf(stderr, "connect failed: %.*s\n",
                     static_cast<int>(client.error().message.size()),
                     client.error().message.data());
        return 1;
    }
    const auto local_fds =
        shell_run("/bin/sh -c 'ls -l /proc/$$/fd'");
    if (!local_fds || local_fds->exit_code != 0) {
        std::fprintf(stderr,
                     "local shell fd probe failed: present=%d exit_code=%d err=%s\n",
                     local_fds ? 1 : 0,
                     local_fds ? local_fds->exit_code : -1,
                     local_fds ? local_fds->stderr_text.c_str() : "<null>");
        return 1;
    }
    if (local_fds->stdout_text.find("socket:[") != std::string::npos) {
        std::fprintf(stderr,
                     "client socket leaked into a local shell child:\n%s\n",
                     local_fds->stdout_text.c_str());
        return 1;
    }
    const auto environment = client->environment();
    if (!environment ||
        environment->find("Native Linux/UNIX environment.") ==
            std::string::npos) {
        std::fprintf(stderr, "environment failed\n");
        return 1;
    }
    const auto raw_environment =
        client->request_json(R"({"op":"environment"})");
    if (!raw_environment ||
        raw_environment->find("Native Linux/UNIX environment.") ==
            std::string::npos) {
        std::fprintf(stderr, "raw request failed\n");
        return 1;
    }
    const auto shell = client->shell_run("printf client-ok");
    if (!shell || shell->exit_code != 0 ||
        shell->stdout_text != "client-ok") {
        std::fprintf(stderr, "shell failed\n");
        return 1;
    }
    std::string streamed;
    const auto streamed_shell = client->shell_run_stream(
        "printf client-stream; printf client-err >&2", 5000,
        [&](bool stderr, std::string_view chunk) {
            if (stderr) {
                streamed.append("E:");
            }
            streamed.append(chunk);
            return true;
        });
    if (!streamed_shell || streamed_shell->exit_code != 0 ||
        streamed.find("client-stream") == std::string::npos ||
        streamed.find("E:client-err") == std::string::npos) {
        std::fprintf(stderr, "streaming shell failed: %s\n",
                     streamed.c_str());
        return 1;
    }
    const auto timeout = client->shell_run("sleep 2", 100);
    if (!timeout || !timeout->timed_out) {
        std::fprintf(stderr, "timeout failed\n");
        return 1;
    }
    const auto cancel_start = std::chrono::steady_clock::now();
    const std::filesystem::path marker =
        std::filesystem::temp_directory_path() /
        ("libliui-unix-cancel-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code marker_error;
    std::filesystem::remove(marker, marker_error);
    const auto cancelled = client->shell_run_stream(
        "sleep 1; touch " + marker.string(), 5000,
        [](bool, std::string_view) { return true; },
        [&] {
            return std::chrono::steady_clock::now() - cancel_start <
                   std::chrono::milliseconds(100);
        });
    const auto cancel_elapsed =
        std::chrono::steady_clock::now() - cancel_start;
    (void)cancelled;
    if (cancel_elapsed > std::chrono::seconds(2)) {
        std::fprintf(stderr, "remote stream cancellation was slow\n");
        return 1;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    if (std::filesystem::exists(marker)) {
        std::fprintf(stderr, "unixd did not stop the cancelled command\n");
        std::filesystem::remove(marker, marker_error);
        return 1;
    }

    const std::filesystem::path remote_base =
        std::filesystem::path(argv[1]).parent_path();
    auto remote_client = ServiceClient::connect(argv[1]);
    if (!remote_client) {
        std::fprintf(stderr, "remote file client connect failed\n");
        return 1;
    }
    const std::filesystem::path remote_file_path =
        remote_base / "remote-client-file";
    std::error_code remote_error;
    std::filesystem::remove(remote_file_path, remote_error);

    {
        const std::filesystem::path exclusive_path =
            remote_base / "remote-client-exclusive";
        std::filesystem::remove(exclusive_path, remote_error);
        FileOpenOptions exclusive;
        exclusive.read = false;
        exclusive.write = true;
        exclusive.create = true;
        exclusive.exclusive = true;
        {
            auto first =
                RemoteFile::open(*remote_client, exclusive_path.string(),
                                 exclusive);
            if (!first) {
                std::fprintf(stderr,
                             "remote exclusive create failed\n");
                return 1;
            }
        }
        auto duplicate =
            RemoteFile::open(*remote_client, exclusive_path.string(),
                             exclusive);
        if (duplicate || duplicate.error().system_error != EEXIST) {
            std::fprintf(stderr,
                         "remote exclusive create did not reject existing\n");
            return 1;
        }
        std::filesystem::remove(exclusive_path, remote_error);
    }
    {
        const std::filesystem::path target =
            remote_base / "remote-client-nofollow-target";
        const std::filesystem::path link =
            remote_base / "remote-client-nofollow-link";
        std::filesystem::remove(target, remote_error);
        std::filesystem::remove(link, remote_error);
        {
            std::ofstream out(target);
            out << "target";
        }
        std::filesystem::create_symlink(target, link, remote_error);
        FileOpenOptions nofollow;
        nofollow.read = true;
        nofollow.nofollow = true;
        auto opened = RemoteFile::open(*remote_client, link.string(),
                                       nofollow);
        if (opened || opened.error().system_error != ELOOP) {
            std::fprintf(stderr,
                         "remote nofollow did not reject symlink\n");
            return 1;
        }
        FileOpenOptions no_symlinks;
        no_symlinks.read = true;
        no_symlinks.no_symlinks = true;
        auto opened_path = RemoteFile::open(*remote_client, link.string(),
                                            no_symlinks);
        if (opened_path || opened_path.error().system_error != ELOOP) {
            std::fprintf(stderr,
                         "remote no_symlinks did not reject symlink path\n");
            return 1;
        }
        std::filesystem::remove(link, remote_error);
        std::filesystem::remove(target, remote_error);
    }
    {
        const std::filesystem::path rooted =
            remote_base / "remote-client-beneath";
        std::filesystem::remove(rooted, remote_error);
        FileOpenOptions options;
        options.read = true;
        options.write = true;
        options.create = true;
        options.truncate = true;
        options.no_symlinks = true;
        auto file = RemoteFile::open_beneath(
            *remote_client, remote_base.string(),
            rooted.filename().string(), options);
        if (!file) {
            std::fprintf(stderr, "remote beneath open failed: %s\n",
                         file.error().message.c_str());
            return 1;
        }
        const std::string payload = "rooted";
        const auto bytes = std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t *>(payload.data()),
            payload.size());
        auto written = file->write(0, bytes);
        if (!written || *written != payload.size() ||
            !file->sync(false)) {
            std::fprintf(stderr, "remote beneath write failed\n");
            return 1;
        }
        const auto read_back = file->read(0, 64);
        if (!read_back || read_back->data != payload) {
            std::fprintf(stderr, "remote beneath content mismatch\n");
            return 1;
        }
        std::filesystem::remove(rooted, remote_error);
    }
    {
        const std::filesystem::path target =
            remote_base / "remote-client-stage";
        std::filesystem::remove(target, remote_error);
        nlohmann::json stage;
        stage["op"] = "file.stage";
        stage["root"] = remote_base.string();
        stage["path"] = target.filename().string();
        const auto staged = remote_client->request_json(stage.dump());
        if (!staged) {
            std::fprintf(stderr, "remote stage failed: %.*s\n",
                         static_cast<int>(staged.error().message.size()),
                         staged.error().message.data());
            return 1;
        }
        std::uint64_t handle = 0;
        try {
            const auto response = nlohmann::json::parse(*staged);
            handle = response.at("handle").get<std::uint64_t>();
        } catch (...) {
            std::fprintf(stderr, "invalid remote stage response\n");
            return 1;
        }
        auto file = RemoteFile::adopt(*remote_client, handle);
        if (!file) {
            std::fprintf(stderr, "remote stage adopt failed\n");
            return 1;
        }
        const std::string payload = "staged";
        const auto bytes = std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t *>(payload.data()),
            payload.size());
        if (!file->write(0, bytes) || !file->sync(false)) {
            std::fprintf(stderr, "remote stage write failed\n");
            return 1;
        }
        nlohmann::json commit;
        commit["op"] = "file.commit";
        commit["handle"] = handle;
        commit["mode"] = 0600;
        if (!remote_client->request_json(commit.dump())) {
            std::fprintf(stderr, "remote stage commit failed\n");
            return 1;
        }
        std::ifstream in(target);
        const std::string content((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
        if (content != payload) {
            std::fprintf(stderr, "remote stage content mismatch\n");
            return 1;
        }
        std::filesystem::remove(target, remote_error);
    }
    {
        const std::filesystem::path target =
            remote_base / "remote-client-stage-stale";
        {
            std::ofstream out(target);
            out << "stable\n";
        }
        FileOpenOptions read_options;
        read_options.read = true;
        read_options.no_symlinks = true;
        auto current = RemoteFile::open_beneath(
            *remote_client, remote_base.string(), target.filename().string(),
            read_options);
        if (!current) {
            std::fprintf(stderr, "remote stale fixture open failed\n");
            return 1;
        }
        const auto stat = current->stat();
        if (!stat) {
            std::fprintf(stderr, "remote stale fixture stat failed\n");
            return 1;
        }
        // UX-09 元数据全中即快速通过（不读全文算 hash）；要真实模拟并发第三方改动使元数据失效：
        {
            std::ofstream ext(target, std::ios::trunc);
            ext << "external-change\n";
        }
        nlohmann::json stage;
        stage["op"] = "file.stage";
        stage["root"] = remote_base.string();
        stage["path"] = target.filename().string();
        const auto staged = remote_client->request_json(stage.dump());
        if (!staged) {
            std::fprintf(stderr, "remote stale stage failed\n");
            return 1;
        }
        std::uint64_t handle = 0;
        try {
            handle = nlohmann::json::parse(*staged).at("handle")
                         .get<std::uint64_t>();
        } catch (...) {
            std::fprintf(stderr, "invalid remote stale stage response\n");
            return 1;
        }
        auto file = RemoteFile::adopt(*remote_client, handle);
        if (!file) {
            std::fprintf(stderr, "remote stale adopt failed\n");
            return 1;
        }
        const std::string payload = "changed\n";
        const auto bytes = std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t *>(payload.data()),
            payload.size());
        if (!file->write(0, bytes) || !file->sync(false)) {
            std::fprintf(stderr, "remote stale write failed\n");
            return 1;
        }
        nlohmann::json commit;
        commit["op"] = "file.commit";
        commit["handle"] = handle;
        commit["expected_inode"] = stat->inode;
        commit["expected_device"] = stat->device;
        commit["expected_size"] = stat->size;
        commit["expected_ctime_ms"] = stat->ctime_ms;
        commit["expected_mtime_ns"] = stat->mtime_ns;
        commit["expected_hash"] = 0;
        if (remote_client->request_json(commit.dump())) {
            std::fprintf(stderr, "remote stale commit unexpectedly succeeded\n");
            return 1;
        }
        std::ifstream in(target);
        const std::string content((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
        if (content != "external-change\n") {
            std::fprintf(stderr, "remote stale commit changed target\n");
            return 1;
        }
        std::filesystem::remove(target, remote_error);
    }
    {
        const auto missing = RemoteFile::open(
            *remote_client,
            (remote_base / "remote-client-missing").string());
        if (missing ||
            missing.error().message.find("No such file") ==
                std::string::npos) {
            std::fprintf(stderr, "remote file error mapping failed\n");
            return 1;
        }
    }
    {
        auto remote_file = RemoteFile::open(
            *remote_client, remote_file_path.string(),
            FileOpenOptions{.read = true, .write = true, .create = true,
                            .truncate = true});
        if (!remote_file) {
            std::fprintf(stderr, "remote file open failed: %s\n",
                         remote_file.error().message.c_str());
            return 1;
        }
        const std::string payload = "remote-native-file";
        const auto payload_bytes = std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t *>(payload.data()),
            payload.size());
        const auto written = remote_file->write(0, payload_bytes);
        if (!written || *written != payload.size()) {
            std::fprintf(stderr, "remote file write failed\n");
            return 1;
        }
        const auto read_back = remote_file->read(0, 64);
        if (!read_back || read_back->data != payload || !read_back->eof) {
            std::fprintf(stderr, "remote file read failed\n");
            return 1;
        }
        const auto remote_stat = remote_file->stat();
        if (!remote_stat || remote_stat->size != payload.size() ||
            remote_stat->kind != LIBLIUI_UNIX_FILE_REGULAR) {
            std::fprintf(stderr, "remote file stat failed\n");
            return 1;
        }
        if (!remote_file->sync(true)) {
            std::fprintf(stderr, "remote file sync failed\n");
            return 1;
        }
        if (!remote_file->truncate(6)) {
            std::fprintf(stderr, "remote file truncate failed\n");
            return 1;
        }
        const auto truncated = remote_file->read(0, 64);
        if (!truncated || truncated->data != "remote" || !truncated->eof) {
            std::fprintf(stderr, "remote file truncated read failed\n");
            return 1;
        }
    }
    std::filesystem::remove(remote_file_path, remote_error);

    const std::filesystem::path remote_directory =
        remote_base / "remote-client-directory";
    std::filesystem::remove_all(remote_directory, remote_error);
    std::filesystem::create_directories(remote_directory, remote_error);
    for (const std::string_view name : {"one", "two"}) {
        auto entry = RemoteFile::open(
            *remote_client, (remote_directory / name).string(),
            FileOpenOptions{.write = true, .create = true,
                            .truncate = true});
        if (!entry) {
            std::fprintf(stderr, "remote directory fixture failed\n");
            return 1;
        }
    }
    bool saw_one = false;
    bool saw_two = false;
    {
        auto directory = RemoteDirectory::open(
            *remote_client, remote_directory.string());
        if (!directory) {
            std::fprintf(stderr, "remote directory open failed\n");
            return 1;
        }
        for (;;) {
            const auto entry = directory->next();
            if (!entry) {
                std::fprintf(stderr, "remote directory next failed\n");
                return 1;
            }
            if (!*entry) {
                break;
            }
            if ((*entry)->name == "one") {
                saw_one = true;
            } else if ((*entry)->name == "two") {
                saw_two = true;
            }
        }
    }
    if (!saw_one || !saw_two) {
        std::fprintf(stderr, "remote directory entries missing\n");
        return 1;
    }
    std::filesystem::remove_all(remote_directory, remote_error);

    {
        // 0.2 C ABI 假服务端（32B 帧头 + JSON 控制）验证：超时取消不毒化连接、迟到旧 req_id 响应被丢弃不错位、手动 reconnect 与 0.1 拒绝。
        const std::filesystem::path fake_socket =
            std::filesystem::temp_directory_path() /
            ("libliui-unix-timeout-" + std::to_string(static_cast<long long>(::getpid())) + ".sock");
        std::error_code fake_error;
        std::filesystem::remove(fake_socket, fake_error);
        const int server_fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_un fake_address{};
        fake_address.sun_family = AF_UNIX;
        std::strncpy(fake_address.sun_path, fake_socket.c_str(), sizeof(fake_address.sun_path) - 1);
        if (server_fd < 0 ||
            ::bind(server_fd, reinterpret_cast<const sockaddr *>(&fake_address), sizeof(fake_address)) != 0 ||
            ::listen(server_fd, 4) != 0) {
            std::fprintf(stderr, "fake unixd socket setup failed\n");
            return 1;
        }
        namespace wire = libliui::unix_wire;
        const auto read_exact = [](int fd, void *dst, std::size_t n) -> bool {
            std::size_t off = 0;
            auto *p = static_cast<std::uint8_t *>(dst);
            while (off < n) {
                const ssize_t r = ::recv(fd, p + off, n - off, 0);
                if (r > 0) { off += static_cast<std::size_t>(r); continue; }
                if (r < 0 && errno == EINTR) continue;
                return false;
            }
            return true;
        };
        const auto write_all = [](int fd, std::string_view data) -> bool {
            std::size_t off = 0;
            while (off < data.size()) {
                const ssize_t w = ::send(fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
                if (w > 0) { off += static_cast<std::size_t>(w); continue; }
                if (w < 0 && errno == EINTR) continue;
                return false;
            }
            return true;
        };
        // 读一帧返回 (type, req_id, json_text)
        struct FakeFrame { std::uint16_t type = 0; std::uint64_t req_id = 0; std::string json; bool ok = false; };
        const auto read_frame = [&](int fd, int timeout_ms) -> FakeFrame {
            FakeFrame out;
            pollfd pf{fd, POLLIN, 0};
            if (::poll(&pf, 1, timeout_ms) <= 0) return out;
            std::uint8_t hdr_b[wire::header_size];
            if (!read_exact(fd, hdr_b, sizeof(hdr_b))) return out;
            wire::Header h;
            if (!wire::decode_header(hdr_b, h)) return out;
            std::string js(h.json_len, '\0');
            if (h.json_len > 0 && !read_exact(fd, js.data(), h.json_len)) return out;
            if (h.body_len > 0) {
                std::string skip(static_cast<std::size_t>(h.body_len), '\0');
                if (!read_exact(fd, skip.data(), skip.size())) return out;
            }
            out.type = h.type;
            out.req_id = h.req_id;
            out.json = std::move(js);
            out.ok = true;
            return out;
        };
        const auto send_resp = [&](int fd, std::uint64_t rid, const std::string &json) -> bool {
            return write_all(fd, wire::encode_frame(wire::type_response, rid, json, ""));
        };
        const std::string ok_hello =
            "{\"ok\":true,\"result\":{\"protocol\":\"libliui-unix/0.2\",\"capabilities\":[\"mux\",\"raw_payload\",\"resume\"]}}";

        // 子场景 1：0.1 NDJSON 假服务端回包必须被客户端拒绝（不返回成功 client）。
        {
            const std::filesystem::path old_sock =
                fake_socket.string() + ".old01";
            ::unlink(old_sock.c_str());
            const int sfd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
            sockaddr_un oa{};
            oa.sun_family = AF_UNIX;
            std::strncpy(oa.sun_path, old_sock.c_str(), sizeof(oa.sun_path) - 1);
            ::bind(sfd, reinterpret_cast<const sockaddr *>(&oa), sizeof(oa));
            ::listen(sfd, 2);
            std::thread old_th([&] {
                int c = ::accept(sfd, nullptr, nullptr);
                if (c >= 0) {
                    char buf[256];
                    (void)::recv(c, buf, sizeof(buf), 0);
                    write_all(c, "{\"ok\":true,\"result\":{\"protocol\":\"libliui-unix/0.1\"}}\n");
                    ::close(c);
                }
            });
            libliui_unix_client *old_client = nullptr;
            const libliui_result old_rc = libliui_unix_client_connect(old_sock.c_str(), &old_client);
            if (old_client != nullptr) libliui_unix_client_destroy(old_client);
            old_th.join();
            ::close(sfd);
            ::unlink(old_sock.c_str());
            if (old_rc == LIBLIUI_RESULT_OK) {
                std::fprintf(stderr, "client accepted legacy 0.1 server hello!\n");
                return 1;
            }
        }

        std::thread fake_server([&] {
            int fd = ::accept(server_fd, nullptr, nullptr);
            if (fd < 0) return;
            const FakeFrame h1 = read_frame(fd, 3000);
            if (!h1.ok) { ::close(fd); return; }
            send_resp(fd, h1.req_id, ok_hello);
            const FakeFrame r1 = read_frame(fd, 3000); // environment (超时测试)
            if (!r1.ok) { ::close(fd); return; }
            // 等客户端超时后发来的 CANCEL 帧（客户端 200ms 超时立即发 cancel）。
            bool saw_cancel = false;
            for (int i = 0; i < 4; ++i) {
                FakeFrame cf = read_frame(fd, 1500);
                if (cf.ok && cf.type == wire::type_cancel) { saw_cancel = true; break; }
            }
            if (!saw_cancel) {
                std::fprintf(stderr, "fake server did not receive CANCEL after client timeout\n");
                ::close(fd);
                return;
            }
            // 故意发一条已超时 req_id 的迟到响应（含误导性文本），再处理新请求：
            // 客户端必须丢弃这条迟到帧，把下一请求的响应准确配给下一 req_id！
            send_resp(fd, r1.req_id, "{\"ok\":true,\"result\":{\"text\":\"STALE-LATE-RESPONSE\"}}");
            const FakeFrame r2 = read_frame(fd, 3000); // 第 2 个请求
            if (r2.ok) {
                send_resp(fd, r2.req_id, "{\"ok\":true,\"result\":{\"text\":\"alive-after-timeout\"}}");
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            ::close(fd);

            // reconnect 后的第二条连接
            int second = ::accept(server_fd, nullptr, nullptr);
            if (second < 0) return;
            const FakeFrame h2 = read_frame(second, 3000);
            if (h2.ok) {
                send_resp(second, h2.req_id, ok_hello);
                const FakeFrame r3 = read_frame(second, 3000);
                if (r3.ok) {
                    send_resp(second, r3.req_id, "{\"ok\":true,\"result\":{\"text\":\"reconnected\"}}");
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            ::close(second);
        });

        libliui_unix_client *raw = nullptr;
        const libliui_result connected = libliui_unix_client_connect(fake_socket.c_str(), &raw);
        if (connected != LIBLIUI_RESULT_OK || raw == nullptr) {
            std::fprintf(stderr, "fake unixd connect failed\n");
            fake_server.join();
            return 1;
        }
        (void)libliui_unix_client_set_timeout_ms(raw, 200);
        char *result_text = nullptr;
        std::uint32_t result_length = 0;
        const auto started = std::chrono::steady_clock::now();
        const libliui_result timed_out =
            libliui_unix_client_request_json(raw, "{\"op\":\"environment\"}", 20, &result_text, &result_length);
        const auto elapsed = std::chrono::steady_clock::now() - started;
        if (timed_out == LIBLIUI_RESULT_OK ||
            elapsed > std::chrono::milliseconds(600) || errno != ETIMEDOUT) {
            std::fprintf(stderr, "client timeout missing (code=%d elapsed=%lldms errno=%d)\n",
                         static_cast<int>(timed_out),
                         static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()),
                         errno);
            libliui_unix_client_destroy(raw);
            fake_server.join();
            return 1;
        }
        // 超时不调 reconnect 直接同连接再发请求：必须拿到 alive-after-timeout 而不是迟到旧响应！
        (void)libliui_unix_client_set_timeout_ms(raw, 2000);
        const libliui_result same_conn = libliui_unix_client_request_json(
            raw, "{\"op\":\"environment\"}", 20, &result_text, &result_length);
        if (same_conn != LIBLIUI_RESULT_OK || result_text == nullptr ||
            std::string_view(result_text, result_length).find("alive-after-timeout") == std::string_view::npos) {
            std::fprintf(stderr, "same-connection request after timeout mismatched (got %.*s)\n",
                         static_cast<int>(result_length), result_text ? result_text : "");
            if (result_text) libliui_unix_text_destroy(result_text);
            libliui_unix_client_destroy(raw);
            fake_server.join();
            return 1;
        }
        libliui_unix_text_destroy(result_text);
        result_text = nullptr;
        if (libliui_unix_client_reconnect(raw) != LIBLIUI_RESULT_OK) {
            std::fprintf(stderr, "reconnect failed\n");
            libliui_unix_client_destroy(raw);
            fake_server.join();
            return 1;
        }
        const libliui_result reconnected = libliui_unix_client_request_json(
            raw, "{\"op\":\"environment\"}", 20, &result_text, &result_length);
        if (reconnected != LIBLIUI_RESULT_OK || result_text == nullptr ||
            std::string_view(result_text, result_length).find("reconnected") == std::string_view::npos) {
            std::fprintf(stderr, "request after reconnect failed\n");
            if (result_text) libliui_unix_text_destroy(result_text);
            libliui_unix_client_destroy(raw);
            fake_server.join();
            return 1;
        }
        libliui_unix_text_destroy(result_text);
        libliui_unix_client_destroy(raw);
        fake_server.join();
        (void)::close(server_fd);
        std::filesystem::remove(fake_socket, fake_error);
    }

    {
        // 发送超时：服务端 1500ms 不读，客户端 200ms deadline 必须自行触发 ETIMEDOUT。
        const std::filesystem::path fake_socket =
            std::filesystem::temp_directory_path() /
            ("libliui-unix-send-timeout-" + std::to_string(static_cast<long long>(::getpid())) + ".sock");
        std::error_code fake_error;
        std::filesystem::remove(fake_socket, fake_error);
        const int server_fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_un fake_address{};
        fake_address.sun_family = AF_UNIX;
        std::strncpy(fake_address.sun_path, fake_socket.c_str(), sizeof(fake_address.sun_path) - 1);
        if (server_fd < 0 ||
            ::bind(server_fd, reinterpret_cast<const sockaddr *>(&fake_address), sizeof(fake_address)) != 0 ||
            ::listen(server_fd, 4) != 0) {
            std::fprintf(stderr, "send-timeout fake socket setup failed\n");
            return 1;
        }
        namespace wire = libliui::unix_wire;
        std::thread fake_server([&] {
            int fd = ::accept(server_fd, nullptr, nullptr);
            if (fd < 0) return;
            int receive_buffer = 8192;
            (void)::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &receive_buffer, sizeof(receive_buffer));
            // 读 32B 头 + json_len 完成 hello
            std::uint8_t hdr_b[wire::header_size];
            std::size_t off = 0;
            while (off < sizeof(hdr_b)) {
                ssize_t r = ::recv(fd, hdr_b + off, sizeof(hdr_b) - off, 0);
                if (r > 0) off += static_cast<std::size_t>(r); else break;
            }
            wire::Header h;
            std::string js;
            if (wire::decode_header(hdr_b, h)) {
                js.resize(h.json_len);
                std::size_t jo = 0;
                while (jo < h.json_len) {
                    ssize_t r = ::recv(fd, js.data() + jo, h.json_len - jo, 0);
                    if (r > 0) jo += static_cast<std::size_t>(r); else break;
                }
                const std::string reply = wire::encode_frame(
                    wire::type_response, h.req_id,
                    "{\"ok\":true,\"result\":{\"protocol\":\"libliui-unix/0.2\",\"capabilities\":[\"mux\",\"raw_payload\",\"resume\"]}}", "");
                (void)::send(fd, reply.data(), reply.size(), MSG_NOSIGNAL);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            (void)::close(fd);
        });

        libliui_unix_client *raw = nullptr;
        const libliui_result connected = libliui_unix_client_connect(fake_socket.c_str(), &raw);
        if (connected != LIBLIUI_RESULT_OK || raw == nullptr) {
            std::fprintf(stderr, "send-timeout fake unixd connect failed\n");
            fake_server.join();
            (void)::close(server_fd);
            return 1;
        }
        (void)libliui_unix_client_set_timeout_ms(raw, 200);
        std::string request = "{\"op\":\"file.write\",\"data\":\"";
        request.append(2 * 1024 * 1024, 'x');
        request += "\"}";
        char *result_text = nullptr;
        std::uint32_t result_length = 0;
        const auto started = std::chrono::steady_clock::now();
        const libliui_result timed_out = libliui_unix_client_request_json(
            raw, request.data(), static_cast<std::uint32_t>(request.size()), &result_text, &result_length);
        const auto elapsed = std::chrono::steady_clock::now() - started;
        const bool failed_as_expected =
            timed_out != LIBLIUI_RESULT_OK && errno == ETIMEDOUT &&
            elapsed < std::chrono::milliseconds(900);
        if (!failed_as_expected) {
            std::fprintf(stderr, "client write timeout missing (code=%d elapsed=%lldms errno=%d)\n",
                         static_cast<int>(timed_out),
                         static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()),
                         errno);
        }
        libliui_unix_client_destroy(raw);
        fake_server.join();
        (void)::close(server_fd);
        std::filesystem::remove(fake_socket, fake_error);
        if (!failed_as_expected) return 1;
    }
    return 0;
}
