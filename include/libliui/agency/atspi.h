#pragma once

#include <stdint.h>

#include "libliui/agency/agency.h"
#include "libliui/agency/atspi_export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_agency_atspi libliui_agency_atspi;

typedef struct libliui_agency_atspi_desc {
    uint32_t struct_size; /* sizeof(libliui_agency_atspi_desc) */
    const char *application_name;
} libliui_agency_atspi_desc;

typedef enum libliui_agency_atspi_announcement_priority {
    LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE = 1,
    LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_ASSERTIVE = 2
} libliui_agency_atspi_announcement_priority;

/*
 * Optional AT-SPI compatibility projection of an Agency World. The adapter
 * mirrors World nodes into the existing accessibility bridge (no second
 * semantic tree) and routes AT requests back to World actions: explicit node
 * actions keep their order as AT-SPI Action entries; Value writes use set_value
 * (normalized AT value mapped to the node's numeric range); text selection/scroll
 * use set_text_selection and scroll with their argument objects. Text geometry
 * comes from text.rects when supplied. The World must outlive the adapter.
 * start() is optional and fails when no accessibility bus is available; sync()
 * can be used before start(), and a successful start() refreshes the projection
 * once.
 */
LIBLIUI_AGENCY_ATSPI_API libliui_result
libliui_agency_atspi_create(libliui_agency_world *world,
                            const libliui_agency_atspi_desc *desc,
                            libliui_agency_atspi **out_adapter);
LIBLIUI_AGENCY_ATSPI_API void
libliui_agency_atspi_destroy(libliui_agency_atspi *adapter);
LIBLIUI_AGENCY_ATSPI_API libliui_result
libliui_agency_atspi_start(libliui_agency_atspi *adapter);
LIBLIUI_AGENCY_ATSPI_API void
libliui_agency_atspi_stop(libliui_agency_atspi *adapter);
/* Refreshes the bridge from a fresh World snapshot. */
LIBLIUI_AGENCY_ATSPI_API libliui_result
libliui_agency_atspi_sync(libliui_agency_atspi *adapter);
/* Drains queued AT requests and invokes the corresponding World actions. */
LIBLIUI_AGENCY_ATSPI_API void
libliui_agency_atspi_process(libliui_agency_atspi *adapter);

/*
 * Queues a screen-reader announcement on the AT-SPI object mirroring the
 * World node id. NULL or an empty node_id targets the application root.
 * The node must be present in the last synced snapshot (otherwise
 * INVALID_ARGUMENT). POLITE announcements coalesce per object inside the
 * bridge's announce window (default 100 ms) keeping the last message;
 * ASSERTIVE announcements are emitted immediately. message is non-empty
 * UTF-8 of at most 4096 bytes. Announcements do not change the World.
 */
LIBLIUI_AGENCY_ATSPI_API libliui_result
libliui_agency_atspi_announce(libliui_agency_atspi *adapter,
                              const char *node_id, const char *message,
                              uint32_t message_length, uint32_t priority);

#ifdef __cplusplus
}
#endif
