#pragma once

#include <cstdint>

namespace libliui::ui {

enum class CaretAffinity : std::uint8_t {
    previous,
    next
};

enum class CaretMove : std::uint8_t {
    left,
    right
};

} // namespace libliui::ui
