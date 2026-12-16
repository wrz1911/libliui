#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <string_view>

#include "libliui/media/core.hpp"
#include "libliui/media/ui.h"
#include "libliui/ui/canvas.hpp"

namespace libliui::media {

inline Error make_media_ui_error(libliui_result code) noexcept {
    return Error{code,
                 std::string_view{libliui_media_ui_result_message(code)}};
}

struct NowPlayingDesc {
    std::string_view title;
    std::string_view artist;
    float progress = 0.0f;
};

struct NowPlayingSize {
    float width = 0.0f;
    float height = 0.0f;
};

inline std::expected<NowPlayingSize, Error>
measure_now_playing(const ui::Canvas &canvas, const NowPlayingDesc &desc) {
    if (desc.title.empty() ||
        desc.title.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.artist.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_media_ui_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_ui_now_playing_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.title = desc.title.data();
    public_desc.title_length =
        static_cast<std::uint32_t>(desc.title.size());
    public_desc.artist =
        desc.artist.empty() ? nullptr : desc.artist.data();
    public_desc.artist_length =
        static_cast<std::uint32_t>(desc.artist.size());
    public_desc.progress = desc.progress;
    float width = 0.0f;
    float height = 0.0f;
    const libliui_result result = libliui_media_ui_now_playing_measure(
        canvas.native_handle(), &public_desc, &width, &height);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_media_ui_error(result));
    }
    return NowPlayingSize{width, height};
}

inline std::expected<void, Error>
draw_now_playing(const ui::Canvas &canvas, core::Rect rect,
                 const NowPlayingDesc &desc) {
    if (desc.title.empty() ||
        desc.title.size() > std::numeric_limits<std::uint32_t>::max() ||
        desc.artist.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_media_ui_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_media_ui_now_playing_desc public_desc{};
    public_desc.struct_size = sizeof(public_desc);
    public_desc.title = desc.title.data();
    public_desc.title_length =
        static_cast<std::uint32_t>(desc.title.size());
    public_desc.artist =
        desc.artist.empty() ? nullptr : desc.artist.data();
    public_desc.artist_length =
        static_cast<std::uint32_t>(desc.artist.size());
    public_desc.progress = desc.progress;
    const libliui_result result = libliui_media_ui_now_playing_draw(
        canvas.native_handle(), &public_desc,
        libliui_rect{rect.x, rect.y, rect.width, rect.height});
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_media_ui_error(result));
    }
    return {};
}

} // namespace libliui::media
