#pragma once

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#include "libliui/core/error.h"
#include "libliui/agency/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_agency_world libliui_agency_world;
typedef struct libliui_agency_session libliui_agency_session;
typedef struct libliui_agency_server libliui_agency_server;

typedef enum libliui_agency_mode {
    LIBLIUI_AGENCY_MODE_HEADLESS = 1,
    LIBLIUI_AGENCY_MODE_LIVE = 2
} libliui_agency_mode;

typedef enum libliui_agency_profile {
    LIBLIUI_AGENCY_PROFILE_AGENT = 1u << 0,
    LIBLIUI_AGENCY_PROFILE_AT = 1u << 1
} libliui_agency_profile;

typedef enum libliui_agency_capability {
    LIBLIUI_AGENCY_CAPABILITY_OBSERVE = 1u << 0,
    LIBLIUI_AGENCY_CAPABILITY_ACT = 1u << 1,
    LIBLIUI_AGENCY_CAPABILITY_INPUT = 1u << 2,
    LIBLIUI_AGENCY_CAPABILITY_COMMAND = 1u << 3,
    LIBLIUI_AGENCY_CAPABILITY_TIME = 1u << 4,
    LIBLIUI_AGENCY_CAPABILITY_RENDER = 1u << 5
} libliui_agency_capability;

typedef struct libliui_agency_grant {
    uint32_t struct_size;
    uint32_t profiles;
    uint32_t capabilities;
    uint32_t flags;
} libliui_agency_grant;

typedef enum libliui_agency_node_flag {
    LIBLIUI_AGENCY_NODE_FOCUSED = 1u << 0,
    LIBLIUI_AGENCY_NODE_DISABLED = 1u << 1,
    LIBLIUI_AGENCY_NODE_FOCUSABLE = 1u << 2,
    LIBLIUI_AGENCY_NODE_CHECKED = 1u << 3,
    LIBLIUI_AGENCY_NODE_SELECTED = 1u << 4,
    LIBLIUI_AGENCY_NODE_HAS_TEXT = 1u << 5,
    LIBLIUI_AGENCY_NODE_EDITABLE = 1u << 6,
    LIBLIUI_AGENCY_NODE_FOCUS_VISIBLE = 1u << 7,
    LIBLIUI_AGENCY_NODE_ACTIVE = 1u << 8,
    LIBLIUI_AGENCY_NODE_HAS_NUMERIC = 1u << 9,
    /* Host-owned node: it remains in the World for AT-SPI but Agent
     * Sessions do not see it in snapshots and may not invoke its actions. */
    LIBLIUI_AGENCY_NODE_HOST_ONLY = 1u << 10
} libliui_agency_node_flag;

typedef struct libliui_agency_world_desc {
    uint32_t struct_size;
    uint32_t mode;
    const char *app_name;
    const char *app_version;
} libliui_agency_world_desc;

/*
 * Self-description of one node action, mirroring a command description: the
 * JSON schema of its arguments and an example invocation. Every entry must
 * name an action declared by the node.
 */
typedef struct libliui_agency_action_desc {
    uint32_t struct_size;
    const char *name;
    const char *description;
    const char *arguments_json;
    const char *example_json;
} libliui_agency_action_desc;

typedef struct libliui_agency_node_desc {
    uint32_t struct_size;
    const char *id;
    const char *parent;
    const char *role;
    const char *name;
    const char *description;
    const char *value;
    double bounds[4];
    uint32_t flags;
    const char *const *actions;
    uint32_t action_count;
    uint64_t caret;
    uint64_t anchor;
    /*
     * Appended accessibility fields. Descriptors from older callers may end
     * after anchor; set struct_size to the size the caller knows and the
     * remaining fields are treated as absent. HAS_NUMERIC requires the
     * numeric fields to be present.
     */
    const char *help_text;
    double numeric_value;
    double numeric_min;
    double numeric_max;
    double numeric_increment;
    /*
     * Optional per-character text geometry, four doubles per rectangle in
     * x/y/width/height order. Coordinates are in the same window coordinate
     * space as bounds; the count must match text code points for AT-SPI
     * character extents. Older descriptors may end before these fields.
     */
    const double *text_rects;
    uint32_t text_rect_count;
    /*
     * Optional per-action descriptions for the actions declared above.
     * Entries name actions the node lists in `actions`; each name must
     * match one declared action and appear at most once. Older descriptors
     * may end before these fields.
     */
    const libliui_agency_action_desc *action_details;
    uint32_t action_detail_count;
} libliui_agency_node_desc;

