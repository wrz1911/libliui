// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <cstdint>
#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "wl/protocols.hpp"

namespace libliui {
    class Loop;
}

namespace libliui::wl {

    class Input;
    class Clipboard;

    struct OutputInfo {
        uint32_t global_name = 0;
        uint32_t version = 1;
        wl_output *output = nullptr;
        std::string name;
        std::string description;
        int32_t x = 0, y = 0;
        uint32_t mode_width = 0, mode_height = 0;
        uint32_t scale = 1;
        uint32_t transform = 0;

        bool swapped_axes() const {
            return transform == WL_OUTPUT_TRANSFORM_90 ||
                   transform == WL_OUTPUT_TRANSFORM_270 ||
                   transform == WL_OUTPUT_TRANSFORM_FLIPPED_90 ||
                   transform == WL_OUTPUT_TRANSFORM_FLIPPED_270;
        }
        uint32_t logical_width() const {
            const uint32_t px = swapped_axes() ? mode_height : mode_width;
            return scale ? px / scale : px;
        }
        uint32_t logical_height() const {
            const uint32_t py = swapped_axes() ? mode_width : mode_height;
            return scale ? py / scale : py;
        }
    };

    // Connection, globals and the seat. Integrates the display fd into the loop.
    class Display {
    public:
        explicit Display(Loop &loop);
        ~Display();
        Display(const Display &) = delete;
        Display &operator=(const Display &) = delete;

        const std::vector<OutputInfo> &outputs() const {
            return outputs_;
        }
        wl_output *find_output(std::string_view name) const;

        std::move_only_function<void()> on_outputs_changed;

        Loop &loop;
        wl_display *display = nullptr;
        wl_registry *registry = nullptr;
        wl_compositor *compositor = nullptr;
        wl_shm *shm = nullptr;
        xdg_wm_base *wm_base = nullptr;
        wl_seat *seat = nullptr;
        wp_viewporter *viewporter = nullptr;
        wp_fractional_scale_manager_v1 *fractional_scale = nullptr;
        wp_presentation *presentation = nullptr;
        int presentation_clock_id = CLOCK_MONOTONIC;
        wp_cursor_shape_manager_v1 *cursor_shape = nullptr;
        wp_color_manager_v1 *color_manager = nullptr;
        uint32_t color_features = 0;
        uint32_t color_primaries = 0;
        uint32_t color_transfers = 0;
        zxdg_decoration_manager_v1 *decoration = nullptr;
        zwp_text_input_manager_v3 *text_input = nullptr;
        xdg_activation_v1 *activation = nullptr;
        xdg_toplevel_icon_manager_v1 *toplevel_icon = nullptr;
        zwlr_layer_shell_v1 *layer_shell = nullptr;
        ext_background_effect_manager_v1 *background_effect = nullptr;
        uint32_t background_effect_capabilities = 0;
        uint64_t background_effect_capability_seq = 0;
        wl_data_device_manager *data_device_manager = nullptr;
        zwp_primary_selection_device_manager_v1 *primary_selection = nullptr;
        zwp_tablet_manager_v2 *tablet_manager = nullptr;
        zwp_pointer_constraints_v1 *pointer_constraints = nullptr;
        zwp_relative_pointer_manager_v1 *relative_pointer_manager = nullptr;

        std::unique_ptr<Input> input;
        std::unique_ptr<Clipboard> clipboard;

        // True when the compositor advertises background blur through
        // ext-background-effect-v1.
        bool background_blur_available() const {
            return background_effect != nullptr &&
                   (background_effect_capabilities &
                    EXT_BACKGROUND_EFFECT_MANAGER_V1_CAPABILITY_BLUR) != 0;
        }
        // Runs when the background-effect capabilities event changes flags;
        // the owner can schedule a frame so blur regions are re-sent.
        std::move_only_function<void()> on_background_effect_changed;

        // Registry plumbing.
        void add_output(uint32_t global_name, uint32_t ver);
        void remove_output(uint32_t global_name);
        void output_geometry(wl_output *out, int32_t x, int32_t y,
                             int32_t transform, const char *make,
                             const char *model);
        void output_mode(wl_output *out, uint32_t flags, int32_t width,
                         int32_t height);
        void output_scale(wl_output *out, int32_t scale);
        void output_name(wl_output *out, const char *name);
        void output_description(wl_output *out, const char *desc);
        void output_done(wl_output *out);

    private:
        OutputInfo *find_output_mut(wl_output *out);
        std::vector<OutputInfo> outputs_;
    };

} // namespace libliui::wl
