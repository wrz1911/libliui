#include <libliui/agency_host/host.h>
#include <memory>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "libliui/agency/agency.h"

#if defined(LIBLIUI_AGENCY_HOST_HAS_IMAGE)
#include <expected>
#include "libliui/image/image.hpp"
#endif



struct libliui_agency_host_frame_snapshot {
public:
    libliui_agency_host_frame_snapshot() = default;

    ~libliui_agency_host_frame_snapshot() {
        detach();
    }

    libliui_agency_host_frame_snapshot(const libliui_agency_host_frame_snapshot &) = delete;
    libliui_agency_host_frame_snapshot &operator=(const libliui_agency_host_frame_snapshot &) = delete;

    bool attach(libliui_agency_world *world) {
        if (world == nullptr) {
            return false;
        }
        if (libliui_agency_world_set_render_handler_ex(
                world, &libliui_agency_host_frame_snapshot::on_render, this) !=
            LIBLIUI_RESULT_OK) {
            return false;
        }
        world_ = world;
        wanted_ = false;
        return true;
    }

    void set_refresh(std::function<void()> refresh) {
        refresh_ = std::move(refresh);
    }

    bool attached() const {
        return world_ != nullptr;
    }

    void detach() {
        if (world_ != nullptr) {
            (void)libliui_agency_world_set_render_handler_ex(
                world_, nullptr, nullptr);
            world_ = nullptr;
        }
        wanted_ = false;
    }

    void mark() {
        wanted_ = true;
    }

    bool take_want() {
        if (!wanted_) {
            return false;
        }
        wanted_ = false;
        return true;
    }

    bool has_frame() const {
        return width_ != 0 && height_ != 0 &&
               bgra_.size() ==
                   static_cast<std::size_t>(width_) * height_ * 4u;
    }

    std::uint64_t frame_generation() const noexcept {
        return frame_generation_;
    }

    void set_frame(const std::uint8_t *pixels, std::uint32_t width,
                   std::uint32_t height) {
        if (pixels == nullptr || width == 0 || height == 0) {
            return;
        }
        const std::size_t bytes =
            static_cast<std::size_t>(width) * height * 4u;
        bgra_.assign(pixels, pixels + bytes);
        width_ = width;
        height_ = height;
        ++frame_generation_;
    }

private:
    static std::string encode_base64(const std::uint8_t *data,
                                     std::size_t size) {
        static constexpr char alphabet[] =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        out.reserve(((size + 2u) / 3u) * 4u);
        for (std::size_t i = 0; i + 2u < size; i += 3u) {
            const std::uint32_t value =
                (static_cast<std::uint32_t>(data[i]) << 16) |
                (static_cast<std::uint32_t>(data[i + 1]) << 8) |
                static_cast<std::uint32_t>(data[i + 2]);
            out.push_back(alphabet[(value >> 18) & 63u]);
            out.push_back(alphabet[(value >> 12) & 63u]);
            out.push_back(alphabet[(value >> 6) & 63u]);
            out.push_back(alphabet[value & 63u]);
        }
        const std::size_t remaining = size % 3u;
        if (remaining != 0) {
            const std::size_t i = size - remaining;
            std::uint32_t value = static_cast<std::uint32_t>(data[i]) << 16;
            if (remaining == 2) {
                value |= static_cast<std::uint32_t>(data[i + 1]) << 8;
            }
            out.push_back(alphabet[(value >> 18) & 63u]);
            out.push_back(alphabet[(value >> 12) & 63u]);
            out.push_back(remaining == 2 ? alphabet[(value >> 6) & 63u] : '=');
            out.push_back('=');
        }
        return out;
    }

    static bool append_result(char **out_json, const nlohmann::json &json) {
        const std::string encoded = json.dump();
        char *copy = static_cast<char *>(std::malloc(encoded.size() + 1u));
        if (copy == nullptr) {
            return false;
        }
        std::memcpy(copy, encoded.c_str(), encoded.size() + 1u);
        *out_json = copy;
        return true;
    }