typedef struct libliui_agency_command_desc {
    uint32_t struct_size;
    const char *name;
    const char *description;
    const char *arguments_json;
    const char *example_json;
} libliui_agency_command_desc;

/*
 * Host callbacks run synchronously on the thread that calls
 * handle_json/serve_stdio. They may mutate the same world through set_node or
 * emit_event. Returning a value other than LIBLIUI_RESULT_OK is reported as a
 * JSON-RPC action/command/input error.
 */
typedef libliui_result (LIBLIUI_CALL *libliui_agency_action_fn)(
    void *userdata, const char *node, const char *action,
    const char *args_json);
typedef libliui_result (LIBLIUI_CALL *libliui_agency_command_fn)(
    void *userdata, const char *name, const char *args_json);
typedef libliui_result (LIBLIUI_CALL *libliui_agency_input_fn)(
    void *userdata, const char *event_json);
/*
 * Result handlers (LAP 0.3 ABI):
 * - On LIBLIUI_RESULT_OK: *out_result_json may receive a malloc'd JSON result
 *   string (or NULL for empty object); Agency frees it.
 * - On non-OK (except LIBLIUI_RESULT_UNSUPPORTED which declines routing):
 *   *out_error_message may receive a malloc'd UTF-8 failure reason (or plain
 *   error text in *out_result_json as fallback). Agency reads and frees both.
 *   Custom error text is surfaced verbatim to LAP clients in error.message.
 */
typedef libliui_result (LIBLIUI_CALL *libliui_agency_action_result_fn)(
    void *userdata, const char *node, const char *action,
    const char *args_json, char **out_result_json,
    char **out_error_message);
typedef libliui_result (LIBLIUI_CALL *libliui_agency_command_result_fn)(
    void *userdata, const char *name, const char *args_json,
    char **out_result_json, char **out_error_message);
typedef libliui_result (LIBLIUI_CALL *libliui_agency_render_fn)(
    void *userdata, char **out_json);
typedef libliui_result (LIBLIUI_CALL *libliui_agency_render_ex_fn)(
    void *userdata, const char *params_json, char **out_json);
typedef libliui_result (LIBLIUI_CALL *libliui_agency_desktop_observe_fn)(
    void *userdata, const char *args_json, char **out_json);
typedef libliui_result (LIBLIUI_CALL *libliui_agency_desktop_input_fn)(
    void *userdata, const char *event_json);

