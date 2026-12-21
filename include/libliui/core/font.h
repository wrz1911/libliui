#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Optional font-family override for a text context or a Wayland application.
 * Each field is a UTF-8 family name; NULL/0 selects the built-in default.
 * struct_size must be sizeof(libliui_core_font_desc) or larger.
 */
typedef struct libliui_core_font_desc {
    uint32_t struct_size;
    const char *latin;
    uint32_t latin_length;
    const char *cjk;
    uint32_t cjk_length;
    const char *numeric;
    uint32_t numeric_length;
    const char *lyrics;
    uint32_t lyrics_length;
    const char *alternate;
    uint32_t alternate_length;
} libliui_core_font_desc;

/*
 * One installed font family. family/path are UTF-8 and are owned by the
 * library; they stay valid only for the duration of the enumeration callback.
 * flags is a bitmask of libliui_core_font_family_flag.
 */
typedef enum libliui_core_font_family_flag {
    LIBLIUI_CORE_FONT_FAMILY_CJK = 1u << 0,
    LIBLIUI_CORE_FONT_FAMILY_MONO = 1u << 1,
    LIBLIUI_CORE_FONT_FAMILY_SERIF = 1u << 2
} libliui_core_font_family_flag;

typedef struct libliui_core_font_family {
    uint32_t struct_size;
    const char *family;
    uint32_t family_length;
    const char *path;
    uint32_t path_length;
    int32_t index;
    uint32_t flags;
} libliui_core_font_family;

/*
 * Called once per installed family, in the order returned by Fontconfig.
 * The callback must not retain the pointers after returning. It must not throw.
 */
typedef void (LIBLIUI_CALL *libliui_core_font_family_fn)(
    void *userdata, const libliui_core_font_family *family);

/*
 * Enumerates installed font families through the same Fontconfig path used by
 * the text engine. The callback must be non-NULL. Returns the first error from
 * the font scan, or OK after all callbacks have run.
 */
LIBLIUI_API libliui_result
libliui_core_list_system_fonts(libliui_core_font_family_fn callback,
                               void *userdata);

#ifdef __cplusplus
}
#endif
