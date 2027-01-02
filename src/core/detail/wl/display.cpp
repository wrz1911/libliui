// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "wl/display.hpp"

#include <algorithm>
#include <cerrno>
#include <stdexcept>
#include <cstdlib>
#include <string_view>

#include <libliui/core/log.hpp>
#include "core/loop.hpp"
#include "wl/clipboard.hpp"
#include "wl/input.hpp"

namespace libliui::wl {

    template <class T>
    static void bind(wl_registry *reg, uint32_t name, const wl_interface *iface, uint32_t have, uint32_t want, T *&out) {
        out = static_cast<T *>(wl_registry_bind(reg, name, iface, std::min(have, want)));
    }

    static const wl_output_listener output_listener{
        .geometry =
            [](void *data, wl_output *out, int32_t x, int32_t y, int32_t, int32_t, int32_t, const char *make, const char *model, int32_t transform) {
                static_cast<Display *>(data)->output_geometry(
                    out, x, y, transform, make, model);
            },
        .mode = [](void *data, wl_output *out, uint32_t flags, int32_t width, int32_t height, int32_t) {
            static_cast<Display *>(data)->output_mode(out, flags, width, height);
        },
        .done =
            [](void *data, wl_output *out) {
                static_cast<Display *>(data)->output_done(out);
            },
        .scale = [](void *data, wl_output *out, int32_t scale) {
            static_cast<Display *>(data)->output_scale(out, scale);
        },
        .name =
            [](void *data, wl_output *out, const char *name) {
                static_cast<Display *>(data)->output_name(out, name);
            },
        .description =
            [](void *data, wl_output *out, const char *desc) {
                static_cast<Display *>(data)->output_description(out, desc);
            },
    };

    static const wp_color_manager_v1_listener color_manager_listener{
        .supported_intent = [](void *, wp_color_manager_v1 *, uint32_t) {},
        .supported_feature =
            [](void *data, wp_color_manager_v1 *, uint32_t feature) {
                if (feature < 32u) {
                    static_cast<Display *>(data)->color_features |=
                        1u << feature;
                }
            },
        .supported_tf_named =
            [](void *data, wp_color_manager_v1 *, uint32_t tf) {
                if (tf < 32u) {
                    static_cast<Display *>(data)->color_transfers |= 1u << tf;
                }
            },
        .supported_primaries_named =
            [](void *data, wp_color_manager_v1 *, uint32_t primaries) {
                if (primaries < 32u) {
                    static_cast<Display *>(data)->color_primaries |=
                        1u << primaries;
                }
            },
        .done = [](void *, wp_color_manager_v1 *) {},
    };

    static const ext_background_effect_manager_v1_listener
        background_effect_listener{
            .capabilities =
                [](void *data, ext_background_effect_manager_v1 *,
                   uint32_t flags) {
                    auto *d = static_cast<Display *>(data);
                    const uint32_t previous =
                        d->background_effect_capabilities;
                    d->background_effect_capabilities = flags;
                    ++d->background_effect_capability_seq;
                    if (previous != flags &&
                        d->on_background_effect_changed) {
                        d->on_background_effect_changed();
                    }
                },
        };

