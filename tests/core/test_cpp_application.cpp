#include <cstdio>
#include <chrono>
#include <cstdint>
#include <optional>
#include <thread>
#include <unistd.h>
#include <utility>

#include "libliui/core/application.hpp"
#include "libliui/core/text_layout.hpp"
#include "libliui/core/window.hpp"

int text_layout_failures();
int color_pipeline_failures();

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

void c_fd_task(void *, std::uint32_t) {}
void c_timer_task(void *) {}

void event_source_failures() {
    using libliui::core::Application;
    using libliui::core::Backend;
    using libliui::core::EventFlag;
    using libliui::core::EventSource;
    using namespace std::chrono_literals;

    int fds[2] = {-1, -1};
    if (::pipe(fds) != 0) {
        CHECK(false);
        return;
    }
    auto application = Application::create(Backend::Headless);
    CHECK(application.has_value());
    if (!application.has_value()) {
        ::close(fds[0]);
        ::close(fds[1]);
        return;
    }
    libliui_core_application *const raw = application->native_handle();

    libliui_core_event_source *tmp = reinterpret_cast<libliui_core_event_source *>(1);
    CHECK(libliui_core_application_watch_fd(raw, fds[0], 0, c_fd_task, nullptr, &tmp) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(tmp == nullptr);
    tmp = reinterpret_cast<libliui_core_event_source *>(1);
    CHECK(libliui_core_application_watch_fd(raw, fds[0], LIBLIUI_CORE_EVENT_ERROR, c_fd_task,
                                            nullptr, &tmp) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(tmp == nullptr);
    tmp = reinterpret_cast<libliui_core_event_source *>(1);
    CHECK(libliui_core_application_watch_fd(raw, -1, LIBLIUI_CORE_EVENT_READ, c_fd_task,
                                            nullptr, &tmp) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(tmp == nullptr);
    CHECK(libliui_core_application_watch_fd(raw, fds[0], LIBLIUI_CORE_EVENT_READ, nullptr,
                                            nullptr, nullptr) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    tmp = reinterpret_cast<libliui_core_event_source *>(1);
    CHECK(libliui_core_application_add_timer(raw, 0, 0, nullptr, nullptr, &tmp) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(tmp == nullptr);
    CHECK(libliui_core_event_source_cancel(nullptr) == LIBLIUI_RESULT_INVALID_ARGUMENT);

    auto negative_delay = application->add_timer(-1ns, 0ns, [] {});
    CHECK(!negative_delay.has_value());
    if (!negative_delay.has_value()) {
        CHECK(negative_delay.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT);
    }
    auto negative_interval = application->add_timer(0ns, -1ns, [] {});
    CHECK(!negative_interval.has_value());
    if (!negative_interval.has_value()) {
        CHECK(negative_interval.error().code == LIBLIUI_RESULT_INVALID_ARGUMENT);
    }

    int fd_calls = 0;
    int periodic_count = 0;
    int read_result = -2;
    char received = 0;
    EventFlag seen_events = static_cast<EventFlag>(0);
    auto watch = application->watch_fd(fds[0], EventFlag::read, [&](EventFlag events) {
        fd_calls += 1;
        seen_events = events;
        const ssize_t n = ::read(fds[0], &received, 1);
        read_result = static_cast<int>(n);
        if (periodic_count == 3) {
            (void)libliui_core_application_stop(raw);
        }
    });
    CHECK(watch.has_value());
    if (!watch.has_value()) {
        ::close(fds[0]);
        ::close(fds[1]);
        return;
    }
    auto duplicate = application->watch_fd(fds[0], EventFlag::read, [](EventFlag) {});
    CHECK(!duplicate.has_value());
    if (!duplicate.has_value()) {
        CHECK(duplicate.error().code == LIBLIUI_RESULT_INVALID_STATE);
    }

    int canceled_fired = 0;
    auto canceled = application->add_timer(0ns, 0ns, [&] { canceled_fired += 1; });
    CHECK(canceled.has_value());
    if (canceled.has_value()) {
        CHECK(canceled->cancel().has_value());
        CHECK(!canceled->valid());
    }

    int writer_fired = 0;
    int written = 0;
    auto writer = application->add_timer(20ms, 0ns, [&] {
        writer_fired += 1;
        const char value = 'x';
        written = static_cast<int>(::write(fds[1], &value, 1));
    });
    CHECK(writer.has_value());

    std::optional<EventSource> periodic;
    long long periodic_elapsed_ms = -1;
    const auto periodic_start = std::chrono::steady_clock::now();
    auto periodic_created = application->add_timer(1ms, 1ms, [&] {
        periodic_count += 1;
        if (periodic_count == 3 && periodic.has_value()) {
            periodic_elapsed_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - periodic_start)
                    .count();
            CHECK(periodic->cancel().has_value());
            if (fd_calls == 1) {
                (void)libliui_core_application_stop(raw);
            }
        }
    });
    CHECK(periodic_created.has_value());
    if (periodic_created.has_value()) {
        periodic.emplace(std::move(*periodic_created));
    }

    int watchdog_fired = 0;
    auto watchdog = application->add_timer(3000ms, 0ns, [&] {
        watchdog_fired += 1;
        (void)libliui_core_application_stop(raw);
    });
    CHECK(watchdog.has_value());

    const auto run = application->run();
    CHECK(run.has_value());
    CHECK(fd_calls == 1);
    CHECK(read_result == 1);
    CHECK(received == 'x');
    CHECK(written == 1);
    CHECK(writer_fired == 1);
    CHECK(periodic_count == 3);
    // Three 1 ms timer periods actually fire promptly; accuracy=0 used to
    // apply sd-event's 250 ms default slack and take over 700 ms.
    CHECK(periodic_elapsed_ms >= 0 && periodic_elapsed_ms < 150);
    CHECK(canceled_fired == 0);
    CHECK(watchdog_fired == 0);
    CHECK((seen_events & EventFlag::read) == EventFlag::read);

    auto late_timer = application->add_timer(1ms, 0ns, [] {});
    CHECK(!late_timer.has_value());
    if (!late_timer.has_value()) {
        CHECK(late_timer.error().code == LIBLIUI_RESULT_INVALID_STATE);
    }
    tmp = reinterpret_cast<libliui_core_event_source *>(1);
    CHECK(libliui_core_application_add_timer(raw, 0, 0, c_timer_task, nullptr, &tmp) ==
          LIBLIUI_RESULT_INVALID_STATE);
    CHECK(tmp == nullptr);
    tmp = reinterpret_cast<libliui_core_event_source *>(1);
    CHECK(libliui_core_application_watch_fd(raw, fds[0], LIBLIUI_CORE_EVENT_READ, c_fd_task,
                                            nullptr, &tmp) == LIBLIUI_RESULT_INVALID_STATE);
    CHECK(tmp == nullptr);

    if (writer.has_value()) {
        CHECK(writer->cancel().has_value());
    }
    CHECK(watch->cancel().has_value());
    if (watchdog.has_value()) {
        CHECK(watchdog->cancel().has_value());
    }
    if (periodic.has_value()) {
        CHECK(periodic->cancel().has_value());
    }
    ::close(fds[0]);
    ::close(fds[1]);
}

} // namespace

int main() {
    using libliui::core::Application;
    using libliui::core::Backend;
    using libliui::core::Window;

    [[maybe_unused]] auto *draw_cells_api =
        &libliui::core::draw_text_cells;

    auto wayland = Application::create(Backend::Wayland);
    CHECK(!wayland.has_value());
    if (!wayland.has_value()) {
        CHECK(wayland.error().code == LIBLIUI_RESULT_PLATFORM);
    }

    auto application = Application::create(Backend::Headless);
    CHECK(application.has_value());
    if (!application.has_value()) {
        return 1;
    }
    libliui_core_font_desc font_desc{};
    font_desc.struct_size = sizeof(font_desc);
    auto fonts = application->set_fonts(font_desc);
    CHECK(!fonts.has_value());
    if (!fonts.has_value()) {
        CHECK(fonts.error().code == LIBLIUI_RESULT_UNSUPPORTED);
    }

    auto headless_window = Window::create(
        *application,
        Window::Options{.width = 640, .height = 480, .title = "test"},
        {});
    CHECK(!headless_window.has_value());
    if (!headless_window.has_value()) {
        CHECK(headless_window.error().code == LIBLIUI_RESULT_UNSUPPORTED);
    }
    Window::Callbacks callbacks;
    callbacks.state = [](const libliui::core::WindowState &) {};
    (void)callbacks;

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

    failures += text_layout_failures();
    failures += color_pipeline_failures();
    event_source_failures();
    return failures == 0 ? 0 : 1;
}
