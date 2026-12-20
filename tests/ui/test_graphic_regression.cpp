#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "core/loop.hpp"
#include "gfx/context.hpp"
#include "gfx/renderer.hpp"
#include "text/atlas.hpp"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"
#include "ui/theme.hpp"
#include "ui/types.hpp"
#include "ui/ui.hpp"
#include "wl/display.hpp"

namespace {

constexpr int image_width = 640;
constexpr int image_height = 360;
constexpr int cells_x = 32;
constexpr int cells_y = 18;
constexpr int max_channel_delta = 3;

struct Signature {
    int width = 0;
    int height = 0;
    int cells_x = 0;
    int cells_y = 0;
    std::vector<std::array<int, 3>> cells;
};

int nibble(char value) {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return -1;
}

bool parse_cell(std::string_view token, std::array<int, 3> &cell) {
    if (token.size() != 6) {
        return false;
    }
    int values[3];
    for (int channel = 0; channel < 3; ++channel) {
        const int high = nibble(token[static_cast<std::size_t>(channel * 2)]);
        const int low = nibble(token[static_cast<std::size_t>(channel * 2 + 1)]);
        if (high < 0 || low < 0) {
            return false;
        }
        values[channel] = high * 16 + low;
    }
    cell = {values[0], values[1], values[2]};
    return true;
}

bool parse_signature(const std::string &text, Signature &signature, std::string &error) {
    std::istringstream input(text);
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#') {
            continue;
        }
        std::istringstream row(line.substr(first));
        std::string key;
        row >> key;
        if (key == "width") {
            row >> signature.width;
        } else if (key == "height") {
            row >> signature.height;
        } else if (key == "cells") {
            row >> signature.cells_x >> signature.cells_y;
        } else {
            std::array<int, 3> cell{};
            if (!parse_cell(key, cell)) {
                error = "invalid cell token: " + key;
                return false;
            }
            signature.cells.push_back(cell);
            while (row >> key) {
                if (!parse_cell(key, cell)) {
                    error = "invalid cell token: " + key;
                    return false;
                }
                signature.cells.push_back(cell);
            }
        }
    }
    if (signature.width <= 0 || signature.height <= 0 || signature.cells_x <= 0 ||
        signature.cells_y <= 0) {
        error = "missing width/height/cells";
        return false;
    }
    if (signature.cells.size() !=
        static_cast<std::size_t>(signature.cells_x) * signature.cells_y) {
        error = "cell count does not match cells_x * cells_y";
        return false;
    }
    return true;
}

std::string format_signature(const Signature &signature) {
    std::string out = "# libliui graphic regression signature\n";
    out += "width " + std::to_string(signature.width) + "\n";
    out += "height " + std::to_string(signature.height) + "\n";
    out += "cells " + std::to_string(signature.cells_x) + " " +
           std::to_string(signature.cells_y) + "\n";
    for (int cy = 0; cy < signature.cells_y; ++cy) {
        for (int cx = 0; cx < signature.cells_x; ++cx) {
            if (cx != 0) {
                out.push_back(' ');
            }
            const auto &cell =
                signature.cells[static_cast<std::size_t>(cy) * signature.cells_x + cx];
            char buffer[7];
            std::snprintf(buffer, sizeof(buffer), "%02x%02x%02x", cell[0], cell[1],
                          cell[2]);
            out += buffer;
        }
        out.push_back('\n');
    }
    return out;
}

Signature signature_from(const libliui::gfx::Readback &readback) {
    Signature signature;
    signature.width = static_cast<int>(readback.w);
    signature.height = static_cast<int>(readback.h);
    signature.cells_x = cells_x;
    signature.cells_y = cells_y;
    const auto pixels = readback.pixels();
    if (readback.w % cells_x != 0 || readback.h % cells_y != 0) {
        return signature;
    }
    const int cell_w = static_cast<int>(readback.w) / cells_x;
    const int cell_h = static_cast<int>(readback.h) / cells_y;
    signature.cells.reserve(static_cast<std::size_t>(cells_x) * cells_y);
    for (int cy = 0; cy < cells_y; ++cy) {
        for (int cx = 0; cx < cells_x; ++cx) {
            std::array<std::int64_t, 3> sums{0, 0, 0};
            for (int y = cy * cell_h; y < (cy + 1) * cell_h; ++y) {
                for (int x = cx * cell_w; x < (cx + 1) * cell_w; ++x) {
                    const std::size_t offset =
                        (static_cast<std::size_t>(y) * readback.w +
                         static_cast<std::size_t>(x)) *
                        4;
                    for (int channel = 0; channel < 3; ++channel) {
                        sums[channel] += pixels[offset + channel];
                    }
                }
            }
            const int count = cell_w * cell_h;
            signature.cells.push_back(
                {static_cast<int>((sums[0] + count / 2) / count),
                 static_cast<int>((sums[1] + count / 2) / count),
                 static_cast<int>((sums[2] + count / 2) / count)});
        }
    }
    return signature;
}

