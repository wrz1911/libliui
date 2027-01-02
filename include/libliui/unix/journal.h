#pragma once

/*
 * Public system/user journal query C ABI (libliui_unix).
 * String fields in `query` may be NULL for empty. Results are freed with
 * libliui_unix_journal_result_destroy; error text with libliui_unix_text_destroy.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/unix/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_unix_journal_query {
    const char *scope;   /* "system", "user", or NULL (default system) */
    const char *boot;
    const char *since;
    const char *until;
    const char *unit;
    const char *comm;
    const char *query;
    int32_t pid;
    int32_t priority;    /* 0..7, -1 disables filter */
    size_t limit;
    int64_t timeout_ms;
} libliui_unix_journal_query;

typedef struct libliui_unix_journal_entry {
    uint64_t realtime_usec;
    int32_t pid;
    int32_t priority;
    bool message_truncated;
    char *timestamp;
    char *boot_id;
    char *comm;
    char *system_unit;
    char *user_unit;
    char *identifier;
    char *message;
    char *session_id;
    char *turn_id;
    char *request_id;
    char *module;
} libliui_unix_journal_entry;

typedef struct libliui_unix_journal_result {
    libliui_unix_journal_entry *entries;
    size_t count;
    bool truncated;
    bool timed_out;
    char *current_boot_id;
    char *source;
    char *log_file;
} libliui_unix_journal_result;

LIBLIUI_UNIX_API libliui_result
libliui_unix_journal_query_run(const libliui_unix_journal_query *query,
                               libliui_unix_journal_result *out_result,
                               char **out_error_message);

LIBLIUI_UNIX_API void
libliui_unix_journal_result_destroy(libliui_unix_journal_result *result);

/* Serialized JSON released with libliui_unix_text_destroy. */
LIBLIUI_UNIX_API libliui_result
libliui_unix_journal_result_json(const libliui_unix_journal_result *result,
                                 char **out_json);

#ifdef __cplusplus
}
#endif
