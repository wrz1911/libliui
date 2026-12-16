#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

#include <taglib/id3v2tag.h>
#include <taglib/mpegfile.h>

#include "libliui/media/metadata.hpp"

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
        ("libliui-media-metadata-" + std::to_string(::getpid()));
    std::error_code error;
    std::filesystem::create_directories(root, error);
    const std::filesystem::path mp3 = root / "tagged.mp3";
    {
        std::ofstream empty(mp3, std::ios::binary);
    }
    {
        TagLib::MPEG::File file(mp3.c_str(), true);
        auto *tag = file.ID3v2Tag(true);
        tag->setTitle("Tagged Title");
        tag->setArtist("Tagged Artist");
        tag->setAlbum("Tagged Album");
        tag->setGenre("Jazz");
        tag->setYear(2026);
        tag->setTrack(3);
        file.save();
    }
    const auto tagged = libliui::media::read_metadata(mp3.string());
    check(tagged.has_value(), "read tagged metadata");
    if (tagged) {
        check(tagged->title == "Tagged Title" &&
                  tagged->artist == "Tagged Artist" &&
                  tagged->album == "Tagged Album" &&
                  tagged->genre == "Jazz" && tagged->year == 2026 &&
                  tagged->track == 3,
              "tag fields");
    }
    const std::filesystem::path wav = root / "audio.wav";
    write_wav(wav);
    const auto audio = libliui::media::read_metadata(wav.string());
    check(audio.has_value() && audio->duration_ms == 1000 &&
              audio->sample_rate == 8000 && audio->channels == 1 &&
              audio->bitrate_kbps > 0,
          "wav audio properties");
    check(!libliui::media::read_metadata((root / "missing").string())
               .has_value(),
          "missing file rejected");
    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
