#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "libliui/agency_host/host.h"

static int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
            failures += 1;                                                                         \
        }                                                                                          \
    } while (0)

static void sleep_ms(long milliseconds) {
    struct timespec delay = {
        .tv_sec = milliseconds / 1000,
        .tv_nsec = (milliseconds % 1000) * 1000000L,
    };
    nanosleep(&delay, NULL);
}

int main(void) {
    libliui_agency_host_desc desc = {0};
    desc.struct_size = (uint32_t)sizeof(desc);
    desc.app_name = "agency-host-test";
    desc.app_version = "0.1";
    desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
    libliui_agency_host *host = NULL;
    CHECK(libliui_agency_host_create(&desc, &host) == LIBLIUI_RESULT_OK);
    CHECK(host != NULL);
    if (host == NULL) {
        return 1;
    }
    libliui_agency_world *world = libliui_agency_host_world(host);
    CHECK(world != NULL);
    CHECK(!libliui_agency_host_atspi_available(host));
    CHECK(!libliui_agency_host_has_server(host));
    CHECK(libliui_agency_host_last_error(host) != NULL);
    if (world == NULL) {
        libliui_agency_host_destroy(host);
        return 1;
    }

    libliui_agency_node_desc root = {0};
    root.struct_size = (uint32_t)sizeof(root);
    root.id = "root";
    root.role = "window";
    root.name = "Host Test";
    CHECK(libliui_agency_world_set_node(world, &root) == LIBLIUI_RESULT_OK);

    CHECK(libliui_agency_host_tick(host) == LIBLIUI_RESULT_OK);
    const double before = libliui_agency_world_time(world);
    sleep_ms(20);
    CHECK(libliui_agency_host_tick(host) == LIBLIUI_RESULT_OK);
    const double after = libliui_agency_world_time(world);
    CHECK(after > before);
    CHECK(libliui_agency_host_announce(
              NULL, NULL, "hello", 5,
              LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(libliui_agency_host_announce(
              host, NULL, "hello", 5,
              LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE) ==
          LIBLIUI_RESULT_INVALID_STATE);

    libliui_agency_host_destroy(host);
    if (failures == 0) {
        printf("Agency Host C ABI test passed\n");
    }
    return failures == 0 ? 0 : 1;
}
