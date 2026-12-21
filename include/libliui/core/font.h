#pragma once

#include <stdint.h>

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

#ifdef __cplusplus
}
#endif
