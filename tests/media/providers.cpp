#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "libliui/media/providers.hpp"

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
        ("libliui-media-providers-" + std::to_string(::getpid()));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "sub", error);
    write_wav(root / "Test Song.wav");
    write_wav(root / "sub" / "Nested.wav");
    const std::string root_string = root.string();

    std::vector<libliui::media::ProviderTrack> found;
    const auto all = libliui::media::search_local_provider(
        libliui::media::LocalProviderQuery{
            .directory = root_string, .query = "", .recursive = true},
        [&](const libliui::media::ProviderTrack &track) {
            found.push_back(track);
        });
    check(all.has_value(), "empty query");
    check(found.size() == 2, "empty query sees all");

    found.clear();
    const auto filtered = libliui::media::search_local_provider(
        libliui::media::LocalProviderQuery{
            .directory = root_string, .query = "test", .recursive = true},
        [&](const libliui::media::ProviderTrack &track) {
            found.push_back(track);
        });
    check(filtered.has_value(), "case-insensitive query");
    check(found.size() == 1 && found[0].path.ends_with("Test Song.wav"),
          "title/path filter");

    found.clear();
    check(libliui::media::search_local_provider(
              libliui::media::LocalProviderQuery{
                  .directory = root_string,
                  .query = "NESTED",
                  .recursive = true},
              [&](const libliui::media::ProviderTrack &track) {
                  found.push_back(track);
              })
              .has_value(),
          "nested query");
    check(found.size() == 1 && found[0].track.title == "Nested",
          "nested title filter");
    check(!libliui::media::search_local_provider(
               libliui::media::LocalProviderQuery{
                   .directory = (root / "missing").string(),
                   .query = "",
                   .recursive = false},
               [](const auto &) {})
               .has_value(),
          "missing directory rejected");

    int raw_count = 0;
    libliui_media_providers_local_query public_query{};
    public_query.struct_size = sizeof(public_query);
    public_query.directory = root_string.data();
    public_query.directory_length =
        static_cast<std::uint32_t>(root_string.size());
    public_query.query = "test";
    public_query.query_length = 4;
    public_query.recursive = true;
    check(libliui_media_providers_local_search(
              &public_query,
              [](void *userdata, const char *, std::uint32_t,
                 const libliui_media_core_track *) {
                  ++*static_cast<int *>(userdata);
              },
              &raw_count) == LIBLIUI_RESULT_OK,
          "C ABI search");
    check(raw_count == 1, "C ABI filtered count");
    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
