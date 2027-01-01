#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

#include <poll.h>
#include <unistd.h>

#include "libliui/agency/agency.h"

static libliui_result authorize_peer(void *, const libliui_agency_peer *peer,
                                     const libliui_agency_grant *grant) {
    (void)peer;
    (void)grant;
    const char *slow_ms = std::getenv("LIBLIUI_SLOW_AUTHORIZE_MS");
    if (slow_ms != nullptr) {
        std::this_thread::sleep_for(
            std::chrono::milliseconds(std::strtol(slow_ms, nullptr, 10)));
    }
    const char *mode = std::getenv("LIBLIUI_AUTHORIZE");
    if (mode != nullptr && std::strcmp(mode, "deny") == 0) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return LIBLIUI_RESULT_OK;
}

struct FixtureState {
    libliui_agency_world *world = nullptr;
    std::string editor_value = "shared world";
    unsigned bumps = 0;
};

static libliui_result LIBLIUI_CALL desktop_observe_oversize(
    void *, const char *, char **out_json) {
    if (out_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    std::string json = "{\"source\":\"desktop\",\"image_base64\":\"";
    json.append(5u << 20, 'A');
    json += "\"}";
    char *buffer =
        static_cast<char *>(std::malloc(json.size() + 1));
    if (buffer == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(buffer, json.data(), json.size());
    buffer[json.size()] = '\0';
    *out_json = buffer;
    return LIBLIUI_RESULT_OK;
}

static libliui_result LIBLIUI_CALL run_command(void *userdata,
                                               const char *name,
                                               const char *) {
    if (name == nullptr || std::strcmp(name, "bump") != 0) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    auto *state = static_cast<FixtureState *>(userdata);
    if (state == nullptr || state->world == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    ++state->bumps;
    state->editor_value = "bumped " + std::to_string(state->bumps);
    libliui_agency_node_desc editor = {};
    editor.struct_size = sizeof(editor);
    editor.id = "editor";
    editor.parent = "root";
    editor.role = "text_area";
    editor.name = "Editor";
    editor.value = state->editor_value.c_str();
    editor.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT |
                   LIBLIUI_AGENCY_NODE_EDITABLE;
    return libliui_agency_world_set_node(state->world, &editor);
}

static void drain_authorizations(libliui_agency_server *server) {
    const char *env_mode = std::getenv("LIBLIUI_HELLO_AUTHORIZE");
    if (env_mode != nullptr && std::strcmp(env_mode, "never_pull") == 0) {
        return;
    }
    for (;;) {
        libliui_agency_authorization *auth = nullptr;
        if (libliui_agency_server_next_authorization(server, &auth) !=
                LIBLIUI_RESULT_OK ||
            auth == nullptr) {
            break;
        }
        const char *mode = std::getenv("LIBLIUI_HELLO_AUTHORIZE");
        if (mode != nullptr && std::strcmp(mode, "never") == 0) {
            libliui_agency_authorization_destroy(auth);
            continue;
        }
        const bool allow =
            mode != nullptr && std::strcmp(mode, "deny") != 0;
        std::uint32_t caps = auth->requested_capabilities;
        if (mode != nullptr && std::strcmp(mode, "partial") == 0) {
            caps &= LIBLIUI_AGENCY_CAPABILITY_OBSERVE;
        }
        (void)libliui_agency_server_decide_authorization(
            server, auth->request_id,
            allow ? LIBLIUI_AGENCY_AUTHORIZATION_ALLOW
                  : LIBLIUI_AGENCY_AUTHORIZATION_DENY,
            caps);
        libliui_agency_authorization_destroy(auth);
    }
}

int main(int argc, char **argv) {
    if (argc != 2 && !(argc == 3 && std::strcmp(argv[2], "poll") == 0)) {
        std::fprintf(stderr, "usage: %s SOCKET_PATH [poll]\n", argv[0]);
        return 2;
    }
    libliui_agency_world_desc world_desc = {};
    world_desc.struct_size = sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "agency-server-fixture";
    world_desc.app_version = "0.1";
    libliui_agency_world *world = nullptr;
    if (libliui_agency_world_create(&world_desc, &world) !=
        LIBLIUI_RESULT_OK) {
        return 1;
    }

    libliui_agency_node_desc root = {};
    root.struct_size = sizeof(root);
    root.id = "root";
    root.role = "window";
    root.name = "Agency Server Fixture";
    if (libliui_agency_world_set_node(world, &root) != LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }
    libliui_agency_node_desc editor = {};
    editor.struct_size = sizeof(editor);
    editor.id = "editor";
    editor.parent = "root";
    editor.role = "text_area";
    editor.name = "Editor";
    editor.value = "shared world";
    editor.flags = LIBLIUI_AGENCY_NODE_HAS_TEXT |
                   LIBLIUI_AGENCY_NODE_EDITABLE;
    if (libliui_agency_world_set_node(world, &editor) !=
        LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }
    if (libliui_agency_world_set_desktop_observe_handler(
            world, desktop_observe_oversize, nullptr) !=
        LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }
    FixtureState state;
    state.world = world;
    libliui_agency_command_desc bump = {};
    bump.struct_size = sizeof(bump);
    bump.name = "bump";
    bump.description = "Change the shared editor value";
    bump.arguments_json = "{\"type\":\"object\"}";
    bump.example_json = "{}";
    if (libliui_agency_world_add_command(world, &bump) !=
            LIBLIUI_RESULT_OK ||
        libliui_agency_world_set_command_handler(world, run_command,
                                                 &state) !=
            LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    libliui_agency_grant grant = {};
    grant.struct_size = sizeof(grant);
    grant.profiles =
        LIBLIUI_AGENCY_PROFILE_AGENT | LIBLIUI_AGENCY_PROFILE_AT;
    grant.capabilities = LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                         LIBLIUI_AGENCY_CAPABILITY_ACT |
                         LIBLIUI_AGENCY_CAPABILITY_INPUT |
                         LIBLIUI_AGENCY_CAPABILITY_COMMAND |
                         LIBLIUI_AGENCY_CAPABILITY_TIME |
                         LIBLIUI_AGENCY_CAPABILITY_RENDER;
    libliui_agency_server_desc server_desc = {};
    server_desc.struct_size = sizeof(server_desc);
    server_desc.socket_path = argv[1];
    server_desc.grant = &grant;
    server_desc.max_clients = 4;
    if (const char *mc = std::getenv("LIBLIUI_MAX_CLIENTS")) {
        server_desc.max_clients = static_cast<std::uint32_t>(std::atoi(mc));
    }
    if (const char *pt = std::getenv("LIBLIUI_PENDING_AUTH_TIMEOUT_MS")) {
        server_desc.pending_auth_timeout_ms =
            static_cast<std::uint32_t>(std::strtoul(pt, nullptr, 10));
    }
    const char *hello_authorize =
        std::getenv("LIBLIUI_HELLO_AUTHORIZE");
    if (hello_authorize != nullptr) {
        server_desc.flags = LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO;
    }
    if (std::getenv("LIBLIUI_AUTHORIZE") != nullptr) {
        server_desc.authorize = authorize_peer;
    }
    libliui_agency_server *server = nullptr;
    if (libliui_agency_server_create(world, &server_desc, &server) !=
        LIBLIUI_RESULT_OK) {
        libliui_agency_world_destroy(world);
        return 1;
    }

    libliui_result served = LIBLIUI_RESULT_INTERNAL;
    if (argc == 3 && std::strcmp(argv[2], "poll") == 0) {
        served = LIBLIUI_RESULT_OK;
        bool stopping = false;
        while (!stopping) {
            const libliui_result polled =
                libliui_agency_server_poll(server, 10);
            if (polled != LIBLIUI_RESULT_OK) {
                served = polled;
                break;
            }
            drain_authorizations(server);
            struct pollfd stdin_poll {
                .fd = STDIN_FILENO,
                .events = POLLIN | POLLHUP,
            };
            if (::poll(&stdin_poll, 1, 0) > 0) {
                char buffer[64];
                const ssize_t received =
                    ::read(STDIN_FILENO, buffer, sizeof(buffer));
                if (received <= 0) {
                    stopping = true;
                }
            }
        }
        libliui_agency_server_stop(server);
    } else {
        std::thread serving([&] {
            served = libliui_agency_server_serve(server);
        });
        std::atomic<bool> auth_stop{false};
        std::thread authorizer;
        if (std::getenv("LIBLIUI_HELLO_AUTHORIZE") != nullptr) {
            authorizer = std::thread([&] {
                while (!auth_stop.load()) {
                    drain_authorizations(server);
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(5));
                }
            });
        }
        std::string line;
        std::getline(std::cin, line);
        libliui_agency_server_stop(server);
        serving.join();
        auth_stop.store(true);
        if (authorizer.joinable()) {
            authorizer.join();
        }
    }
    libliui_agency_server_destroy(server);
    libliui_agency_world_destroy(world);
    if (served != LIBLIUI_RESULT_OK) {
        std::fprintf(stderr, "server serve failed: %d\n", (int)served);
        return 1;
    }
    return 0;
}
