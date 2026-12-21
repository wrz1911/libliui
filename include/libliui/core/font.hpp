#pragma once

#include <expected>
#include <string>
#include <utility>
#include <vector>

#include "libliui/core/error.hpp"
#include "libliui/core/font.h"

namespace libliui::core {

struct FontFamilyInfo {
    std::string family;
    std::string path;
    int index = 0;
    bool cjk = false;
    bool mono = false;
    bool serif = false;
};

namespace detail {

inline void collect_font_family(void *userdata,
                               const libliui_core_font_family *family) {
    auto *out = static_cast<std::vector<FontFamilyInfo> *>(userdata);
    if (out == nullptr || family == nullptr || family->family == nullptr) {
        return;
    }
    FontFamilyInfo info;
    info.family.assign(family->family, family->family_length);
    if (family->path != nullptr) {
        info.path.assign(family->path, family->path_length);
    }
    info.index = family->index;
    info.cjk = (family->flags & LIBLIUI_CORE_FONT_FAMILY_CJK) != 0;
    info.mono = (family->flags & LIBLIUI_CORE_FONT_FAMILY_MONO) != 0;
    info.serif = (family->flags & LIBLIUI_CORE_FONT_FAMILY_SERIF) != 0;
    out->push_back(std::move(info));
}

} // namespace detail

// C++ convenience wrapper over libliui_core_list_system_fonts(); the strings
// are copied because the C callback only lends its pointers.
[[nodiscard]] inline std::expected<std::vector<FontFamilyInfo>, Error>
list_system_fonts() {
    std::vector<FontFamilyInfo> families;
    const libliui_result status = libliui_core_list_system_fonts(
        &detail::collect_font_family, &families);
    if (status != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(status));
    }
    return families;
}

} // namespace libliui::core