bool write_ppm(const libliui::gfx::Readback &readback, const std::string &path) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << "P6\n" << readback.w << " " << readback.h << "\n255\n";
    const auto pixels = readback.pixels();
    for (std::size_t pixel = 0; pixel < readback.w * readback.h; ++pixel) {
        out.write(reinterpret_cast<const char *>(pixels.data() + pixel * 4), 3);
    }
    return static_cast<bool>(out);
}

bool check_atlas_clear_retires_texture(libliui::gfx::Renderer &renderer,
                                       libliui::text::Fonts &fonts,
                                       libliui::text::Shaper &shaper) {
    libliui::text::Atlas atlas{renderer, fonts};
    libliui::ui::Painter painter{atlas, shaper, fonts};
    std::vector<libliui::gfx::Prim> prims;
    atlas.begin_frame();
    painter.capture(prims, 1.0f, [](libliui::ui::Painter &p) {
        p.text(4.0f, 24.0f, "A",
               libliui::ui::TextStyle{.size = 24.0f,
                                      .color = {1.0f, 1.0f, 1.0f, 1.0f}});
    });
    std::uint32_t early_texture = 0;
    for (const auto &prim : prims) {
        if (prim.info[0] ==
            static_cast<std::uint32_t>(libliui::gfx::Kind::glyph)) {
            early_texture = prim.info[1];
            break;
        }
    }
    if (early_texture == 0 || early_texture != atlas.texture()) {
        std::fprintf(stderr,
                     "atlas clear test did not capture a glyph prim\n");
        return false;
    }
    bool cleared = false;
    for (std::uint32_t size = 8; size <= 96 && !cleared; ++size) {
        for (std::uint32_t gid = 1; gid <= 512; ++gid) {
            (void)atlas.glyph(0, gid, static_cast<float>(size), 0);
            if (atlas.reset()) {
                cleared = true;
                break;
            }
        }
    }
    if (!cleared) {
        std::fprintf(stderr, "atlas clear test did not fill a sheet\n");
        return false;
    }
    if (atlas.texture() == early_texture) {
        std::fprintf(stderr,
                     "atlas clear reused the sheet texture while glyph "
                     "prims were still referenced\n");
        return false;
    }
    const std::uint32_t after_first_clear = atlas.texture();
    atlas.begin_frame();
    bool cleared_at_max = false;
    for (std::uint32_t gid = 1; gid <= 1024 && !cleared_at_max; ++gid) {
        (void)atlas.glyph(0, gid, 256.0f, 0);
        if (atlas.reset()) {
            cleared_at_max = true;
        }
    }
    if (!cleared_at_max) {
        std::fprintf(stderr,
                     "atlas clear test did not fill the max sheet\n");
        return false;
    }
    if (atlas.texture() == after_first_clear) {
        std::fprintf(stderr,
                     "atlas clear reused the max-size sheet texture\n");
        return false;
    }
    return true;
}

void render_scene(libliui::ui::Painter &p) {
    using namespace libliui::ui;
    const Theme dark = Theme::dark_theme();
    p.rect({0, 0, image_width, image_height}, dark.bg, 0);
    p.gradient({24, 16, 592, 72}, dark.elevated, dark.surface, 14);
    p.rect({24, 16, 592, 72}, Color{}, 14, dark.line(1.2f), 1);
    p.text(44, 52, "libliui", dark.style(type::display, dark.text));
    p.text(44, 76, "通用控件 · 图形回归", dark.style(type::caption, dark.text_dim));

    p.shadow({24, 104, 280, 232}, 12, 26, dark.shadow.with_alpha(0.55f));
    p.rect({24, 104, 280, 232}, dark.surface, 12, dark.line(1.2f), 1);
    p.icon("settings", {40, 148, 32, 32}, dark.accent);
    p.arc({84, 148, 32, 32}, 3, 0.35f, 4.2f, dark.accent);
    p.icon("check", {128, 148, 32, 32}, dark.text_dim);
    p.gradient({40, 198, 248, 40}, dark.accent, dark.accent.with_alpha(0.4f), 8);
    p.hairline({40, 250, 248, 1}, dark.line());
    p.push_clip({40, 262, 248, 30});
    p.rect({40, 262, 248, 30}, dark.fill(1.4f), 8);
    p.rect({120, 262, 150, 30}, dark.accent.with_alpha(0.35f), 0);
    p.pop_clip();

    p.shadow({320, 104, 296, 232}, 12, 26, dark.shadow.with_alpha(0.55f));
    p.rect({320, 104, 296, 232}, dark.elevated, 12, dark.line(1.2f), 1);

    Ui ui;
    FrameInput input;
    ui.begin(p, dark, image_width, image_height, 1.0, input);
    ui.label({40, 116, 200, 18}, "核心绘制", dark.style(type::caption, dark.text_dim));
    ui.label({336, 116, 200, 18}, "控件", dark.style(type::caption, dark.text_dim));
    ui.label({40, 300, 248, 18}, "阴影 · 渐变 · 裁剪", dark.style(type::caption, dark.faint()));
    (void)ui.icon_button(ui.id("graphic-icon"), {336, 142, 36, 36}, "settings", 16, false,
                         "设置");
    (void)ui.button(ui.id("graphic-primary"), {382, 142, 96, 36}, "保存",
                    ButtonKind::primary);
    (void)ui.chip(ui.id("graphic-chip"), {490, 142, 104, 36}, "已选中", true, "check");
    bool enabled = true;
    (void)ui.toggle(ui.id("graphic-toggle"), {336, 190, 49, 28}, enabled);
    ui.label({394, 194, 52, 22}, "启用", dark.style(type::caption, dark.text));
    float value = 0.62f;
    (void)ui.slider(ui.id("graphic-slider"), {452, 190, 144, 28}, value);
    std::string field = "图集";
    (void)ui.text_box(ui.id("graphic-field"), {336, 232, 260, 40}, field, "输入名称",
                      "search");
    int selected = 0;
    static constexpr std::array<std::string_view, 3> tab_labels{"概览", "动画", "输入"};
    (void)ui.tabs(ui.id("graphic-tabs"), {336, 284, 260, 36}, tab_labels, selected);
    ui.end();
}

} // namespace

