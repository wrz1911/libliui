#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>

#include "core/loop.hpp"
#include "gfx/context.hpp"
#include "gfx/renderer.hpp"
#include "internal.hpp"
#include "libliui/ui/document.h"
#include "libliui/ui/theme.h"
#include "text/atlas.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"
#include "ui/path_mask.hpp"
#include "wl/display.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL document image: %s\n", message);
    }
}

struct ResolveState {
    libliui_core_image *image = nullptr;
    std::uint32_t width = 64;
    std::uint32_t height = 64;
    int calls = 0;
};

const libliui_core_image *LIBLIUI_CALL resolve_image(
    libliui_core_canvas *canvas, const libliui_ui_document_image *image,
    std::uint32_t *width, std::uint32_t *height, void *userdata) {
    (void)canvas;
    (void)image;
    auto *state = static_cast<ResolveState *>(userdata);
    ++state->calls;
    *width = state->width;
    *height = state->height;
    return state->image;
}

libliui_ui_document_image make_image(ResolveState &state) {
    libliui_ui_document_image image{};
    image.struct_size = sizeof(image);
    image.source = "memory://red";
    image.source_length = 12;
    image.alt = "red image";
    image.alt_length = 9;
    image.link = "image://red";
    image.link_length = 11;
    image.resolve = &resolve_image;
    image.userdata = &state;
    return image;
}

libliui_ui_document_desc make_document(
    const libliui_ui_document_image &image,
    libliui_ui_document_block &block,
    libliui_ui_document_desc &desc) {
    block.struct_size = sizeof(block);
    block.style = LIBLIUI_UI_DOCUMENT_BLOCK_IMAGE;
    block.image = &image;
    desc.struct_size = sizeof(desc);
    desc.blocks = &block;
    desc.block_count = 1;
    return desc;
}

} // namespace

