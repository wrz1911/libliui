#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

struct sd_bus_error;
struct sd_bus_message;

namespace libliui {
class Loop;
}

namespace libliui::system {

// Snapshot of the XDG desktop appearance portal keys used by the UI layer.
struct Appearance {
    bool reduced_motion = false;
    bool high_contrast = false;
    // org.freedesktop.appearance color-scheme: 0 = no preference, 1 = dark,
    // 2 = light. Unknown values are normalized to 0.
    std::uint32_t color_scheme = 0;
};

// Reads org.freedesktop.portal.Settings for reduced-motion, contrast and
// color-scheme. Returns nullopt when the portal or all keys are unavailable.
std::optional<Appearance> read_appearance();

// Subscribes to org.freedesktop.portal.Settings.SettingChanged on the loop
// thread. The callback runs on that thread and only fires when a watched value
// actually changes. create() returns nullptr when the user bus is unavailable;
// destroy the watcher before the Loop.
class AppearanceWatcher {
public:
    using Callback = std::function<void(Appearance)>;

    static std::unique_ptr<AppearanceWatcher> create(Loop &loop, Appearance initial,
                                                     Callback callback);
    ~AppearanceWatcher();
    AppearanceWatcher(const AppearanceWatcher &) = delete;
    AppearanceWatcher &operator=(const AppearanceWatcher &) = delete;

    Appearance current() const;

private:
    struct Impl;

    explicit AppearanceWatcher(std::unique_ptr<Impl> impl) noexcept;
    static int on_setting_changed(sd_bus_message *message, void *userdata, sd_bus_error *error);

    std::unique_ptr<Impl> impl_;
};

} // namespace libliui::system
