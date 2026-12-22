#include <type_traits>

#include "libliui/agency/agency.h"
#include "libliui/agency/atspi.h"
#include "libliui/agency_host/host.h"
#include "libliui/canvas_agency/projection.h"
#include "libliui/ui_agency/projection.h"

int main() {
    // Taking addresses forces each archive member and its dependencies to be
    // linked; this is an installation/link smoke, not a runtime API test.
    volatile auto agency = &libliui_agency_world_create;
    volatile auto atspi = &libliui_agency_atspi_create;
    volatile auto host = &libliui_agency_host_create;
    volatile auto ui = &libliui_ui_agency_create;
    volatile auto canvas = &libliui_canvas_agency_create;
    (void)agency;
    (void)atspi;
    (void)host;
    (void)ui;
    (void)canvas;
    return 0;
}