    static void on_global(void *data, wl_registry *reg, uint32_t name, const char *iface, uint32_t ver) {
        auto *d = static_cast<Display *>(data);
        auto is = [&](const wl_interface &i) {
            return std::string_view(iface) == i.name;
        };
        if (is(wl_compositor_interface) && !d->compositor) {
            bind(reg, name, &wl_compositor_interface, ver, 6, d->compositor);
        } else if (is(wl_shm_interface) && !d->shm) {
            bind(reg, name, &wl_shm_interface, ver, 1, d->shm);
            static const wl_shm_listener shm_listener{
                .format = [](void *, wl_shm *, uint32_t) {},
            };
            wl_shm_add_listener(d->shm, &shm_listener, nullptr);
        } else if (is(xdg_wm_base_interface) && !d->wm_base) {
            bind(reg, name, &xdg_wm_base_interface, ver, 6, d->wm_base);
        } else if (is(wl_seat_interface) && !d->seat) {
            bind(reg, name, &wl_seat_interface, ver, 9, d->seat);
        } else if (is(zwp_tablet_manager_v2_interface) && !d->tablet_manager) {
            bind(reg, name, &zwp_tablet_manager_v2_interface, ver, 1, d->tablet_manager);
        } else if (is(wp_viewporter_interface) && !d->viewporter) {
            bind(reg, name, &wp_viewporter_interface, ver, 1, d->viewporter);
        } else if (is(wp_fractional_scale_manager_v1_interface) && !d->fractional_scale) {
            bind(reg, name, &wp_fractional_scale_manager_v1_interface, ver, 1, d->fractional_scale);
        } else if (is(wp_presentation_interface) && !d->presentation) {
            bind(reg, name, &wp_presentation_interface, ver, 2,
                 d->presentation);
            static const wp_presentation_listener presentation_listener{
                .clock_id =
                    [](void *data, wp_presentation *, uint32_t clock_id) {
                        static_cast<Display *>(data)
                            ->presentation_clock_id =
                            static_cast<int>(clock_id);
                    },
            };
            wp_presentation_add_listener(d->presentation,
                                         &presentation_listener, d);
        } else if (is(wp_cursor_shape_manager_v1_interface) && !d->cursor_shape) {
            bind(reg, name, &wp_cursor_shape_manager_v1_interface, ver, 1, d->cursor_shape);
        } else if (is(wp_color_manager_v1_interface) && !d->color_manager) {
            bind(reg, name, &wp_color_manager_v1_interface, ver, 3,
                 d->color_manager);
            wp_color_manager_v1_add_listener(d->color_manager,
                                             &color_manager_listener, d);
        } else if (is(zxdg_decoration_manager_v1_interface) && !d->decoration) {
            bind(reg, name, &zxdg_decoration_manager_v1_interface, ver, 1, d->decoration);
        } else if (is(zwp_text_input_manager_v3_interface) && !d->text_input) {
            // Version 2 ties cursor-rectangle updates to the next
            // wl_surface.commit, so the IME popup follows the same frame as
            // the caret pixels. Older compositors still bind version 1.
            bind(reg, name, &zwp_text_input_manager_v3_interface, ver, 2, d->text_input);
        } else if (is(xdg_activation_v1_interface) && !d->activation) {
            bind(reg, name, &xdg_activation_v1_interface, ver, 1, d->activation);
        } else if (is(xdg_toplevel_icon_manager_v1_interface) && !d->toplevel_icon) {
            bind(reg, name, &xdg_toplevel_icon_manager_v1_interface, ver, 1, d->toplevel_icon);
            static const xdg_toplevel_icon_manager_v1_listener icon_listener{
                .icon_size = [](void *, xdg_toplevel_icon_manager_v1 *, int32_t) {},
                .done = [](void *, xdg_toplevel_icon_manager_v1 *) {},
            };
            xdg_toplevel_icon_manager_v1_add_listener(d->toplevel_icon, &icon_listener, nullptr);
        } else if (is(zwlr_layer_shell_v1_interface) && !d->layer_shell) {
            bind(reg, name, &zwlr_layer_shell_v1_interface, ver, 4, d->layer_shell);
        } else if (is(ext_background_effect_manager_v1_interface) &&
                   !d->background_effect) {
            bind(reg, name, &ext_background_effect_manager_v1_interface, ver, 1,
                 d->background_effect);
            ext_background_effect_manager_v1_add_listener(
                d->background_effect, &background_effect_listener, d);
        } else if (is(wl_data_device_manager_interface) && !d->data_device_manager) {
            bind(reg, name, &wl_data_device_manager_interface, ver, 3, d->data_device_manager);
        } else if (is(zwp_primary_selection_device_manager_v1_interface) && !d->primary_selection) {
            bind(reg, name, &zwp_primary_selection_device_manager_v1_interface, ver, 1,
                 d->primary_selection);
        } else if (is(zwp_pointer_constraints_v1_interface) && !d->pointer_constraints) {
            bind(reg, name, &zwp_pointer_constraints_v1_interface, ver, 1,
                 d->pointer_constraints);
        } else if (is(zwp_relative_pointer_manager_v1_interface) && !d->relative_pointer_manager) {
            bind(reg, name, &zwp_relative_pointer_manager_v1_interface, ver, 1,
                 d->relative_pointer_manager);
        } else if (is(wl_output_interface)) {
            d->add_output(name, ver);
        }
    }
    static void on_global_remove(void *data, wl_registry *, uint32_t name) {
        static_cast<Display *>(data)->remove_output(name);
    }
    static const wl_registry_listener registry_listener{on_global, on_global_remove};

    static void on_ping(void *, xdg_wm_base *wm, uint32_t serial) {
        xdg_wm_base_pong(wm, serial);
    }
    static const xdg_wm_base_listener wm_listener{on_ping};

    Display::Display(Loop &l)
    : loop(l) {
        display = wl_display_connect(nullptr);
        if (!display) {
            log::error("cannot connect to a Wayland compositor");
            throw std::runtime_error("libliui: cannot connect to a Wayland compositor");
        }
        registry = wl_display_get_registry(display);
        wl_registry_add_listener(registry, &registry_listener, this);
        wl_display_roundtrip(display);
        if (!compositor || !wm_base || !seat || !viewporter) {
            log::error("compositor lacks required globals (wl_compositor, xdg_wm_base, wl_seat, wp_viewporter)");
            throw std::runtime_error("libliui: compositor lacks required Wayland globals");
        }
        xdg_wm_base_add_listener(wm_base, &wm_listener, this);
        input = std::make_unique<Input>(*this);
        clipboard = std::make_unique<Clipboard>(*this);
        wl_display_roundtrip(display);

        loop.set_poll_hook({
            .fd = wl_display_get_fd(display),
            .before =
                [this] {
                    while (wl_display_prepare_read(display) != 0) {
                        wl_display_dispatch_pending(display);
                    }
                    const bool want_write = wl_display_flush(display) < 0 && errno == EAGAIN;
                    loop.set_poll_hook_write(want_write);
                },
            .after =
                [this](bool readable) {
                    if (readable) {
                        wl_display_read_events(display);
                    } else {
                        wl_display_cancel_read(display);
                    }
                    if (wl_display_dispatch_pending(display) < 0) {
                        log::error("Wayland connection lost");
                        throw std::runtime_error("libliui: Wayland connection lost");
                    }
                },
        });
    }

