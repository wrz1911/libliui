#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/image.h"
#include "libliui/ui/canvas.h"
#include "libliui/ui/export.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LIBLIUI_UI_DOCUMENT_RUN_BOLD LIBLIUI_TEXT_STYLE_BOLD
#define LIBLIUI_UI_DOCUMENT_RUN_ITALIC LIBLIUI_TEXT_STYLE_ITALIC
#define LIBLIUI_UI_DOCUMENT_RUN_UNDERLINE LIBLIUI_TEXT_STYLE_UNDERLINE
#define LIBLIUI_UI_DOCUMENT_RUN_STRIKETHROUGH \
    LIBLIUI_TEXT_STYLE_STRIKETHROUGH
#define LIBLIUI_UI_DOCUMENT_RUN_MONO LIBLIUI_TEXT_STYLE_MONO
/* Inline code gets a rounded fill; unlike MONO, this bit is draw-only and is
 * never forwarded to the core text shaper. */
#define LIBLIUI_UI_DOCUMENT_RUN_INLINE_CODE (1u << 8)

/*
 * Optional block-level style bits (libliui_ui_document_block::style):
 *   CODE  - boxed code block: theme fill background, hairline border and
 *           rounded corners; text is inset by pad_x/pad_y on all sides.
 *   QUOTE - quote block: a 3px bar at the block indent; text is shifted by
 *           pad_x + bar + gap and inset by pad_y top/bottom.
 *   RULE  - horizontal hairline separator; run_count must be 0.
 */
#define LIBLIUI_UI_DOCUMENT_BLOCK_CODE (1u << 0)
#define LIBLIUI_UI_DOCUMENT_BLOCK_QUOTE (1u << 1)
#define LIBLIUI_UI_DOCUMENT_BLOCK_RULE (1u << 2)
/* TABLE delegates measurement/drawing/link hit-testing to document_table.h.
 * The block has no direct text runs; table points to a borrowed descriptor. */
#define LIBLIUI_UI_DOCUMENT_BLOCK_TABLE (1u << 3)
/* IMAGE resolves an application-provided core Image at measure/draw time. */
#define LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE (1u << 4)

struct libliui_ui_document_image;

/* canvas is NULL for offscreen measurement. Return a borrowed Image (or NULL
 * when unavailable) and, when known, positive intrinsic pixel dimensions.
 * No implicit file/network I/O is performed by Document. */
typedef const libliui_core_image *(LIBLIUI_CALL *libliui_ui_document_image_resolve_fn)(
    libliui_core_canvas *canvas, const struct libliui_ui_document_image *image,
    uint32_t *out_width, uint32_t *out_height, void *userdata);

typedef struct libliui_ui_document_image {
    uint32_t struct_size; /* sizeof(libliui_ui_document_image) */
    const char *source;
    uint32_t source_length;
    const char *alt;
    uint32_t alt_length;
    const char *link;
    uint32_t link_length;
    libliui_ui_document_image_resolve_fn resolve;
    void *userdata;
} libliui_ui_document_image;

/*
 * Draw-only read-only document model: blocks are laid out vertically; runs in
 * a block are one wrapped paragraph. role/color are libliui_ui_text_role and
 * libliui_ui_theme_color_token. link is borrowed UTF-8 data returned by
 * libliui_ui_document_link_at; it is not used for layout or drawing.
 */
typedef struct libliui_ui_document_run {
    uint32_t struct_size; /* sizeof(libliui_ui_document_run) */
    const char *utf8;
    uint32_t utf8_length;
    uint32_t role;
    uint32_t color;
    uint32_t flags; /* LIBLIUI_UI_DOCUMENT_RUN_* */
    const char *link;
    uint32_t link_length;
} libliui_ui_document_run;

struct libliui_ui_document_table_desc;

typedef struct libliui_ui_document_block {
    uint32_t struct_size; /* sizeof(libliui_ui_document_block) */
    const libliui_ui_document_run *runs;
    uint32_t run_count;
    float spacing_before;
    float spacing_after;
    float indent;
    /*
     * Optional style fields. A 32-byte block (struct_size covering only the
     * fields above) is still accepted and behaves as style=0, pad=0.
     */
    uint32_t style; /* LIBLIUI_UI_DOCUMENT_BLOCK_* */
    float pad_x;    /* horizontal inset for CODE/QUOTE */
    float pad_y;    /* vertical inset for CODE/QUOTE */
    /* Optional TABLE descriptor; old struct sizes keep table == nullptr. */
    const struct libliui_ui_document_table_desc *table;
    /* Optional IMAGE descriptor; table/image are mutually exclusive. */
    const struct libliui_ui_document_image *image;
} libliui_ui_document_block;

