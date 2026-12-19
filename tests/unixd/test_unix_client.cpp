#include <chrono>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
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
    return 0;
}
