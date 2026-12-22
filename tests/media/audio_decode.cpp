#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>

#include <unistd.h>

#include "libliui/media/audio_decode.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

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

void put_i16(std::ofstream &file, std::int16_t value) {
    put_u16(file, static_cast<std::uint16_t>(value));
}

} // namespace

int main() {
    const std::string path =
        "/tmp/libliui-audio-decode-" + std::to_string(::getpid()) + ".wav";
    {
        std::ofstream file(path, std::ios::binary);
        file.write("RIFF", 4);
        put_u32(file, 44);
        file.write("WAVE", 4);
        file.write("fmt ", 4);
        put_u32(file, 16);
        put_u16(file, 1);
        put_u16(file, 1);
        put_u32(file, 8000);
        put_u32(file, 16000);
        put_u16(file, 2);
        put_u16(file, 16);
        file.write("data", 4);
        put_u32(file, 8);
        put_i16(file, 0);
        put_i16(file, 16384);
        put_i16(file, -16384);
        put_i16(file, 32767);
    }
    auto decoded = libliui::media::decode_audio_file(path);
    check(decoded.has_value(), "WAV decode succeeds");
    if (decoded) {
        check(decoded->channels == 1 && decoded->sample_rate == 8000 &&
                  decoded->frames == 4 && decoded->samples.size() == 4,
              "decoded dimensions");
        check(std::fabs(decoded->samples[0] - 0.0f) < 0.001f &&
                  std::fabs(decoded->samples[1] - 0.5f) < 0.001f &&
                  std::fabs(decoded->samples[2] + 0.5f) < 0.001f &&
                  std::fabs(decoded->samples[3] - 0.99997f) < 0.001f,
              "normalized float samples");
    }
    check(!libliui::media::decode_audio_file("").has_value(),
          "empty path rejected");
    check(!libliui::media::decode_audio_file("/no/such/libliui.wav")
               .has_value(),
          "missing file rejected");

    {
        auto stream = libliui::media::AudioStream::open(path);
        check(stream.has_value(), "streaming decode opens");
        if (stream) {
            check(stream->info().channels == 1 &&
                      stream->info().sample_rate == 8000 &&
                      stream->info().frames == 4,
                  "streaming dimensions");
            std::vector<float> chunk(2, 0.0f);
            auto first = stream->read(chunk);
            check(first.has_value() && *first == 2 &&
                      std::fabs(chunk[0]) < 0.001f &&
                      std::fabs(chunk[1] - 0.5f) < 0.001f,
                  "streaming first chunk");
            auto second = stream->read(chunk);
            check(second.has_value() && *second == 2 &&
                      std::fabs(chunk[0] + 0.5f) < 0.001f &&
                      std::fabs(chunk[1] - 0.99997f) < 0.001f,
                  "streaming second chunk");
            auto eof = stream->read(chunk);
            check(eof.has_value() && *eof == 0,
                  "streaming EOF");
            check(stream->seek(1).has_value(), "streaming seek");
            auto after_seek = stream->read(chunk);
            check(after_seek.has_value() && *after_seek == 2 &&
                      std::fabs(chunk[0] - 0.5f) < 0.001f &&
                      std::fabs(chunk[1] + 0.5f) < 0.001f,
                  "streaming read after seek");
            check(!stream->seek(5).has_value(),
                  "streaming seek beyond known end rejected");
        }
        check(!libliui::media::AudioStream::open("").has_value(),
              "streaming empty path rejected");
    }

    {
        libliui_media_audio_decode_stream_info stream_info{};
        stream_info.struct_size = sizeof(stream_info);
        libliui_media_audio_decode_stream *stream = nullptr;
        check(libliui_media_audio_decode_stream_open(
                  path.data(), static_cast<std::uint32_t>(path.size()),
                  &stream_info, &stream) == LIBLIUI_RESULT_OK,
              "C ABI streaming open");
        if (stream != nullptr) {
            check(stream_info.channels == 1 &&
                      stream_info.sample_rate == 8000 &&
                      stream_info.frames == 4,
                  "C ABI streaming info");
            float samples[2]{};
            std::uint32_t frames = 0;
            check(libliui_media_audio_decode_stream_read(
                      stream, samples, 2, &frames) ==
                          LIBLIUI_RESULT_OK &&
                      frames == 2,
                  "C ABI streaming read");
            check(libliui_media_audio_decode_stream_seek(stream, 3) ==
                      LIBLIUI_RESULT_OK,
                  "C ABI streaming seek");
            check(libliui_media_audio_decode_stream_read(
                      stream, samples, 1, &frames) ==
                          LIBLIUI_RESULT_OK &&
                      frames == 1,
                  "C ABI streaming read after seek");
            libliui_media_audio_decode_stream_destroy(stream);
        }
    }

    libliui_media_audio_decode_buffer public_buffer{};
    public_buffer.struct_size = sizeof(public_buffer);
    const libliui_result result = libliui_media_audio_decode_file(
        path.data(), static_cast<std::uint32_t>(path.size()),
        &public_buffer);
    check(result == LIBLIUI_RESULT_OK && public_buffer.channels == 1 &&
              public_buffer.sample_rate == 8000 &&
              public_buffer.frames == 4 &&
              public_buffer.sample_count == 4 &&
              public_buffer.samples != nullptr,
          "C ABI decode");
    libliui_media_audio_decode_buffer_destroy(&public_buffer);
    check(public_buffer.samples == nullptr &&
              public_buffer.sample_count == 0,
          "C ABI buffer destroy");
    check(libliui_media_audio_decode_result_message(LIBLIUI_RESULT_OK) !=
              nullptr,
          "audio decode result message");
    (void)std::remove(path.c_str());
    return failures == 0 ? 0 : 1;
}
