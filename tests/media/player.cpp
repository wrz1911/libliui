#include <cstdio>
#include <string>
#include <vector>

#include "libliui/media/player.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    auto player = libliui::media::Player::create();
    check(player.has_value(), "player create");
    if (!player) {
        return 1;
    }
    const auto queue = std::vector<libliui::media::Track>{
        libliui::media::Track{.uri = "file:///one.wav",
                              .title = "One",
                              .artist = "Artist",
                              .duration_ms = 1000},
        libliui::media::Track{.uri = "file:///two.wav",
                              .title = "Two",
                              .artist = "Artist",
                              .duration_ms = 2000},
    };
    check(player->set_queue(queue).has_value(), "set queue");
    check(player->queue_count().value_or(0) == 2, "queue count");
    check(!player->current_index().value_or(std::nullopt).has_value(),
          "no current before play");
    check(player->play_index(0).has_value(), "play index 0");
    check(player->state().value_or(
              libliui::media::PlaybackState::stopped) ==
              libliui::media::PlaybackState::playing,
          "playing after play_index");
    check(player->duration().value_or(0) == 1000, "current duration");
    check(player->next().has_value(), "next to second");
    check(player->current_index().value_or(std::nullopt).value_or(99) == 1,
          "current index 1");
    check(player->next().has_value(), "next at end is no-op");
    check(player->current_index().value_or(std::nullopt).value_or(99) == 1,
          "still index 1");
    check(player->finish().has_value(), "finish");
    check(player->state().value_or(
              libliui::media::PlaybackState::stopped) ==
              libliui::media::PlaybackState::ended,
          "ended after finish");
    check(player->set_repeat(libliui::media::RepeatMode::all).has_value(),
          "repeat all");
    check(player->play_index(1).has_value(), "play last");
    check(player->finish().has_value(), "finish wraps");
    check(player->current_index().value_or(std::nullopt).value_or(99) == 0,
          "wrapped to index 0");
    check(player->state().value_or(
              libliui::media::PlaybackState::stopped) ==
              libliui::media::PlaybackState::playing,
          "wrapped replays");
    check(player->set_repeat(libliui::media::RepeatMode::one).has_value(),
          "repeat one");
    check(player->finish().has_value(), "finish repeats one");
    check(player->current_index().value_or(std::nullopt).value_or(99) == 0,
          "repeat one keeps index");
    check(player->state().value_or(
              libliui::media::PlaybackState::stopped) ==
              libliui::media::PlaybackState::playing,
          "repeat one replays");
    check(player->set_repeat(libliui::media::RepeatMode::all).has_value(),
          "repeat all again");
    check(player->previous().has_value(), "previous wraps");
    check(player->current_index().value_or(std::nullopt).value_or(99) == 1,
          "wrapped previous to last");
    check(player->clear().has_value(), "clear");
    check(player->queue_count().value_or(1) == 0, "queue cleared");
    check(!player->play().has_value(), "play empty rejected");
    check(!player->next().has_value(), "next empty rejected");
    check(!player->play_index(0).has_value(), "bad index rejected");
    check(!player->set_repeat(
                    static_cast<libliui::media::RepeatMode>(99))
               .has_value(),
          "bad repeat rejected");

    libliui_media_player *raw = nullptr;
    check(libliui_media_player_create(&raw) == LIBLIUI_RESULT_OK,
          "C ABI create");
    if (raw != nullptr) {
        std::string uri = "file:///raw.wav";
        std::string title = "Raw";
        libliui_media_core_track track{};
        track.struct_size = sizeof(track);
        track.uri = uri.data();
        track.uri_length = static_cast<std::uint32_t>(uri.size());
        track.title = title.data();
        track.title_length = static_cast<std::uint32_t>(title.size());
        track.duration_ms = 3000;
        check(libliui_media_player_set_queue(raw, &track, 1) ==
                  LIBLIUI_RESULT_OK,
              "C ABI set queue");
        check(libliui_media_player_play_index(raw, 0) == LIBLIUI_RESULT_OK,
              "C ABI play");
        std::uint32_t state = 0;
        std::uint32_t duration = 0;
        check(libliui_media_player_get_state(raw, &state) ==
                      LIBLIUI_RESULT_OK &&
                  state == LIBLIUI_MEDIA_CORE_PLAYING,
              "C ABI state");
        check(libliui_media_player_get_duration(raw, &duration) ==
                      LIBLIUI_RESULT_OK &&
                  duration == 3000,
              "C ABI duration");
        libliui_media_player_destroy(raw);
    }
    return failures == 0 ? 0 : 1;
}
