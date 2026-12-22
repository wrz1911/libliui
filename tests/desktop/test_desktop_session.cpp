#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "libliui/desktop/desktop.h"

namespace {

struct Transitions {
    std::atomic<unsigned> states[LIBLIUI_DESKTOP_SESSION_ERROR + 1]{};
};

void LIBLIUI_CALL on_state(void *userdata, uint32_t state, uint32_t) {
    auto *transitions = static_cast<Transitions *>(userdata);
    if (transitions != nullptr &&
        state <= static_cast<uint32_t>(LIBLIUI_DESKTOP_SESSION_ERROR)) {
        transitions->states[state].fetch_add(1);
    }
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <success|cancel|partial|closed>\n",
                     argv[0]);
        return 2;
    }
    const std::string mode = argv[1];
    libliui_desktop_session_state expected =
        LIBLIUI_DESKTOP_SESSION_ERROR;
    uint32_t expected_granted = 0;
    bool wait_for_closed = false;
    if (mode == "success") {
        expected = LIBLIUI_DESKTOP_SESSION_READY;
        expected_granted = LIBLIUI_DESKTOP_CAPTURE |
                           LIBLIUI_DESKTOP_INPUT_POINTER |
                           LIBLIUI_DESKTOP_INPUT_KEYBOARD;
    } else if (mode == "cancel") {
        expected = LIBLIUI_DESKTOP_SESSION_CANCELLED;
    } else if (mode == "partial") {
        expected = LIBLIUI_DESKTOP_SESSION_READY;
        expected_granted = LIBLIUI_DESKTOP_CAPTURE |
                           LIBLIUI_DESKTOP_INPUT_KEYBOARD;
    } else if (mode == "closed") {
        expected = LIBLIUI_DESKTOP_SESSION_CLOSED;
        wait_for_closed = true;
    } else if (mode == "window" || mode == "window_bad" ||
               mode == "text") {
        if (mode != "window_bad") {
            expected = LIBLIUI_DESKTOP_SESSION_READY;
            expected_granted = LIBLIUI_DESKTOP_CAPTURE |
                               LIBLIUI_DESKTOP_INPUT_POINTER |
                               LIBLIUI_DESKTOP_INPUT_KEYBOARD;
        }
    } else if (mode == "eis") {
        expected = LIBLIUI_DESKTOP_SESSION_READY;
        expected_granted = LIBLIUI_DESKTOP_CAPTURE |
                           LIBLIUI_DESKTOP_INPUT_POINTER |
                           LIBLIUI_DESKTOP_INPUT_KEYBOARD |
                           LIBLIUI_DESKTOP_INPUT_TOUCH;
    } else {
        std::fprintf(stderr, "unknown mode: %s\n", mode.c_str());
        return 2;
    }

    Transitions transitions;
    libliui_desktop_open_options options{};
    options.struct_size = sizeof(options);
    options.capabilities = LIBLIUI_DESKTOP_CAPTURE |
                           LIBLIUI_DESKTOP_INPUT_POINTER |
                           LIBLIUI_DESKTOP_INPUT_KEYBOARD;
    options.source_types = LIBLIUI_DESKTOP_SOURCE_MONITOR;
    options.cursor_mode = LIBLIUI_DESKTOP_CURSOR_HIDDEN;
    options.persist_mode = 0;
    options.state_changed = &on_state;
    options.state_userdata = &transitions;
    if (mode == "window" || mode == "window_bad") {
        options.source_types = LIBLIUI_DESKTOP_SOURCE_WINDOW;
    }
    if (mode == "eis") {
        options.capabilities |= LIBLIUI_DESKTOP_INPUT_TOUCH;
    }

    libliui_desktop_session *session = nullptr;
    if (libliui_desktop_session_open(&options, &session) !=
        LIBLIUI_RESULT_OK || session == nullptr) {
        std::fprintf(stderr, "session_open failed\n");
        return 1;
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(8);
    libliui_desktop_session_state state =
        LIBLIUI_DESKTOP_SESSION_OPENING;
    while (std::chrono::steady_clock::now() < deadline) {
        state = libliui_desktop_session_get_state(session);
        if (wait_for_closed) {
            if (state == LIBLIUI_DESKTOP_SESSION_CLOSED) {
                break;
            }
            if (state == LIBLIUI_DESKTOP_SESSION_ERROR ||
                state == LIBLIUI_DESKTOP_SESSION_CANCELLED) {
                break;
            }
        } else if (state != LIBLIUI_DESKTOP_SESSION_OPENING) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const uint32_t granted =
        libliui_desktop_session_granted_capabilities(session);
    char error[512] = {};
    char capture_error[512] = {};
    char input_error[512] = {};
    (void)libliui_desktop_session_error(session, error, sizeof(error));
    (void)libliui_desktop_session_capture_error(
        session, capture_error, sizeof(capture_error));
    (void)libliui_desktop_session_input_error(
        session, input_error, sizeof(input_error));
    std::printf("mode=%s state=%u granted=0x%x error=%s capture_error=%s "
                "input_error=%s transitions=%u/%u/%u/%u/%u\n",
                mode.c_str(), static_cast<unsigned>(state), granted, error,
                capture_error, input_error,
                transitions.states[LIBLIUI_DESKTOP_SESSION_CLOSED].load(),
                transitions.states[LIBLIUI_DESKTOP_SESSION_OPENING].load(),
                transitions.states[LIBLIUI_DESKTOP_SESSION_READY].load(),
                transitions.states[LIBLIUI_DESKTOP_SESSION_CANCELLED].load(),
                transitions.states[LIBLIUI_DESKTOP_SESSION_ERROR].load());
    bool ok = state == expected;
    if (mode == "success") {
        ok = ok && granted == expected_granted &&
             transitions.states[LIBLIUI_DESKTOP_SESSION_READY].load() >= 1;
    }
    if ((mode == "window" || mode == "window_bad" || mode == "text") &&
        expected == LIBLIUI_DESKTOP_SESSION_READY) {
        ok = ok && granted == expected_granted &&
             transitions.states[LIBLIUI_DESKTOP_SESSION_READY].load() >= 1;
    }
    if (mode == "eis" && state == LIBLIUI_DESKTOP_SESSION_READY) {
        bool input_ready = false;
        const auto input_deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < input_deadline) {
            const std::uint32_t bits =
                libliui_desktop_session_data_plane_capabilities(session);
            if ((bits & (LIBLIUI_DESKTOP_INPUT_POINTER |
                         LIBLIUI_DESKTOP_INPUT_KEYBOARD |
                         LIBLIUI_DESKTOP_INPUT_TOUCH)) ==
                (LIBLIUI_DESKTOP_INPUT_POINTER |
                 LIBLIUI_DESKTOP_INPUT_KEYBOARD |
                 LIBLIUI_DESKTOP_INPUT_TOUCH)) {
                input_ready = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        bool sent = input_ready &&
                    libliui_desktop_session_pointer_motion_absolute(
                        session, 0, 100.0, 80.0) == LIBLIUI_RESULT_OK &&
                    libliui_desktop_session_pointer_button(
                        session, 272, 1) == LIBLIUI_RESULT_OK &&
                    libliui_desktop_session_keycode(
                        session, 30, 1) == LIBLIUI_RESULT_OK &&
                    libliui_desktop_session_touch(
                        session, 1, 20.0, 30.0,
                        LIBLIUI_DESKTOP_TOUCH_DOWN) == LIBLIUI_RESULT_OK &&
                    libliui_desktop_session_touch(
                        session, 1, 20.0, 30.0,
                        LIBLIUI_DESKTOP_TOUCH_UP) == LIBLIUI_RESULT_OK;
        if (sent) {
            libliui_result text_result = LIBLIUI_RESULT_UNSUPPORTED;
            for (int attempt = 0; attempt < 50 && text_result != LIBLIUI_RESULT_OK;
                 ++attempt) {
                text_result = libliui_desktop_session_text(
                    session, "你好", LIBLIUI_DESKTOP_TEXT_MODE_TEXT);
                if (text_result != LIBLIUI_RESULT_OK) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(10));
                }
            }
            sent = text_result == LIBLIUI_RESULT_OK;
        }
        ok = ok && sent;
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    if (mode == "window" && state == LIBLIUI_DESKTOP_SESSION_READY) {
        char *json = nullptr;
        const libliui_result result =
            libliui_desktop_session_streams_json(session, &json);
        ok = ok && result == LIBLIUI_RESULT_OK && json != nullptr &&
             std::string(json).find("\"source_type\":2") !=
                 std::string::npos &&
             std::string(json).find("\"source_type_name\":\"window\"") !=
                 std::string::npos &&
             std::string(json).find("\"mapping_id\":\"window-1\"") !=
                 std::string::npos;
        libliui_desktop_string_free(json);
    }
    if (mode == "text" && state == LIBLIUI_DESKTOP_SESSION_READY) {
        const libliui_result clipboard = libliui_desktop_session_text(
            session, "你好", LIBLIUI_DESKTOP_TEXT_MODE_CLIPBOARD);
        const libliui_result default_text = libliui_desktop_session_text(
            session, "你好", 0);
        const libliui_result ascii = libliui_desktop_session_text(
            session, "a", 0);
        ok = ok && clipboard == LIBLIUI_RESULT_UNSUPPORTED &&
             default_text == LIBLIUI_RESULT_UNSUPPORTED &&
             ascii == LIBLIUI_RESULT_INVALID_STATE;
    }
    libliui_desktop_session_close(session);
    return ok ? 0 : 1;
}
