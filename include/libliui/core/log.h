#pragma once

/*
 * Public structured asynchronous logging C ABI (liblibliui_log).
 *
 * All libliui shared libraries and external applications link the same
 * libliui_log shared library, so there is exactly one async log queue, one
 * minimum level and one thread-local correlation context per process.
 * C++ callers normally include <libliui/core/log.hpp> for inline format wrappers.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_log_level {
    LIBLIUI_LOG_LEVEL_DEBUG = 0,
    LIBLIUI_LOG_LEVEL_INFO = 1,
    LIBLIUI_LOG_LEVEL_WARN = 2,
    LIBLIUI_LOG_LEVEL_ERROR = 3
} libliui_log_level;

typedef struct libliui_log_async_stats {
    uint64_t enqueued;
    uint64_t written_journal;
    uint64_t written_stderr;
    uint64_t dropped_low;
    uint64_t ratelimited;
    uint64_t sync_overflow_warn_error;
    uint64_t journal_errors;
    uint64_t suppressed_summary_emitted;
    bool journal_active;
    bool consumer_paused;
    size_t ring_capacity;
    size_t ring_used;
} libliui_log_async_stats;

/* Writes a message (non-NUL-terminated slice of message_len bytes) at level. */
LIBLIUI_API libliui_result
libliui_log_write_message(int level, const char *module, const char *message,
                          size_t message_len);

LIBLIUI_API int libliui_log_min_level_get(void);
LIBLIUI_API libliui_result libliui_log_min_level_set(int level);

LIBLIUI_API libliui_result libliui_log_flush(uint32_t timeout_ms);
LIBLIUI_API void libliui_log_shutdown(void);
LIBLIUI_API void libliui_log_configure_async_for_test(bool force_journal,
                                                     bool pause_consumer,
                                                     double rate_per_sec,
                                                     size_t burst);
LIBLIUI_API libliui_result
libliui_log_async_stats_get(libliui_log_async_stats *out_stats);

/*
 * Pushes thread-local correlation fields (session/turn/request; empty slices
 * keep the previous value) and returns an opaque handle to restore them with
 * libliui_log_context_leave. Never pass secrets/tokens here.
 */
LIBLIUI_API void *
libliui_log_context_enter(const char *session_id, size_t session_len,
                          const char *turn_id, size_t turn_len,
                          const char *request_id, size_t request_len);
LIBLIUI_API void libliui_log_context_leave(void *handle);

#ifdef __cplusplus
}
#endif
