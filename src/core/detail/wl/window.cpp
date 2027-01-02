// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "wl/window.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <span>
#include <stdexcept>

#include <sys/mman.h>
#include <unistd.h>

#include <libliui/core/log.hpp>
#include "wl/display.hpp"

namespace libliui::wl {

    static Window *self(void *data) {
        return static_cast<Window *>(data);
    }

    static const xdg_surface_listener xdg_surface_listener_{
        .configure =
            [](void *d, xdg_surface *, uint32_t serial) {
                self(d)->surface_configure(serial);
            },
    };
    static const xdg_toplevel_listener toplevel_listener{
        .configure =
            [](void *d, xdg_toplevel *, int32_t w, int32_t h, wl_array *states) {
                self(d)->toplevel_configure(w, h, states);
            },
        .close =
            [](void *d, xdg_toplevel *) {
                self(d)->close_requested();
            },
        .configure_bounds =
            [](void *d, xdg_toplevel *, int32_t w, int32_t h) {
                self(d)->configure_bounds(w, h);
            },
        .wm_capabilities = [](void *, xdg_toplevel *, wl_array *) {},
    };
    static const xdg_popup_listener popup_listener{
        .configure =
            [](void *d, xdg_popup *, int32_t x, int32_t y,
               int32_t w, int32_t h) {
                self(d)->popup_configure(x, y, w, h);
            },
        .popup_done = [](void *d, xdg_popup *) {
            self(d)->close_requested();
        },
        .repositioned = [](void *, xdg_popup *, uint32_t) {},
    };
    static const zwlr_layer_surface_v1_listener layer_surface_listener_{
        .configure =
            [](void *d, zwlr_layer_surface_v1 *, uint32_t serial,
               uint32_t width, uint32_t height) {
                self(d)->layer_configure(serial, width, height);
            },
        .closed =
            [](void *d, zwlr_layer_surface_v1 *) {
                self(d)->close_requested();
            },
    };
    static const zxdg_toplevel_decoration_v1_listener decoration_listener{
        .configure =
            [](void *d, zxdg_toplevel_decoration_v1 *, uint32_t mode) {
                self(d)->decoration_configure(mode);
            },
    };
    static const zwp_locked_pointer_v1_listener locked_pointer_listener{
        .locked =
            [](void *d, zwp_locked_pointer_v1 *) {
                self(d)->on_pointer_constraint(
                    {.type = PointerConstraintEvent::Type::locked});
            },
        .unlocked =
            [](void *d, zwp_locked_pointer_v1 *) {
                self(d)->on_pointer_constraint(
                    {.type = PointerConstraintEvent::Type::unlocked});
            },
    };
    static const zwp_confined_pointer_v1_listener confined_pointer_listener{
        .confined =
            [](void *d, zwp_confined_pointer_v1 *) {
                self(d)->on_pointer_constraint(
                    {.type = PointerConstraintEvent::Type::confined});
            },
        .unconfined =
            [](void *d, zwp_confined_pointer_v1 *) {
                self(d)->on_pointer_constraint(
                    {.type = PointerConstraintEvent::Type::unconfined});
            },
    };

    const wp_image_description_v1_listener Window::color_image_listener_{
        .failed =
            [](void *d, wp_image_description_v1 *description, uint32_t cause,
               const char *) {
                self(d)->on_color_failed(description, cause);
            },
        .ready =
            [](void *d, wp_image_description_v1 *description, uint32_t) {
                self(d)->on_color_ready(description);
            },
        .ready2 =
            [](void *d, wp_image_description_v1 *description, uint32_t,
               uint32_t) {
                self(d)->on_color_ready(description);
            },
    };

