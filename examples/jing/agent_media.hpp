#pragma once

// Provider-neutral multimodal content descriptions reserved for the future
// native DeepSeek video/audio path. The current Agent loop is text-only and
// does not encode these parts into model messages yet. Keep this layer
// independent of any provider's wire format; a future DeepSeek adapter will
// translate descriptors through AgentSettings::media_encoder.

#include <cstdint>
#include <functional>
#include <string>

#include <nlohmann/json.hpp>

namespace jing {

enum class AgentMediaKind {
    image,
    video,
    audio,
    file,
};

enum class AgentMediaTransport {
    inline_base64,
    artifact,
    cpu_handle,
    dma_buf,
};

struct AgentMediaDescriptor {
    AgentMediaKind kind = AgentMediaKind::image;
    AgentMediaTransport transport = AgentMediaTransport::inline_base64;
    std::string mime;
    std::string artifact_id;
    std::string data_base64;
    std::uint64_t seq = 0;
    std::uint64_t timestamp_ns = 0;
    std::uint64_t duration_ns = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t stride = 0;
    std::uint32_t format = 0;
    std::uint32_t sample_rate = 0;
    std::uint32_t channels = 0;
    nlohmann::json metadata = nlohmann::json::object();
};

struct AgentContentPart {
    enum class Kind {
        text,
        media,
    };

    Kind kind = Kind::text;
    std::string text;
    AgentMediaDescriptor media;
};

struct AgentModelMediaSupport {
    bool native_image = false;
    bool native_video = false;
    bool native_audio = false;
};

using AgentMediaEncoder =
    std::function<nlohmann::json(const AgentMediaDescriptor &)>;

inline const char *agent_media_kind_name(AgentMediaKind kind) {
    switch (kind) {
    case AgentMediaKind::image:
        return "image";
    case AgentMediaKind::video:
        return "video";
    case AgentMediaKind::audio:
        return "audio";
    case AgentMediaKind::file:
        return "file";
    }
    return "file";
}

} // namespace jing
