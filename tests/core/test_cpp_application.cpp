#include <cstdio>
#include <thread>

#include "libliui/core/application.hpp"

namespace {

int failures;

#define CHECK(condition)                                                                           \
    do {                                                                                           \
        if (!(condition)) {                                                                        \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);              \
            failures += 1;                                                                         \
        }                                                                                          \
    } while (0)

void stop_task(void *userdata) {
    (void)libliui_core_application_stop(static_cast<libliui_core_application *>(userdata));
}

} // namespace

int main() {
    using libliui::core::Application;
    using libliui::core::Backend;

    auto unsupported = Application::create(Backend::Wayland);
    CHECK(!unsupported.has_value());
    if (!unsupported.has_value()) {
        CHECK(unsupported.error().code == LIBLIUI_RESULT_UNSUPPORTED);
    }

    auto application = Application::create(Backend::Headless);
    CHECK(application.has_value());
    if (!application.has_value()) {
        return 1;
    }

    libliui_core_application *raw = application->native_handle();
    std::thread poster([raw] {
        (void)libliui_core_application_post(raw, stop_task, raw);
    });
    const auto result = application->run();
    poster.join();
    CHECK(result.has_value());

    auto too_late = application->post(stop_task, raw);
    CHECK(!too_late.has_value());
    if (!too_late.has_value()) {
        CHECK(too_late.error().code == LIBLIUI_RESULT_INVALID_STATE);
    }

    return failures == 0 ? 0 : 1;
}
