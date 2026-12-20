#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/unix/export.h"

#ifdef __cplusplus
extern "C" {
#endif

LIBLIUI_UNIX_API const char *
libliui_unix_result_message(libliui_result result);

/*
 * Describe the current native UNIX environment for a model prompt.
 * On success *text is a NUL-terminated allocation and *length is its byte
 * length. Release it with libliui_unix_text_destroy.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_environment_describe(char **out_text, uint32_t *out_length);

LIBLIUI_UNIX_API void
libliui_unix_text_destroy(char *text);

/*
 * Run a command through the current user's shell (falling back to bash/sh)
 * using -c semantics. The command is intentionally passed to a shell; use a
 * separate process API when argv semantics are required.
 *
 * timeout_ms == 0 selects 30000 ms. A timeout is reported in the result rather
 * than as an error. Output is bounded; truncated is set if either stream hit
 * the capture limit. Release owned strings with libliui_unix_run_result_destroy.
 */
typedef struct libliui_unix_run_result {
    uint32_t struct_size; /* sizeof(libliui_unix_run_result) */
    int32_t exit_code;
    int32_t term_signal;
    bool timed_out;
    bool truncated;
    char *stdout_text;
    uint32_t stdout_length;
    char *stderr_text;
    uint32_t stderr_length;
} libliui_unix_run_result;

typedef enum libliui_unix_stream_kind {
    LIBLIUI_UNIX_STREAM_STDOUT = 0,
    LIBLIUI_UNIX_STREAM_STDERR = 1
} libliui_unix_stream_kind;

/*
 * Shell output callback. The data is borrowed for the duration of the call,
 * is not NUL-terminated, and may contain bytes in arbitrary chunks. The
 * callback runs on the thread that called shell_run_stream; it must not
 * block for long or destroy the result. Return false to request termination
 * of the process group; the call still returns a normal result object.
 */
typedef bool (LIBLIUI_CALL *libliui_unix_shell_stream_fn)(
    void *userdata, libliui_unix_stream_kind stream, const char *data,
    uint32_t length);

/*
 * Polled while a streaming command is running (including silent commands).
 * Return false to request termination of the process group.
 */
typedef bool (LIBLIUI_CALL *libliui_unix_shell_continue_fn)(
    void *userdata);

typedef void (LIBLIUI_CALL *libliui_unix_shell_started_fn)(
    void *userdata, int32_t pid);

/*
 * Called after a PTY command has been forked. master_fd is borrowed and is
 * valid for the duration of the call; duplicate it if it must outlive the
 * call (for example to write terminal input from another thread).
 */
typedef void (LIBLIUI_CALL *libliui_unix_pty_started_fn)(
    void *userdata, int32_t pid, int32_t master_fd);

LIBLIUI_UNIX_API libliui_result
libliui_unix_shell_run_stream(const char *command, uint32_t command_length,
                              uint32_t timeout_ms,
                              libliui_unix_shell_stream_fn callback,
                              void *userdata,
                              libliui_unix_run_result *out_result);

LIBLIUI_UNIX_API libliui_result
libliui_unix_shell_run_stream_ex(const char *command,
                                 uint32_t command_length,
                                 uint32_t timeout_ms,
                                 libliui_unix_shell_stream_fn callback,
                                 void *userdata,
                                 libliui_unix_shell_continue_fn continue_fn,
                                 void *continue_userdata,
                                 libliui_unix_run_result *out_result);

/*
 * Full-duplex variant. stdin_fd is the read end of a caller-created pipe
 * (or -1 for /dev/null); this call takes ownership and closes it after the
 * spawn attempt. started_fn receives the child process-group id.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_shell_run_stream_io(
    const char *command, uint32_t command_length, uint32_t timeout_ms,
    int32_t stdin_fd,
    libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_shell_continue_fn continue_fn, void *continue_userdata,
    libliui_unix_shell_started_fn started_fn, void *started_userdata,
    libliui_unix_run_result *out_result);

/*
 * Run a command on a fresh POSIX PTY with its own controlling terminal.
 * stdout and stderr are merged; callback receives LIBLIUI_UNIX_STREAM_STDOUT
 * only. The result's stdout_text contains the merged capture and
 * stderr_text is empty. rows/cols 0 select 24x80; values above 500 are
 * invalid. started_fn receives the child pid and a borrowed master fd.
 * timeout_ms == 0 selects 30000 ms. Input is supplied by writing to a
 * duplicated master fd; the caller owns that duplicate and any terminal
 * input state. The call owns and closes its own master fd on return.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_shell_run_pty(
    const char *command, uint32_t command_length, uint32_t timeout_ms,
    uint32_t rows, uint32_t cols,
    libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_shell_continue_fn continue_fn, void *continue_userdata,
    libliui_unix_pty_started_fn started_fn, void *started_userdata,
    libliui_unix_run_result *out_result);

LIBLIUI_UNIX_API libliui_result
libliui_unix_shell_run(const char *command, uint32_t command_length,
                       uint32_t timeout_ms,
                       libliui_unix_run_result *out_result);

LIBLIUI_UNIX_API void
libliui_unix_run_result_destroy(libliui_unix_run_result *result);

/*
 * Client for a per-user libliui-unixd socket. Authentication is performed by
 * the daemon with SO_PEERCRED; this API never sends a password. A client
 * handle is not thread-safe and should be used by one request producer.
 */
typedef struct libliui_unix_client libliui_unix_client;

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_connect(const char *socket_path,
                            libliui_unix_client **out_client);

LIBLIUI_UNIX_API void
libliui_unix_client_destroy(libliui_unix_client *client);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_environment(libliui_unix_client *client,
                               char **out_text, uint32_t *out_length);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_shell_run(libliui_unix_client *client,
                              const char *command,
                              uint32_t command_length,
                              uint32_t timeout_ms,
                              libliui_unix_run_result *out_result);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_shell_run_stream(libliui_unix_client *client,
                                     const char *command,
                                     uint32_t command_length,
                                     uint32_t timeout_ms,
                                     libliui_unix_shell_stream_fn callback,
                                     void *userdata,
                                     libliui_unix_run_result *out_result);

LIBLIUI_UNIX_API libliui_result
libliui_unix_client_shell_run_stream_ex(
    libliui_unix_client *client, const char *command,
    uint32_t command_length, uint32_t timeout_ms,
    libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_shell_continue_fn continue_fn, void *continue_userdata,
    libliui_unix_run_result *out_result);

/*
 * Send one JSON request object and return the JSON "result" object.
 * Release the result with libliui_unix_text_destroy. Used for stateful
 * session operations such as shell.start/poll/input/signal/stop.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_client_request_json(libliui_unix_client *client,
                                 const char *request_json,
                                 uint32_t request_length,
                                 char **out_result,
                                 uint32_t *out_length);

/*
 * Read/write deadline in milliseconds for request/response waits on this
 * client (0 disables the deadline, the default). Applies to request_json,
 * environment, file/directory calls and shell_run/shell_run_stream_ex;
 * streamed commands are still bounded by their own timeout_ms on the daemon.
 * The deadline covers each request send and response wait; a blocked send
 * returns LIBLIUI_RESULT_PLATFORM with errno == ETIMEDOUT just like a blocked
 * read. The connection may be unusable after a partially sent request.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_client_set_timeout_ms(libliui_unix_client *client,
                                   uint32_t timeout_ms);

/*
 * Re-opens the connection to the socket path the client was created with
 * and repeats the hello handshake. Remote file/directory handles and shell
 * sessions obtained over the dropped connection do not survive.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_client_reconnect(libliui_unix_client *client);

#ifdef __cplusplus
}
#endif
