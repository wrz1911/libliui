#include <filesystem>
#include <fstream>
#include <string>

#include <unistd.h>

#include <taglib/attachedpictureframe.h>
#include <taglib/tbytevector.h>
#include <taglib/id3v2tag.h>
#include <taglib/mpegfile.h>

#include "libliui/media/cover.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    const std::filesystem::path path =
        std::filesystem::path("/tmp") /
        ("libliui-media-cover-" + std::to_string(::getpid()) + ".mp3");
    std::error_code error;
    std::filesystem::remove(path, error);
    {
        std::ofstream empty(path, std::ios::binary);
    }
    {
        TagLib::MPEG::File file(path.c_str(), true);
        auto *tag = file.ID3v2Tag(true);
        auto *picture = new TagLib::ID3v2::AttachedPictureFrame();
        picture->setMimeType("image/png");
        picture->setDescription("front");
        picture->setType(TagLib::ID3v2::AttachedPictureFrame::FrontCover);
        const std::string bytes("\x89PNG\r\n\x1a\n", 8);
        picture->setPicture(TagLib::ByteVector(bytes.data(),
                                               bytes.size()));
        tag->addFrame(picture);
        file.save();
    }
    const auto cover = libliui::media::load_cover(path.string());
    check(cover.has_value(), "load embedded cover");
    if (cover) {
        check(cover->data.size() == 8 &&
                  cover->data[0] == 0x89 && cover->data[1] == 'P',
              "cover bytes");
        check(cover->mime_type == "image/png" &&
                  cover->description == "front" &&
                  cover->picture_type == "Front Cover",
              "cover metadata");
    }
    const std::filesystem::path plain =
        std::filesystem::path("/tmp") /
        ("libliui-media-cover-empty-" + std::to_string(::getpid()));
    {
        std::ofstream file(plain);
        file << "not audio";
    }
    check(!libliui::media::load_cover(plain.string()).has_value(),
          "missing cover rejected");
    std::filesystem::remove(path, error);
    std::filesystem::remove(plain, error);
    libliui_media_cover raw{};
    raw.struct_size = sizeof(raw);
    check(libliui_media_cover_load(path.c_str(),
                                   static_cast<std::uint32_t>(path.string().size()),
                                   &raw) == LIBLIUI_RESULT_PLATFORM,
          "removed file rejected");
    libliui_media_cover_destroy(&raw);
    return failures == 0 ? 0 : 1;
}
