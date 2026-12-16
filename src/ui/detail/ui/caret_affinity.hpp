#pragma once

#include <cstdint>

namespace libliui::ui {

enum class CaretAffinity : std::uint8_t {
    previous,
    next
};

} // namespace libliui::ui
