#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "libliui/agency/agency.h"
#include "libliui/agency/atspi.h"
#include "libliui/agency_host/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_agency_host libliui_agency_host;

/*
 * Application composition root for a World:
 *   - creates and owns the World;
 *   - optionally creates a Unix-socket server from `server`;
 *   - optionally starts an AT-SPI projection for `atspi_application_name`;
 *   - owns the single UI-thread tick that advances World time, polls the
 *     server, and syncs/processes AT-SPI.
 *
 * The host owns no UI or Canvas state and installs no action/command/input
 * handlers. Register those through libliui_agency_host_world().
 */
typedef struct libliui_agency_host_desc {
    uint32_t struct_size;
    const char *app_name;
    const char *app_version;
    uint32_t mode; /* LIBLIUI_AGENCY_MODE_HEADLESS / LIVE */
    /*
     * Optional server description. It is used only during create(); the host
     * copies the server configuration and owns the resulting server. The
     * socket path and grant fields follow libliui_agency_server_desc rules.
     */
    const libliui_agency_server_desc *server;
    /*
     * Optional AT-SPI application name. When non-empty the host owns the
     * adapter; if the accessibility bus is unavailable the host remains
     * usable and reports atspi_available() == false.
     */
    const char *atspi_application_name;
} libliui_agency_host_desc;

LIBLIUI_AGENCY_HOST_API libliui_result
libliui_agency_host_create(const libliui_agency_host_desc *desc,
                           libliui_agency_host **out_host);
LIBLIUI_AGENCY_HOST_API void
libliui_agency_host_destroy(libliui_agency_host *host);
LIBLIUI_AGENCY_HOST_API libliui_agency_world *
libliui_agency_host_world(libliui_agency_host *host);

/*
 * Drives the composition root on the UI/application thread:
 *   advance World time from the previous tick,
 *   poll the server (if configured),
 *   sync and process AT-SPI (if started).
 * The first tick establishes the time base and does not advance time.
 */
LIBLIUI_AGENCY_HOST_API libliui_result
libliui_agency_host_tick(libliui_agency_host *host);
LIBLIUI_AGENCY_HOST_API bool
libliui_agency_host_atspi_available(const libliui_agency_host *host);
/*
 * Queues a screen-reader announcement through the owned AT-SPI adapter.
 * node_id is a World node id from the last synced snapshot (NULL or empty for
 * the application root); priority is
 * libliui_agency_atspi_announcement_priority. Returns INVALID_STATE when the
 * host was created without a usable AT-SPI adapter. Coalescing follows
 * libliui_agency_atspi_announce (default 100 ms window, last message wins).
 */
LIBLIUI_AGENCY_HOST_API libliui_result
libliui_agency_host_announce(libliui_agency_host *host, const char *node_id,
                             const char *message, uint32_t message_length,
                             uint32_t priority);
LIBLIUI_AGENCY_HOST_API bool
libliui_agency_host_has_server(const libliui_agency_host *host);
LIBLIUI_AGENCY_HOST_API const char *
libliui_agency_host_last_error(const libliui_agency_host *host);

/*
 * Pending hello authorization for hosts whose server uses
 * LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO. These forward to the server and
 * are safe to call from the UI thread while the host is polled.
 */
LIBLIUI_AGENCY_HOST_API libliui_result
libliui_agency_host_next_authorization(libliui_agency_host *host,
                                       libliui_agency_authorization **out);
LIBLIUI_AGENCY_HOST_API libliui_result
libliui_agency_host_decide_authorization(
    libliui_agency_host *host, uint64_t request_id,
    libliui_agency_authorization_decision decision,
    uint32_t capabilities);
/* Forward to libliui_agency_server_disconnect_all() for the owned server. */
LIBLIUI_AGENCY_HOST_API libliui_result
libliui_agency_host_disconnect_all(libliui_agency_host *host);
/* Forward the client snapshot/disconnect operations to the owned server. */
LIBLIUI_AGENCY_HOST_API libliui_result
libliui_agency_host_list_clients(
    libliui_agency_host *host, libliui_agency_client_info **out_clients,
    uint32_t *out_count);
LIBLIUI_AGENCY_HOST_API libliui_result
libliui_agency_host_disconnect_client(libliui_agency_host *host,
                                      uint64_t client_id);

/* Borrowed pointer to the owned server (nullptr if none); lifetime bound to host. */
LIBLIUI_AGENCY_HOST_API libliui_agency_server *
libliui_agency_host_server(libliui_agency_host *host);

/*
 * Window frame render.snapshot provider: attach to a World and respond with
 * captured premultiplied BGRA window frames supplied by the host. PNG encoding
 * (when libliui is built with image support), blob storage and JSON responses
 * are handled inside libliui_agency_host.
 */
typedef struct libliui_agency_host_frame_snapshot libliui_agency_host_frame_snapshot;
typedef void (*libliui_agency_host_snapshot_refresh_fn)(void *userdata);

LIBLIUI_AGENCY_HOST_API libliui_agency_host_frame_snapshot *
libliui_agency_host_frame_snapshot_create(libliui_agency_world *world,
                                         libliui_agency_host_snapshot_refresh_fn refresh,
                                         void *userdata);
LIBLIUI_AGENCY_HOST_API void
libliui_agency_host_frame_snapshot_destroy(libliui_agency_host_frame_snapshot *snapshot);
LIBLIUI_AGENCY_HOST_API void
libliui_agency_host_frame_snapshot_detach(libliui_agency_host_frame_snapshot *snapshot);
LIBLIUI_AGENCY_HOST_API bool
libliui_agency_host_frame_snapshot_attached(const libliui_agency_host_frame_snapshot *snapshot);
LIBLIUI_AGENCY_HOST_API void
libliui_agency_host_frame_snapshot_mark(libliui_agency_host_frame_snapshot *snapshot);
LIBLIUI_AGENCY_HOST_API bool
libliui_agency_host_frame_snapshot_take_want(libliui_agency_host_frame_snapshot *snapshot);
LIBLIUI_AGENCY_HOST_API void
libliui_agency_host_frame_snapshot_set_frame(libliui_agency_host_frame_snapshot *snapshot,
                                            const uint8_t *bgra, uint32_t width,
                                            uint32_t height);
LIBLIUI_AGENCY_HOST_API bool
libliui_agency_host_frame_snapshot_has_frame(const libliui_agency_host_frame_snapshot *snapshot);
LIBLIUI_AGENCY_HOST_API uint64_t
libliui_agency_host_frame_snapshot_generation(const libliui_agency_host_frame_snapshot *snapshot);

#ifdef __cplusplus
}
#endif