typedef struct libliui_ui_document_desc {
    uint32_t struct_size; /* sizeof(libliui_ui_document_desc) */
    const libliui_ui_document_block *blocks;
    uint32_t block_count;
} libliui_ui_document_desc;

typedef struct libliui_ui_document_layout {
    uint32_t struct_size; /* sizeof(libliui_ui_document_layout) */
    float width;
    float height;
    uint32_t line_count;
} libliui_ui_document_layout;

typedef struct libliui_ui_document_position {
    uint32_t struct_size; /* sizeof(libliui_ui_document_position) */
    bool hit;
    uint32_t block;
    uint32_t byte_offset;
} libliui_ui_document_position;

/*
 * Selection endpoints are block/byte positions in the document. Byte offsets
 * are relative to the block's runs concatenated in order.
 */
typedef struct libliui_ui_document_selection {
    uint32_t struct_size; /* sizeof(libliui_ui_document_selection) */
    uint32_t start_block;
    uint32_t start_byte;
    uint32_t end_block;
    uint32_t end_byte;
} libliui_ui_document_selection;

LIBLIUI_UI_API libliui_result
libliui_ui_document_measure(const libliui_ui_canvas *canvas,
                            const libliui_ui_document_desc *desc,
                            float max_width,
                            libliui_ui_document_layout *out_layout);

/*
 * Draws the document top-left at rect.x/rect.y using rect.width as the wrap
 * width; clips to rect. The caller normally passes the height measured by
 * libliui_ui_document_measure.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_draw(const libliui_ui_canvas *canvas,
                         const libliui_ui_document_desc *desc,
                         libliui_rect rect);

LIBLIUI_UI_API libliui_result
libliui_ui_document_draw_selection(const libliui_ui_canvas *canvas,
                                    const libliui_ui_document_desc *desc,
                                    libliui_rect rect,
                                    const libliui_ui_document_selection *selection);

LIBLIUI_UI_API libliui_result
libliui_ui_document_position_at(const libliui_ui_canvas *canvas,
                                const libliui_ui_document_desc *desc,
                                float max_width, float x, float y,
                                libliui_ui_document_position *out_position);

/*
 * Hit-tests a point relative to the document's top-left against runs that
 * carry a link. The returned link pointer/length borrow from the caller's
 * descriptors; out_hit is false and link is null on a miss.
 */
LIBLIUI_UI_API libliui_result
libliui_ui_document_link_at(const libliui_ui_canvas *canvas,
                            const libliui_ui_document_desc *desc,
                            float max_width, float x, float y, bool *out_hit,
                            const char **out_link, uint32_t *out_link_length);

/*
 * Offscreen document layout and hit-testing object for event handling outside
 * a frame callback. It borrows the immutable theme, owns an offscreen text
 * shaping context, and never draws. The caller must keep the theme alive while
 * the tester lives. Calls are not thread-safe.
 */
typedef struct libliui_ui_document_hit_tester
    libliui_ui_document_hit_tester;

LIBLIUI_UI_API libliui_result
libliui_ui_document_hit_tester_create(
    const libliui_ui_theme *theme,
    libliui_ui_document_hit_tester **out_tester);
LIBLIUI_UI_API void
libliui_ui_document_hit_tester_destroy(
    libliui_ui_document_hit_tester *tester);
LIBLIUI_UI_API libliui_result
libliui_ui_document_hit_tester_measure(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_desc *desc, float max_width,
    libliui_ui_document_layout *out_layout);
LIBLIUI_UI_API libliui_result
libliui_ui_document_hit_tester_position_at(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_desc *desc, float max_width, float x, float y,
    libliui_ui_document_position *out_position);
LIBLIUI_UI_API libliui_result
libliui_ui_document_hit_tester_link_at(
    const libliui_ui_document_hit_tester *tester,
    const libliui_ui_document_desc *desc, float max_width, float x, float y,
    bool *out_hit, const char **out_link, uint32_t *out_link_length);

#ifdef __cplusplus
}
#endif
