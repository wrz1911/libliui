#include <cstdint>
#include <random>
#include <string>
#include <string_view>

#include "libliui/media/lyrics.hpp"
#include "libliui/media/oauth.hpp"
#include "libliui/media/playlist.hpp"

namespace {

std::string random_text(std::mt19937 &rng) {
    static constexpr char alphabet[] =
        "ABC xyz0123456789#[]:.,\"{}-_\\n\\r\\t\\0\x80\xff";
    std::uniform_int_distribution<int> length(0, 96);
    std::uniform_int_distribution<int> pick(
        0, static_cast<int>(sizeof(alphabet) - 2));
    std::string text;
    text.reserve(96);
    const int count = length(rng);
    for (int i = 0; i < count; ++i) {
        text.push_back(alphabet[pick(rng)]);
    }
    return text;
}

} // namespace

int main() {
    static constexpr std::string_view fixed[] = {
        "", "\xEF\xBB\xBF", "#EXTM3U\r\n", "#EXTINF:", "#EXTINF:,-",
        "#EXTINF:1e309,x\n", "#EXTINF:999999999999999999999,x\n",
        "#EXTINF:-1,\x00x\n", "line\n", "\x00\x00", "[00:00]",
        "[99:99.999]x", "[00:00.000][00:01.000]x", "[00:00", "{}", "[]",
        "null", "{\"access_token\":1}", "{\"access_token\":\"x",
        "\xFF\xFE\x00",
    };
    for (const std::string_view text : fixed) {
        (void)libliui::media::parse_playlist(text);
        (void)libliui::media::parse_lyrics(text);
        (void)libliui::media::token_from_json(text);
    }
    std::mt19937 rng(0x5eed1234u);
    for (int i = 0; i < 512; ++i) {
        const std::string text = random_text(rng);
        const auto playlist =
            libliui::media::parse_playlist(text);
        if (playlist) {
            (void)libliui::media::format_playlist(*playlist);
        }
        (void)libliui::media::parse_lyrics(text);
        (void)libliui::media::token_from_json(text);
    }
    return 0;
}
