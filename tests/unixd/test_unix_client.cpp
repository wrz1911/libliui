#include <cstdio>
#include <string_view>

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
    return 0;
}
