#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <time.h>

#include "libliui/core/application.h"
#include "libliui/core/canvas.h"
#include "libliui/core/window.h"

static const char *window_title = "libliui · 离为火";

struct palette {
    libliui_color window;
    libliui_color surface;
    libliui_color border;
    libliui_color text;
    libliui_color text_muted;
    libliui_color accent;
    libliui_color on_accent;
};

static libliui_color rgb(uint32_t value) {
    libliui_color c;
    c.r = ((value >> 16) & 0xffu) / 255.0f;
    c.g = ((value >> 8) & 0xffu) / 255.0f;
    c.b = (value & 0xffu) / 255.0f;
    c.a = 1.0f;
    return c;
}

static void draw_text(libliui_core_canvas *canvas, float x, float baseline, const char *text, float size, libliui_color color) {
    libliui_text_style style;
    memset(&style, 0, sizeof(style));
    style.struct_size = (uint32_t)sizeof(style);
    style.size = size;
    style.color = color;
    (void)libliui_core_canvas_draw_text(canvas, x, baseline, text, (uint32_t)strlen(text), &style);
}

static void draw_card(libliui_core_canvas *canvas, libliui_rect card, struct palette palette, const char *label, const char *title) {
    (void)libliui_core_canvas_fill_rect(canvas, card, palette.surface, 18.0f);

    const float x = card.x + 28.0f;
    draw_text(canvas, x, card.y + 48.0f, label, 14.0f, palette.text_muted);
    draw_text(canvas, x, card.y + 122.0f, title, 42.0f, palette.accent);
    draw_text(canvas, x, card.y + 172.0f, "天地玄黄，宇宙洪荒。", 18.0f, palette.text);
    draw_text(canvas, x, card.y + 204.0f, "日月盈昃，辰宿列张。", 18.0f, palette.text);
    draw_text(canvas, x, card.y + 252.0f, "HarfBuzz + FreeType + Fontconfig", 14.0f, palette.text_muted);
    draw_text(canvas, x, card.y + 280.0f, "Vulkan 1.3 · Wayland · sd-event", 14.0f, palette.text_muted);

    const libliui_rect button = {card.x + 28.0f, card.y + card.height - 78.0f, 160.0f, 40.0f};
    (void)libliui_core_canvas_fill_rect(canvas, button, palette.accent, 20.0f);
    draw_text(canvas, button.x + 34.0f, button.y + 26.0f, "原生窗口", 16.0f, palette.on_accent);
}

static void frame_callback(libliui_core_window *window, libliui_core_canvas *canvas, void *userdata) {
    (void)window;
    (void)userdata;
    float width = 0.0f, height = 0.0f, scale = 1.0f;
    if (libliui_core_canvas_get_size(canvas, &width, &height, &scale) != LIBLIUI_RESULT_OK) {
        return;
    }
    (void)scale;

    const struct palette dark = {
        .window = rgb(0x08080a),
        .surface = rgb(0x111114),
        .border = rgb(0x26262e),
        .text = rgb(0xf5f5f7),
        .text_muted = rgb(0x8e8e98),
        .accent = rgb(0xe4e4ea),
        .on_accent = rgb(0x08080a),
    };
    const struct palette light = {
        .window = rgb(0xededf2),
        .surface = rgb(0xfafafc),
        .border = rgb(0xdfdfe8),
        .text = rgb(0x141419),
        .text_muted = rgb(0x666674),
        .accent = rgb(0xc4323b),
        .on_accent = rgb(0xffffff),
    };

    (void)libliui_core_canvas_fill_rect(canvas, (libliui_rect){0.0f, 0.0f, width, height}, dark.window, 0.0f);
    draw_text(canvas, 32.0f, 54.0f, "libliui · 离为火", 28.0f, dark.text);
    draw_text(canvas, 32.0f, 84.0f, "Linux 库层原型 · 原生 Wayland + Vulkan 1.3", 14.0f, dark.text_muted);

    const float gap = 24.0f;
    const float top = 112.0f;
    const float bottom = height - 32.0f;
    const float card_w = (width - 64.0f - gap) * 0.5f;
    const float card_h = bottom - top > 220.0f ? bottom - top : 220.0f;
    draw_card(canvas, (libliui_rect){32.0f, top, card_w, card_h}, dark, "Dark · Obsidian", "暗色");
    draw_card(canvas, (libliui_rect){32.0f + card_w + gap, top, card_w, card_h}, light, "Light · Paper", "亮色");
}

