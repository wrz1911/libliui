#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/loop.hpp"
#include "gfx/context.hpp"
#include "gfx/renderer.hpp"
#include "text/atlas.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "wl/display.hpp"
#include "wl/window.hpp"
#include "ui/path_mask.hpp"
#include "geom/transform.hpp"

#include "libliui/core/application.h"
#include "libliui/core/canvas.h"
#include "libliui/core/color.h"
#include "libliui/core/font.h"
#include "libliui/core/window.h"

namespace libliui::ui {
class Painter;
}

struct libliui_core_layer;
struct libliui_core_event_source;
libliui_result libliui_core_layer_configure_transform(
    libliui_core_layer *layer, libliui::gfx::MaterialId material_id,
    const std::array<std::array<float, 4>, 4> &uniforms);

struct WaylandState {
    libliui::wl::Display display;
    libliui::gfx::Context gpu;
    libliui::gfx::Renderer renderer;
    libliui::text::Fonts fonts;
    libliui::text::Shaper shaper;
    libliui::text::Atlas atlas;
    libliui::ui::PathMaskCache path_masks;

    explicit WaylandState(libliui::Loop &loop,
                          const libliui::text::FontSpec &font_spec = {})
    : display(loop),
      gpu(display.display),
      renderer(gpu),
      fonts(font_spec),
      shaper(fonts),
      atlas(renderer, fonts),
      path_masks(renderer) {}

    // Rebuilds the Vulkan device and internal GPU caches after a device-loss
    // event. Public GPU handles created before recovery become stale.
    bool recover_gpu();

    // Rebuilds font faces/fallback chains and invalidates text caches in place.
    // The display/GPU/window surfaces stay alive; callers redraw afterwards.
    bool reconfigure_fonts(const libliui::text::FontSpec &font_spec);
};

inline bool font_spec_from_desc(const libliui_core_font_desc *desc,
                                libliui::text::FontSpec &out) {
    if (desc == nullptr) {
        out = {};
        return true;
    }
    if (desc->struct_size < offsetof(libliui_core_font_desc, alternate)) {
        return false;
    }
    const auto read = [](const char *text, std::uint32_t length,
                         std::string &target) {
        if (length != 0 && text == nullptr) {
            return false;
        }
        target.assign(text != nullptr ? text : "", text != nullptr ? length : 0);
        return true;
    };
    if (!read(desc->latin, desc->latin_length, out.latin) ||
        !read(desc->cjk, desc->cjk_length, out.cjk) ||
        !read(desc->numeric, desc->numeric_length, out.numeric) ||
        !read(desc->lyrics, desc->lyrics_length, out.lyrics)) {
        return false;
    }
    out.alternate.clear();
    constexpr std::size_t alternate_end =
        offsetof(libliui_core_font_desc, alternate) +
        sizeof(desc->alternate) + sizeof(desc->alternate_length);
    if (desc->struct_size >= alternate_end) {
        return read(desc->alternate, desc->alternate_length, out.alternate);
    }
    return true;
}

struct libliui_core_canvas {
    libliui::ui::Painter *painter = nullptr;
    libliui::gfx::Renderer *renderer = nullptr;
    libliui::ui::PathMaskCache *path_masks = nullptr;
    float width = 0;
    float height = 0;
    float scale = 1;
    bool active = false;
    std::uint32_t clip_depth = 0;
    libliui::geom::Affine transform;
    std::vector<libliui::geom::Affine> transform_stack;
    bool legacy_transform_disabled = false;
    libliui::ui::Painter *parent_painter = nullptr;
    libliui_core_layer *active_layer = nullptr;
    libliui_core_canvas_draw_observer_fn draw_observer = nullptr;
    void *draw_observer_userdata = nullptr;
    std::vector<libliui_core_layer *> path_clip_layers;
    std::vector<std::uint8_t> path_clip_legacy;
    libliui::geom::Affine parent_transform;
    std::size_t parent_transform_stack = 0;

    struct LayerFrame {
        libliui::ui::Painter *painter = nullptr;
        libliui::ui::Painter *parent_painter = nullptr;
        libliui_core_layer *active_layer = nullptr;
        libliui::geom::Affine transform;
        std::size_t transform_stack = 0;
        std::uint32_t clip_depth = 0;
    };
    std::vector<LayerFrame> layer_stack;
};