/*
 * A world is the application's semantic truth. Nodes are updated through
 * set_node; no mutable node pointer is exposed, so every change bumps seq and
 * produces an observable event. All strings are copied by the call.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_create(const libliui_agency_world_desc *desc,
                            libliui_agency_world **out);
LIBLIUI_AGENCY_API void
libliui_agency_world_destroy(libliui_agency_world *world);
LIBLIUI_AGENCY_API const char *
libliui_agency_world_last_error(const libliui_agency_world *world);

/*
 * Record a specific error message from inside a host action/command/input
 * handler on the calling thread. When the handler subsequently returns a
 * non-OK result, Agency surfaces this text instead of a generic code label.
 * The string is copied; NULL clears it.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_error_message(libliui_agency_world *world,
                                       const char *message);

LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_node(libliui_agency_world *world,
                              const libliui_agency_node_desc *node);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_remove_node(libliui_agency_world *world, const char *id);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_add_command(libliui_agency_world *world,
                                 const libliui_agency_command_desc *command);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_emit_event(libliui_agency_world *world, const char *type,
                                const char *target, const char *changes_json);
/*
 * Host-side action invocation. The node and action are validated against the
 * same World that sessions observe; this call does not require a Session and
 * is intended for the host/AT projection, not as an agent authorization
 * bypass. args_json may be NULL or empty for an empty object. When
 * out_result_json is non-NULL it receives the handler's result object and must
 * be released with libliui_agency_string_free.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_invoke_action(libliui_agency_world *world,
                                   const char *node, const char *action,
                                   const char *args_json,
                                   char **out_result_json);

LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_action_handler(libliui_agency_world *world,
                                        libliui_agency_action_fn handler,
                                        void *userdata);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_command_handler(libliui_agency_world *world,
                                         libliui_agency_command_fn handler,
                                         void *userdata);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_input_handler(libliui_agency_world *world,
                                       libliui_agency_input_fn handler,
                                       void *userdata);

/*
 * Ordered multi-handler routing. Added handlers run in registration order
 * before the legacy handler installed by set_action/command/input_handler.
 * A handler returning LIBLIUI_RESULT_UNSUPPORTED declines the request; any
 * other non-OK result is an error. The first OK handler wins. Tokens are
 * opaque, non-zero and per-World; remove handlers before releasing their
 * userdata. Host callbacks still run on the World's calling thread.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_add_action_handler(libliui_agency_world *world,
                                        libliui_agency_action_fn handler,
                                        void *userdata, uint64_t *out_token);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_remove_action_handler(libliui_agency_world *world,
                                           uint64_t token);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_add_command_handler(libliui_agency_world *world,
                                         libliui_agency_command_fn handler,
                                         void *userdata, uint64_t *out_token);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_remove_command_handler(libliui_agency_world *world,
                                            uint64_t token);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_add_input_handler(libliui_agency_world *world,
                                       libliui_agency_input_fn handler,
                                       void *userdata, uint64_t *out_token);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_remove_input_handler(libliui_agency_world *world,
                                          uint64_t token);

/*
 * Result-returning route handlers. On OK they may allocate a NUL-terminated
 * JSON object in *out_result_json (malloc; Agency frees it); NULL means an
 * empty result. UNSUPPORTED declines and continues routing. They share the
 * same ordered route list and token space as the corresponding handler kind.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_add_action_result_handler(
    libliui_agency_world *world, libliui_agency_action_result_fn handler,
    void *userdata, uint64_t *out_token);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_add_command_result_handler(
    libliui_agency_world *world, libliui_agency_command_result_fn handler,
    void *userdata, uint64_t *out_token);

/*
 * Attaches a render snapshot provider to a World. The handler writes a
 * NUL-terminated JSON object to *out_json; on success the pointer must be
 * allocated with malloc() and is released by Agency with free(). The result
 * should contain at least width, height, encoding ("png" or "bgra8") and
 * image_base64 (or an artifact/blob reference). Passing NULL detaches the
 * renderer. A handler returning non-OK, invalid JSON, or a non-object result
 * makes render.snapshot fail.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_render_handler(libliui_agency_world *world,
                                        libliui_agency_render_fn handler,
                                        void *userdata);

/*
 * Argument-aware variant of the render snapshot provider. params_json is the
 * compact JSON object supplied to render.snapshot (for example
 * {"target":"window","format":"png","transport":"artifact"}). The handler
 * owns the returned malloc-allocated JSON string on success; Agency frees it.
 * Setting an argument-aware handler replaces any handler installed by
 * libliui_agency_world_set_render_handler, and vice versa. Passing NULL
 * detaches either form.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_render_handler_ex(libliui_agency_world *world,
                                           libliui_agency_render_ex_fn handler,
                                           void *userdata);

/*
 * Stores an opaque, bounded blob in the World. The returned id is
 * malloc-allocated and released by libliui_agency_string_free. Blobs are
 * observable through the render capability's blob.read method and are
 * evicted oldest-first when the per-World budget is exceeded.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_put_blob(libliui_agency_world *world,
                              const void *data, size_t size,
                              const char *media_type, char **out_id);

/*
 * Desktop sources are exposed through the observe/input capabilities as
 * parallel protocol methods observe.desktop and input.desktop, not as a
 * separate desktop capability or session. The observe handler returns a
 * JSON object (for example a frame snapshot); the input handler accepts an
 * event JSON object. Passing NULL detaches the provider.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_desktop_observe_handler(
    libliui_agency_world *world, libliui_agency_desktop_observe_fn handler,
    void *userdata);

LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_desktop_input_handler(
    libliui_agency_world *world, libliui_agency_desktop_input_fn handler,
    void *userdata);

LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_pause(libliui_agency_world *world);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_resume(libliui_agency_world *world);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_step(libliui_agency_world *world, double ms);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_advance(libliui_agency_world *world, double elapsed_ms);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_rate(libliui_agency_world *world, double rate);
LIBLIUI_AGENCY_API double
libliui_agency_world_time(const libliui_agency_world *world);

/* Read-only time state for hosts that project World time into their frame loop. */
LIBLIUI_AGENCY_API int
libliui_agency_world_is_paused(const libliui_agency_world *world);
LIBLIUI_AGENCY_API double
libliui_agency_world_rate(const libliui_agency_world *world);
LIBLIUI_AGENCY_API uint64_t
libliui_agency_world_seq(const libliui_agency_world *world);

