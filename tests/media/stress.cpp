#include <cstdio>
#include <string>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/media/library.hpp"
#include "libliui/media/player.hpp"

int main() {
    for (int i = 0; i < 1000; ++i) {
        auto app = libliui::core::Application::create(
            libliui::core::Backend::Headless);
        if (!app) {
            std::fprintf(stderr, "FAIL: headless application create\n");
            return 1;
        }
    }
    std::vector<libliui::media::Track> tracks;
    for (int i = 0; i < 16; ++i) {
        tracks.push_back(libliui::media::Track{
            .uri = "file:///stress/" + std::to_string(i),
            .title = "Track " + std::to_string(i),
            .artist = "Artist",
            .duration_ms = 180000,
        });
    }
    for (int i = 0; i < 1000; ++i) {
        auto player = libliui::media::Player::create();
        if (!player || !player->set_queue(tracks) ||
            !player->play_index(0) || !player->pause() ||
            !player->stop() || !player->clear()) {
            std::fprintf(stderr, "FAIL: player lifecycle\n");
            return 1;
        }
    }
    for (int i = 0; i < 1000; ++i) {
        auto library = libliui::media::Library::create();
        if (!library) {
            std::fprintf(stderr, "FAIL: library create\n");
            return 1;
        }
        for (int j = 0; j < 16; ++j) {
            if (!library->set(libliui::media::LibraryEntry{
                    .uri = "file:///stress/" + std::to_string(j),
                    .title = "Track " + std::to_string(j),
                    .artist = "Artist",
                    .album = "Album",
                    .duration_ms = 180000,
                })) {
                std::fprintf(stderr, "FAIL: library set\n");
                return 1;
            }
        }
        std::size_t hits = 0;
        if (!library->search("track",
                             [&](const libliui::media::LibraryEntry &) {
                                 ++hits;
                             }) ||
            hits != 16) {
            std::fprintf(stderr, "FAIL: library search\n");
            return 1;
        }
        if (!library->remove("file:///stress/0")) {
            std::fprintf(stderr, "FAIL: library remove\n");
            return 1;
        }
    }
    std::printf("media stress: ok\n");
    return 0;
}
