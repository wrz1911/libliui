#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string_view>
#include <thread>
#include <unistd.h>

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
    return 0;
}
