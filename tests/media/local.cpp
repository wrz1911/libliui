#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "libliui/media/local.hpp"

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

void write_wav(const std::filesystem::path &path) {
    constexpr std::uint32_t frames = 8000;
    constexpr std::uint32_t data_size = frames * 2;
    std::ofstream file(path, std::ios::binary);
    file.write("RIFF", 4);
    put_u32(file, 36 + data_size);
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
    put_u32(file, data_size);
    std::vector<char> zeros(data_size, 0);
    file.write(zeros.data(), static_cast<std::streamsize>(zeros.size()));
}

} // namespace

int main() {
    const std::filesystem::path root =
        std::filesystem::path("/tmp") /
        ("libliui-media-local-" + std::to_string(::getpid()));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "sub", error);
    write_wav(root / "Test Song.wav");
    write_wav(root / "sub" / "Nested.wav");
    {
        std::ofstream other(root / "notes.txt");
        other << "not audio";
    }
    std::vector<libliui::media::LocalTrack> found;
    const auto recursive = libliui::media::scan_local_media(
        root.string(), true,
        [&](const libliui::media::LocalTrack &track) {
            found.push_back(track);
        });
    check(recursive.has_value(), "recursive scan");
    check(found.size() == 2, "two audio files found");
    const auto first = std::find_if(
        found.begin(), found.end(), [](const auto &item) {
            return item.path.ends_with("Test Song.wav");
        });
    check(first != found.end(), "root file found");
    if (first != found.end()) {
        check(first->track.title == "Test Song", "title fallback to stem");
        check(first->track.artist.empty(), "artist empty");
        check(first->track.duration_ms == 1000, "wav duration");
        check(first->track.uri.starts_with("file:///"), "file uri");
        check(first->track.uri.find("Test%20Song.wav") !=
                  std::string::npos,
              "uri percent encoding");
    }
    const auto nested = std::find_if(
        found.begin(), found.end(), [](const auto &item) {
            return item.path.ends_with("Nested.wav");
        });
    check(nested != found.end(), "nested file found");
    if (nested != found.end()) {
        check(nested->track.title == "Nested", "nested title");
        check(nested->track.duration_ms == 1000, "nested duration");
    }
    std::size_t flat_count = 0;
    check(libliui::media::scan_local_media(
              root.string(), false,
              [&](const libliui::media::LocalTrack &) { ++flat_count; })
              .has_value(),
          "flat scan");
    check(flat_count == 1, "flat scan count");
    check(!libliui::media::scan_local_media(
               (root / "missing").string(), false, [](const auto &) {})
               .has_value(),
          "missing directory rejected");

    int raw_count = 0;
    check(libliui_media_local_scan(
              root.string().data(),
              static_cast<std::uint32_t>(root.string().size()), true,
              [](void *userdata, const char *path, std::uint32_t,
                 const libliui_media_core_track *track) {
                  if (path != nullptr && track != nullptr &&
                      track->title != nullptr) {
                      ++*static_cast<int *>(userdata);
                  }
              },
              &raw_count) == LIBLIUI_RESULT_OK,
          "C ABI scan");
    check(raw_count == 2, "C ABI scan count");
    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
