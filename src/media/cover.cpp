#include "libliui/media/cover.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <string_view>

#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tvariant.h>

namespace {

std::string to_utf8(const TagLib::String &value) {
    const char *text = value.toCString();
    return text != nullptr ? std::string(text) : std::string{};
}

char *duplicate_text(std::string_view text) {
    if (text.empty()) {
        return nullptr;
    }
    auto *out = static_cast<char *>(std::malloc(text.size() + 1));
    if (out == nullptr) {
        return nullptr;
    }
    std::memcpy(out, text.data(), text.size());
    out[text.size()] = '\0';
    return out;
}

void clear_cover(libliui_media_cover &cover) noexcept {
    std::free(cover.data);
    std::free(cover.mime_type);
    std::free(cover.description);
    std::free(cover.picture_type);
    cover = libliui_media_cover{};
    cover.struct_size = sizeof(cover);
}

} // namespace

extern "C" libliui_result
libliui_media_cover_load(const char *path, std::uint32_t path_length,
                         libliui_media_cover *out_cover) {
    if (out_cover == nullptr ||
        out_cover->struct_size < sizeof(*out_cover) ||
        path == nullptr || path_length == 0 ||
        std::memchr(path, '\0', path_length) != nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    clear_cover(*out_cover);
    try {
        const std::string filename(path, path_length);
        TagLib::FileRef file(filename.c_str());
        if (file.isNull()) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        const TagLib::Tag *tag = file.tag();
        if (tag == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        const TagLib::List<TagLib::VariantMap> properties =
            tag->complexProperties("PICTURE");
        if (properties.isEmpty()) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        const TagLib::VariantMap &picture = properties.front();
        const TagLib::ByteVector bytes =
            picture.value("data").toByteVector();
        if (bytes.isEmpty()) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        if (bytes.size() >
            static_cast<std::size_t>(
                std::numeric_limits<std::uint32_t>::max())) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        libliui_media_cover cover{};
        cover.struct_size = sizeof(cover);
        cover.data = static_cast<std::uint8_t *>(
            std::malloc(bytes.size()));
        if (cover.data == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(cover.data, bytes.data(), bytes.size());
        cover.data_length = static_cast<std::uint32_t>(bytes.size());
        const std::string mime =
            to_utf8(picture.value("mimeType").toString());
        const std::string description =
            to_utf8(picture.value("description").toString());
        const std::string type =
            to_utf8(picture.value("pictureType").toString());
        cover.mime_type = duplicate_text(mime);
        cover.mime_type_length = static_cast<std::uint32_t>(mime.size());
        cover.description = duplicate_text(description);
        cover.description_length =
            static_cast<std::uint32_t>(description.size());
        cover.picture_type = duplicate_text(type);
        cover.picture_type_length =
            static_cast<std::uint32_t>(type.size());
        if ((!mime.empty() && cover.mime_type == nullptr) ||
            (!description.empty() && cover.description == nullptr) ||
            (!type.empty() && cover.picture_type == nullptr)) {
            clear_cover(cover);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *out_cover = cover;
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        clear_cover(*out_cover);
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        clear_cover(*out_cover);
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_media_cover_destroy(libliui_media_cover *cover) {
    if (cover != nullptr) {
        clear_cover(*cover);
    }
}
