// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <string>
#include <vector>

#include "wl/surface.hpp"

namespace libliui::wl {

    // xdg_toplevel with optional client-side decorations. The surface is larger than the window geometry by a
    // shadow margin on each side; the margin disappears when maximized, tiled or fullscreen.
    class Window : public Surface {
    public:
        enum class ColorMode : uint32_t {
            default_mode = 0,
            scrgb_linear = 1,
            bt2100_pq = 2,
            display_p3 = 3,
            custom = 4,
            icc = 5,
        };
        struct ColorDescription {
            uint32_t primaries = 0;
            uint32_t transfer = 0;
            bool has_luminances = false;
            uint32_t min_luminance_x10000 = 0;
            uint32_t max_luminance = 0;
            uint32_t reference_luminance = 0;
        };
        struct ColorEvent {
            ColorMode mode = ColorMode::default_mode;
            bool applied = false;
            uint32_t cause = 0;
        };

        struct PopupDesc {
            int anchor_x = 0;
            int anchor_y = 0;
            int anchor_width = 0;
            int anchor_height = 0;
            int offset_x = 0;
            int offset_y = 0;
            std::uint32_t adjustment = 0;
        };

        struct LayerDesc {
            std::uint32_t layer = 2;
            std::uint32_t anchors = 0;
            int margin_top = 0, margin_right = 0, margin_bottom = 0, margin_left = 0;
            int exclusive_zone = 0;
            std::uint32_t keyboard_interactivity = 0;
            std::string name_space;
            std::string output_name;
        };

        struct Callbacks {
            std::move_only_function<void(std::optional<bool> fullscreen)> configure; // compositor state, or nullopt for a scale change
            std::move_only_function<void()> close;
            std::move_only_function<void()> frame; // the compositor is ready for the next frame
            std::move_only_function<void(const PointerEvent &)> pointer;
            std::move_only_function<void(const KeyEvent &)> key;
            std::move_only_function<void(bool)> focus;
            std::move_only_function<void(const TextInputEvent &)> text_input;
            std::move_only_function<void(std::string_view)>
                text_input_language;
            std::move_only_function<void(const TouchEvent &)> touch;
            std::move_only_function<void(const TabletEvent &)> tablet;
            std::move_only_function<void(const TabletPadEvent &)> tablet_pad;
            std::move_only_function<void(const DragEvent &)> drag;
            std::move_only_function<void(const DragSourceEvent &)>
                drag_source;
            std::move_only_function<void(const PointerConstraintEvent &)>
                pointer_constraint;
            std::move_only_function<void(const ColorEvent &)> color;
            bool accepts_drop = false;
        };

        Window(Display &display, Callbacks cb, int width, int height);
        Window(Display &display, Callbacks cb, int width, int height,
               Window &parent, const PopupDesc &popup);
        Window(Display &display, Callbacks cb, int width, int height,
               const LayerDesc &layer);
        ~Window() override;

        bool is_popup() const { return popup_ != nullptr; }
        bool is_layer() const { return layer_surface_ != nullptr; }
        std::pair<int, int> popup_position() const {
            return {popup_x_, popup_y_};
        }

        int width() const {
            return width_;
        }
        int height() const {
            return height_;
        }
        std::pair<int, int> normal_size() const {
            return {normal_w_, normal_h_};
        }
        // Synthetic input hooks used by Agency hosts; they call the same
        // window callbacks as compositor input without touching Wayland state.
        void inject_pointer(const PointerEvent &event) {
            if (cb_.pointer) {
                cb_.pointer(event);
            }
        }
        void inject_key(const KeyEvent &event) {
            if (cb_.key) {
                cb_.key(event);
            }
        }
        void inject_text_input(const TextInputEvent &event) {
            if (cb_.text_input) {
                cb_.text_input(event);
            }
        }
        void inject_touch(const TouchEvent &event) {
            if (cb_.touch) {
                cb_.touch(event);
            }
        }
        int margin() const {
            return margin_;
        }
        int surface_width() const {
            return width_ + 2 * margin_;
        }
        int surface_height() const {
            return height_ + 2 * margin_;
        }
        uint32_t buffer_width() const {
            return buffer_px(surface_width());
        }
        uint32_t buffer_height() const {
            return buffer_px(surface_height());
        }
        bool client_side() const {
            return csd_;
        }
        bool maximized() const {
            return maximized_;
        }
        bool fullscreen() const {
            return fullscreen_;
        }
        bool activated() const {
            return activated_;
        }
        bool tiled() const {
            return tiled_;
        }
        // A configure arrived that the next presented frame must acknowledge.
        bool configure_pending() const {
            return needs_ack_ || geometry_dirty_;
        }

