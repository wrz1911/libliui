#include "core/system_appearance.hpp"

#include <cstdint>

#include <systemd/sd-bus.h>

namespace libliui::system {

namespace {

constexpr const char *portal_service = "org.freedesktop.portal.Desktop";
constexpr const char *portal_path = "/org/freedesktop/portal/desktop";
constexpr const char *settings_interface = "org.freedesktop.portal.Settings";
constexpr const char *appearance_namespace = "org.freedesktop.appearance";

bool read_u32(sd_bus *bus, const char *key, std::uint32_t &value) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    int result = sd_bus_call_method(bus, portal_service, portal_path, settings_interface,
                                    "ReadOne", &error, &reply, "ss", appearance_namespace, key);
    bool legacy = false;
    if (result < 0) {
        sd_bus_error_free(&error);
        sd_bus_message_unref(reply);
        reply = nullptr;
        error = SD_BUS_ERROR_NULL;
        result = sd_bus_call_method(bus, portal_service, portal_path, settings_interface, "Read",
                                    &error, &reply, "ss", appearance_namespace, key);
        legacy = true;
        if (result < 0) {
            sd_bus_error_free(&error);
            return false;
        }
    }

    bool ok = false;
    if (sd_bus_message_enter_container(reply, 'v', nullptr) > 0 &&
        (!legacy || sd_bus_message_enter_container(reply, 'v', nullptr) > 0)) {
        ok = sd_bus_message_read(reply, "u", &value) > 0;
    }
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    return ok;
}

} // namespace

std::optional<Appearance> read_appearance() {
    sd_bus *bus = nullptr;
    if (sd_bus_open_user(&bus) < 0) {
        return std::nullopt;
    }
    (void)sd_bus_set_method_call_timeout(bus, 1000'000);

    std::uint32_t reduced_motion = 0;
    std::uint32_t contrast = 0;
    const bool got_reduced_motion = read_u32(bus, "reduced-motion", reduced_motion);
    const bool got_contrast = read_u32(bus, "contrast", contrast);
    sd_bus_flush_close_unref(bus);

    if (!got_reduced_motion && !got_contrast) {
        return std::nullopt;
    }
    Appearance appearance;
    appearance.reduced_motion = got_reduced_motion && reduced_motion == 1;
    appearance.high_contrast = got_contrast && contrast == 1;
    return appearance;
}

} // namespace libliui::system
