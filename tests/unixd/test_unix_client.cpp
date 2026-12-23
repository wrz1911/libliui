#include <chrono>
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
    if (!local_fds || local_fds->exit_code != 0 ||
        local_fds->stdout_text.find("socket:[") != std::string::npos) {
        std::fprintf(stderr, "client socket leaked into a local shell child\n");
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
        if (content != "stable\n") {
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
        // Request timeout and reconnect against a fake, self-contained
        // unixd socket: the first connection answers hello and then goes
        // silent; the second (after reconnect) answers one request.
        const std::filesystem::path fake_socket =
            std::filesystem::temp_directory_path() /
            ("libliui-unix-timeout-" +
             std::to_string(static_cast<long long>(::getpid())) + ".sock");
        std::error_code fake_error;
        std::filesystem::remove(fake_socket, fake_error);
        const int server_fd =
            ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_un fake_address{};
        fake_address.sun_family = AF_UNIX;
        std::strncpy(fake_address.sun_path, fake_socket.c_str(),
                     sizeof(fake_address.sun_path) - 1);
        if (server_fd < 0 ||
            ::bind(server_fd,
                   reinterpret_cast<const sockaddr *>(&fake_address),
                   sizeof(fake_address)) != 0 ||
            ::listen(server_fd, 4) != 0) {
            std::fprintf(stderr, "fake unixd socket setup failed\n");
            return 1;
        }
        const auto read_one_line = [](int fd) {
            std::string line;
            char byte = 0;
            while (::read(fd, &byte, 1) == 1) {
                line.push_back(byte);
                if (byte == '\n') {
                    break;
                }
            }
            return line;
        };
        const auto write_all = [](int fd, std::string_view text) {
            std::size_t sent = 0;
            while (sent < text.size()) {
                const ssize_t written =
                    ::write(fd, text.data() + sent, text.size() - sent);
                if (written <= 0) {
                    break;
                }
                sent += static_cast<std::size_t>(written);
            }
        };
        const std::string hello_reply =
            "{\"ok\":true,\"result\":{\"protocol\":"
            "\"libliui-unix/0.1\"}}\n";
        std::thread fake_server([&] {
            int fd = ::accept(server_fd, nullptr, nullptr);
            if (fd < 0) {
                return;
            }
            (void)read_one_line(fd);  // hello
            write_all(fd, hello_reply);
            (void)read_one_line(fd);  // environment request
            // Stay silent past the client's deadline, then drop the link.
            std::this_thread::sleep_for(std::chrono::milliseconds(700));
            (void)::close(fd);

            int second = ::accept(server_fd, nullptr, nullptr);
            if (second < 0) {
                return;
            }
            (void)read_one_line(second);  // hello (reconnect)
            write_all(second, hello_reply);
            (void)read_one_line(second);  // environment request
            write_all(second,
                      "{\"ok\":true,\"result\":{\"text\":\"reconnected\"}}"
                      "\n");
            (void)::close(second);
        });

        libliui_unix_client *raw = nullptr;
        const libliui_result connected =
            libliui_unix_client_connect(fake_socket.c_str(), &raw);
        if (connected != LIBLIUI_RESULT_OK || raw == nullptr) {
            std::fprintf(stderr, "fake unixd connect failed\n");
            return 1;
        }
        if (libliui_unix_client_set_timeout_ms(raw, 200) !=
            LIBLIUI_RESULT_OK) {
            std::fprintf(stderr, "set_timeout_ms failed\n");
            return 1;
        }
        char *result_text = nullptr;
        std::uint32_t result_length = 0;
        const auto started = std::chrono::steady_clock::now();
        const libliui_result timed_out =
            libliui_unix_client_request_json(
                raw, "{\"op\":\"environment\"}", 20, &result_text,
                &result_length);
        const auto elapsed = std::chrono::steady_clock::now() - started;
        if (timed_out == LIBLIUI_RESULT_OK ||
            elapsed > std::chrono::milliseconds(600) ||
            errno != ETIMEDOUT) {
            std::fprintf(stderr,
                         "client request timeout missing (code=%d "
                         "elapsed=%lldms errno=%d)\n",
                         static_cast<int>(timed_out),
                         static_cast<long long>(
                             std::chrono::duration_cast<
                                 std::chrono::milliseconds>(elapsed)
                                 .count()),
                         errno);
            libliui_unix_client_destroy(raw);
            fake_server.join();
            return 1;
        }
        (void)libliui_unix_client_set_timeout_ms(raw, 2000);
        if (libliui_unix_client_reconnect(raw) != LIBLIUI_RESULT_OK) {
            std::fprintf(stderr, "reconnect failed\n");
            libliui_unix_client_destroy(raw);
            fake_server.join();
            return 1;
        }
        const libliui_result reconnected =
            libliui_unix_client_request_json(
                raw, "{\"op\":\"environment\"}", 20, &result_text,
                &result_length);
        if (reconnected != LIBLIUI_RESULT_OK || result_text == nullptr ||
            std::string_view(result_text, result_length)
                    .find("reconnected") == std::string_view::npos) {
            std::fprintf(stderr, "request after reconnect failed\n");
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
        // A client request that fills the socket must honor the same deadline
        // as a stalled response read instead of blocking until the server
        // closes the connection.
        const std::filesystem::path fake_socket =
            std::filesystem::temp_directory_path() /
            ("libliui-unix-send-timeout-" +
             std::to_string(static_cast<long long>(::getpid())) + ".sock");
        std::error_code fake_error;
        std::filesystem::remove(fake_socket, fake_error);
        const int server_fd =
            ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_un fake_address{};
        fake_address.sun_family = AF_UNIX;
        std::strncpy(fake_address.sun_path, fake_socket.c_str(),
                     sizeof(fake_address.sun_path) - 1);
        if (server_fd < 0 ||
            ::bind(server_fd,
                   reinterpret_cast<const sockaddr *>(&fake_address),
                   sizeof(fake_address)) != 0 ||
            ::listen(server_fd, 4) != 0) {
            std::fprintf(stderr,
                         "send-timeout fake socket setup failed\n");
            return 1;
        }
        const auto read_one_line = [](int fd) {
            std::string line;
            char byte = 0;
            while (::read(fd, &byte, 1) == 1) {
                line.push_back(byte);
                if (byte == '\n') {
                    break;
                }
            }
            return line;
        };
        const auto write_all = [](int fd, std::string_view text) {
            std::size_t sent = 0;
            while (sent < text.size()) {
                const ssize_t written =
                    ::write(fd, text.data() + sent, text.size() - sent);
                if (written <= 0) {
                    break;
                }
                sent += static_cast<std::size_t>(written);
            }
        };
        std::thread fake_server([&] {
            int fd = ::accept(server_fd, nullptr, nullptr);
            if (fd < 0) {
                return;
            }
            int receive_buffer = 8192;
            (void)::setsockopt(fd, SOL_SOCKET, SO_RCVBUF,
                               &receive_buffer, sizeof(receive_buffer));
            (void)read_one_line(fd);  // hello
            write_all(
                fd,
                "{\"ok\":true,\"result\":{\"protocol\":"
                "\"libliui-unix/0.1\"}}\n");
            // Do not read the next request until the client deadline has
            // passed; the send must fail on its own wait.
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            (void)::close(fd);
        });

        libliui_unix_client *raw = nullptr;
        const libliui_result connected =
            libliui_unix_client_connect(fake_socket.c_str(), &raw);
        if (connected != LIBLIUI_RESULT_OK || raw == nullptr) {
            std::fprintf(stderr,
                         "send-timeout fake unixd connect failed\n");
            fake_server.join();
            (void)::close(server_fd);
            std::filesystem::remove(fake_socket, fake_error);
            return 1;
        }
        if (libliui_unix_client_set_timeout_ms(raw, 200) !=
            LIBLIUI_RESULT_OK) {
            std::fprintf(stderr,
                         "send-timeout set_timeout_ms failed\n");
            libliui_unix_client_destroy(raw);
            fake_server.join();
            (void)::close(server_fd);
            std::filesystem::remove(fake_socket, fake_error);
            return 1;
        }
        std::string request = "{\"op\":\"file.write\",\"data\":\"";
        request.append(2 * 1024 * 1024, 'x');
        request += "\"}";
        char *result_text = nullptr;
        std::uint32_t result_length = 0;
        const auto started = std::chrono::steady_clock::now();
        const libliui_result timed_out =
            libliui_unix_client_request_json(
                raw, request.data(),
                static_cast<std::uint32_t>(request.size()),
                &result_text, &result_length);
        const auto elapsed = std::chrono::steady_clock::now() - started;
        const bool failed_as_expected =
            timed_out != LIBLIUI_RESULT_OK && errno == ETIMEDOUT &&
            elapsed < std::chrono::milliseconds(900);
        if (!failed_as_expected) {
            std::fprintf(
                stderr,
                "client write timeout missing (code=%d elapsed=%lldms "
                "errno=%d)\n",
                static_cast<int>(timed_out),
                static_cast<long long>(
                    std::chrono::duration_cast<
                        std::chrono::milliseconds>(elapsed)
                        .count()),
                errno);
        }
        libliui_unix_client_destroy(raw);
        fake_server.join();
        (void)::close(server_fd);
        std::filesystem::remove(fake_socket, fake_error);
        if (!failed_as_expected) {
            return 1;
        }
    }
    return 0;
}
