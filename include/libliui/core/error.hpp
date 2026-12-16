#pragma once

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

} // namespace libliui::core
