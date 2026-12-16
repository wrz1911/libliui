#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_ui_locale libliui_ui_locale;
typedef struct libliui_ui_catalog libliui_ui_catalog;

typedef enum libliui_ui_message_argument_kind {
    LIBLIUI_UI_MESSAGE_ARGUMENT_TEXT = 0,
    LIBLIUI_UI_MESSAGE_ARGUMENT_INTEGER = 1,
    LIBLIUI_UI_MESSAGE_ARGUMENT_NUMBER = 2,
    LIBLIUI_UI_MESSAGE_ARGUMENT_DATE = 3
} libliui_ui_message_argument_kind;

/*
 * Positional argument for ICU MessageFormat patterns. struct_size must be
 * sizeof(libliui_ui_message_argument). TEXT uses text/text_length; INTEGER
 * uses integer; NUMBER uses number; DATE uses date_ms (milliseconds since the
 * Unix epoch).
 */
typedef struct libliui_ui_message_argument {
    uint32_t struct_size;
    uint32_t kind; /* libliui_ui_message_argument_kind */
    const char *text;
    uint32_t text_length;
    int64_t integer;
    double number;
    int64_t date_ms;
} libliui_ui_message_argument;

/*
 * Locale handles are immutable and owned by the caller; destroy them with
 * libliui_ui_locale_destroy. Returned string pointers are valid until the
 * handle is destroyed. A null tag with length zero is treated as an empty tag.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_locale_parse(const char *tag,
                        uint32_t tag_length,
                        libliui_ui_locale **out_locale);

LIBLIUI_UI_API libliui_result
libliui_ui_locale_from_environment(libliui_ui_locale **out_locale);

LIBLIUI_UI_API void libliui_ui_locale_destroy(libliui_ui_locale *locale);

LIBLIUI_UI_API const char *
libliui_ui_locale_tag(const libliui_ui_locale *locale);

LIBLIUI_UI_API uint32_t
libliui_ui_locale_tag_length(const libliui_ui_locale *locale);

LIBLIUI_UI_API uint32_t
libliui_ui_locale_fallback_count(const libliui_ui_locale *locale);

LIBLIUI_UI_API const char *
libliui_ui_locale_fallback(const libliui_ui_locale *locale,
                           uint32_t index);

/*
 * Catalogs are mutable. Loading merges entries; a syntax error leaves the
 * catalog unchanged and returns LIBLIUI_RESULT_PLATFORM. Message formatting
 * uses ICU MessageFormat and falls back to the key on missing or invalid
 * patterns.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_catalog_create(libliui_ui_catalog **out_catalog);

LIBLIUI_UI_API void libliui_ui_catalog_destroy(libliui_ui_catalog *catalog);

LIBLIUI_UI_API libliui_result
libliui_ui_catalog_load_file(libliui_ui_catalog *catalog,
                             const char *path,
                             uint32_t path_length);

LIBLIUI_UI_API libliui_result
libliui_ui_catalog_add(libliui_ui_catalog *catalog,
                       const char *locale,
                       uint32_t locale_length,
                       const char *key,
                       uint32_t key_length,
                       const char *pattern,
                       uint32_t pattern_length);

/*
 * The output string is UTF-8, NUL-terminated, and owned by the caller; free it
 * with libliui_ui_free. On error *out_text is set to NULL.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_catalog_translate(const libliui_ui_catalog *catalog,
                             const libliui_ui_locale *locale,
                             const char *key,
                             uint32_t key_length,
                             char **out_text);

LIBLIUI_UI_API libliui_result
libliui_ui_catalog_format(const libliui_ui_catalog *catalog,
                          const libliui_ui_locale *locale,
                          const char *key,
                          uint32_t key_length,
                          const libliui_ui_message_argument *arguments,
                          uint32_t argument_count,
                          char **out_text);

LIBLIUI_UI_API libliui_result
libliui_ui_catalog_format_number(const libliui_ui_catalog *catalog,
                                 const libliui_ui_locale *locale,
                                 double value,
                                 char **out_text);

LIBLIUI_UI_API libliui_result
libliui_ui_catalog_format_date(const libliui_ui_catalog *catalog,
                               const libliui_ui_locale *locale,
                               int64_t epoch_ms,
                               char **out_text);

LIBLIUI_UI_API void libliui_ui_free(char *text);

#ifdef __cplusplus
}
#endif