static void close_callback(void *userdata) {
    (void)libliui_core_application_stop((libliui_core_application *)userdata);
}

struct quit_request {
    libliui_core_application *app;
    unsigned milliseconds;
};

static int quit_thread(void *userdata) {
    struct quit_request *request = (struct quit_request *)userdata;
    struct timespec delay;
    delay.tv_sec = (time_t)(request->milliseconds / 1000u);
    delay.tv_nsec = (long)(request->milliseconds % 1000u) * 1000000L;
    thrd_sleep(&delay, NULL);
    (void)libliui_core_application_stop(request->app);
    return 0;
}

int main(int argc, char **argv) {
    unsigned quit_after_ms = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--quit-after-ms") == 0 && i + 1 < argc) {
            char *end = NULL;
            const unsigned long value = strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = (unsigned)value;
            continue;
        }
        fprintf(stderr, "usage: %s [--quit-after-ms N]\n", argv[0]);
        return 2;
    }

    libliui_core_application_desc app_desc;
    memset(&app_desc, 0, sizeof(app_desc));
    app_desc.struct_size = (uint32_t)sizeof(app_desc);
    app_desc.backend = LIBLIUI_CORE_BACKEND_WAYLAND;

    libliui_core_application *app = NULL;
    libliui_result result = libliui_core_application_create(&app_desc, &app);
    if (result != LIBLIUI_RESULT_OK) {
        fprintf(stderr, "application_create failed: %s\n", libliui_core_result_message(result));
        return 1;
    }

    libliui_core_window_desc window_desc;
    memset(&window_desc, 0, sizeof(window_desc));
    window_desc.struct_size = (uint32_t)sizeof(window_desc);
    window_desc.width = 960;
    window_desc.height = 600;
    window_desc.title = window_title;
    window_desc.title_length = (uint32_t)strlen(window_title);

    libliui_core_window_callbacks callbacks;
    memset(&callbacks, 0, sizeof(callbacks));
    callbacks.struct_size = (uint32_t)sizeof(callbacks);
    callbacks.frame = frame_callback;
    callbacks.close = close_callback;
    callbacks.close_userdata = app;

    libliui_core_window *window = NULL;
    result = libliui_core_window_create(app, &window_desc, &callbacks, &window);
    if (result != LIBLIUI_RESULT_OK) {
        fprintf(stderr, "window_create failed: %s\n", libliui_core_result_message(result));
        libliui_core_application_destroy(app);
        return 1;
    }

    thrd_t timer;
    struct quit_request request = {.app = app, .milliseconds = quit_after_ms};
    int timer_started = 0;
    if (quit_after_ms > 0) {
        if (thrd_create(&timer, quit_thread, &request) != thrd_success) {
            fprintf(stderr, "cannot start quit timer thread\n");
            libliui_core_window_destroy(window);
            libliui_core_application_destroy(app);
            return 1;
        }
        timer_started = 1;
    }

    result = libliui_core_application_run(app);
    if (timer_started) {
        (void)thrd_join(timer, NULL);
    }

    if (result != LIBLIUI_RESULT_OK) {
        fprintf(stderr, "application_run failed: %s\n", libliui_core_result_message(result));
    }

    libliui_core_window_destroy(window);
    libliui_core_application_destroy(app);
    return result == LIBLIUI_RESULT_OK ? 0 : 1;
}