/*
 * JSON views and protocol replies allocate a NUL-terminated string owned by
 * the library; release it with libliui_agency_string_free.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_snapshot_json(libliui_agency_world *world,
                                    char **out_json);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_describe_json(libliui_agency_world *world,
                                    char **out_json);
LIBLIUI_AGENCY_API void libliui_agency_string_free(char *string);

/*
 * Creates a development Session with full Agency authority. This is the
 * "developer is the owner" path; runtime hosts should use
 * libliui_agency_session_create_with_grant after the user authorizes access.
 * A Session references its World and must be destroyed before the World.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_session_create(libliui_agency_world *world,
                              const char *session_id,
                              libliui_agency_session **out);

/*
 * Grants are the host-side authorization boundary. profiles selects which
 * session.hello profiles are allowed; capabilities is intersected with the
 * selected profile's intrinsic scope. Unknown bits are ignored for forward
 * compatibility. The Session must still be created by code that has obtained
 * the user's authorization.
 *
 * Agency exposes authorization primitives, not a standard consent UI or
 * policy. Hosts choose their entry, presentation, default policy and stronger
 * input isolation; the reference applications are demonstrations, not a
 * normative standard. Grant is a courtesy: the boundary is public, but the
 * visitor's respect for it is voluntary, not an adversarial security claim.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_session_create_with_grant(libliui_agency_world *world,
                                         const char *session_id,
                                         const libliui_agency_grant *grant,
                                         libliui_agency_session **out);
LIBLIUI_AGENCY_API void
libliui_agency_session_destroy(libliui_agency_session *session);
LIBLIUI_AGENCY_API const char *
libliui_agency_session_last_error(const libliui_agency_session *session);

/*
 * Handles one JSON-RPC request. response_json is NULL for notifications; an
 * empty notifications_json is returned as NULL. Both outputs are owned by the
 * library. The caller must set *response_json and *notifications_json to NULL
 * before each call and free any returned strings before reusing the outputs.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_session_handle_json(libliui_agency_session *session,
                                   const char *request_json,
                                   char **response_json,
                                   char **notifications_json);

/*
 * Development/headless transport: read newline-delimited JSON-RPC from stdin
 * and write one response/notifications per line to stdout. Runtime transports
 * (Unix socket, UI-hosted loop) are separate.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_session_serve_stdio(libliui_agency_session *session);

/*
 * Single-client Unix socket transport (v0). Creates the socket with mode 0600,
 * accepts exactly one same-UID peer (SO_PEERCRED), serves newline-delimited
 * JSON-RPC until the client disconnects, then removes the socket. The host owns
 * the directory permissions and the authorization decision that created this
 * Session.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_session_serve_unix(libliui_agency_session *session,
                                  const char *socket_path);

/*
 * Multi-client Unix socket server (v0). Each accepted same-UID client gets an
 * independent Session with the same optional grant; all sessions share the
 * World. Requests are processed sequentially on the serve thread with
 * newline-delimited JSON-RPC, per-client input/output buffers, and bounded
 * buffers. Passing grant = NULL uses the development full-authority path;
 * otherwise grant is copied and requires at least one profile. max_clients = 0
 * selects the default (8). The server path is created with mode 0600 and
 * removed when serve returns/destroy runs. The World and action handlers must
 * outlive the server; handlers run on the serve thread. destroy must not run
 * concurrently with serve; stop() then join/return serve first.
 */
typedef struct libliui_agency_peer {
    uint32_t struct_size;
    uint32_t uid;
    uint32_t pid;
} libliui_agency_peer;

