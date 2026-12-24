#include "libliui/ui/xun.h"

#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>

#include "libliui/xun.hpp"
#include "libliui/xun_json.hpp"

struct libliui_ui_xun {
    libliui_ui_xun(libliui::xun::Engine engine_value,
                   libliui::ui::Theme theme_value)
        : engine(std::move(engine_value)), theme(std::move(theme_value)) {}

    libliui::xun::Engine engine;
    libliui::ui::Theme theme;
};

extern "C" libliui_result libliui_ui_xun_create(
    std::uint32_t theme_kind, libliui_ui_xun **out_session) {
    if (out_session == nullptr || theme_kind > LIBLIUI_UI_THEME_DARK) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_session = nullptr;
    try {
        auto theme = libliui::ui::Theme::create(
            static_cast<libliui::ui::ThemeKind>(theme_kind));
        if (!theme) return LIBLIUI_RESULT_INVALID_ARGUMENT;
        auto engine = libliui::xun::Engine::create();
        if (!engine) return LIBLIUI_RESULT_PLATFORM;
        auto session = std::make_unique<libliui_ui_xun>(
            std::move(*engine), std::move(*theme));
        *out_session = session.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_ui_xun_destroy(libliui_ui_xun *session) {
    delete session;
}

extern "C" libliui_result libliui_ui_xun_run_json(
    libliui_ui_xun *session, const char *request_json,
    std::uint32_t request_length, char **out_json,
    std::uint32_t *out_length) {
    if (session == nullptr || out_json == nullptr || out_length == nullptr ||
        (request_json == nullptr && request_length != 0) ||
        request_length > 16u * 1024u * 1024u) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    *out_length = 0;
    try {
        const std::string_view request = request_json == nullptr
            ? std::string_view{}
            : std::string_view(request_json, request_length);
        const std::string result = libliui::xun::json::run_tool(
            session->engine, session->theme, request);
        if (result.size() >= std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        auto *output = static_cast<char *>(std::malloc(result.size() + 1));
        if (output == nullptr) return LIBLIUI_RESULT_OUT_OF_MEMORY;
        std::memcpy(output, result.data(), result.size());
        output[result.size()] = '\0';
        *out_json = output;
        *out_length = static_cast<std::uint32_t>(result.size());
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void libliui_ui_xun_json_free(char *json) {
    std::free(json);
}