        void set_title(const std::string &title);
        // Application id advertised through xdg_toplevel.set_app_id; may be
        // changed after mapping (reverse-DNS desktop-entry id recommended).
        void set_app_id(const std::string &app_id);
        // Assigns a toplevel icon by XDG icon-theme name (empty clears it).
        // Returns false when the compositor lacks xdg_toplevel_icon_manager_v1.
        bool set_icon_name(const std::string &name);
        // Sets a square, premultiplied ARGB8888 pixel icon. Returns false when
        // the icon manager or wl_shm is unavailable or the size is invalid.
        bool set_icon_pixels(std::uint32_t width, std::uint32_t height,
                             const std::uint32_t *pixels);
        bool pointer_constraint_supported() const;
        // Requests a persistent pointer lock/confine or clears it. The
        // compositor may activate it later; state changes arrive through the
        // pointer_constraint callback.
        bool set_pointer_constraint(PointerConstraint mode);
        bool color_mode_supported(ColorMode mode) const;
        bool color_description_supported(const ColorDescription &description) const;
        bool color_icc_supported() const;
        ColorMode color_mode() const {
            return color_mode_;
        }
        // Requests HDR content encoding; image description creation is
        // asynchronous and reports through the color callback.
        bool set_color_mode(ColorMode mode);
        bool set_color_description(const ColorDescription &description);
        bool set_color_icc(const uint8_t *data, size_t length);
        bool icon_pixels_supported() const;
        // Requests client-side or server-side decorations; false when the
        // compositor did not advertise xdg-decoration.
        bool set_decoration_mode(bool client_side);
        // Effective decoration mode from the last xdg-decoration configure.
        bool client_side_decorations() const {
            return csd_;
        }
        // Whether the compositor advertised xdg_activation_v1.
        bool activation_supported() const;
        // Minimum content size (logical px); zero on both axes removes the constraint.
        void set_min_size(int width, int height);
        // Shadow margin and the band outside the geometry that still resizes (logical px); only used with CSD.
        void set_shadow(int margin, int resize_border);
        // Requests compositor background blur behind the window content via
        // ext-background-effect-v1. The blur region is the window content
        // (excluding CSD shadow margins) and follows geometry changes. It is
        // applied only while the compositor advertises blur; otherwise it
        // degrades silently to plain transparency.
        void set_background_blur(bool enabled);
        bool background_blur_active() const;
        // Corner radius (logical px) used to build the blur region: rounded
        // corners are approximated by a union of rectangles; 0 = full rect.
        void set_background_blur_radius(float radius);
        int background_blur_applied_radius() const noexcept;

        void move();
        void resize(uint32_t xdg_edges);
        // Takes another size, as a floating window may; the compositor follows the next commit (scripted runs).
        void set_size(int width, int height);
        void show_menu(int x, int y);
        void minimize();
        void toggle_maximize();
        void set_fullscreen(bool on);
        // Asks to be focused. A launcher's token is honoured; without one, requests a token from source (default: this
        // window's surface) using the latest input serial.
        void activate(const std::string &token, wl_surface *source = nullptr);

        // Must run right before the frame is presented (the present commits the surface).
        void prepare_present();
        // Internal diagnostic: time from presentation feedback request to the
        // compositor's presented event. Empty when wp_presentation is absent
        // or no feedback has been delivered yet.
        std::optional<double> last_present_latency_ms() const {
            return last_present_latency_ms_;
        }

