// Reference streaming playback pipeline:
// audio_decode stream -> fill callback -> audio_output -> media_player.
//
// This intentionally small example decodes on demand from the pull callback.
// It keeps one shared lock around the stream so seek/stop cannot race a fill;
// a production player should prefetch on a decoder thread and use a bounded
// ring buffer instead of blocking the PipeWire callback on file I/O.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "libliui/media/audio_decode.hpp"
#include "libliui/media/audio_output.hpp"
#include "libliui/media/player.hpp"

namespace {

void usage(const char *program) {
    std::fprintf(stderr,
                 "usage: %s <audio-file> [--seek-ms N] [--stop-after-ms N]\n",
                 program);
}

bool parse_milliseconds(const char *text, std::uint32_t &out) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    std::uint64_t value = 0;
    for (const char *p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        value = value * 10 + static_cast<std::uint64_t>(*p - '0');
        if (value > 0xffffffffull) {
            return false;
        }
    }
    out = static_cast<std::uint32_t>(value);
    return true;
}

struct PlaybackShared {
    libliui::media::AudioStream *stream = nullptr;
    std::mutex mutex;
    std::atomic<bool> ended{false};
    std::atomic<bool> failed{false};

    std::uint32_t read(float *samples, std::uint32_t frames) {
        if (stream == nullptr || samples == nullptr || frames == 0) {
            return 0;
        }
        std::lock_guard lock(mutex);
        if (ended.load(std::memory_order_acquire) ||
            failed.load(std::memory_order_acquire)) {
            return 0;
        }
        const auto info = stream->info();
        if (info.channels == 0 ||
            frames > UINT32_MAX / info.channels) {
            failed.store(true, std::memory_order_release);
            return 0;
        }
        std::span<float> buffer(
            samples, static_cast<std::size_t>(frames) * info.channels);
        const auto got = stream->read(buffer);
        if (!got) {
            failed.store(true, std::memory_order_release);
            return 0;
        }
        if (*got == 0) {
            ended.store(true, std::memory_order_release);
            return 0;
        }
        return *got;
    }
};

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(argc > 0 ? argv[0] : "libliui_media_pipeline_demo");
        return 2;
    }
    const std::string path = argv[1];
    std::uint32_t seek_ms = 0;
    std::uint32_t stop_after_ms = 0;
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--seek-ms") == 0 && i + 1 < argc) {
            if (!parse_milliseconds(argv[++i], seek_ms)) {
                usage(argv[0]);
                return 2;
            }
        } else if (std::strcmp(argv[i], "--stop-after-ms") == 0 &&
                   i + 1 < argc) {
            if (!parse_milliseconds(argv[++i], stop_after_ms)) {
                usage(argv[0]);
                return 2;
            }
        } else {
            usage(argv[0]);
            return 2;
        }
    }

    auto stream = libliui::media::AudioStream::open(path);
    if (!stream) {
        std::fprintf(stderr, "cannot open audio stream: %.*s\n",
                     static_cast<int>(stream.error().message.size()),
                     stream.error().message.data());
        return 1;
    }
    const auto info = stream->info();
    const std::uint32_t duration_ms =
        info.frames == 0
            ? 0
            : static_cast<std::uint32_t>(
                  std::min<std::uint64_t>(0xffffffffull,
                                          info.frames * 1000 /
                                              info.sample_rate));

    auto player = libliui::media::Player::create();
    if (!player) {
        std::fprintf(stderr, "cannot create player\n");
        return 1;
    }
    libliui::media::Track track;
    track.uri = path;
    track.title = "media pipeline";
    track.duration_ms = duration_ms;
    if (!player->set_queue(std::span<const libliui::media::Track>(&track, 1)) ||
        !player->play_index(0)) {
        std::fprintf(stderr, "cannot start player queue\n");
        return 1;
    }
    if (seek_ms != 0) {
        if (seek_ms > duration_ms && duration_ms != 0) {
            std::fprintf(stderr, "seek beyond track end\n");
            return 1;
        }
        const std::uint64_t frame =
            static_cast<std::uint64_t>(seek_ms) * info.sample_rate / 1000;
        if (!stream->seek(frame) || !player->seek(seek_ms)) {
            std::fprintf(stderr, "cannot seek\n");
            return 1;
        }
    }

    PlaybackShared shared{.stream = &*stream};
    auto output = libliui::media::AudioOutput::create(
        info.sample_rate, info.channels,
        [&](std::span<float> samples) -> std::uint32_t {
            const std::uint32_t frames = static_cast<std::uint32_t>(
                samples.size() / info.channels);
            return shared.read(samples.data(), frames);
        });
    if (!output) {
        std::fprintf(stderr, "cannot create audio output: %.*s\n",
                     static_cast<int>(output.error().message.size()),
                     output.error().message.data());
        return 1;
    }
    if (!output->start()) {
        std::fprintf(stderr, "cannot start audio output\n");
        return 1;
    }

    const auto start = std::chrono::steady_clock::now();
    bool stopped = false;
    while (!shared.ended.load(std::memory_order_acquire) &&
           !shared.failed.load(std::memory_order_acquire)) {
        if (stop_after_ms != 0) {
            const auto elapsed = std::chrono::duration_cast<
                std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start);
            if (elapsed.count() >= stop_after_ms) {
                if (!player->stop() || !output->stop()) {
                    std::fprintf(stderr, "cannot stop pipeline\n");
                    return 1;
                }
                stopped = true;
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!stopped) {
        if (shared.failed.load(std::memory_order_acquire)) {
            std::fprintf(stderr, "streaming decode failed\n");
            (void)output->stop();
            return 1;
        }
        if (!player->finish() || !output->stop()) {
            std::fprintf(stderr, "cannot finish pipeline\n");
            return 1;
        }
    }
    return 0;
}
