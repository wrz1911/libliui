#include "core/system_appearance.hpp"

#include <cstdint>
#include <cstring>

#include <systemd/sd-event.h>
#include <systemd/sd-bus.h>

#include "core/loop.hpp"

namespace libliui::system {

namespace {

constexpr const char *portal_service = "org.freedesktop.portal.Desktop";
constexpr const char *portal_path = "/org/freedesktop/portal/desktop";
constexpr const char *settings_interface = "org.freedesktop.portal.Settings";
constexpr const char *appearance_namespace = "org.freedesktop.appearance";

std::uint32_t normalize_color_scheme(std::uint32_t value) {
    // 0 = no preference, 1 = dark, 2 = light; unknown values mean no preference.
    return value <= 2 ? value : 0;
}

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
    std::uint32_t color_scheme = 0;
    const bool got_reduced_motion = read_u32(bus, "reduced-motion", reduced_motion);
    const bool got_contrast = read_u32(bus, "contrast", contrast);
    const bool got_color_scheme = read_u32(bus, "color-scheme", color_scheme);
    sd_bus_flush_close_unref(bus);

    if (!got_reduced_motion && !got_contrast && !got_color_scheme) {
        return std::nullopt;
    }
    Appearance appearance;
    appearance.reduced_motion = got_reduced_motion && reduced_motion == 1;
    appearance.high_contrast = got_contrast && contrast == 1;
    appearance.color_scheme =
        got_color_scheme ? normalize_color_scheme(color_scheme) : 0;
    return appearance;
}

struct AppearanceWatcher::Impl {
    sd_bus *bus = nullptr;
    sd_bus_slot *slot = nullptr;
    Appearance current{};
    AppearanceWatcher::Callback callback;
};

AppearanceWatcher::AppearanceWatcher(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

AppearanceWatcher::~AppearanceWatcher() {
    if (!impl_) {
        return;
    }
    if (impl_->slot != nullptr) {
        sd_bus_slot_unref(impl_->slot);
        impl_->slot = nullptr;
    }
    if (impl_->bus != nullptr) {
        (void)sd_bus_detach_event(impl_->bus);
        sd_bus_flush_close_unref(impl_->bus);
        impl_->bus = nullptr;
    }
}

std::unique_ptr<AppearanceWatcher>
AppearanceWatcher::create(Loop &loop, Appearance initial, Callback callback) {
    auto watcher = std::unique_ptr<AppearanceWatcher>(new AppearanceWatcher(std::make_unique<Impl>()));
    Impl &impl = *watcher->impl_;
    impl.current = initial;
    impl.callback = std::move(callback);

    if (sd_bus_open_user(&impl.bus) < 0) {
        impl.bus = nullptr;
        return nullptr;
    }
    (void)sd_bus_set_method_call_timeout(impl.bus, 1'000'000);
    const auto cleanup = [&] {
        if (impl.slot != nullptr) {
            sd_bus_slot_unref(impl.slot);
            impl.slot = nullptr;
        }
        if (impl.bus != nullptr) {
            (void)sd_bus_detach_event(impl.bus);
            sd_bus_flush_close_unref(impl.bus);
            impl.bus = nullptr;
        }
    };
    if (sd_bus_attach_event(impl.bus, loop.native_handle(), SD_EVENT_PRIORITY_NORMAL) < 0 ||
        sd_bus_match_signal(impl.bus, &impl.slot, portal_service, portal_path,
                            settings_interface, "SettingChanged",
                            &AppearanceWatcher::on_setting_changed, watcher.get()) < 0) {
        cleanup();
        return nullptr;
    }
    return watcher;
}

Appearance AppearanceWatcher::current() const {
    return impl_ ? impl_->current : Appearance{};
}

int AppearanceWatcher::on_setting_changed(sd_bus_message *message, void *userdata,
                                          sd_bus_error *) {
    auto *watcher = static_cast<AppearanceWatcher *>(userdata);
    if (watcher == nullptr || !watcher->impl_) {
        return 0;
    }
    Impl &impl = *watcher->impl_;
    const char *ns = nullptr;
    const char *key = nullptr;
    if (sd_bus_message_read(message, "ss", &ns, &key) < 0 || ns == nullptr ||
        key == nullptr || std::strcmp(ns, appearance_namespace) != 0) {
        return 0;
    }
    const bool is_reduced_motion = std::strcmp(key, "reduced-motion") == 0;
    const bool is_contrast = std::strcmp(key, "contrast") == 0;
    const bool is_color_scheme = std::strcmp(key, "color-scheme") == 0;
    if (!is_reduced_motion && !is_contrast && !is_color_scheme) {
        return 0;
    }
    if (sd_bus_message_enter_container(message, 'v', nullptr) <= 0) {
        return 0;
    }
    std::uint32_t value = 0;
    const bool read = sd_bus_message_read(message, "u", &value) > 0;
    sd_bus_message_exit_container(message);
    if (!read) {
        return 0;
    }
    if (is_reduced_motion || is_contrast) {
        bool *field = is_reduced_motion ? &impl.current.reduced_motion
                                        : &impl.current.high_contrast;
        const bool next = value == 1;
        if (*field == next) {
            return 0;
        }
        *field = next;
    } else {
        const std::uint32_t next = normalize_color_scheme(value);
        if (impl.current.color_scheme == next) {
            return 0;
        }
        impl.current.color_scheme = next;
    }
    if (impl.callback) {
        impl.callback(impl.current);
    }
    return 0;
}

} // namespace libliui::system
