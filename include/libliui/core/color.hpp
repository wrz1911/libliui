#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace libliui::core {

struct OutputColorEvent {
    std::uint32_t output_index = 0;
    bool ready = false;
    std::uint32_t cause = 0;
    std::string output_name;
    std::uint32_t fields = 0;
    std::uint32_t primaries_named = 0;
    std::array<std::int32_t, 8> primaries{};
    std::uint32_t transfer_named = 0;
    std::uint32_t transfer_power_x10000 = 0;
    std::uint32_t min_luminance_x10000 = 0;
    std::uint32_t max_luminance = 0;
    std::uint32_t reference_luminance = 0;
    std::array<std::int32_t, 8> target_primaries{};
    std::uint32_t target_min_luminance_x10000 = 0;
    std::uint32_t target_max_luminance = 0;
    std::uint32_t target_max_cll = 0;
    std::uint32_t target_max_fall = 0;
    std::uint32_t icc_size = 0;
};

struct PreferredColorEvent {
    bool ready = false;
    std::uint32_t cause = 0;
    std::uint32_t fields = 0;
    std::uint32_t primaries_named = 0;
    std::array<std::int32_t, 8> primaries{};
    std::uint32_t transfer_named = 0;
    std::uint32_t transfer_power_x10000 = 0;
    std::uint32_t min_luminance_x10000 = 0;
    std::uint32_t max_luminance = 0;
    std::uint32_t reference_luminance = 0;
    std::array<std::int32_t, 8> target_primaries{};
    std::uint32_t target_min_luminance_x10000 = 0;
    std::uint32_t target_max_luminance = 0;
    std::uint32_t target_max_cll = 0;
    std::uint32_t target_max_fall = 0;
    std::uint32_t icc_size = 0;
};

} // namespace libliui::core
