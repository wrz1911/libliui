#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"
#include "libliui/ui/document.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Markdown dialect flags for libliui_ui_markdown_options::flags.
 * Zero selects the default GFM-core dialect: CommonMark plus tables, task
 * lists, strikethrough and permissive URL/e-mail/WWW autolinks. Raw HTML is
 * never rendered. COMMONMARK_ONLY disables those GFM extensions.
 */
#define LIBLIUI_UI_MARKDOWN_COMMONMARK_ONLY (1u << 0)
/* Optional md4c extensions, disabled by default and by COMMONMARK_ONLY. */
#define LIBLIUI_UI_MARKDOWN_FOOTNOTES (1u << 1)
#define LIBLIUI_UI_MARKDOWN_ADMONITIONS (1u << 2)
/* Emit structured IMAGE blocks instead of inline alt/link runs. */
#define LIBLIUI_UI_MARKDOWN_IMAGES (1u << 3)

/*
 * Returns the copy link for fenced code block `ordinal` (zero-based among
 * non-empty fenced blocks), or NULL/0 to omit it. The returned bytes are
 * borrowed and copied immediately by the renderer; *out_length may be NULL.
 */
typedef const char *(LIBLIUI_CALL *libliui_ui_markdown_copy_link_fn)(
    void *userdata, uint32_t ordinal, uint32_t *out_length);

/*
 * Called once per output block. All pointers in the block are borrowed and
 * valid only during the callback. Empty RULE blocks have run_count == 0.
 */
typedef void (LIBLIUI_CALL *libliui_ui_markdown_block_fn)(
    void *userdata, const libliui_ui_document_block *block);

typedef void (LIBLIUI_CALL *libliui_ui_markdown_code_block_fn)(
    void *userdata, const char *utf8, uint32_t utf8_length);

typedef struct libliui_ui_markdown_options {
    uint32_t struct_size; /* sizeof(libliui_ui_markdown_options) */
    float indent;
    float after;
    uint32_t body_role;  /* libliui_ui_text_role */
    uint32_t body_color; /* libliui_ui_theme_color_token */
    const char *code_copy_label;
    uint32_t code_copy_label_length;
    libliui_ui_markdown_copy_link_fn code_copy_link;
    void *code_copy_userdata;
    uint32_t flags; /* LIBLIUI_UI_MARKDOWN_* */
    /* Appended optional IMAGE resolver; smaller old struct sizes remain valid. */
    libliui_ui_document_image_resolve_fn image_resolve;
    void *image_userdata;
} libliui_ui_markdown_options;

/*
 * Parses UTF-8 Markdown and emits DocumentBuilder-compatible blocks. The
 * callback must not modify the input. Returns INVALID_ARGUMENT for null
 * callbacks/invalid lengths, OUT_OF_MEMORY/INTERNAL on failure, and OK on
 * completion. Raw HTML is treated as literal text and no resource is loaded.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_markdown_render(const char *utf8, uint32_t utf8_length,
                           const libliui_ui_markdown_options *options,
                           libliui_ui_markdown_block_fn on_block,
                           void *userdata);

/*
 * Emits non-empty fenced code blocks in render order, with trailing newlines
 * removed. Used by application-specific copy-link schemes.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_markdown_code_blocks(const char *utf8, uint32_t utf8_length,
                                libliui_ui_markdown_code_block_fn on_code,
                                void *userdata);

#ifdef __cplusplus
}
#endif
