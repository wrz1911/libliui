#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "libliui/media/core.hpp"
#include "libliui/media/cover.h"

namespace libliui::media {

struct CoverArt {
    std::vector<std::uint8_t> data;
    std::string mime_type;
    std::string description;
    std::string picture_type;
};

inline std::expected<CoverArt, Error>
load_cover(std::string_view path) {
    if (path.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_cover public_cover{};
    public_cover.struct_size = sizeof(public_cover);
    const libliui_result result = libliui_media_cover_load(
        path.data(), static_cast<std::uint32_t>(path.size()),
        &public_cover);
    if (result != LIBLIUI_RESULT_OK) {
        libliui_media_cover_destroy(&public_cover);
        return std::unexpected(make_error(result));
    }
    CoverArt output;
    if (public_cover.data != nullptr && public_cover.data_length != 0) {
        output.data.assign(public_cover.data,
                           public_cover.data + public_cover.data_length);
    }
    if (public_cover.mime_type != nullptr) {
        output.mime_type.assign(public_cover.mime_type,
                                public_cover.mime_type_length);
    }
    if (public_cover.description != nullptr) {
        output.description.assign(public_cover.description,
                                  public_cover.description_length);
    }
    if (public_cover.picture_type != nullptr) {
        output.picture_type.assign(public_cover.picture_type,
                                   public_cover.picture_type_length);
    }
    libliui_media_cover_destroy(&public_cover);
    return output;
}

} // namespace libliui::media