struct libliui_core_texture_shadow {
    libliui::gfx::TextureId id = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t pad = 0;
    std::uint32_t blur_q = 0;
    float source_width = 0.0f;
    float source_height = 0.0f;
};

struct libliui_core_texture {
    libliui::gfx::Renderer *renderer = nullptr;
    std::uint64_t generation = 0;
    libliui::gfx::TextureId id = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t color_space = 0;
    // Coverage is retained so image/icon shadows can reuse the same
    // pre-blurred alpha-mask path as text glyphs.
    std::vector<std::uint8_t> alpha;
    std::vector<libliui_core_texture_shadow> shadows;
};

struct ColorInfoData {
    std::uint32_t type = 0;
    std::uint32_t cause = 0;
    std::uint32_t fields = 0;
    std::uint32_t primaries_named = 0;
    std::int32_t primaries[8]{};
    std::uint32_t transfer_named = 0;
    std::uint32_t transfer_power_x10000 = 0;
    std::uint32_t min_luminance_x10000 = 0;
    std::uint32_t max_luminance = 0;
    std::uint32_t reference_luminance = 0;
    std::int32_t target_primaries[8]{};
    std::uint32_t target_min_luminance_x10000 = 0;
    std::uint32_t target_max_luminance = 0;
    std::uint32_t target_max_cll = 0;
    std::uint32_t target_max_fall = 0;
    std::uint32_t icc_size = 0;
};

struct ColorInfoQuery {
    ColorInfoData data;
    wp_image_description_v1 *description = nullptr;
    wp_image_description_info_v1 *info = nullptr;
    bool completed = false;
    void *owner = nullptr;
    void (*on_done)(void *owner, const ColorInfoData &data) = nullptr;

    ~ColorInfoQuery();
};

struct PreferredColorQuery;

struct libliui_core_window {
    libliui_core_application *app = nullptr;
    std::uint64_t id = 0;
    std::unique_ptr<libliui::wl::Window> native;
    libliui_core_window *popup_parent = nullptr;
    libliui::gfx::Target *target = nullptr;
    libliui_core_window_callbacks callbacks{};
    libliui_core_window_capture_fn capture = nullptr;
    void *capture_userdata = nullptr;
    bool capture_async = false;
    bool dirty = true;
    bool render_scheduled = false;
    unsigned device_lost_retries = 0;
    bool ready = false;
    bool transparent = false;
    bool background_blur = false;
    float background_blur_radius = 0.0f;
    std::uint32_t last_click_count = 0;
    std::uint32_t last_click_time = 0;
    float last_click_x = 0;
    float last_click_y = 0;
    std::unique_ptr<PreferredColorQuery> preferred_color_query;

    ~libliui_core_window();
};

struct OutputColorQuery {
    libliui_core_application *app = nullptr;
    std::uint32_t output_index = 0;
    std::string output_name;
    libliui_core_output_color_fn callback = nullptr;
    void *userdata = nullptr;
    wp_color_management_output_v1 *color_output = nullptr;
    ColorInfoQuery info_query;
    libliui_core_output_color_event event{};

    ~OutputColorQuery();
};

struct PreferredColorQuery {
    libliui_core_window *window = nullptr;
    libliui_core_preferred_color_fn callback = nullptr;
    void *userdata = nullptr;
    wp_color_management_surface_feedback_v1 *feedback = nullptr;
    ColorInfoQuery info_query;
    libliui_core_preferred_color_event event{};

    ~PreferredColorQuery();
};

struct libliui_core_application {
    ~libliui_core_application();

    std::unique_ptr<libliui::Loop> loop;
    std::unique_ptr<WaylandState> wayland;
    std::unordered_map<std::uint64_t, std::unique_ptr<libliui_core_window>> windows;
    std::uint64_t next_window_id = 1;
    std::thread::id owner;
    std::atomic<bool> started{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> stop_requested{false};
    std::atomic<bool> faulted{false};
    std::unique_ptr<OutputColorQuery> output_color_query;
    std::unordered_map<std::uint64_t, std::unique_ptr<libliui_core_event_source>> event_sources;
    std::uint64_t next_event_source_id = 1;
    // set_fonts() called after the loop/windows started; applied at next frame.
    std::optional<libliui::text::FontSpec> pending_fonts;
};

// Requests a frame for every ready window that asked for background blur
// while transparent; used when compositor blur capability changes.
void refresh_background_blur_windows(libliui_core_application *app) noexcept;
