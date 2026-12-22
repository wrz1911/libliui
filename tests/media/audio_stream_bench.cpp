#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "libliui/media/audio_decode.hpp"

namespace {

void put_u16(std::ofstream &file, std::uint16_t value) {
    const char bytes[2] = {static_cast<char>(value & 0xffu),
                           static_cast<char>((value >> 8) & 0xffu)};
    file.write(bytes, 2);
}

void put_u32(std::ofstream &file, std::uint32_t value) {
    const char bytes[4] = {static_cast<char>(value & 0xffu),
                           static_cast<char>((value >> 8) & 0xffu),
                           static_cast<char>((value >> 16) & 0xffu),
                           static_cast<char>((value >> 24) & 0xffu)};
    file.write(bytes, 4);
}

} // namespace

int main() {
    constexpr std::uint32_t frames = 48000 * 10;
    constexpr std::uint32_t channels = 2;
    const std::string path =
        "/tmp/libliui-audio-stream-bench-" + std::to_string(::getpid()) +
        ".wav";
    {
        std::ofstream file(path, std::ios::binary);
        file.write("RIFF", 4);
        put_u32(file, 36 + frames * channels * 2);
        file.write("WAVEfmt ", 8);
        put_u32(file, 16);
        put_u16(file, 1);
        put_u16(file, static_cast<std::uint16_t>(channels));
        put_u32(file, 48000);
        put_u32(file, 48000 * channels * 2);
        put_u16(file, static_cast<std::uint16_t>(channels * 2));
        put_u16(file, 16);
        file.write("data", 4);
        put_u32(file, frames * channels * 2);
        for (std::uint32_t i = 0; i < frames; ++i) {
            put_u16(file, static_cast<std::uint16_t>(i & 0x7fffu));
            put_u16(file, static_cast<std::uint16_t>((i * 3) & 0x7fffu));
        }
    }

    auto stream = libliui::media::AudioStream::open(path);
    if (!stream || stream->info().frames != frames ||
        stream->info().channels != channels) {
        std::fprintf(stderr, "FAIL: open streaming WAV\n");
        (void)std::remove(path.c_str());
        return 1;
    }
    constexpr std::uint32_t chunk_frames = 4096;
    std::vector<float> chunk(chunk_frames * channels);
    const auto started = std::chrono::steady_clock::now();
    std::uint64_t read_frames = 0;
    while (true) {
        const auto got = stream->read(chunk);
        if (!got) {
            std::fprintf(stderr, "FAIL: streaming read\n");
            (void)std::remove(path.c_str());
            return 1;
        }
        if (*got == 0) {
            break;
        }
        read_frames += *got;
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - started);
    if (read_frames != frames) {
        std::fprintf(stderr, "FAIL: stream decoded %llu frames\n",
                     static_cast<unsigned long long>(read_frames));
        (void)std::remove(path.c_str());
        return 1;
    }
    const double seconds = std::max(1.0, elapsed.count() / 1e6);
    std::printf("audio stream: %u frames, chunk=%u frames, %.2f MiB/s\n",
                frames, chunk_frames,
                static_cast<double>(frames * channels * 2) / seconds /
                    (1024.0 * 1024.0));
    (void)stream->seek(0);
    (void)std::remove(path.c_str());
    return 0;
}
