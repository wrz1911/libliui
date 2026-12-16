#pragma once

#include <expected>
#include <string_view>

#include "libliui/core/error.h"

namespace libliui::core {

struct Error {
    libliui_result code;
    std::string_view message;
};

[[nodiscard]] inline Error make_error(libliui_result code) noexcept {
    return Error{code, std::string_view{libliui_core_result_message(code)}};
}

[[nodiscard]] inline std::expected<void, Error> to_expected(libliui_result code) {
    if (code == LIBLIUI_RESULT_OK) {
        return {};
    }
    return std::unexpected(make_error(code));
}

} // namespace libliui::core
