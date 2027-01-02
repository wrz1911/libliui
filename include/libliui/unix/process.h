#pragma once

/*
 * Public Linux /proc process inspection C ABI (libliui_unix).
 * Returned strings are heap-allocated; release with the matching destroy call.
 */

#include <stddef.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/unix/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_unix_process_info {
    uint32_t struct_size;
    int32_t pid;
    int32_t ppid;
    int32_t pgrp;
    uint64_t threads;
    uint64_t start_time;
    uint64_t virtual_bytes;
    int64_t rss_pages;
    char *state;
    char *comm;
    char *cmdline;
    char *exe;
    char *cwd;
} libliui_unix_process_info;

LIBLIUI_UNIX_API libliui_result
libliui_unix_process_read(int32_t pid, libliui_unix_process_info *out_info);

/* recent_limit == 0 lists all processes; > 0 lists up to recent_limit newest. */
LIBLIUI_UNIX_API libliui_result
libliui_unix_process_list(size_t recent_limit,
                          libliui_unix_process_info **out_items,
                          size_t *out_count);

LIBLIUI_UNIX_API void
libliui_unix_process_info_destroy(libliui_unix_process_info *info);
LIBLIUI_UNIX_API void
libliui_unix_process_list_destroy(libliui_unix_process_info *items,
                                  size_t count);

/* JSON strings released with libliui_unix_text_destroy (or free). */
LIBLIUI_UNIX_API libliui_result
libliui_unix_process_info_json(const libliui_unix_process_info *info,
                              char **out_json);
LIBLIUI_UNIX_API libliui_result
libliui_unix_process_tree_json(int32_t root_pid, size_t limit,
                              char **out_json);

#ifdef __cplusplus
}
#endif
