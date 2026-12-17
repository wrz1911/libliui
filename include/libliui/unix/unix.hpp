#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>

#include "libliui/unix/unix.h"

// The public C ABI is libliui_unix_*. The C++ namespace is "native" rather
// than "unix" because some system headers define unix as a feature macro.
namespace libliui::native {

struct Error {
    libliui_result code = LIBLIUI_RESULT_INTERNAL;
    std::string_view message;
};

[[nodiscard]] inline Error make_error(libliui_result code) noexcept {
    return Error{code, std::string_view{libliui_unix_result_message(code)}};
}

struct RunResult {
    std::int32_t exit_code = 0;
    std::int32_t term_signal = 0;
    bool timed_out = false;
    bool truncated = false;
    std::string stdout_text;
    std::string stderr_text;
};

namespace detail {

struct ResultOwner {
    libliui_unix_run_result value{};

    ResultOwner() { value.struct_size = sizeof(value); }
    ResultOwner(const ResultOwner &) = delete;
    ResultOwner &operator=(const ResultOwner &) = delete;
    ~ResultOwner() { libliui_unix_run_result_destroy(&value); }
};

} // namespace detail

[[nodiscard]] inline std::expected<std::string, Error>
environment_description() {
    char *text = nullptr;
    std::uint32_t length = 0;
    const libliui_result result =
        libliui_unix_environment_describe(&text, &length);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    std::string output;
    if (text != nullptr && length != 0) {
        output.assign(text, length);
    }
    libliui_unix_text_destroy(text);
    return output;
}

[[nodiscard]] inline std::expected<RunResult, Error>
shell_run(std::string_view command, std::uint32_t timeout_ms = 30000) {
    if (command.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    detail::ResultOwner owner;
    const libliui_result result = libliui_unix_shell_run(
        command.data(), static_cast<std::uint32_t>(command.size()),
        timeout_ms, &owner.value);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    RunResult output;
    output.exit_code = owner.value.exit_code;
    output.term_signal = owner.value.term_signal;
    output.timed_out = owner.value.timed_out;
    output.truncated = owner.value.truncated;
    if (owner.value.stdout_text != nullptr &&
        owner.value.stdout_length != 0) {
        output.stdout_text.assign(owner.value.stdout_text,
                                  owner.value.stdout_length);
    }
    if (owner.value.stderr_text != nullptr &&
        owner.value.stderr_length != 0) {
        output.stderr_text.assign(owner.value.stderr_text,
                                  owner.value.stderr_length);
    }
    return output;
}

} // namespace libliui::native