    void Display::add_output(uint32_t global_name, uint32_t ver) {
        const uint32_t bound_ver = std::min(ver, 4u);
        auto *out = static_cast<wl_output *>(wl_registry_bind(registry, global_name, &wl_output_interface, bound_ver));
        if (!out) {
            return;
        }
        wl_output_add_listener(out, &output_listener, this);
        outputs_.push_back({.global_name = global_name, .version = bound_ver, .output = out});
    }

    void Display::remove_output(uint32_t global_name) {
        auto it = std::ranges::find(outputs_, global_name, &OutputInfo::global_name);
        if (it == outputs_.end()) {
            return;
        }
        if (it->output) {
            if (it->version >= 3) {
                wl_output_release(it->output);
            } else {
                wl_output_destroy(it->output);
            }
        }
        outputs_.erase(it);
        if (on_outputs_changed) {
            on_outputs_changed();
        }
    }

    OutputInfo *Display::find_output_mut(wl_output *out) {
        auto it = std::ranges::find(outputs_, out, &OutputInfo::output);
        return it == outputs_.end() ? nullptr : &*it;
    }

    void Display::output_geometry(wl_output *out, int32_t x, int32_t y,
                                  int32_t transform, const char *make,
                                  const char *model) {
        auto *info = find_output_mut(out);
        if (info) {
            info->x = x;
            info->y = y;
            info->transform = transform >= 0 ? static_cast<uint32_t>(transform) : 0u;
        }
        if (!info || !info->description.empty()) {
            return;
        }
        if (make && *make) {
            info->description = make;
        }
        if (model && *model) {
            if (!info->description.empty()) {
                info->description += ' ';
            }
            info->description += model;
        }
        if (info->name.empty() && !info->description.empty()) {
            info->name = info->description;
        }
    }

    void Display::output_mode(wl_output *out, uint32_t flags, int32_t width,
                              int32_t height) {
        if ((flags & WL_OUTPUT_MODE_CURRENT) == 0) {
            return;
        }
        if (auto *info = find_output_mut(out)) {
            info->mode_width = width > 0 ? static_cast<uint32_t>(width) : 0u;
            info->mode_height = height > 0 ? static_cast<uint32_t>(height) : 0u;
        }
    }

    void Display::output_scale(wl_output *out, int32_t scale) {
        if (scale <= 0) {
            return;
        }
        if (auto *info = find_output_mut(out)) {
            info->scale = static_cast<uint32_t>(scale);
        }
    }

    void Display::output_name(wl_output *out, const char *name) {
        if (name && *name) {
            if (auto *info = find_output_mut(out)) {
                info->name = name;
            }
        }
    }

    void Display::output_description(wl_output *out, const char *desc) {
        if (desc && *desc) {
            if (auto *info = find_output_mut(out)) {
                info->description = desc;
            }
        }
    }

    void Display::output_done(wl_output *) {
        if (on_outputs_changed) {
            on_outputs_changed();
        }
    }

    wl_output *Display::find_output(std::string_view name) const {
        if (name.empty()) {
            return nullptr;
        }
        for (const auto &info : outputs_) {
            if (info.name == name) {
                return info.output;
            }
        }
        return nullptr;
    }

    Display::~Display() {
        loop.set_poll_hook({});
        clipboard.reset();
        input.reset();
        // Disconnect releases the server objects. Drop the client-side global proxies first.
        for (auto &info : outputs_) {
            if (info.output) {
                if (info.version >= 3) {
                    wl_output_release(info.output);
                } else {
                    wl_output_destroy(info.output);
                }
            }
        }
        outputs_.clear();
        auto release = [](auto *proxy) {
            if (proxy) {
                wl_proxy_destroy(reinterpret_cast<wl_proxy *>(proxy));
            }
        };
        release(layer_shell);
        release(background_effect);
        release(toplevel_icon);
        release(shm);
        release(activation);
        release(text_input);
        release(decoration);
        release(cursor_shape);
        release(color_manager);
        release(fractional_scale);
        release(viewporter);
        release(primary_selection);
        release(tablet_manager);
        release(pointer_constraints);
        release(relative_pointer_manager);
        release(presentation);
        release(data_device_manager);
        release(seat);
        release(wm_base);
        release(compositor);
        release(registry);
        wl_display_flush(display);
        wl_display_disconnect(display);
    }

} // namespace libliui::wl
