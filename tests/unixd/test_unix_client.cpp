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
    const auto timeout = client->shell_run("sleep 2", 100);
    if (!timeout || !timeout->timed_out) {
        std::fprintf(stderr, "timeout failed\n");
        return 1;
    }
    return 0;
}
