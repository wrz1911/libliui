#include "libliui/agency_host/host.h"

#include <chrono>
#include <memory>
#include <string>

#include "libliui/agency/atspi.h"

struct libliui_agency_host {
    libliui_agency_world *world = nullptr;
    libliui_agency_server *server = nullptr;
    libliui_agency_atspi *atspi = nullptr;
    std::chrono::steady_clock::time_point last_tick{};
    bool has_tick = false;
    std::string last_error;

    ~libliui_agency_host() {
        if (atspi != nullptr) {
            libliui_agency_atspi_stop(atspi);
            libliui_agency_atspi_destroy(atspi);
        }
        if (server != nullptr) {
            libliui_agency_server_destroy(server);
        }
        if (world != nullptr) {
            libliui_agency_world_destroy(world);
        }
    }
};

extern "C" libliui_result libliui_agency_host_create(
    const libliui_agency_host_desc *desc, libliui_agency_host **out_host) {
    if (out_host == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_host = nullptr;
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        (desc->mode != LIBLIUI_AGENCY_MODE_HEADLESS &&
         desc->mode != LIBLIUI_AGENCY_MODE_LIVE)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    auto host = std::make_unique<libliui_agency_host>();
    libliui_agency_world_desc world_desc{};
    world_desc.struct_size =
        static_cast<std::uint32_t>(sizeof(world_desc));
    world_desc.mode = desc->mode;
    world_desc.app_name =
        desc->app_name == nullptr ? "libliui-app" : desc->app_name;
    world_desc.app_version =
        desc->app_version == nullptr ? "0.1" : desc->app_version;
    if (libliui_agency_world_create(&world_desc, &host->world) !=
            LIBLIUI_RESULT_OK ||
        host->world == nullptr) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    if (desc->server != nullptr) {
        const libliui_result result = libliui_agency_server_create(
            host->world, desc->server, &host->server);
        if (result != LIBLIUI_RESULT_OK || host->server == nullptr) {
            return result == LIBLIUI_RESULT_OK ? LIBLIUI_RESULT_INTERNAL
                                               : result;
        }
    }
    if (desc->atspi_application_name != nullptr &&
        desc->atspi_application_name[0] != '\0') {
        libliui_agency_atspi_desc atspi_desc{};
        atspi_desc.struct_size =
            static_cast<std::uint32_t>(sizeof(atspi_desc));
        atspi_desc.application_name = desc->atspi_application_name;
        if (libliui_agency_atspi_create(host->world, &atspi_desc,
                                        &host->atspi) !=
                LIBLIUI_RESULT_OK ||
            host->atspi == nullptr ||
            libliui_agency_atspi_start(host->atspi) !=
                LIBLIUI_RESULT_OK) {
            if (host->atspi != nullptr) {
                libliui_agency_atspi_destroy(host->atspi);
                host->atspi = nullptr;
            }
        }
    }
    *out_host = host.release();
    return LIBLIUI_RESULT_OK;
}

extern "C" void libliui_agency_host_destroy(libliui_agency_host *host) {
    delete host;
}

extern "C" libliui_agency_world *
libliui_agency_host_world(libliui_agency_host *host) {
    return host == nullptr ? nullptr : host->world;
}

extern "C" libliui_agency_server *
libliui_agency_host_server(libliui_agency_host *host) {
    return host == nullptr ? nullptr : host->server;
}

extern "C" libliui_result
libliui_agency_host_tick(libliui_agency_host *host) {
    if (host == nullptr || host->world == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const auto now = std::chrono::steady_clock::now();
    if (host->has_tick) {
        const double elapsed =
            std::chrono::duration_cast<
                std::chrono::duration<double, std::milli>>(
                now - host->last_tick)
                .count();
        const libliui_result advanced =
            libliui_agency_world_advance(host->world, elapsed);
        if (advanced != LIBLIUI_RESULT_OK) {
            host->last_error = "world advance failed";
            return advanced;
        }
    } else {
        host->has_tick = true;
    }
    host->last_tick = now;
    if (host->server != nullptr) {
        const libliui_result polled =
            libliui_agency_server_poll(host->server, 0);
        if (polled != LIBLIUI_RESULT_OK) {
            host->last_error = "server poll failed";
            return polled;
        }
    }
    if (host->atspi != nullptr) {
        const libliui_result synced =
            libliui_agency_atspi_sync(host->atspi);
        if (synced != LIBLIUI_RESULT_OK) {
            host->last_error = "atspi sync failed";
            return synced;
        }
        libliui_agency_atspi_process(host->atspi);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" bool libliui_agency_host_atspi_available(
    const libliui_agency_host *host) {
    return host != nullptr && host->atspi != nullptr;
}

extern "C" bool libliui_agency_host_has_server(
    const libliui_agency_host *host) {
    return host != nullptr && host->server != nullptr;
}

extern "C" const char *libliui_agency_host_last_error(
    const libliui_agency_host *host) {
    if (host == nullptr) {
        return "invalid host";
    }
    return host->last_error.c_str();
}

extern "C" libliui_result libliui_agency_host_next_authorization(
    libliui_agency_host *host, libliui_agency_authorization **out) {
    if (host == nullptr || host->server == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return libliui_agency_server_next_authorization(host->server, out);
}

extern "C" libliui_result libliui_agency_host_decide_authorization(
    libliui_agency_host *host, uint64_t request_id,
    libliui_agency_authorization_decision decision, uint32_t capabilities) {
    if (host == nullptr || host->server == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return libliui_agency_server_decide_authorization(
        host->server, request_id, decision, capabilities);
}

extern "C" libliui_result libliui_agency_host_disconnect_all(
    libliui_agency_host *host) {
    if (host == nullptr || host->server == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return libliui_agency_server_disconnect_all(host->server);
}

extern "C" libliui_result libliui_agency_host_list_clients(
    libliui_agency_host *host, libliui_agency_client_info **out_clients,
    uint32_t *out_count) {
    if (host == nullptr || host->server == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return libliui_agency_server_list_clients(host->server, out_clients,
                                              out_count);
}

extern "C" libliui_result libliui_agency_host_disconnect_client(
    libliui_agency_host *host, uint64_t client_id) {
    if (host == nullptr || host->server == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return libliui_agency_server_disconnect_client(host->server, client_id);
}

extern "C" libliui_result libliui_agency_host_announce(
    libliui_agency_host *host, const char *node_id, const char *message,
    std::uint32_t message_length, std::uint32_t priority) {
    if (host == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (host->atspi == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return libliui_agency_atspi_announce(host->atspi, node_id, message,
                                         message_length, priority);
}