    Window::Window(Display &display, Callbacks cb, int width, int height)
    : Surface(display),
      cb_(std::move(cb)),
      width_(width),
      height_(height),
      normal_w_(width),
      normal_h_(height) {
        xdg_surface_ = xdg_wm_base_get_xdg_surface(display_.wm_base, surface_);
        xdg_surface_add_listener(xdg_surface_, &xdg_surface_listener_, this);
        toplevel_ = xdg_surface_get_toplevel(xdg_surface_);
        xdg_toplevel_add_listener(toplevel_, &toplevel_listener, this);
        xdg_toplevel_set_app_id(toplevel_, "libliui");
        if (display_.decoration) {
            decoration_ = zxdg_decoration_manager_v1_get_toplevel_decoration(display_.decoration, toplevel_);
            zxdg_toplevel_decoration_v1_add_listener(decoration_, &decoration_listener, this);
            zxdg_toplevel_decoration_v1_set_mode(decoration_, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
        }
        wl_surface_commit(surface_);

        // Launchers hand over focus through this variable.
        if (const char *token = std::getenv("XDG_ACTIVATION_TOKEN"); token && display_.activation) {
            xdg_activation_v1_activate(display_.activation, token, surface_);
            unsetenv("XDG_ACTIVATION_TOKEN");
        }
        while (!needs_ack_) {
            if (wl_display_dispatch(display_.display) < 0) {
                log::error("Wayland connection lost");
                throw std::runtime_error("libliui: Wayland connection lost while creating window");
            }
        }
    }

    Window::Window(Display &display, Callbacks cb, int width, int height,
                   Window &parent, const PopupDesc &popup)
    : Surface(display),
      cb_(std::move(cb)),
      width_(width),
      height_(height),
      normal_w_(width),
      normal_h_(height) {
        if (&display != &parent.display_ || parent.xdg_surface_ == nullptr ||
            width <= 0 || height <= 0 || popup.anchor_width <= 0 ||
            popup.anchor_height <= 0) {
            throw std::invalid_argument("libliui: popup parent is invalid");
        }
        xdg_surface_ = xdg_wm_base_get_xdg_surface(display_.wm_base, surface_);
        if (xdg_surface_ == nullptr) {
            throw std::runtime_error("libliui: failed to create popup xdg_surface");
        }
        xdg_surface_add_listener(xdg_surface_, &xdg_surface_listener_, this);
        xdg_positioner *positioner =
            xdg_wm_base_create_positioner(display_.wm_base);
        if (positioner == nullptr) {
            xdg_surface_destroy(xdg_surface_);
            xdg_surface_ = nullptr;
            throw std::runtime_error("libliui: failed to create popup positioner");
        }
        xdg_positioner_set_size(positioner, width, height);
        xdg_positioner_set_anchor_rect(
            positioner, popup.anchor_x, popup.anchor_y,
            popup.anchor_width, popup.anchor_height);
        xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_TOP_LEFT);
        xdg_positioner_set_gravity(positioner,
                                   XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
        xdg_positioner_set_constraint_adjustment(positioner, popup.adjustment);
        xdg_positioner_set_offset(positioner, popup.offset_x, popup.offset_y);
        popup_ = xdg_surface_get_popup(xdg_surface_, parent.xdg_surface_,
                                       positioner);
        xdg_positioner_destroy(positioner);
        if (popup_ == nullptr) {
            xdg_surface_destroy(xdg_surface_);
            xdg_surface_ = nullptr;
            throw std::runtime_error("libliui: failed to create xdg_popup");
        }
        xdg_popup_add_listener(popup_, &popup_listener, this);
        wl_surface_commit(surface_);
        while (!needs_ack_) {
            if (wl_display_dispatch(display_.display) < 0) {
                throw std::runtime_error(
                    "libliui: Wayland connection lost while creating popup");
            }
        }
    }

    Window::Window(Display &display, Callbacks cb, int width, int height,
                   const LayerDesc &layer)
    : Surface(display),
      cb_(std::move(cb)),
      width_(width),
      height_(height),
      normal_w_(width),
      normal_h_(height) {
        if (display_.layer_shell == nullptr) {
            throw std::runtime_error(
                "libliui: wlr-layer-shell is not available on this compositor");
        }
        if (width <= 0 || height <= 0) {
            throw std::invalid_argument(
                "libliui: layer window size must be positive");
        }
        wl_output *output = nullptr;
        if (!layer.output_name.empty()) {
            output = display_.find_output(layer.output_name);
            if (output == nullptr) {
                throw std::invalid_argument(
                    "libliui: layer window output is not known");
            }
        }
        const std::string name_space =
            layer.name_space.empty() ? std::string{"libliui"} : layer.name_space;
        layer_surface_ = zwlr_layer_shell_v1_get_layer_surface(
            display_.layer_shell, surface_, output, layer.layer,
            name_space.c_str());
        if (layer_surface_ == nullptr) {
            throw std::runtime_error("libliui: failed to create layer surface");
        }
        zwlr_layer_surface_v1_add_listener(layer_surface_,
                                           &layer_surface_listener_, this);
        csd_ = false;
        shadow_ = 0;
        margin_ = 0;
        if (layer.anchors != 0) {
            zwlr_layer_surface_v1_set_anchor(layer_surface_, layer.anchors);
        }
        zwlr_layer_surface_v1_set_margin(
            layer_surface_, layer.margin_top, layer.margin_right,
            layer.margin_bottom, layer.margin_left);
        zwlr_layer_surface_v1_set_exclusive_zone(layer_surface_,
                                                 layer.exclusive_zone);
        zwlr_layer_surface_v1_set_keyboard_interactivity(
            layer_surface_, layer.keyboard_interactivity);
        zwlr_layer_surface_v1_set_size(layer_surface_,
                                       static_cast<std::uint32_t>(width),
                                       static_cast<std::uint32_t>(height));
        wl_surface_commit(surface_);
        while (!layer_configured_) {
            if (wl_display_dispatch(display_.display) < 0) {
                throw std::runtime_error(
                    "libliui: Wayland connection lost while creating layer window");
            }
        }
    }

    Window::~Window() {
        for (auto &pending : presentation_feedback_) {
            if (pending.feedback != nullptr) {
                wp_presentation_feedback_destroy(pending.feedback);
            }
        }
        presentation_feedback_.clear();
        if (layer_surface_ != nullptr) {
            zwlr_layer_surface_v1_destroy(layer_surface_);
            layer_surface_ = nullptr;
        }
        clear_pointer_constraint();
        clear_pending_color();
        if (background_effect_ != nullptr) {
            ext_background_effect_surface_v1_destroy(background_effect_);
            background_effect_ = nullptr;
        }
        if (color_surface_ != nullptr) {
            wp_color_management_surface_v1_destroy(color_surface_);
            color_surface_ = nullptr;
        }
        if (pixel_icon_ != nullptr && display_.toplevel_icon != nullptr &&
            toplevel_ != nullptr) {
            xdg_toplevel_icon_manager_v1_set_icon(display_.toplevel_icon, toplevel_, nullptr);
        }
        release_pixel_icon();
        if (activation_token_) {
            xdg_activation_token_v1_destroy(activation_token_);
        }
        if (decoration_) {
            zxdg_toplevel_decoration_v1_destroy(decoration_);
        }
        if (toplevel_ != nullptr) {
            xdg_toplevel_destroy(toplevel_);
        }
        if (popup_ != nullptr) {
            xdg_popup_destroy(popup_);
        }
        if (xdg_surface_ != nullptr) {
            xdg_surface_destroy(xdg_surface_);
        }
    }

    void Window::set_title(const std::string &title) {
        if (toplevel_ == nullptr) return;
        xdg_toplevel_set_title(toplevel_, title.c_str());
    }

    void Window::set_app_id(const std::string &app_id) {
        if (toplevel_ == nullptr) return;
        xdg_toplevel_set_app_id(toplevel_, app_id.c_str());
    }

    bool Window::set_icon_name(const std::string &name) {
        if (display_.toplevel_icon == nullptr || toplevel_ == nullptr) {
            return false;
        }
        if (name.empty()) {
            xdg_toplevel_icon_manager_v1_set_icon(display_.toplevel_icon, toplevel_, nullptr);
            release_pixel_icon();
            return true;
        }
        xdg_toplevel_icon_v1 *icon =
            xdg_toplevel_icon_manager_v1_create_icon(display_.toplevel_icon);
        xdg_toplevel_icon_v1_set_name(icon, name.c_str());
        xdg_toplevel_icon_manager_v1_set_icon(display_.toplevel_icon, toplevel_, icon);
        xdg_toplevel_icon_v1_destroy(icon);
        release_pixel_icon();
        return true;
    }

    bool Window::set_icon_pixels(std::uint32_t width, std::uint32_t height,
                                 const std::uint32_t *pixels) {
        if (display_.toplevel_icon == nullptr || display_.shm == nullptr ||
            toplevel_ == nullptr || pixels == nullptr ||
            width == 0 || width != height || width > 4096) {
            return false;
        }
        const std::size_t bytes = static_cast<std::size_t>(width) * height * sizeof(std::uint32_t);
        const int fd = memfd_create("libliui-icon", MFD_CLOEXEC);
        if (fd < 0) {
            return false;
        }
        if (ftruncate(fd, static_cast<off_t>(bytes)) != 0) {
            close(fd);
            return false;
        }
        void *mapping = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (mapping == MAP_FAILED) {
            close(fd);
            return false;
        }
        std::memcpy(mapping, pixels, bytes);
        wl_shm_pool *pool =
            wl_shm_create_pool(display_.shm, fd, static_cast<std::int32_t>(bytes));
        wl_buffer *buffer = nullptr;
        if (pool != nullptr) {
            buffer = wl_shm_pool_create_buffer(pool, 0, static_cast<std::int32_t>(width),
                                               static_cast<std::int32_t>(height),
                                               static_cast<std::int32_t>(width * 4),
                                               WL_SHM_FORMAT_ARGB8888);
            wl_shm_pool_destroy(pool);
        }
        munmap(mapping, bytes);
        close(fd);
        if (buffer == nullptr) {
            return false;
        }
        xdg_toplevel_icon_v1 *icon =
            xdg_toplevel_icon_manager_v1_create_icon(display_.toplevel_icon);
        if (icon == nullptr) {
            wl_buffer_destroy(buffer);
            return false;
        }
        xdg_toplevel_icon_v1_add_buffer(icon, buffer, 1);
        xdg_toplevel_icon_manager_v1_set_icon(display_.toplevel_icon, toplevel_, icon);
        release_pixel_icon();
        pixel_icon_ = icon;
        pixel_icon_buffer_ = buffer;
        return true;
    }

    bool Window::pointer_constraint_supported() const {
        return display_.pointer_constraints != nullptr &&
               display_.input != nullptr &&
               display_.input->pointer() != nullptr;
    }

    void Window::clear_pointer_constraint() {
        if (locked_pointer_) {
            zwp_locked_pointer_v1_destroy(locked_pointer_);
            locked_pointer_ = nullptr;
        }
        if (confined_pointer_) {
            zwp_confined_pointer_v1_destroy(confined_pointer_);
            confined_pointer_ = nullptr;
        }
    }

    bool Window::set_pointer_constraint(PointerConstraint mode) {
        if (mode == PointerConstraint::none) {
            clear_pointer_constraint();
            return true;
        }
        if (!pointer_constraint_supported()) {
            return false;
        }
        clear_pointer_constraint();
        wl_pointer *pointer = display_.input->pointer();
        if (mode == PointerConstraint::locked) {
            locked_pointer_ = zwp_pointer_constraints_v1_lock_pointer(
                display_.pointer_constraints, surface(), pointer, nullptr,
                ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
            if (locked_pointer_ == nullptr) {
                return false;
            }
            zwp_locked_pointer_v1_add_listener(
                locked_pointer_, &locked_pointer_listener, this);
            return true;
        }
        confined_pointer_ = zwp_pointer_constraints_v1_confine_pointer(
            display_.pointer_constraints, surface(), pointer, nullptr,
            ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
        if (confined_pointer_ == nullptr) {
            return false;
        }
        zwp_confined_pointer_v1_add_listener(
            confined_pointer_, &confined_pointer_listener, this);
        return true;
    }

    bool Window::color_mode_supported(ColorMode mode) const {
        if (mode == ColorMode::default_mode) {
            return true;
        }
        if (mode == ColorMode::custom || mode == ColorMode::icc) {
            return false;
        }
        if (display_.color_manager == nullptr) {
            return false;
        }
        if (mode == ColorMode::display_p3) {
            return (display_.color_features &
                    (1u << WP_COLOR_MANAGER_V1_FEATURE_PARAMETRIC)) != 0 &&
                   (display_.color_primaries &
                    (1u << WP_COLOR_MANAGER_V1_PRIMARIES_DISPLAY_P3)) != 0 &&
                   (display_.color_transfers &
                    (1u << WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_GAMMA22)) != 0;
        }
        const uint32_t feature =
            mode == ColorMode::scrgb_linear
                ? WP_COLOR_MANAGER_V1_FEATURE_WINDOWS_SCRGB
                : WP_COLOR_MANAGER_V1_FEATURE_WINDOWS_BT2100;
        return (display_.color_features & (1u << feature)) != 0;
    }

    bool Window::color_description_supported(
        const ColorDescription &description) const {
        if (display_.color_manager == nullptr ||
            (display_.color_features &
             (1u << WP_COLOR_MANAGER_V1_FEATURE_PARAMETRIC)) == 0 ||
            description.primaries >= 32u || description.transfer >= 32u ||
            description.primaries == 0 || description.transfer == 0) {
            return false;
        }
        if ((display_.color_primaries &
             (1u << description.primaries)) == 0 ||
            (display_.color_transfers &
             (1u << description.transfer)) == 0) {
            return false;
        }
        if (description.has_luminances &&
            (display_.color_features &
             (1u << WP_COLOR_MANAGER_V1_FEATURE_SET_LUMINANCES)) == 0) {
            return false;
        }
        return true;
    }

    bool Window::color_icc_supported() const {
        return display_.color_manager != nullptr &&
               (display_.color_features &
                (1u << WP_COLOR_MANAGER_V1_FEATURE_ICC_V2_V4)) != 0;
    }

    void Window::clear_pending_color() {
        if (pending_color_description_ != nullptr) {
            wp_image_description_v1_destroy(pending_color_description_);
            pending_color_description_ = nullptr;
        }
    }

    bool Window::set_color_mode(ColorMode mode) {
        clear_pending_color();
        if (mode == ColorMode::default_mode) {
            if (color_surface_ != nullptr) {
                wp_color_management_surface_v1_unset_image_description(
                    color_surface_);
            }
            color_mode_ = mode;
            if (cb_.color) {
                cb_.color(ColorEvent{.mode = mode, .applied = true, .cause = 0});
            }
            return true;
        }
        if (!color_mode_supported(mode)) {
            return false;
        }
        if (color_surface_ == nullptr) {
            color_surface_ = wp_color_manager_v1_get_surface(
                display_.color_manager, surface());
            if (color_surface_ == nullptr) {
                return false;
            }
        }
        wp_image_description_v1 *description = nullptr;
        if (mode == ColorMode::display_p3) {
            wp_image_description_creator_params_v1 *creator =
                wp_color_manager_v1_create_parametric_creator(
                    display_.color_manager);
            if (creator == nullptr) {
                return false;
            }
            wp_image_description_creator_params_v1_set_primaries_named(
                creator, WP_COLOR_MANAGER_V1_PRIMARIES_DISPLAY_P3);
            wp_image_description_creator_params_v1_set_tf_named(
                creator, WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_GAMMA22);
            description = wp_image_description_creator_params_v1_create(creator);
        } else {
            description =
                mode == ColorMode::scrgb_linear
                    ? wp_color_manager_v1_create_windows_scrgb(
                          display_.color_manager)
                    : wp_color_manager_v1_create_windows_bt2100(
                          display_.color_manager);
        }
        if (description == nullptr) {
            return false;
        }
        pending_color_description_ = description;
        pending_color_mode_ = mode;
        wp_image_description_v1_add_listener(description,
                                             &color_image_listener_, this);
        return true;
    }

    bool Window::set_color_description(
        const ColorDescription &description) {
        clear_pending_color();
        if (!color_description_supported(description)) {
            return false;
        }
        if (color_surface_ == nullptr) {
            color_surface_ = wp_color_manager_v1_get_surface(
                display_.color_manager, surface());
            if (color_surface_ == nullptr) {
                return false;
            }
        }
        wp_image_description_creator_params_v1 *creator =
            wp_color_manager_v1_create_parametric_creator(
                display_.color_manager);
        if (creator == nullptr) {
            return false;
        }
        wp_image_description_creator_params_v1_set_primaries_named(
            creator, description.primaries);
        wp_image_description_creator_params_v1_set_tf_named(
            creator, description.transfer);
        if (description.has_luminances) {
            wp_image_description_creator_params_v1_set_luminances(
                creator, description.min_luminance_x10000,
                description.max_luminance,
                description.reference_luminance);
        }
        wp_image_description_v1 *image_description =
            wp_image_description_creator_params_v1_create(creator);
        if (image_description == nullptr) {
            return false;
        }
        pending_color_description_ = image_description;
        pending_color_mode_ = ColorMode::custom;
        wp_image_description_v1_add_listener(image_description,
                                             &color_image_listener_, this);
        return true;
    }

    bool Window::set_color_icc(const uint8_t *data, size_t length) {
        constexpr size_t max_icc_size = 32u * 1024u * 1024u;
        if (data == nullptr || length == 0 || length > max_icc_size) {
            return false;
        }
        clear_pending_color();
        if (!color_icc_supported()) {
            return false;
        }
        if (color_surface_ == nullptr) {
            color_surface_ = wp_color_manager_v1_get_surface(
                display_.color_manager, surface());
            if (color_surface_ == nullptr) {
                return false;
            }
        }
        const int fd = memfd_create("libliui-icc", MFD_CLOEXEC);
        if (fd < 0) {
            return false;
        }
        size_t written = 0;
        while (written < length) {
            const ssize_t count =
                write(fd, data + written, length - written);
            if (count < 0) {
                if (errno == EINTR) {
                    continue;
                }
                close(fd);
                return false;
            }
            if (count == 0) {
                close(fd);
                return false;
            }
            written += static_cast<size_t>(count);
        }
        if (lseek(fd, 0, SEEK_SET) < 0) {
            close(fd);
            return false;
        }
        wp_image_description_creator_icc_v1 *creator =
            wp_color_manager_v1_create_icc_creator(
                display_.color_manager);
        if (creator == nullptr) {
            close(fd);
            return false;
        }
        wp_image_description_creator_icc_v1_set_icc_file(
            creator, fd, 0, static_cast<uint32_t>(length));
        wp_image_description_v1 *description =
            wp_image_description_creator_icc_v1_create(creator);
        close(fd);
        if (description == nullptr) {
            return false;
        }
        pending_color_description_ = description;
        pending_color_mode_ = ColorMode::icc;
        wp_image_description_v1_add_listener(description,
                                             &color_image_listener_, this);
        return true;
    }

    void Window::on_color_ready(wp_image_description_v1 *description) {
        if (description != pending_color_description_) {
            return;
        }
        const ColorMode mode = pending_color_mode_;
        wp_color_management_surface_v1_set_image_description(
            color_surface_, description,
            WP_COLOR_MANAGER_V1_RENDER_INTENT_PERCEPTUAL);
        color_mode_ = mode;
        pending_color_description_ = nullptr;
        wp_image_description_v1_destroy(description);
        if (cb_.color) {
            cb_.color(ColorEvent{.mode = mode, .applied = true, .cause = 0});
        }
    }

    void Window::on_color_failed(wp_image_description_v1 *description,
                                 uint32_t cause) {
        if (description != pending_color_description_) {
            return;
        }
        const ColorMode mode = pending_color_mode_;
        pending_color_description_ = nullptr;
        wp_image_description_v1_destroy(description);
        if (cb_.color) {
            cb_.color(ColorEvent{.mode = mode, .applied = false, .cause = cause});
        }
    }

    void Window::release_pixel_icon() {
        if (pixel_icon_ != nullptr) {
            xdg_toplevel_icon_v1_destroy(pixel_icon_);
            pixel_icon_ = nullptr;
        }
        if (pixel_icon_buffer_ != nullptr) {
            wl_buffer_destroy(pixel_icon_buffer_);
            pixel_icon_buffer_ = nullptr;
        }
    }

    bool Window::activation_supported() const {
        return display_.activation != nullptr;
    }

    bool Window::icon_pixels_supported() const {
        return display_.toplevel_icon != nullptr && display_.shm != nullptr;
    }

    bool Window::set_decoration_mode(bool client_side) {
        if (decoration_ == nullptr) {
            return false;
        }
        zxdg_toplevel_decoration_v1_set_mode(
            decoration_, client_side ? ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE
                                     : ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
        return true;
    }

    void Window::set_min_size(int width, int height) {
        if (toplevel_ != nullptr) {
            xdg_toplevel_set_min_size(toplevel_, std::max(0, width), std::max(0, height));
        }
    }

    void Window::set_shadow(int margin, int resize_border) {
        if (layer_surface_ != nullptr) {
            return;
        }
        shadow_ = margin, resize_border_ = resize_border;
        update_margin();
    }

    void Window::set_size(int width, int height) {
        if (layer_surface_ != nullptr) {
            // Keep width_/height_ at the last configured size until the
            // compositor's layer configure arrives; never commit a buffer of
            // an unconfigured size.
            normal_w_ = width;
            normal_h_ = height;
            zwlr_layer_surface_v1_set_size(layer_surface_,
                                           static_cast<std::uint32_t>(width),
                                           static_cast<std::uint32_t>(height));
            wl_surface_commit(surface_);
            return;
        }
        width_ = normal_w_ = width, height_ = normal_h_ = height, geometry_dirty_ = true;
    }

    void Window::set_background_blur(bool enabled) {
        background_blur_requested_ = enabled;
    }

    void Window::set_background_blur_radius(float radius) {
        background_blur_radius_ = radius;
    }

    int Window::background_blur_applied_radius() const noexcept {
        return background_blur_radius_applied_;
    }

    namespace {
        // Approximate a rounded content rectangle with a union of horizontal
        // strips: one row per pixel for the top and bottom radius bands plus
        // the full-width middle, i.e. 2*r+1 rectangles. The corners are
        // symmetric so each strip spans both left and right insets.
        void add_blur_region_rects(wl_region *region, int x, int y,
                                   int width, int height, int radius) {
            if (radius <= 0) {
                wl_region_add(region, x, y, width, height);
                return;
            }
            const int r = std::min({radius, width / 2, height / 2});
            if (r <= 0) {
                wl_region_add(region, x, y, width, height);
                return;
            }
            const auto row_inset = [r](int row) {
                const double dy = static_cast<double>(r) -
                                  (static_cast<double>(row) + 0.5);
                const double inside = std::sqrt(std::max(
                    0.0, static_cast<double>(r) * r - dy * dy));
                return std::min(
                    r, static_cast<int>(std::ceil(
                           static_cast<double>(r) - inside)));
            };
            for (int row = 0; row < r; ++row) {
                const int inset = row_inset(row);
                const int strip_width = width - 2 * inset;
                if (strip_width <= 0) {
                    continue;
                }
                wl_region_add(region, x + inset, y + row, strip_width, 1);
                wl_region_add(region, x + inset, y + height - 1 - row,
                              strip_width, 1);
            }
            if (height > 2 * r) {
                wl_region_add(region, x, y + r, width, height - 2 * r);
            }
        }
    } // namespace

    bool Window::background_blur_active() const {
        return background_blur_requested_ &&
               display_.background_blur_available();
    }

    void Window::ensure_background_effect() {
        if (background_effect_ == nullptr &&
            display_.background_effect != nullptr) {
            background_effect_ =
                ext_background_effect_manager_v1_get_background_effect(
                    display_.background_effect, surface_);
        }
    }

    void Window::update_background_blur() {
        ensure_background_effect();
        if (background_effect_ == nullptr) {
            return;
        }
        const bool capability_changed =
            background_blur_capability_seq_ !=
            display_.background_effect_capability_seq;
        if (capability_changed) {
            background_blur_capability_seq_ =
                display_.background_effect_capability_seq;
        }
        const bool should_apply =
            background_blur_requested_ &&
            display_.background_blur_available();
        const int x = margin_, y = margin_;
        const int width = width_, height = height_;
        const int max_radius = std::min(width, height) / 2;
        const int radius = std::clamp(
            static_cast<int>(std::lround(
                std::max(0.0f, background_blur_radius_))),
            0, max_radius);
        const bool geometry_changed =
            x != background_blur_x_ || y != background_blur_y_ ||
            width != background_blur_w_ || height != background_blur_h_ ||
            radius != background_blur_radius_applied_;
        if (should_apply) {
            if ((!background_blur_applied_ || capability_changed ||
                 geometry_changed) &&
                width > 0 && height > 0) {
                wl_region *region =
                    wl_compositor_create_region(display_.compositor);
                if (region != nullptr) {
                    add_blur_region_rects(region, x, y, width, height,
                                          radius);
                    ext_background_effect_surface_v1_set_blur_region(
                        background_effect_, region);
                    wl_region_destroy(region);
                    background_blur_applied_ = true;
                    background_blur_x_ = x;
                    background_blur_y_ = y;
                    background_blur_w_ = width;
                    background_blur_h_ = height;
                    background_blur_radius_applied_ = radius;
                }
            }
        } else if (background_blur_applied_ || capability_changed) {
            ext_background_effect_surface_v1_set_blur_region(
                background_effect_, nullptr);
            background_blur_applied_ = false;
            background_blur_x_ = background_blur_y_ = 0;
            background_blur_w_ = background_blur_h_ = 0;
            background_blur_radius_applied_ = 0;
        }
    }

    void Window::activate(const std::string &token, wl_surface *source) {
        if (!display_.activation) {
            return;
        }
        if (activation_token_) {
            xdg_activation_token_v1_destroy(activation_token_);
            activation_token_ = nullptr;
        }
        if (!token.empty()) {
            return xdg_activation_v1_activate(display_.activation, token.c_str(), surface_);
        }
        static const xdg_activation_token_v1_listener listener{
            .done =
                [](void *d, xdg_activation_token_v1 *t, const char *token) {
                    Window *w = self(d);
                    if (w->activation_token_ == t) {
                        w->activation_token_ = nullptr;
                    }
                    xdg_activation_v1_activate(w->display_.activation, token, w->surface_);
                    xdg_activation_token_v1_destroy(t);
                },
        };
        activation_token_ = xdg_activation_v1_get_activation_token(display_.activation);
        xdg_activation_token_v1_add_listener(activation_token_, &listener, this);
        xdg_activation_token_v1_set_serial(activation_token_, display_.input->serial(), display_.seat);
        xdg_activation_token_v1_set_surface(activation_token_, source ? source : surface_);
        xdg_activation_token_v1_commit(activation_token_);
    }

    void Window::move() {
        if (toplevel_ != nullptr) {
            xdg_toplevel_move(toplevel_, display_.seat, display_.input->serial());
        }
    }
    void Window::resize(uint32_t edges) {
        if (toplevel_ != nullptr) {
            xdg_toplevel_resize(toplevel_, display_.seat, display_.input->serial(), edges);
        }
    }
    void Window::show_menu(int x, int y) {
        if (toplevel_ != nullptr) {
            xdg_toplevel_show_window_menu(toplevel_, display_.seat, display_.input->serial(), x - margin_, y - margin_);
        }
    }
    void Window::minimize() {
        if (toplevel_ != nullptr) {
            xdg_toplevel_set_minimized(toplevel_);
        }
    }
    void Window::toggle_maximize() {
        if (toplevel_ == nullptr) {
            return;
        }
        if (maximized_) {
            xdg_toplevel_unset_maximized(toplevel_);
        } else {
            xdg_toplevel_set_maximized(toplevel_);
        }
    }
    void Window::set_fullscreen(bool on) {
        if (toplevel_ == nullptr) {
            return;
        }
        if (on) {
            xdg_toplevel_set_fullscreen(toplevel_, nullptr);
        } else {
            xdg_toplevel_unset_fullscreen(toplevel_);
        }
    }

    void Window::toplevel_configure(int w, int h, wl_array *states) {
        pending_w_ = w, pending_h_ = h;
        pending_max_ = pending_full_ = pending_act_ = pending_tiled_ = false;
        for (uint32_t state : std::span{static_cast<const uint32_t *>(states->data), states->size / sizeof(uint32_t)}) {
            switch (state) {
                case XDG_TOPLEVEL_STATE_MAXIMIZED:
                    pending_max_ = true;
                    break;
                case XDG_TOPLEVEL_STATE_FULLSCREEN:
                    pending_full_ = true;
                    break;
                case XDG_TOPLEVEL_STATE_ACTIVATED:
                    pending_act_ = true;
                    break;
                case XDG_TOPLEVEL_STATE_TILED_LEFT:
                case XDG_TOPLEVEL_STATE_TILED_RIGHT:
                case XDG_TOPLEVEL_STATE_TILED_TOP:
                case XDG_TOPLEVEL_STATE_TILED_BOTTOM:
                    pending_tiled_ = true;
                    break;
            }
        }
    }

    // The work area; only the initial size has to fit inside it.
    void Window::configure_bounds(int w, int h) {
        if (!configured_ && w > 0 && h > 0) {
            width_ = normal_w_ = std::min(width_, w), height_ = normal_h_ = std::min(height_, h);
        }
    }

    void Window::decoration_configure(uint32_t mode) {
        const bool client_side = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
        if (csd_ == client_side) {
            return;
        }
        csd_ = client_side;
        update_margin();
        if (cb_.configure) {
            cb_.configure(std::nullopt);
        }
    }

    void Window::popup_configure(int x, int y, int w, int h) {
        popup_x_ = x;
        popup_y_ = y;
        if (w > 0) pending_w_ = w;
        if (h > 0) pending_h_ = h;
    }

    void Window::layer_configure(uint32_t serial, uint32_t w, uint32_t h) {
        if (layer_surface_ == nullptr) {
            return;
        }
        // wlr-layer-shell asks for ack_configure before the next surface commit.
        zwlr_layer_surface_v1_ack_configure(layer_surface_, serial);
        layer_configured_ = true;
        configured_ = true;
        needs_ack_ = false;
        if (w != 0) normal_w_ = static_cast<int>(w);
        if (h != 0) normal_h_ = static_cast<int>(h);
        if (normal_w_ > 0 && normal_h_ > 0) {
            width_ = normal_w_;
            height_ = normal_h_;
        }
        pending_w_ = 0, pending_h_ = 0;
        maximized_ = fullscreen_ = activated_ = tiled_ = false;
        update_margin();
        geometry_dirty_ = true;
        if (cb_.configure) {
            cb_.configure(std::nullopt);
        }
    }

    void Window::surface_configure(uint32_t serial) {
        const bool normal = !pending_max_ && !pending_full_ && !pending_tiled_;
        width_ = pending_w_ > 0 ? pending_w_ : normal ? normal_w_ : width_;
        height_ = pending_h_ > 0 ? pending_h_ : normal ? normal_h_ : height_;
        if (normal) {
            normal_w_ = width_, normal_h_ = height_;
        }
        maximized_ = pending_max_, fullscreen_ = pending_full_, activated_ = pending_act_, tiled_ = pending_tiled_;
        ack_serial_ = serial;
        needs_ack_ = configured_ = true;
        update_margin();
        geometry_dirty_ = true;
        if (cb_.configure) {
            cb_.configure(fullscreen_);
        }
    }

    void Window::on_scale_changed() {
        geometry_dirty_ = true;
        if (cb_.configure) {
            cb_.configure(std::nullopt);
        }
    }

    void Window::update_margin() {
        if (layer_surface_ != nullptr) {
            if (margin_ != 0) {
                margin_ = 0;
                geometry_dirty_ = true;
            }
            return;
        }
        int m = csd_ && !maximized_ && !fullscreen_ && !tiled_ ? shadow_ : 0;
        if (m != margin_) {
            margin_ = m, geometry_dirty_ = true;
        }
    }

    void Window::on_frame_done() {
        if (cb_.frame) {
            cb_.frame();
        }
    }

    void Window::prepare_present() {
        if (layer_surface_ != nullptr) {
            if (geometry_dirty_) {
                geometry_dirty_ = false;
                set_viewport(surface_width(), surface_height());
                set_input_region(0, 0, width_, height_);
            }
            update_background_blur();
            request_presentation_feedback();
            request_frame();
            return;
        }
        if (needs_ack_) {
            xdg_surface_ack_configure(xdg_surface_, ack_serial_);
            needs_ack_ = false;
        }
        if (geometry_dirty_) {
            geometry_dirty_ = false;
            xdg_surface_set_window_geometry(xdg_surface_, margin_, margin_, width_, height_);
            set_viewport(surface_width(), surface_height());
            int b = margin_ ? resize_border_ : 0;
            set_input_region(margin_ - b, margin_ - b, width_ + 2 * b, height_ + 2 * b);
        }
        update_background_blur();
        request_presentation_feedback();
        request_frame();
    }

    void Window::request_presentation_feedback() {
        if (display_.presentation == nullptr) {
            return;
        }
        auto *feedback = wp_presentation_feedback(
            display_.presentation, surface_);
        if (feedback == nullptr) {
            return;
        }
        static const wp_presentation_feedback_listener listener{
            .sync_output =
                [](void *, struct wp_presentation_feedback *, wl_output *) {},
            .presented =
                [](void *data, struct wp_presentation_feedback *feedback,
                   uint32_t tv_sec_hi, uint32_t tv_sec_lo,
                   uint32_t tv_nsec, uint32_t, uint32_t, uint32_t,
                   uint32_t) {
                    static_cast<Window *>(data)
                        ->on_presentation_presented(
                            feedback, tv_sec_hi, tv_sec_lo, tv_nsec);
                },
            .discarded =
                [](void *data, struct wp_presentation_feedback *feedback) {
                    static_cast<Window *>(data)
                        ->on_presentation_discarded(feedback);
                },
        };
        timespec now{};
        double submitted_ms = -1.0;
        if (clock_gettime(display_.presentation_clock_id, &now) == 0) {
            submitted_ms =
                static_cast<double>(now.tv_sec) * 1000.0 +
                static_cast<double>(now.tv_nsec) / 1000000.0;
        }
        wp_presentation_feedback_add_listener(feedback, &listener, this);
        try {
            presentation_feedback_.push_back({feedback, submitted_ms});
        } catch (...) {
            wp_presentation_feedback_destroy(feedback);
            throw;
        }
    }

    void Window::on_presentation_presented(
        struct wp_presentation_feedback *feedback, uint32_t tv_sec_hi,
        uint32_t tv_sec_lo, uint32_t tv_nsec) {
        const std::uint64_t seconds =
            (static_cast<std::uint64_t>(tv_sec_hi) << 32) | tv_sec_lo;
        const double presented_ms =
            static_cast<double>(seconds) * 1000.0 +
            static_cast<double>(tv_nsec) / 1000000.0;
        for (auto it = presentation_feedback_.begin();
             it != presentation_feedback_.end(); ++it) {
            if (it->feedback == feedback) {
                if (it->submitted_ms >= 0.0) {
                    last_present_latency_ms_ =
                        presented_ms - it->submitted_ms;
                }
                presentation_feedback_.erase(it);
                break;
            }
        }
        wp_presentation_feedback_destroy(feedback);
    }

    void Window::on_presentation_discarded(
        struct wp_presentation_feedback *feedback) {
        for (auto it = presentation_feedback_.begin();
             it != presentation_feedback_.end(); ++it) {
            if (it->feedback == feedback) {
                presentation_feedback_.erase(it);
                break;
            }
        }
        wp_presentation_feedback_destroy(feedback);
    }

} // namespace libliui::wl
