#pragma once
// libliui-unix/0.2 二进制帧协议共享定义（unixd 与 libliui_unix 客户端内部共用，非公开 ABI）。
// 32 字节定长小端头 + json_len 字节 JSON 控制体 + body_len 字节裸二进制 payload（去 base64）。
// 布局：
//   [0..4) magic u32 = 'JUN2' (0x324E554A，内存字节 4A 55 4E 32)
//   [4..6) version u16 = 2
//   [6..8) type u16 (1=request, 2=response, 3=event, 4=cancel)
//   [8..12) flags u32 (保留，0)
//   [12..20) req_id u64 (非 0，多路复用关联键)
//   [20..24) json_len u32
//   [24..32) body_len u64

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace libliui::unix_wire {

constexpr std::uint32_t magic = 0x324E554A; // 小端内存字节 "JUN2"
constexpr std::uint16_t version = 2;
constexpr std::string_view protocol_name = "libliui-unix/0.2";
constexpr std::size_t header_size = 32;

constexpr std::uint16_t type_request = 1;
constexpr std::uint16_t type_response = 2;
constexpr std::uint16_t type_event = 3;
constexpr std::uint16_t type_cancel = 4;

constexpr std::uint32_t max_json_bytes = 16u * 1024u * 1024u;
constexpr std::uint64_t max_payload_bytes = 16u * 1024u * 1024u;
inline constexpr std::string_view required_caps[] = {"mux", "raw_payload", "resume"};

inline void put_u16(std::uint8_t *p, std::uint16_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xffu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xffu);
}
inline void put_u32(std::uint8_t *p, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xffu);
}
inline void put_u64(std::uint8_t *p, std::uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) p[i] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xffu);
}
inline std::uint16_t get_u16(const std::uint8_t *p) noexcept {
    return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
}
inline std::uint32_t get_u32(const std::uint8_t *p) noexcept {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(p[i]) << (8 * i);
    return v;
}
inline std::uint64_t get_u64(const std::uint8_t *p) noexcept {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(p[i]) << (8 * i);
    return v;
}

struct Header {
    std::uint16_t type = 0;
    std::uint32_t flags = 0;
    std::uint64_t req_id = 0;
    std::uint32_t json_len = 0;
    std::uint64_t body_len = 0;
};

inline void encode_header(std::uint8_t *out, std::uint16_t type, std::uint64_t req_id,
                          std::uint32_t json_len, std::uint64_t body_len) noexcept {
    std::memset(out, 0, header_size);
    put_u32(out + 0, magic);
    put_u16(out + 4, version);
    put_u16(out + 6, type);
    put_u32(out + 8, 0);
    put_u64(out + 12, req_id);
    put_u32(out + 20, json_len);
    put_u64(out + 24, body_len);
}

inline bool decode_header(const std::uint8_t *in, Header &out) noexcept {
    if (get_u32(in + 0) != magic || get_u16(in + 4) != version) return false;
    out.type = get_u16(in + 6);
    out.flags = get_u32(in + 8);
    out.req_id = get_u64(in + 12);
    out.json_len = get_u32(in + 20);
    out.body_len = get_u64(in + 24);
    if (out.type != type_request && out.type != type_response &&
        out.type != type_event && out.type != type_cancel) return false;
    if (out.json_len > max_json_bytes || out.body_len > max_payload_bytes) return false;
    return true;
}

inline std::string encode_frame(std::uint16_t type, std::uint64_t req_id,
                                std::string_view json, std::string_view payload = {}) {
    std::string frame;
    frame.resize(header_size + json.size() + payload.size());
    encode_header(reinterpret_cast<std::uint8_t *>(frame.data()), type, req_id,
                  static_cast<std::uint32_t>(json.size()), payload.size());
    if (!json.empty()) std::memcpy(frame.data() + header_size, json.data(), json.size());
    if (!payload.empty()) std::memcpy(frame.data() + header_size + json.size(), payload.data(), payload.size());
    return frame;
}

} // namespace libliui::unix_wire