/*
 * Synchronous runtime authorization hook for server connections (non-AT_HELLO
 * path). It runs inline on the server driver thread (inside server_poll_once
 * accept drain, without holding server locks) and must return quickly:
 * NO blocking IO, NO modal UI prompts. Callbacks taking > 20 ms emit a WARN
 * diagnostic to stderr. For slow or interactive user consent, use
 * LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO instead. It receives the requested
 * server grant (NULL for the development full-authority path) and returns
 * LIBLIUI_RESULT_OK to accept or any other value to reject and close the peer.
 */
typedef libliui_result (LIBLIUI_CALL *libliui_agency_authorize_fn)(
    void *userdata, const libliui_agency_peer *peer,
    const libliui_agency_grant *requested_grant);

typedef enum libliui_agency_server_flag {
    /* Hold each accepted connection until session.hello is examined, then
     * publish an authorization request through next_authorization(). */
    LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO = 1u << 0
} libliui_agency_server_flag;

typedef enum libliui_agency_authorization_decision {
    LIBLIUI_AGENCY_AUTHORIZATION_DENY = 0,
    LIBLIUI_AGENCY_AUTHORIZATION_ALLOW = 1
} libliui_agency_authorization_decision;

/*
 * A pending hello authorization request. The host polls pending requests,
 * presents the peer/profile/capabilities to the user, then calls
 * libliui_agency_server_decide_authorization(). requested_capabilities is the
 * effective set the Agent asked for, already intersected with the profile and
 * the server's offered grant. offered_capabilities is the maximum the server
 * can grant for that profile.
 */
typedef struct libliui_agency_authorization {
    uint32_t struct_size;
    uint64_t request_id;
    libliui_agency_peer peer;
    char profile[8];
    uint32_t requested_capabilities;
    uint32_t offered_capabilities;
} libliui_agency_authorization;

typedef struct libliui_agency_server_desc {
    uint32_t struct_size;
    const char *socket_path;
    const libliui_agency_grant *grant;
    uint32_t max_clients;
    libliui_agency_authorize_fn authorize;
    void *authorize_userdata;
    uint32_t flags; /* libliui_agency_server_flag */
    /* AT_HELLO pending authorization TTL in milliseconds. 0 (or an omitted
     * trailing field) selects the default of 60000 ms (60 s). When a pending
     * hello exceeds this TTL without a decision, the server erases its pending
     * authorization/delivered/decision entries, sends an error with
     * error.data.reason == "authorization_expired", and closes after flush
     * (close_after_flush), releasing the max_clients slot. */
    uint32_t pending_auth_timeout_ms;
} libliui_agency_server_desc;

/*
 * Non-blocking pending authorization queue for servers created with
 * LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO. next_authorization returns the
 * oldest undelivered request, or OK with *out == NULL when none is pending.
 * The returned object is allocated by the library and released with
 * libliui_agency_authorization_destroy(). decide_authorization() may be called
 * from the UI thread; the server applies the decision on its poll/serve path
 * and wakes a blocked serve(). An allowed capability set can only reduce the
 * request; the server intersects it with requested_capabilities. Unknown or
 * expired request ids return LIBLIUI_RESULT_INVALID_STATE: here "expired"
 * means the pending hello was reaped after exceeding pending_auth_timeout_ms
 * (the client receives authorization_expired and the pending map entries are
 * removed) or was already decided. While a hello is pending, the server sends
 * a session.authorization_pending notification (params.timeout_ms) once the
 * hello is accepted, answers non-hello requests with a waiting-for-
 * authorization error without dropping the connection, and rejects duplicate
 * session.hello attempts.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_next_authorization(libliui_agency_server *server,
                                         libliui_agency_authorization **out);
LIBLIUI_AGENCY_API void
libliui_agency_authorization_destroy(
    libliui_agency_authorization *authorization);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_decide_authorization(
    libliui_agency_server *server, uint64_t request_id,
    libliui_agency_authorization_decision decision,
    uint32_t capabilities);
/*
 * Request that all currently connected clients, including pending hello
 * connections, be closed at the next poll/serve step. The listening socket
 * remains open; new connections still go through the normal grant path.
 * The request is atomic and safe to issue from another thread (it wakes a
 * blocked serve()). Pending authorization requests are discarded.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_disconnect_all(libliui_agency_server *server);

typedef enum libliui_agency_client_state {
    LIBLIUI_AGENCY_CLIENT_STATE_PENDING = 1,
    LIBLIUI_AGENCY_CLIENT_STATE_ACTIVE = 2
} libliui_agency_client_state;

/* A connected client snapshot. PENDING has not passed hello authorization;
 * ACTIVE has a Session (profile/capabilities are filled after hello). */
