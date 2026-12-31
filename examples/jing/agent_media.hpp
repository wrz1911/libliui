#pragma once

// Provider-neutral multimodal content descriptions. Image parts are encoded
// by Agent::run_turn_with_media through AgentSettings::media_encoder when
// model_media.native_image is enabled (B-790); video/audio/DMA-BUF parts are
// reserved for the future native path and are not encoded into model messages
// yet. Keep this layer independent of any provider's wire format; a provider
// adapter translates descriptors through AgentSettings::media_encoder.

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

inline const char *agent_media_kind_name(AgentMediaKind kind);

inline const char *agent_media_transport_name(AgentMediaTransport transport) {
    switch (transport) {
    case AgentMediaTransport::inline_base64:
        return "inline_base64";
    case AgentMediaTransport::artifact:
        return "artifact";
    case AgentMediaTransport::cpu_handle:
        return "cpu_handle";
    case AgentMediaTransport::dma_buf:
        return "dma_buf";
    }
    return "artifact";
}

inline nlohmann::json agent_media_descriptor_json(
    const AgentMediaDescriptor &media) {
    // Persist references and metadata only. data_base64 is deliberately not
    // serialized into session history; it is resolved for each request copy.
    nlohmann::json j = nlohmann::json{
        {"kind", agent_media_kind_name(media.kind)},
        {"transport", agent_media_transport_name(media.transport)},
        {"mime", media.mime},
        {"artifact_id", media.artifact_id},
        {"seq", media.seq},
        {"timestamp_ns", media.timestamp_ns},
        {"width", media.width},
        {"height", media.height},
    };
    if (media.metadata.is_object() && !media.metadata.empty()) {
        j["metadata"] = media.metadata;
    }
    return j;
}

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
