#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/media/library.hpp"
#include "libliui/media/lyrics.hpp"
#include "libliui/media/oauth.hpp"
#include "libliui/media/playlist.hpp"
#include "libliui/media/player.hpp"
#include "libliui/ui/layout.hpp"

namespace {

template <typename Fn>
void bench(const char *name, int iterations, Fn &&fn) {
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < iterations; ++i) {
        fn();
    }
    const auto end = std::chrono::steady_clock::now();
    const double ms =
        std::chrono::duration<double, std::milli>(end - start).count();
    const double per_iteration = ms / iterations;
    if (per_iteration < 0.1) {
        std::printf("%-24s iterations=%-5d %.3f us/iter\n", name,
                    iterations, per_iteration * 1000.0);
    } else {
        std::printf("%-24s iterations=%-5d %.3f ms/iter\n", name,
                    iterations, per_iteration);
    }
}

} // namespace

int main(int argc, char **argv) {
    int iterations = 200;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--iterations" && i + 1 < argc) {
            iterations = std::max(1, std::atoi(argv[++i]));
        }
    }

    std::string playlist = "#EXTM3U\n";
    std::string lyrics;
    for (int i = 0; i < 512; ++i) {
        playlist += "#EXTINF:180.5,Artist - Song " + std::to_string(i) +
                    "\nmusic/song_" + std::to_string(i) + ".flac\n";
        lyrics += "[0" + std::to_string(i / 60) + ":" +
                  (i % 60 < 10 ? "0" : "") + std::to_string(i % 60) +
                  ".00] lyric " + std::to_string(i) + "\n";
    }
    const std::string token_json =
        "{\"access_token\":\"access\",\"token_type\":\"Bearer\","
        "\"refresh_token\":\"refresh\",\"expires_in\":3600,"
        "\"scope\":\"read write\"}";

    std::vector<libliui::ui::LayoutItem> layout_items;
    layout_items.resize(512);
    for (auto &item : layout_items) {
        item.width = 96.0f;
        item.height = 32.0f;
        item.grow = 0.0f;
        item.shrink = 1.0f;
    }
    const libliui::ui::LayoutFlowOptions layout_options{
        .direction = libliui::ui::LayoutDirection::row,
        .wrap = true,
        .gap = 8.0f,
        .cross_gap = 8.0f,
        .padding = {},
    };

    bench("playlist.parse", iterations, [&] {
        (void)libliui::media::parse_playlist(playlist);
    });
    bench("playlist.format", iterations, [&] {
        const auto parsed = libliui::media::parse_playlist(playlist);
        if (parsed) {
            (void)libliui::media::format_playlist(*parsed);
        }
    });
    bench("lyrics.parse", iterations, [&] {
        (void)libliui::media::parse_lyrics(lyrics);
    });
    bench("oauth.token_from_json", iterations, [&] {
        (void)libliui::media::token_from_json(token_json);
    });
    bench("layout.flow_512", iterations, [&] {
        (void)libliui::ui::flow_layout(
            libliui::core::Rect{0.0f, 0.0f, 1280.0f, 800.0f},
            layout_items, layout_options);
    });

    std::vector<libliui::media::Track> tracks;
    for (int i = 0; i < 256; ++i) {
        tracks.push_back(libliui::media::Track{
            .uri = "file:///bench/" + std::to_string(i),
            .title = "Track " + std::to_string(i),
            .artist = "Artist",
            .duration_ms = 180000,
        });
    }
    auto player = libliui::media::Player::create();
    bench("player.set_queue_256", iterations, [&] {
        if (player) {
            (void)player->set_queue(tracks);
        }
    });

    auto library = libliui::media::Library::create();
    if (library) {
        for (int i = 0; i < 256; ++i) {
            (void)library->set(libliui::media::LibraryEntry{
                .uri = "file:///bench/" + std::to_string(i),
                .title = "Track " + std::to_string(i),
                .artist = "Artist",
                .album = "Album",
                .duration_ms = 180000,
            });
        }
    }
    bench("library.search_256", iterations, [&] {
        if (library) {
            (void)library->search("track", [](const auto &) {});
        }
    });
    bench("application.create_headless", iterations, [&] {
        (void)libliui::core::Application::create(
            libliui::core::Backend::Headless);
    });
    return 0;
}
