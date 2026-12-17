#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

#include "libliui/unix/unix.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    using namespace libliui::native;

    const auto environment = environment_description();
    check(environment.has_value(), "environment description succeeds");
    if (environment) {
        check(environment->find("Native Linux/UNIX environment.") !=
                  std::string::npos,
              "environment identifies native UNIX");
        check(environment->find("detected tools") != std::string::npos,
              "environment lists detected tools");
        check(environment->find("user:") != std::string::npos,
              "environment lists the current user");
    }

    {
        const auto result = shell_run("printf 'hello'");
        check(result.has_value(), "shell run succeeds");
        if (result) {
            check(result->exit_code == 0, "shell hello exit status");
            check(result->stdout_text == "hello", "shell hello stdout");
            check(result->stderr_text.empty(), "shell hello stderr");
            check(!result->timed_out, "shell hello not timed out");
        }
    }
    {
        const auto result =
            shell_run("printf 'err' >&2; exit 7");
        check(result.has_value(), "shell failure returns a result");
        if (result) {
            check(result->exit_code == 7, "shell exit code");
            check(result->stderr_text == "err", "shell stderr");
        }
    }
    {
        const auto started = std::chrono::steady_clock::now();
        const auto result = shell_run("sleep 5", 100);
        const auto elapsed = std::chrono::steady_clock::now() - started;
        check(result.has_value(), "shell timeout returns a result");
        if (result) {
            check(result->timed_out, "shell timeout is reported");
        }
        check(elapsed < std::chrono::seconds(3),
              "shell timeout terminates promptly");
    }

    char *text = nullptr;
    std::uint32_t length = 0;
    check(libliui_unix_environment_describe(&text, &length) ==
                  LIBLIUI_RESULT_OK &&
              text != nullptr && length != 0,
          "C ABI environment description");
    libliui_unix_text_destroy(text);
    check(std::string_view(libliui_unix_result_message(
                              LIBLIUI_RESULT_INVALID_ARGUMENT)) ==
              "invalid argument",
          "C ABI result message");

    libliui_unix_run_result public_result{};
    public_result.struct_size = sizeof(public_result);
    const char command[] = "printf 'c-abi'";
    check(libliui_unix_shell_run(command,
                                 sizeof(command) - 1, 5000,
                                 &public_result) == LIBLIUI_RESULT_OK,
          "C ABI shell run");
    check(public_result.exit_code == 0 &&
              public_result.stdout_length == 5 &&
              std::string_view(public_result.stdout_text,
                               public_result.stdout_length) == "c-abi",
          "C ABI shell output");
    libliui_unix_run_result_destroy(&public_result);
    check(public_result.stdout_text == nullptr &&
              public_result.stderr_text == nullptr &&
              public_result.stdout_length == 0 &&
              public_result.stderr_length == 0,
          "C ABI result destroy");

    libliui_unix_run_result invalid{};
    invalid.struct_size = sizeof(invalid);
    check(libliui_unix_shell_run(nullptr, 1, 1000, &invalid) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "C ABI rejects a null command with non-zero length");
    check(libliui_unix_shell_run(command, sizeof(command) - 1, 1000,
                                 nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "C ABI rejects a null result");

    return failures == 0 ? 0 : 1;
}
