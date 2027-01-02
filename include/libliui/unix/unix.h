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
 * Persistent local PTY session for interactive terminals. Unlike
 * shell_run_pty there is no timeout and no output capture: the session owns a
 * non-blocking master fd that the caller reads/writes (for example through
 * libliui_core_application_watch_fd), while resize/signal/reap control the
 * child. start() returns after fork; the child is non-reaped until reap().
 */
typedef struct libliui_unix_pty_session libliui_unix_pty_session;

typedef struct libliui_unix_pty_session_desc {
    uint32_t struct_size; /* sizeof(libliui_unix_pty_session_desc) */
    /* Optional program path; NULL/0 selects the caller's $SHELL, then /bin/sh.
       Ignored when argv is non-NULL (argv[0] is then the program). */
    const char *program;
    uint32_t program_length;
    /* Optional NULL-terminated argv; NULL means {program-or-shell, NULL}. */
    const char *const *argv;
    /* Optional NUL-terminated working directory; NULL/0 inherits the caller's. */
    const char *cwd;
    uint32_t cwd_length;
    /* Optional NULL-terminated environment (NAME=VALUE), execve-style: NULL
       inherits the caller's environment, non-NULL replaces it completely. */
    const char *const *envp;
    /* 0 selects 24 rows x 80 cols; values above 500 are invalid. */
    uint32_t rows;
    uint32_t cols;
} libliui_unix_pty_session_desc;

typedef struct libliui_unix_pty_exit {
    uint32_t struct_size; /* sizeof(libliui_unix_pty_exit) */
    bool exited;
    int32_t exit_code;   /* -1 when terminated by a signal */
    int32_t term_signal; /* 0 for a normal exit */
} libliui_unix_pty_exit;

LIBLIUI_UNIX_API libliui_result
libliui_unix_pty_session_start(const libliui_unix_pty_session_desc *desc,
                               libliui_unix_pty_session **out_session);

/* Closes the master fd, terminates the child process group if it is still
 * running, and reaps the child. Passing NULL is a no-op. */
LIBLIUI_UNIX_API void
libliui_unix_pty_session_destroy(libliui_unix_pty_session *session);

/* Borrowed non-blocking master fd owned by the session; -1 for NULL. */
LIBLIUI_UNIX_API int32_t
libliui_unix_pty_session_fd(const libliui_unix_pty_session *session);

/* Child pid (also its process-group id); -1 for NULL. */
LIBLIUI_UNIX_API int32_t
libliui_unix_pty_session_pid(const libliui_unix_pty_session *session);

/* rows/cols must be 1..500; applies TIOCSWINSZ (which signals SIGWINCH). */
LIBLIUI_UNIX_API libliui_result
libliui_unix_pty_session_resize(libliui_unix_pty_session *session,
                                uint32_t rows, uint32_t cols);

/* Sends signal_number to the child's process group; already-reaped sessions
 * are a no-op. signal_number must be in [0, NSIG). */
LIBLIUI_UNIX_API libliui_result
libliui_unix_pty_session_signal(libliui_unix_pty_session *session,
                                int32_t signal_number);

/*
 * Non-blocking waitpid(WNOHANG). exited is false when the child is still
 * running; once reaped, later calls return the same cached status.
 * out_exit->struct_size must be at least sizeof(libliui_unix_pty_exit).
 * ECHILD or another wait failure returns LIBLIUI_RESULT_PLATFORM.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_pty_session_reap(libliui_unix_pty_session *session,
                              libliui_unix_pty_exit *out_exit);

/*
 * Client for a per-user libliui-unixd socket (libliui-unix/0.2 multiplexed binary
 * framing). Authentication is performed by the daemon with SO_PEERCRED and an
 * optional LIBLIUI_UNIX_TOKEN at hello; this API never sends a password.
 * A client handle is thread-safe: concurrent calls are multiplexed by req_id.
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
 * Like libliui_unix_client_request_json, but also attaches raw request bytes
 * (no base64) and returns raw response payload bytes (out_payload may be NULL
 * to discard them). Both *out_result and *out_payload are heap allocations
 * released with libliui_unix_text_destroy. Remote file/shell binary payloads
 * travel in frame payload bytes, never base64 text.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_client_request_binary(libliui_unix_client *client,
                                   const char *request_json,
                                   uint32_t request_length,
                                   const uint8_t *payload,
                                   uint32_t payload_length,
                                   char **out_result,
                                   uint32_t *out_length,
                                   uint8_t **out_payload,
                                   uint32_t *out_payload_length);

/*
 * Read/write deadline in milliseconds for request/response waits on this
 * client (default 15000 ms; explicit 0 disables the deadline). Applies to
 * request_json, request_binary, environment, file/directory calls and
 * shell_run/shell_run_stream_ex. On request timeout, only that req_id is
 * cancelled (a CANCEL frame is sent and late replies are discarded); the
 * multiplexed connection stays healthy for subsequent requests. Returns
 * LIBLIUI_RESULT_PLATFORM with errno == ETIMEDOUT on timeout. Frame corruption
 * or socket failure marks the connection poisoned; the next call reconnects
 * and repeats the libliui-unix/0.2 hello handshake automatically.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_client_set_timeout_ms(libliui_unix_client *client,
                                   uint32_t timeout_ms);

/*
 * Closes the current socket and re-opens a fresh connection to the socket
 * path the client was created with, repeating the strict libliui-unix/0.2
 * hello handshake (version and required capabilities must match). Remote
 * file/directory handles opened over the old socket do not survive; remote
 * shell sessions stay alive during the server grace window and can be
 * resumed by job_id + resume_token + offset.
 */
LIBLIUI_UNIX_API libliui_result
libliui_unix_client_reconnect(libliui_unix_client *client);

/* Disable libliui_unix's built-in default cgroup when the caller manages
 * cgroups itself (pass 1 to re-enable). */
LIBLIUI_UNIX_API void libliui_unix_shell_set_builtin_cgroup_enabled(int enabled);

#ifdef __cplusplus
}
#endif
