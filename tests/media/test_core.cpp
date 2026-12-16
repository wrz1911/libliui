#include <cstdint>
#include <cstdio>
#include <utility>

#include "libliui/media/core.hpp"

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
    using namespace libliui::media;
    auto created = Session::create();
    check(created.has_value(), "session creation");
    if (!created) {
        return 1;
    }
    Session session = std::move(*created);
    const auto empty_has_track = session.has_track();
    check(empty_has_track && !*empty_has_track,
          "new session has no track");
    check(!session.play().has_value(),
          "play without track is rejected");
    check(!session.pause().has_value(),
          "pause while stopped is rejected");
    check(!session.finish().has_value(),
          "finish without track is rejected");

    Track track;
    track.uri = "file:///music/example.flac";
    track.title = "Example";
    track.artist = "Artist";
    track.duration_ms = 1000;
    check(session.set_track(track).has_value(), "track metadata");
    const auto has_track = session.has_track();
    check(has_track && *has_track, "has track after set_track");
    const auto duration = session.duration();
    check(duration && *duration == 1000, "duration");
    const auto initial_state = session.state();
    check(initial_state && *initial_state == PlaybackState::stopped,
          "set_track resets to stopped");

    check(session.play().has_value(), "play");
    const auto playing = session.state();
    check(playing && *playing == PlaybackState::playing,
          "state playing");
    check(session.pause().has_value(), "pause");
    const auto paused = session.state();
    check(paused && *paused == PlaybackState::paused,
          "state paused");
    check(session.play().has_value(), "resume");
    check(session.seek(2000).has_value(), "seek clamps to duration");
    const auto end_position = session.position();
    check(end_position && *end_position == 1000,
          "seek position clamped");
    check(session.finish().has_value(), "finish");
    const auto ended = session.state();
    check(ended && *ended == PlaybackState::ended,
          "state ended");
    check(session.seek(300).has_value(), "seek from ended");
    const auto seeked = session.state();
    const auto seeked_position = session.position();
    check(seeked && *seeked == PlaybackState::paused &&
              seeked_position && *seeked_position == 300,
          "seek before end leaves ended state");
    check(session.play().has_value(), "play from ended");
    check(session.finish().has_value(), "finish again");
    check(session.play().has_value(), "restart from ended");
    const auto restarted = session.position();
    check(restarted && *restarted == 0, "play from ended resets position");
    check(session.stop().has_value(), "stop");
    const auto stopped = session.state();
    const auto stopped_position = session.position();
    check(stopped && *stopped == PlaybackState::stopped &&
              stopped_position && *stopped_position == 0,
          "stop resets position");
    check(session.clear().has_value(), "clear");
    const auto cleared = session.has_track();
    check(cleared && !*cleared, "clear removes track");
    check(!session.play().has_value(), "play after clear is rejected");

    libliui_media_core_session *public_session = nullptr;
    check(libliui_media_core_session_create(&public_session) ==
                  LIBLIUI_RESULT_OK &&
              public_session != nullptr,
          "C ABI create");
    libliui_media_core_session_destroy(public_session);
    check(libliui_media_core_result_message(LIBLIUI_RESULT_OK) != nullptr,
          "media result message");
    return failures == 0 ? 0 : 1;
}