    static libliui_result LIBLIUI_CALL on_render(void *userdata,
                                                 const char *params_json,
                                                 char **out_json) {
        auto *self = static_cast<libliui_agency_host_frame_snapshot *>(userdata);
        if (self == nullptr || out_json == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        self->wanted_ = true;
        if (self->refresh_) {
            self->refresh_();
        }
        if (!self->has_frame()) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        std::string format = "bgra8";
        std::string transport = "auto";
        try {
            const nlohmann::json params =
                nlohmann::json::parse(params_json != nullptr ? params_json
                                                              : "{}");
            if (params.is_object()) {
                if (params.contains("format")) {
                    if (!params["format"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    format = params["format"].get<std::string>();
                }
                if (params.contains("transport")) {
                    if (!params["transport"].is_string()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    transport = params["transport"].get<std::string>();
                }
            }
        } catch (const std::exception &) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (format != "bgra8" && format != "png") {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        if (transport != "auto" && transport != "inline" &&
            transport != "artifact") {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (format == "png") {
#if defined(LIBLIUI_AGENCY_HOST_HAS_IMAGE)
            std::vector<std::uint8_t> rgba(self->bgra_.size());
            for (std::size_t i = 0; i < self->bgra_.size(); i += 4u) {
                rgba[i] = self->bgra_[i + 2u];
                rgba[i + 1u] = self->bgra_[i + 1u];
                rgba[i + 2u] = self->bgra_[i];
                rgba[i + 3u] = self->bgra_[i + 3u];
            }
            auto image = libliui::image::Image::create(
                self->width_, self->height_, rgba);
            if (!image) {
                return LIBLIUI_RESULT_INTERNAL;
            }
            auto png = image->encode_png();
            if (!png) {
                return LIBLIUI_RESULT_INTERNAL;
            }
            return self->emit(out_json, format, transport, *png);
#else
            return LIBLIUI_RESULT_UNSUPPORTED;
#endif
        }
        return self->emit(out_json, format, transport, self->bgra_);
    }

    libliui_result emit(char **out_json, const std::string &format,
                        const std::string &transport,
                        const std::vector<std::uint8_t> &bytes) {
        const char *media_type =
            format == "png" ? "image/png" : "image/bgra8";
        const bool artifact =
            transport == "artifact" ||
            (transport == "auto" &&
             ((bytes.size() + 2u) / 3u) * 4u > (2u << 20));
        nlohmann::json result{{"width", width_}, {"height", height_}};
        result["encoding"] = format;
        result["frame_generation"] = frame_generation_;
        if (artifact) {
            char *id = nullptr;
            const libliui_result stored = libliui_agency_world_put_blob(
                world_, bytes.data(), bytes.size(), media_type, &id);
            if (stored != LIBLIUI_RESULT_OK || id == nullptr) {
                if (id != nullptr) {
                    libliui_agency_string_free(id);
                }
                return stored != LIBLIUI_RESULT_OK ? stored
                                                   : LIBLIUI_RESULT_INTERNAL;
            }
            const std::string id_string(id);
            libliui_agency_string_free(id);
            result["transport"] = "artifact";
            result["artifact"] = {{"id", id_string},
                                  {"size", bytes.size()},
                                  {"media_type", media_type}};
            result["artifact_id"] = id_string;
        } else {
            result["transport"] = "inline";
            result["image_base64"] =
                encode_base64(bytes.data(), bytes.size());
        }
        return append_result(out_json, result)
                   ? LIBLIUI_RESULT_OK
                   : LIBLIUI_RESULT_OUT_OF_MEMORY;
    }

    libliui_agency_world *world_ = nullptr;
    std::function<void()> refresh_;
    bool wanted_ = false;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint64_t frame_generation_ = 0;
    std::vector<std::uint8_t> bgra_;
};



extern "C" {

libliui_agency_host_frame_snapshot *
libliui_agency_host_frame_snapshot_create(libliui_agency_world *world,
                                          libliui_agency_host_snapshot_refresh_fn refresh,
                                          void *userdata) {
    if (world == nullptr) return nullptr;
    auto state = std::make_unique<libliui_agency_host_frame_snapshot>();
    state->set_refresh([refresh, userdata]() {
        if (refresh != nullptr) refresh(userdata);
    });
    if (!state->attach(world)) return nullptr;
    return state.release();
}

void libliui_agency_host_frame_snapshot_destroy(libliui_agency_host_frame_snapshot *s) {
    delete s;
}

void libliui_agency_host_frame_snapshot_detach(libliui_agency_host_frame_snapshot *s) {
    if (s != nullptr) s->detach();
}

bool libliui_agency_host_frame_snapshot_attached(const libliui_agency_host_frame_snapshot *s) {
    return s != nullptr && s->attached();
}

void libliui_agency_host_frame_snapshot_mark(libliui_agency_host_frame_snapshot *s) {
    if (s != nullptr) s->mark();
}

bool libliui_agency_host_frame_snapshot_take_want(libliui_agency_host_frame_snapshot *s) {
    return s != nullptr && s->take_want();
}

void libliui_agency_host_frame_snapshot_set_frame(libliui_agency_host_frame_snapshot *s,
                                                  const uint8_t *bgra, uint32_t width,
                                                  uint32_t height) {
    if (s != nullptr) s->set_frame(bgra, width, height);
}

bool libliui_agency_host_frame_snapshot_has_frame(const libliui_agency_host_frame_snapshot *s) {
    return s != nullptr && s->has_frame();
}

uint64_t libliui_agency_host_frame_snapshot_generation(const libliui_agency_host_frame_snapshot *s) {
    return s != nullptr ? s->frame_generation() : 0;
}

} // extern "C"
