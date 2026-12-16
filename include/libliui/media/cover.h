#pragma once

#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/media/export.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Extract the first embedded cover picture through TagLib's generic PICTURE
 * complex property (MP3/FLAC/MP4/Ogg metadata understood by TagLib). The
 * image bytes are returned verbatim; MIME/description/picture type may be
 * empty. No filesystem cover lookup or image decoding is performed.
 */
typedef struct libliui_media_cover {
    uint32_t struct_size; /* sizeof(libliui_media_cover) */
    uint8_t *data;
    uint32_t data_length;
    char *mime_type;
    uint32_t mime_type_length;
    char *description;
    uint32_t description_length;
    char *picture_type;
    uint32_t picture_type_length;
} libliui_media_cover;

LIBLIUI_MEDIA_COVER_API libliui_result
libliui_media_cover_load(const char *path, uint32_t path_length,
                         libliui_media_cover *out_cover);

LIBLIUI_MEDIA_COVER_API void
libliui_media_cover_destroy(libliui_media_cover *cover);

#ifdef __cplusplus
}
#endif