typedef struct libliui_agency_client_info {
    uint32_t struct_size;
    uint64_t client_id;
    libliui_agency_peer peer;
    uint32_t state;
    char profile[8];
    uint32_t capabilities;
} libliui_agency_client_info;

/*
 * Returns a snapshot of currently connected clients (pending or active).
 * The returned array is allocated by the library and must be released with
 * libliui_agency_client_info_array_destroy(). Safe to call while the server is
 * driven by poll() or serve(); the snapshot updates on the server thread.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_list_clients(
    libliui_agency_server *server,
    libliui_agency_client_info **out_clients, uint32_t *out_count);
LIBLIUI_AGENCY_API void
libliui_agency_client_info_array_destroy(
    libliui_agency_client_info *clients);
/*
 * Request that one connected client be closed at the next poll/serve step.
 * Returns INVALID_STATE if the client id is no longer listed. Thread-safe and
 * wakes a blocked serve().
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_disconnect_client(libliui_agency_server *server,
                                        uint64_t client_id);

LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_create(libliui_agency_world *world,
                             const libliui_agency_server_desc *desc,
                             libliui_agency_server **out_server);
LIBLIUI_AGENCY_API void
libliui_agency_server_destroy(libliui_agency_server *server);
/* Blocks until stop() is called or a transport error occurs. One call only. */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_serve(libliui_agency_server *server);
/*
 * Non-blocking/event-loop driver: performs one poll step with timeout_ms >= 0
 * and returns. Handlers run on the calling thread, so a UI host can call this
 * (for example with timeout 0 at frame start) to keep UI affinity. serve() and
 * poll() are alternative drivers and must not run concurrently on one server.
 */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_poll(libliui_agency_server *server, int timeout_ms);
/* Thread-safe; wakes a blocked serve(). */
LIBLIUI_AGENCY_API void
libliui_agency_server_stop(libliui_agency_server *server);

/*
 * libliui-agency/0.3 additions (libliui_agency SOVERSION = 1).
 * fd listener bridge: server reports fd interest changes on the thread driving
 * server_poll. events uses core event flag bits (1 = READ, 2 = WRITE). On
 * active=false the host must stop watching that fd. Setting fn == NULL unregisters
 * and emits active=false for all previously reported fds. Mutually exclusive
 * with libliui_agency_server_serve.
 */
typedef void (LIBLIUI_CALL *libliui_agency_fd_watch_fn)(
    void *userdata, int fd, bool active, uint32_t events);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_set_fd_listener(libliui_agency_server *server,
                                      libliui_agency_fd_watch_fn fn,
                                      void *userdata);
/* Flush pending subscription notifications and async responses immediately. */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_server_flush_notifications(libliui_agency_server *server);

/* Batch remove nodes in one O(N) compaction and one index rebuild. */
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_remove_nodes_batch(libliui_agency_world *world,
                                        const char *const *ids,
                                        uint32_t count);

/*
 * Async desktop observe handler: return true to take ownership and call done
 * exactly once later (from any thread) with result_json (JSON text, copied)
 * or error_text. args_json is valid only during the callback; copy if needed.
 * Returning false falls back to the synchronous handler and never calls done.
 */
typedef void (LIBLIUI_CALL *libliui_agency_async_done_fn)(
    void *done_userdata, libliui_result code,
    const char *result_json, const char *error_text);
typedef bool (LIBLIUI_CALL *libliui_agency_desktop_observe_async_fn)(
    void *userdata, const char *args_json,
    libliui_agency_async_done_fn done, void *done_userdata);
LIBLIUI_AGENCY_API libliui_result
libliui_agency_world_set_desktop_observe_async_handler(
    libliui_agency_world *world,
    libliui_agency_desktop_observe_async_fn fn, void *userdata);

#ifdef __cplusplus
}
#endif
