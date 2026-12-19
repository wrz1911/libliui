#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace jing {

// Standard base64 (RFC 4648 alphabet, with padding). Writes into a
// pre-sized string; callers that need the historical square-byte loop
// can keep their local wrappers but should not reimplement the padding.
inline std::string base64_encode_fast(std::string_view input) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string output;
    output.resize((input.size() + 2) / 3 * 4);
    std::size_t source = 0;
    std::size_t target = 0;
    while (source + 2 < input.size()) {
        const unsigned a =
            static_cast<unsigned char>(input[source++]);
        const unsigned b =
            static_cast<unsigned char>(input[source++]);
        const unsigned c =
            static_cast<unsigned char>(input[source++]);
        output[target++] = alphabet[a >> 2];
        output[target++] = alphabet[((a & 0x03u) << 4) | (b >> 4)];
        output[target++] = alphabet[((b & 0x0fu) << 2) | (c >> 6)];
        output[target++] = alphabet[c & 0x3fu];
    }
    if (source < input.size()) {
        const unsigned a =
            static_cast<unsigned char>(input[source++]);
        output[target++] = alphabet[a >> 2];
        if (source < input.size()) {
            const unsigned b =
                static_cast<unsigned char>(input[source]);
            output[target++] =
                alphabet[((a & 0x03u) << 4) | (b >> 4)];
            output[target++] = alphabet[(b & 0x0fu) << 2];
            output[target++] = '=';
        } else {
            output[target++] = alphabet[(a & 0x03u) << 4];
            output[target++] = '=';
            output[target++] = '=';
        }
    }
    return output;
}

} // namespace jing
