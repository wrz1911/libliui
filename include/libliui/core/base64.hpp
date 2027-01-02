// Shared internal base64 helpers for non-UI modules and examples.
// The RFC 4648 alphabet is used; padding is validated on decode.

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace libliui::base64 {

inline std::string encode(std::string_view input) {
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

inline std::optional<std::string> decode(std::string_view input) {
    if (input.size() % 4 != 0) {
        return std::nullopt;
    }
    static constexpr auto decode_table = [] {
        std::array<signed char, 256> table{};
        table.fill(-1);
        for (int index = 0; index < 26; ++index) {
            table['A' + index] = static_cast<signed char>(index);
            table['a' + index] =
                static_cast<signed char>(index + 26);
        }
        for (int index = 0; index < 10; ++index) {
            table['0' + index] =
                static_cast<signed char>(index + 52);
        }
        table['+'] = 62;
        table['/'] = 63;
        return table;
    }();
    const auto value = [&](unsigned char character) -> int {
        return decode_table[character];
    };
    std::string output;
    output.resize(input.size() / 4 * 3);
    std::size_t target = 0;
    const std::size_t last = input.empty() ? 0 : input.size() - 4;
    for (std::size_t index = 0; index < input.size(); index += 4) {
        if (input[index] == '=' || input[index + 1] == '=') {
            return std::nullopt;
        }
        if (index != last &&
            (input[index + 2] == '=' || input[index + 3] == '=')) {
            return std::nullopt;
        }
        const bool pad_third = input[index + 2] == '=';
        const bool pad_fourth = input[index + 3] == '=';
        if (pad_third && !pad_fourth) {
            return std::nullopt;
        }
        const int a =
            value(static_cast<unsigned char>(input[index]));
        const int b =
            value(static_cast<unsigned char>(input[index + 1]));
        const int c =
            pad_third
                ? 0
                : value(static_cast<unsigned char>(input[index + 2]));
        const int d =
            pad_fourth
                ? 0
                : value(static_cast<unsigned char>(input[index + 3]));
        if (a < 0 || b < 0 || c < 0 || d < 0) {
            return std::nullopt;
        }
        output[target++] = static_cast<char>((a << 2) | (b >> 4));
        if (!pad_third) {
            output[target++] =
                static_cast<char>(((b & 0x0f) << 4) | (c >> 2));
        }
        if (!pad_fourth && !pad_third) {
            output[target++] =
                static_cast<char>(((c & 0x03) << 6) | d);
        }
    }
    output.resize(target);
    return output;
}

inline std::string base64url_encode(std::string_view input) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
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
        } else {
            output[target++] = alphabet[(a & 0x03u) << 4];
        }
    }
    output.resize(target);
    return output;
}

} // namespace libliui::base64
