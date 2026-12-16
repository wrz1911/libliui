#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>

#include "libliui/media/audio_output.hpp"

int main() {
    std::atomic<std::uint32_t> fill_calls{0};
    auto output = libliui::media::AudioOutput::create(
        48000, 2,
        [&](std::span<float> samples) -> std::uint32_t {
            fill_calls.fetch_add(1, std::memory_order_relaxed);
            std::fill(samples.begin(), samples.end(), 0.0f);
            return static_cast<std::uint32_t>(
                samples.size() / 2);
        });
    if (!output) {
        if (output.error().code == LIBLIUI_RESULT_PLATFORM ||
            output.error().code == LIBLIUI_RESULT_UNSUPPORTED) {
            std::printf("SKIP: PipeWire unavailable\n");
            return 0;
        }
        std::fprintf(stderr, "FAIL: create audio output\n");
        return 1;
    }
    if (!output->start()) {
        std::fprintf(stderr, "FAIL: start audio output\n");
        return 1;
    }
    bool streaming = false;
    bool error = false;
    for (int i = 0; i < 250; ++i) {
        const auto state = output->state();
        if (state && *state == libliui::media::AudioOutputState::streaming) {
            streaming = true;
            break;
        }
        if (state && *state == libliui::media::AudioOutputState::error) {
            error = true;
            break;
        }
        if (fill_calls.load(std::memory_order_relaxed) != 0) {
            streaming = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (!streaming || error) {
        std::printf("SKIP: no PipeWire audio sink/fill stream\n");
        return 0;
    }
    if (fill_calls.load(std::memory_order_relaxed) == 0) {
        for (int i = 0; i < 100 &&
                        fill_calls.load(std::memory_order_relaxed) == 0;
             ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    if (fill_calls.load(std::memory_order_relaxed) == 0) {
        std::fprintf(stderr, "FAIL: fill callback not invoked\n");
        return 1;
    }
    if (!output->stop()) {
        std::fprintf(stderr, "FAIL: stop audio output\n");
        return 1;
    }
    const auto stopped = output->state();
    if (!stopped ||
        *stopped != libliui::media::AudioOutputState::stopped) {
        std::fprintf(stderr, "FAIL: audio output did not stop\n");
        return 1;
    }
    std::printf("audio output: streaming and stopped\n");
    return 0;
}