        void on_pointer(const PointerEvent &e) override {
            cb_.pointer(e);
        }
        void on_pointer_constraint(const PointerConstraintEvent &e) override {
            if (cb_.pointer_constraint) {
                cb_.pointer_constraint(e);
            }
        }
        void on_touch(const TouchEvent &e) override {
            if (cb_.touch) {
                cb_.touch(e);
            }
        }
        void on_tablet(const TabletEvent &e) override {
            if (cb_.tablet) {
                cb_.tablet(e);
            }
        }
        void on_tablet_pad(const TabletPadEvent &e) override {
            if (cb_.tablet_pad) {
                cb_.tablet_pad(e);
            }
        }
        bool accepts_drop() const override {
            return cb_.accepts_drop;
        }
        void on_drag(const DragEvent &e) override {
            if (cb_.drag) {
                cb_.drag(e);
            }
        }
        void on_drag_source(const DragSourceEvent &e) override {
            if (cb_.drag_source) {
                cb_.drag_source(e);
            }
        }
        void on_key(const KeyEvent &e) override {
            cb_.key(e);
        }
        void on_keyboard_focus(bool f) override {
            cb_.focus(f);
        }
        void on_text_input(const TextInputEvent &e) override {
            cb_.text_input(e);
        }
        void on_text_input_language(std::string_view language) override {
            if (cb_.text_input_language) {
                cb_.text_input_language(language);
            }
        }

        // Listener plumbing.
        void toplevel_configure(int w, int h, wl_array *states);
        void popup_configure(int x, int y, int w, int h);
        void layer_configure(uint32_t serial, uint32_t w, uint32_t h);
        void surface_configure(uint32_t serial);
        void configure_bounds(int w, int h);
        void decoration_configure(uint32_t mode);
        void release_pixel_icon();
        void close_requested() {
            cb_.close();
        }

    private:
        struct PendingPresentation {
            struct wp_presentation_feedback *feedback = nullptr;
            double submitted_ms = -1.0;
        };
        void request_presentation_feedback();
        void on_presentation_presented(
            struct wp_presentation_feedback *feedback, uint32_t tv_sec_hi,
            uint32_t tv_sec_lo, uint32_t tv_nsec);
        void on_presentation_discarded(
            struct wp_presentation_feedback *feedback);
        void on_scale_changed() override;
        void on_frame_done() override;
        void update_margin();
        void ensure_background_effect();
        void update_background_blur();
        void clear_pointer_constraint();
        void clear_pending_color();
        void on_color_ready(wp_image_description_v1 *description);
        void on_color_failed(wp_image_description_v1 *description,
                             uint32_t cause);
        static const wp_image_description_v1_listener color_image_listener_;

        Callbacks cb_;
        xdg_surface *xdg_surface_ = nullptr;
        xdg_toplevel *toplevel_ = nullptr;
        xdg_popup *popup_ = nullptr;
        zwlr_layer_surface_v1 *layer_surface_ = nullptr;
        bool layer_configured_ = false;
        int popup_x_ = 0, popup_y_ = 0;
        zxdg_toplevel_decoration_v1 *decoration_ = nullptr;
        xdg_activation_token_v1 *activation_token_ = nullptr;
        xdg_toplevel_icon_v1 *pixel_icon_ = nullptr;
        wl_buffer *pixel_icon_buffer_ = nullptr;
        zwp_locked_pointer_v1 *locked_pointer_ = nullptr;
        zwp_confined_pointer_v1 *confined_pointer_ = nullptr;
        wp_color_management_surface_v1 *color_surface_ = nullptr;
        ext_background_effect_surface_v1 *background_effect_ = nullptr;
        wp_image_description_v1 *pending_color_description_ = nullptr;
        std::vector<PendingPresentation> presentation_feedback_;
        std::optional<double> last_present_latency_ms_;
        ColorMode pending_color_mode_ = ColorMode::default_mode;
        ColorMode color_mode_ = ColorMode::default_mode;

        int width_, height_;
        int normal_w_, normal_h_;
        int pending_w_ = 0, pending_h_ = 0;
        bool pending_max_ = false, pending_full_ = false, pending_act_ = false, pending_tiled_ = false;
        bool maximized_ = false, fullscreen_ = false, activated_ = false, tiled_ = false;
        bool csd_ = true;
        int shadow_ = 0, resize_border_ = 0, margin_ = 0;
        bool background_blur_requested_ = false;
        bool background_blur_applied_ = false;
        std::uint64_t background_blur_capability_seq_ = 0;
        int background_blur_x_ = 0, background_blur_y_ = 0;
        int background_blur_w_ = 0, background_blur_h_ = 0;
        float background_blur_radius_ = 0.0f;
        int background_blur_radius_applied_ = 0;
        uint32_t ack_serial_ = 0;
        bool configured_ = false, needs_ack_ = false, geometry_dirty_ = true;
    };

} // namespace libliui::wl
