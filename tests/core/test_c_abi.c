#include <stdio.h>
#include <string.h>

#include "libliui/core/application.h"
#include "libliui/core/version.h"

static int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                   \
            failures += 1;                                                                         \
        }                                                                                          \
    } while (0)

static int marked;

static void mark_task(void *userdata) {
    int *value = (int *)userdata;
    *value = 1;
    marked = 1;
}

static void stop_task(void *userdata) {
    (void)libliui_core_application_stop((libliui_core_application *)userdata);
}

int main(void) {
    libliui_version version = libliui_core_get_version();
    CHECK(version.major == LIBLIUI_CORE_VERSION_MAJOR);
    CHECK(version.minor == LIBLIUI_CORE_VERSION_MINOR);
    CHECK(version.patch == LIBLIUI_CORE_VERSION_PATCH);
    CHECK(strcmp(libliui_core_result_message(LIBLIUI_RESULT_OK), "ok") == 0);
    CHECK(libliui_core_result_message((libliui_result)999) != NULL);

    libliui_core_application *app = NULL;
    libliui_core_application_desc desc = {0};

    CHECK(libliui_core_application_create(NULL, &app) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(app == NULL);
    CHECK(libliui_core_application_create(&desc, NULL) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    desc.struct_size = sizeof(desc);
    CHECK(libliui_core_application_create(&desc, &app) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(app == NULL);

    desc.backend = 999;
    CHECK(libliui_core_application_create(&desc, &app) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    desc.backend = LIBLIUI_CORE_BACKEND_WAYLAND;
    CHECK(libliui_core_application_create(&desc, &app) == LIBLIUI_RESULT_UNSUPPORTED);
    CHECK(app == NULL);

    desc.backend = LIBLIUI_CORE_BACKEND_HEADLESS;
    CHECK(libliui_core_application_create(&desc, &app) == LIBLIUI_RESULT_OK);
    CHECK(app != NULL);
    if (app == NULL) {
        return 1;
    }

    marked = 0;
    CHECK(libliui_core_application_post(app, mark_task, &marked) == LIBLIUI_RESULT_OK);
    CHECK(libliui_core_application_post(app, stop_task, app) == LIBLIUI_RESULT_OK);
    CHECK(libliui_core_application_run(app) == LIBLIUI_RESULT_OK);
    CHECK(marked == 1);
    CHECK(libliui_core_application_post(app, mark_task, &marked) == LIBLIUI_RESULT_INVALID_STATE);
    CHECK(libliui_core_application_run(app) == LIBLIUI_RESULT_INVALID_STATE);
    CHECK(libliui_core_application_stop(app) == LIBLIUI_RESULT_OK);

    libliui_core_application_destroy(app);
    libliui_core_application_destroy(NULL);
    CHECK(libliui_core_application_run(NULL) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(libliui_core_application_post(NULL, mark_task, &marked) == LIBLIUI_RESULT_INVALID_ARGUMENT);

    return failures == 0 ? 0 : 1;
}