int main() {
    if (std::getenv("WAYLAND_DISPLAY") == nullptr &&
        std::getenv("WAYLAND_SOCKET") == nullptr) {
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    try {
        libliui::Loop loop;
        libliui::wl::Display display(loop);
        libliui::gfx::Context gpu(display.display);
        libliui::gfx::Renderer renderer(gpu);
        libliui::text::Fonts fonts{libliui::text::FontSpec{}};
        libliui::text::Shaper shaper{fonts};
        libliui::text::Atlas atlas{renderer, fonts};
        libliui::ui::Painter painter{atlas, shaper, fonts};
        libliui::ui::PathMaskCache masks{renderer};

        libliui_ui_theme *theme = nullptr;
        check(libliui_ui_theme_create(LIBLIUI_UI_THEME_LIGHT, &theme) ==
                      LIBLIUI_RESULT_OK &&
                  theme != nullptr,
              "theme create");
        if (theme == nullptr) {
            return 1;
        }

        const std::uint8_t red_pixels[16] = {
            255, 0, 0, 255, 255, 0, 0, 255,
            255, 0, 0, 255, 255, 0, 0, 255,
        };
        libliui_core_canvas resource_canvas{};
        resource_canvas.painter = &painter;
        resource_canvas.renderer = &renderer;
        resource_canvas.path_masks = &masks;
        resource_canvas.width = 128.0f;
        resource_canvas.height = 128.0f;
        resource_canvas.scale = 1.0f;
        resource_canvas.active = true;
        libliui_core_image *red = nullptr;
        check(libliui_core_image_create(&resource_canvas, 2, 2, red_pixels,
                                        0, LIBLIUI_CORE_IMAGE_FILTER_LINEAR,
                                        &red) == LIBLIUI_RESULT_OK &&
                  red != nullptr,
              "real core image create");
        if (red == nullptr) {
            libliui_ui_theme_destroy(theme);
            return 1;
        }

        ResolveState actual_state{red, 64, 64, 0};
        libliui_ui_document_image actual = make_image(actual_state);
        libliui_ui_document_block actual_block{};
        libliui_ui_document_desc actual_desc{};
        make_document(actual, actual_block, actual_desc);

        libliui_ui_canvas canvas{};
        libliui_ui_canvas_init(&canvas, &resource_canvas, theme);
        libliui_ui_document_layout measured{};
        measured.struct_size = sizeof(measured);
        check(libliui_ui_document_measure(&canvas, &actual_desc, 128.0f,
                                          &measured) == LIBLIUI_RESULT_OK &&
                  std::fabs(measured.width - 64.0f) < 0.01f &&
                  std::fabs(measured.height - 64.0f) < 0.01f,
              "real image uses intrinsic dimensions");

        const auto readback = painter.render_offscreen(
            renderer, 128, 128, 1.0f, [&](libliui::ui::Painter &target) {
                libliui_core_canvas core{};
                core.painter = &target;
                core.renderer = &renderer;
                core.path_masks = &masks;
                core.width = 128.0f;
                core.height = 128.0f;
                core.scale = 1.0f;
                core.active = true;
                libliui_ui_canvas target_canvas{};
                libliui_ui_canvas_init(&target_canvas, &core, theme);
                check(libliui_ui_document_draw(
                          &target_canvas, &actual_desc,
                          libliui_rect{0.0f, 0.0f, 128.0f, 64.0f}) ==
                          LIBLIUI_RESULT_OK,
                      "real image Document draw");
            });
        check(readback.w == 128 && readback.h == 128,
              "offscreen image readback uses the requested full target extent");
        const auto pixels = readback.pixels();
        const std::size_t offset = (16u * 128u + 16u) * 4u;
        check(pixels.size() >= offset + 4 && pixels[offset] > 240 &&
                  pixels[offset + 1] < 10 && pixels[offset + 2] < 10 &&
                  pixels[offset + 3] > 240,
              "real image paint produces red pixels");

        bool hit = false;
        const char *link = nullptr;
        std::uint32_t link_length = 0;
        check(libliui_ui_document_link_at(
                  &canvas, &actual_desc, 128.0f, 16.0f, 16.0f, &hit, &link,
                  &link_length) == LIBLIUI_RESULT_OK && hit &&
                  std::string_view(link, link_length) == "image://red",
              "real image rectangle carries its link");

        libliui_ui_document_hit_tester *tester = nullptr;
        check(libliui_ui_document_hit_tester_create(theme, &tester) ==
                      LIBLIUI_RESULT_OK &&
                  tester != nullptr,
              "offscreen image tester create");
        if (tester != nullptr) {
            libliui_ui_document_layout offscreen{};
            offscreen.struct_size = sizeof(offscreen);
            check(libliui_ui_document_hit_tester_measure(
                      tester, &actual_desc, 128.0f, &offscreen) ==
                          LIBLIUI_RESULT_OK &&
                      std::fabs(offscreen.width - measured.width) < 0.01f &&
                      std::fabs(offscreen.height - measured.height) < 0.01f,
                  "offscreen image measure matches Canvas");
            libliui_ui_document_hit_tester_destroy(tester);
        }

        ResolveState fallback_state{nullptr, 64, 32, 0};
        libliui_ui_document_image fallback = make_image(fallback_state);
        libliui_ui_document_block fallback_block{};
        libliui_ui_document_desc fallback_desc{};
        make_document(fallback, fallback_block, fallback_desc);
        libliui_ui_document_layout fallback_layout{};
        fallback_layout.struct_size = sizeof(fallback_layout);
        check(libliui_ui_document_measure(
                  &canvas, &fallback_desc, 128.0f, &fallback_layout) ==
                      LIBLIUI_RESULT_OK &&
                  std::fabs(fallback_layout.width - 64.0f) < 0.01f &&
                  std::fabs(fallback_layout.height - 32.0f) < 0.01f,
              "missing image still reserves supplied intrinsic dimensions");
        check(libliui_ui_document_draw(
                  &canvas, &fallback_desc,
                  libliui_rect{0.0f, 0.0f, 128.0f, 32.0f}) ==
                  LIBLIUI_RESULT_OK,
              "missing image draws alt/link fallback");
        check(libliui_ui_document_link_at(
                  &canvas, &fallback_desc, 128.0f, 1.0f, 1.0f, &hit, &link,
                  &link_length) == LIBLIUI_RESULT_OK && hit &&
                  std::string_view(link, link_length) == "image://red",
              "fallback alt text preserves link hit");
        check(actual_state.calls > 0 && fallback_state.calls > 0,
              "application resolver is used explicitly");

        libliui_core_image_destroy(red);
        libliui_ui_theme_destroy(theme);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "document image exception: %s\n", error.what());
        return 1;
    }
    if (failures != 0) {
        std::fprintf(stderr, "%d document image checks failed\n", failures);
        return 1;
    }
    std::printf("document image tests passed\n");
    return 0;
}
