#include "internal.hpp"

#include <cstdint>
#include <exception>
#include <new>

#include "libliui/core/font.h"

extern "C" LIBLIUI_API libliui_result
libliui_core_list_system_fonts(libliui_core_font_family_fn callback,
                               void *userdata) {
    if (callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const auto families = libliui::text::list_system_fonts();
        for (const libliui::text::FontInfo &info : families) {
            libliui_core_font_family out{};
            out.struct_size = sizeof(out);
            out.family = info.family.c_str();
            out.family_length = static_cast<std::uint32_t>(info.family.size());
            out.path = info.path.c_str();
            out.path_length = static_cast<std::uint32_t>(info.path.size());
            out.index = info.index;
            out.flags = (info.cjk ? LIBLIUI_CORE_FONT_FAMILY_CJK : 0u) |
                        (info.mono ? LIBLIUI_CORE_FONT_FAMILY_MONO : 0u) |
                        (info.serif ? LIBLIUI_CORE_FONT_FAMILY_SERIF : 0u);
            callback(userdata, &out);
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INTERNAL;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
