#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/application.h"
#include "libliui/core/application.hpp"

namespace {

void LIBLIUI_CALL ignore_color_scheme(void *, uint32_t) {}

struct CancelState {
    libliui_core_event_source *source = nullptr;
    std::uint32_t last = 0;
    int calls = 0;
};

void LIBLIUI_CALL cancel_in_callback(void *userdata, uint32_t scheme) {
    auto *state = static_cast<CancelState *>(userdata);
    ++state->calls;
    state->last = scheme;
    std::printf("cancel_callback[%d]=%u\n", state->calls, scheme);
    std::fflush(stdout);
    if (state->source != nullptr) {
        (void)libliui_core_event_source_cancel(state->source);
    }
}

} // namespace

int main(int argc, char **argv) {
    bool require_portal = false;
    bool cancel_in_callback_mode = false;
    unsigned wait_ms = 400;
    int expect_initial = -1;
    int expect_changes = -1;
    int expect_final = -1;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--require-portal") {
            require_portal = true;
        } else if (arg == "--cancel-in-callback") {
            cancel_in_callback_mode = true;
        } else if (arg == "--wait-ms" && i + 1 < argc) {
            wait_ms = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--expect-initial" && i + 1 < argc) {
            expect_initial = static_cast<int>(std::strtol(argv[++i], nullptr, 10));
        } else if (arg == "--expect-changes" && i + 1 < argc) {
            expect_changes = static_cast<int>(std::strtol(argv[++i], nullptr, 10));
        } else if (arg == "--expect-final" && i + 1 < argc) {
            expect_final = static_cast<int>(std::strtol(argv[++i], nullptr, 10));
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", argv[i]);
            return 2;
        }
    }

    if (libliui_core_color_scheme_read(nullptr) != LIBLIUI_RESULT_INVALID_ARGUMENT) {
        std::fprintf(stderr, "read accepted a null output\n");
        return 1;
    }
    if (libliui_core_application_watch_color_scheme(
            nullptr, ignore_color_scheme, nullptr, nullptr) !=
        LIBLIUI_RESULT_INVALID_ARGUMENT) {
        std::fprintf(stderr, "watch accepted null arguments\n");
        return 1;
    }

    const auto initial = libliui::core::Application::read_color_scheme();
    if (!initial) {
        if (require_portal) {
            std::fprintf(stderr, "desktop color-scheme portal unavailable\n");
            return 1;
        }
        std::printf("SKIP: no desktop color-scheme portal\n");
        return 0;
    }
    if (*initial > 2) {
        std::fprintf(stderr, "color-scheme value out of range: %u\n", *initial);
        return 1;
    }
    std::printf("initial=%u\n", *initial);
    std::fflush(stdout);

    auto application = libliui::core::Application::create(
        libliui::core::Backend::Headless);
    if (!application) {
        std::fprintf(stderr, "headless application creation failed\n");
        return 1;
    }
    if (cancel_in_callback_mode) {
        CancelState state;
        state.last = *initial;
        libliui_core_event_source *source = nullptr;
        const libliui_result watched =
            libliui_core_application_watch_color_scheme(
                application->native_handle(), cancel_in_callback, &state,
                &source);
        if (watched != LIBLIUI_RESULT_OK || source == nullptr) {
            std::fprintf(stderr, "color-scheme watcher unavailable\n");
            return 1;
        }
        state.source = source;
        auto timer = application->add_timer(
            std::chrono::milliseconds(wait_ms), std::chrono::nanoseconds{0},
            [&application] { (void)application->stop(); });
        if (!timer) {
            std::fprintf(stderr, "could not arm the wait timer\n");
            return 1;
        }
        if (auto run = application->run(); !run) {
            std::fprintf(stderr, "headless loop failed\n");
            return 1;
        }
        std::printf("cancel_changes=%d final=%u\n", state.calls, state.last);
        if (expect_initial >= 0 &&
            *initial != static_cast<std::uint32_t>(expect_initial)) {
            std::fprintf(stderr, "initial mismatch\n");
            return 1;
        }
        if (expect_changes >= 0 && state.calls != expect_changes) {
            std::fprintf(stderr, "change count mismatch\n");
            return 1;
        }
        if (expect_final >= 0 &&
            state.last != static_cast<std::uint32_t>(expect_final)) {
            std::fprintf(stderr, "final value mismatch\n");
            return 1;
        }
        std::printf("ok\n");
        return 0;
    }
    std::vector<std::uint32_t> changes;
    auto watch = application->watch_color_scheme(
        [&changes](std::uint32_t scheme) {
            changes.push_back(scheme);
            std::printf("changed[%zu]=%u\n", changes.size(), scheme);
            std::fflush(stdout);
        });
    if (!watch) {
        std::fprintf(stderr, "color-scheme watcher unavailable\n");
        return 1;
    }
    auto timer = application->add_timer(
        std::chrono::milliseconds(wait_ms), std::chrono::nanoseconds{0},
        [&application] { (void)application->stop(); });
    if (!timer) {
        std::fprintf(stderr, "could not arm the wait timer\n");
        return 1;
    }
    if (auto run = application->run(); !run) {
        std::fprintf(stderr, "headless loop failed\n");
        return 1;
    }
    const std::uint32_t final_value =
        changes.empty() ? *initial : changes.back();
    std::printf("changes=%zu final=%u\n", changes.size(), final_value);
    if (!watch->cancel()) {
        std::fprintf(stderr, "color-scheme watcher cancel failed\n");
        return 1;
    }
    if (expect_initial >= 0 &&
        *initial != static_cast<std::uint32_t>(expect_initial)) {
        std::fprintf(stderr, "initial mismatch\n");
        return 1;
    }
    if (expect_changes >= 0 &&
        changes.size() != static_cast<std::size_t>(expect_changes)) {
        std::fprintf(stderr, "change count mismatch\n");
        return 1;
    }
    if (expect_final >= 0 &&
        final_value != static_cast<std::uint32_t>(expect_final)) {
        std::fprintf(stderr, "final value mismatch\n");
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