int main(int argc, char **argv) {
    std::string check_path;
    std::string write_path;
    std::string dump_path;
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--require-wayland") {
            require_wayland = true;
        } else if (arg == "--check" && i + 1 < argc) {
            check_path = argv[++i];
        } else if (arg == "--write" && i + 1 < argc) {
            write_path = argv[++i];
        } else if (arg == "--dump-ppm" && i + 1 < argc) {
            dump_path = argv[++i];
        } else {
            std::fprintf(stderr, "usage: %s (--check FILE | --write FILE) [--dump-ppm FILE] "
                                 "[--require-wayland]\n",
                         argv[0]);
            return 2;
        }
    }
    if ((check_path.empty() && write_path.empty()) ||
        (!check_path.empty() && !write_path.empty())) {
        std::fprintf(stderr, "one of --check or --write is required\n");
        return 2;
    }

    Signature expected;
    if (!check_path.empty()) {
        std::ifstream input(check_path);
        if (!input) {
            std::fprintf(stderr, "cannot read graphic baseline: %s\n", check_path.c_str());
            return 2;
        }
        std::string text((std::istreambuf_iterator<char>(input)),
                         std::istreambuf_iterator<char>());
        std::string error;
        if (!parse_signature(text, expected, error)) {
            std::fprintf(stderr, "invalid graphic baseline: %s\n", error.c_str());
            return 2;
        }
    }

    if (std::getenv("WAYLAND_DISPLAY") == nullptr &&
        std::getenv("WAYLAND_SOCKET") == nullptr) {
        if (require_wayland) {
            std::fprintf(stderr, "graphic regression test requires a Wayland session\n");
            return 1;
        }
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
        if (!check_atlas_clear_retires_texture(renderer, fonts, shaper)) {
            return 1;
        }
        const auto readback = painter.render_offscreen(
            renderer, image_width, image_height, 1.0f, [](libliui::ui::Painter &p) {
                render_scene(p);
            });
        if (readback.w != static_cast<std::uint32_t>(image_width) ||
            readback.h != static_cast<std::uint32_t>(image_height)) {
            std::fprintf(stderr, "graphic regression render failed\n");
            return 1;
        }
        if (!dump_path.empty() && !write_ppm(readback, dump_path)) {
            std::fprintf(stderr, "cannot write %s\n", dump_path.c_str());
            return 1;
        }
        const Signature actual = signature_from(readback);
        if (actual.cells.size() !=
            static_cast<std::size_t>(cells_x) * cells_y) {
            std::fprintf(stderr, "graphic regression signature failed\n");
            return 1;
        }
        if (!write_path.empty()) {
            std::ofstream out(write_path);
            if (!out) {
                std::fprintf(stderr, "cannot write graphic baseline: %s\n",
                             write_path.c_str());
                return 1;
            }
            out << format_signature(actual);
            std::printf("wrote %s (%dx%d cells, %zu cells)\n", write_path.c_str(),
                        cells_x, cells_y, actual.cells.size());
            return 0;
        }
        if (actual.width != expected.width || actual.height != expected.height ||
            actual.cells_x != expected.cells_x || actual.cells_y != expected.cells_y ||
            actual.cells.size() != expected.cells.size()) {
            std::fprintf(stderr, "graphic regression dimensions differ\n");
            return 1;
        }
        int worst = 0;
        std::size_t over = 0;
        for (std::size_t cell = 0; cell < actual.cells.size(); ++cell) {
            for (int channel = 0; channel < 3; ++channel) {
                const int delta = std::abs(actual.cells[cell][channel] -
                                           expected.cells[cell][channel]);
                worst = std::max(worst, delta);
                if (delta > max_channel_delta) {
                    ++over;
                }
            }
        }
        if (over != 0) {
            std::fprintf(stderr,
                         "graphic regression failed: %zu channel-cell values exceed "
                         "delta %d (max delta %d)\n",
                         over, max_channel_delta, worst);
            return 1;
        }
        std::printf("graphic regression passed: max per-cell channel delta %d "
                    "(tolerance %d)\n",
                    worst, max_channel_delta);
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "graphic regression failed: %s\n", error.what());
        return 1;
    }
}
