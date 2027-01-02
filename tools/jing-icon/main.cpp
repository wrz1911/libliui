// 景图标与托盘图标绘制工具：使用公开 libliui Canvas API 绘制。
//
// 设计语言：「墨渊 · 青瓷 · 框景成象」。
// - 「景」的字形上日下京，哲学上是「离火烧出的真实投影」：光无形，依附于器而成像。
// - 园林里「框景」是借一扇门框住远山落日，框中即是景。图标用一扇饱满的
//   青瓷圆环（器 / 世界 / 外明中虚）框住暖金霞光与一线青绿远山（日光 / 离火之景）。
// - 圆环与远山同为青瓷色，内外呼应；暖金霞光与青玉山色冷暖相映，与景界面
//   「墨渊 · 青瓷」主题（bg #10151A、accent #53BFB3）同源。
// - 应用图标带墨渊色圆角底座；托盘图标不带底砖，以便在深色或浅色托盘面板上
//   都有清晰轮廓，并为 22/32 小尺寸优化环厚与弧高。
//
// 实现只走公开 libliui Canvas API（Path、多色标 Gradient、EVEN_ODD 填充、裁剪），
// 在透明 Wayland 窗口中绘制后用 Window::capture_next 读回真实预乘 alpha 像素，
// 经预乘空间面积加权降采样导出 straight-alpha PNG，不再手工计算 SDF 反推透明边。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/gradient.hpp"
#include "libliui/core/path.hpp"
#include "libliui/core/window.hpp"
#include "libliui/desktop/desktop.h"

namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Color;
using libliui::core::FillRule;
using libliui::core::Gradient;
using libliui::core::GradientStop;
using libliui::core::Paint;
using libliui::core::Path;
using libliui::core::Rect;
using libliui::core::StrokeStyle;
using libliui::core::Window;

constexpr std::array<int, 10> kAppSizes{16, 22, 24, 32, 48, 64, 96, 128, 256, 512};
constexpr std::array<int, 3> kTraySizes{22, 32, 64};

Color rgba(int r, int g, int b, float a = 1.0f) {
    return Color{static_cast<float>(r) / 255.0f,
                 static_cast<float>(g) / 255.0f,
                 static_cast<float>(b) / 255.0f, a};
}

Path make_path() {
    auto path = Path::create();
    if (!path.has_value()) {
        std::fprintf(stderr, "jing-icon: Path::create failed\n");
        std::abort();
    }
    return std::move(*path);
}

void add_rrect(Path &path, float x, float y, float w, float h, float r) {
    (void)path.rounded_rect(Rect{x, y, w, h}, r);
}

void fill_paint(Canvas &canvas, Path &path, const Paint &paint,
                FillRule rule = FillRule::non_zero) {
    (void)path.set_fill_rule(rule);
    (void)libliui::core::fill_path_paint(canvas, path, paint);
}

void fill_linear_stops(Canvas &canvas, Path &path,
                       std::vector<GradientStop> stops, float x0, float y0,
                       float x1, float y1) {
    auto gradient = Gradient::create(canvas, stops);
    (void)path.set_fill_rule(FillRule::non_zero);
    if (!gradient.has_value()) {
        (void)libliui::core::fill_path(canvas, path, stops.front().color);
        return;
    }
    // Draw immediately while `gradient` is alive; Paint only holds its pointer.
    Paint paint = Paint::linear_gradient(*gradient, x0, y0, x1, y1);
    (void)libliui::core::fill_path_paint(canvas, path, paint);
}

void stroke_style(Canvas &canvas, Path &path, Color color, float width) {
    StrokeStyle style{};
    style.width = width;
    style.cap = libliui::core::StrokeCap::round;
    style.join = libliui::core::StrokeJoin::round;
    (void)libliui::core::stroke_path_style(canvas, path, color, style);
}

void draw_ring(Canvas &canvas, float cx, float cy, float r_out, float r_in,
               const Paint &paint) {
    Path ring = make_path();
    (void)ring.circle(cx, cy, r_out);
    (void)ring.circle(cx, cy, r_in);
    fill_paint(canvas, ring, paint, FillRule::even_odd);
}

// 墨渊底座：深青墨纵向/斜向多色标渐变，圆角比例 0.23，配一道极细内亮边。
void draw_tile_base(Canvas &canvas, float x, float y, float s) {
    Path tile = make_path();
    add_rrect(tile, x, y, s, s, s * 0.23f);
    fill_linear_stops(
        canvas, tile,
        {{0.0f, rgba(27, 48, 62)},
         {0.42f, rgba(17, 31, 43)},
         {1.0f, rgba(9, 16, 24)}},
        x, y, x + s * 0.75f, y + s);

    Path rim = make_path();
    add_rrect(rim, x + s * 0.008f, y + s * 0.008f, s * 0.984f, s * 0.984f,
              s * 0.224f);
    stroke_style(canvas, rim, rgba(145, 222, 212, 0.17f), s * 0.008f);
}

// 框中之景：青瓷圆环内是一轮暖金霞光天空与青绿远山弧线。
// compact 用于 <=32px 的小尺寸，加厚环壁以保住小图标的圆环轮廓。
void draw_emblem(Canvas &canvas, float x, float y, float s, bool compact) {
    const float cx = x + s * 0.5f;
    const float cy = y + s * 0.5f;
    const float r_out = s * (compact ? 0.47f : 0.455f);
    const float r_in = r_out * (compact ? 0.73f : 0.755f);

    // 1) 框内霞光与远山，裁剪到内圆窗口。
    Path aperture = make_path();
    (void)aperture.circle(cx, cy, r_in);
    if (libliui::core::push_clip_path(canvas, aperture).has_value()) {
        fill_linear_stops(
            canvas, aperture,
            {{0.0f, rgba(255, 242, 192)},
             {0.48f, rgba(255, 203, 113)},
             {1.0f, rgba(250, 140, 80)}},
            cx - r_in * 0.3f, cy - r_in, cx + r_in * 0.3f, cy + r_in);

        Path ridge = make_path();
        const float base = 0.24f;
        (void)ridge.move_to(cx - r_in * 1.25f, cy + r_in * 1.3f);
        (void)ridge.line_to(cx - r_in * 1.25f, cy + r_in * (base + 0.03f));
        // 一道舒缓起伏的山脊：左侧低起、中部微隆、右侧缓缓落下，不画硬直线。
        (void)ridge.cubic_to(
            cx - r_in * 0.50f, cy + r_in * (base - 0.12f),
            cx + r_in * 0.05f, cy + r_in * (base - 0.20f),
            cx + r_in * 1.25f, cy + r_in * (base + 0.10f));
        (void)ridge.line_to(cx + r_in * 1.25f, cy + r_in * 1.3f);
        (void)ridge.close();
        fill_linear_stops(canvas, ridge,
                          {{0.0f, rgba(44, 132, 123)},
                           {0.55f, rgba(26, 96, 92)},
                           {1.0f, rgba(15, 62, 62)}},
                          cx, cy + r_in * base, cx, cy + r_in);
        (void)libliui::core::pop_clip_path(canvas);
    } else {
        fill_linear_stops(canvas, aperture,
                          {{0.0f, rgba(255, 242, 192)},
                           {1.0f, rgba(250, 140, 80)}},
                          cx, cy - r_in, cx, cy + r_in);
    }

    // 2) 外圈青瓷玉质圆环（外明中虚之器）：左上浅玉、右下深玉。
    draw_ring(canvas, cx, cy, r_out, r_in,
              Paint::linear_gradient(rgba(124, 224, 208), rgba(46, 158, 146),
                                     x + s * 0.2f, y + s * 0.15f,
                                     x + s * 0.8f, y + s * 0.85f));
}

void draw_icon(Canvas &canvas, bool tray, int target_size) {
    const auto size = canvas.size();
    if (!size.has_value()) {
        return;
    }
    const float side = std::floor(std::min(size->width, size->height));
    const float left = std::floor((size->width - side) * 0.5f);
    const float top = std::floor((size->height - side) * 0.5f);
    const bool compact = target_size <= 32;
    if (!tray) {
        draw_tile_base(canvas, left, top, side);
        // 应用图标给底座留出呼吸内边距，符号稍小一号避免顶边。
        const float inset = side * 0.065f;
        draw_emblem(canvas, left + inset, top + inset, side - 2.0f * inset,
                    compact);
    } else {
        // 托盘图标无底砖，符号直接铺满画布比例，22px 下依然饱满。
        draw_emblem(canvas, left, top, side, true);
    }
}

// 预乘 BGRA8 面积加权缩小；支持非整数缩放比，数学上等价于超采样积分。
std::vector<std::uint8_t> downscale_premultiplied(
    std::span<const std::uint8_t> src, std::uint32_t src_w, std::uint32_t src_h,
    std::uint32_t dst_w, std::uint32_t dst_h) {
    std::vector<std::uint8_t> dst(static_cast<std::size_t>(dst_w) * dst_h * 4u, 0u);
    const double sx_scale = static_cast<double>(src_w) / dst_w;
    const double sy_scale = static_cast<double>(src_h) / dst_h;
    for (std::uint32_t y = 0; y < dst_h; ++y) {
        const double y0 = y * sy_scale;
        const double y1 = (y + 1) * sy_scale;
        const std::uint32_t iy0 = static_cast<std::uint32_t>(std::floor(y0));
        const std::uint32_t iy1 = std::min<std::uint32_t>(
            src_h, static_cast<std::uint32_t>(std::ceil(y1)));
        for (std::uint32_t x = 0; x < dst_w; ++x) {
            const double x0 = x * sx_scale;
            const double x1 = (x + 1) * sx_scale;
            const std::uint32_t ix0 = static_cast<std::uint32_t>(std::floor(x0));
            const std::uint32_t ix1 = std::min<std::uint32_t>(
                src_w, static_cast<std::uint32_t>(std::ceil(x1)));
            double sum[4] = {0.0, 0.0, 0.0, 0.0};
            double weight_sum = 0.0;
            for (std::uint32_t py = iy0; py < iy1; ++py) {
                const double wy =
                    std::min(y1, static_cast<double>(py + 1)) -
                    std::max(y0, static_cast<double>(py));
                if (wy <= 0.0) continue;
                for (std::uint32_t px = ix0; px < ix1; ++px) {
                    const double wx =
                        std::min(x1, static_cast<double>(px + 1)) -
                        std::max(x0, static_cast<double>(px));
                    const double w = wx * wy;
                    if (w <= 0.0) continue;
                    const std::size_t offset =
                        (static_cast<std::size_t>(py) * src_w + px) * 4u;
                    for (int k = 0; k < 4; ++k) sum[k] += src[offset + k] * w;
                    weight_sum += w;
                }
            }
            const std::size_t out_offset =
                (static_cast<std::size_t>(y) * dst_w + x) * 4u;
            for (int k = 0; k < 4; ++k) {
                dst[out_offset + k] = static_cast<std::uint8_t>(
                    std::clamp(std::lround(sum[k] / std::max(1e-9, weight_sum)),
                               0L, 255L));
            }
        }
    }
    return dst;
}

void unpremultiply_bgra(std::vector<std::uint8_t> &pixels) {
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4) {
        const unsigned a = pixels[i + 3];
        if (a == 0 || a == 255) continue;
        for (int c = 0; c < 3; ++c) {
            pixels[i + c] = static_cast<std::uint8_t>(std::min(
                255u, (static_cast<unsigned>(pixels[i + c]) * 255u + a / 2u) / a));
        }
    }
}

bool encode_png_bgra(std::vector<std::uint8_t> pixels, std::uint32_t width,
                     std::uint32_t height, const std::string &path) {
    unpremultiply_bgra(pixels);
    libliui_desktop_encode_options options{};
    options.struct_size = sizeof(options);
    options.encoding = LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG;
    libliui_desktop_encoded_image encoded{};
    encoded.struct_size = sizeof(encoded);
    const libliui_result result = libliui_desktop_encode_bgra8(
        pixels.data(), width, height, width * 4u, &options, &encoded);
    if (result != LIBLIUI_RESULT_OK || encoded.data == nullptr ||
        encoded.size == 0) {
        libliui_desktop_encoded_image_free(&encoded);
        return false;
    }
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(reinterpret_cast<const char *>(encoded.data),
                 static_cast<std::streamsize>(encoded.size));
    stream.flush();
    const bool ok = stream.good();
    libliui_desktop_encoded_image_free(&encoded);
    return ok;
}

struct RenderJob {
    bool tray = false;
    std::uint32_t size = 0;
    std::string output;
};

class BatchRenderer {
public:
    bool run(const std::vector<RenderJob> &jobs) {
        auto app = Application::create(Backend::Wayland);
        if (!app.has_value()) {
            std::fprintf(stderr, "jing-icon: cannot connect to Wayland display\n");
            return false;
        }
        app_ = std::make_unique<Application>(std::move(*app));
        jobs_ = jobs;
        ok_ = true;
        index_ = 0;

        // Periodic state machine on the event loop; one job finishes on its
        // capture callback, then the timer advances to the next job outside
        // any window frame callback (safe point to destroy Window).
        auto timer = app_->add_timer(
            std::chrono::milliseconds(30), std::chrono::milliseconds(30), [&] {
                step();
            });
        auto watchdog = app_->add_timer(
            std::chrono::milliseconds(60000), std::chrono::milliseconds(0), [&] {
                std::fprintf(stderr, "jing-icon: batch timed out\n");
                ok_ = false;
                (void)app_->stop();
            });
        if (!timer.has_value() || !watchdog.has_value()) {
            return false;
        }
        (void)app_->run();
        // timer / watchdog (locals) are destroyed before member app_ is destroyed.
        return ok_ && index_ >= jobs_.size();
    }

private:
    void begin_job() {
        window_.reset();
        capture_done_ = false;
        capture_failed_ = false;
        capture_pixels_.clear();
        capture_w_ = capture_h_ = 0;

        const RenderJob &job = jobs_[index_];
        constexpr std::uint32_t kRenderSide = 1024;
        Window::Callbacks callbacks;
        callbacks.frame = [this, tray = job.tray, target = job.size](Canvas &canvas) {
            draw_icon(canvas, tray, static_cast<int>(target));
            if (capture_done_ || !window_.has_value()) {
                return;
            }
            auto r = window_->capture_next(
                [this](std::uint32_t w, std::uint32_t h,
                       std::span<const std::uint8_t> pixels) {
                    capture_w_ = w;
                    capture_h_ = h;
                    capture_pixels_.assign(pixels.begin(), pixels.end());
                    capture_done_ = true;
                });
            (void)r;
        };

        auto created = Window::create(
            *app_, Window::Options{kRenderSide, kRenderSide, "景图标"},
            std::move(callbacks));
        if (!created.has_value()) {
            capture_failed_ = true;
            return;
        }
        window_.emplace(std::move(*created));
        (void)window_->set_transparent(true);
        (void)window_->set_decoration_mode(libliui::core::DecorationMode::client_side);
        (void)window_->request_frame();
        current_frames_ = 0;
    }

    void step() {
        if (!ok_ || index_ >= jobs_.size()) {
            return;
        }
        if (!window_.has_value() && !capture_done_ && !capture_failed_) {
            begin_job();
            return;
        }
        if (capture_failed_) {
            std::fprintf(stderr, "jing-icon: could not render job %zu\n", index_);
            ok_ = false;
            (void)app_->stop();
            return;
        }
        if (!capture_done_) {
            // Bound per-job retries if first capture was requested too early.
            if (++current_frames_ > 200) {
                capture_failed_ = true;
            } else if (window_.has_value()) {
                (void)window_->request_frame();
            }
            return;
        }

        const RenderJob &job = jobs_[index_];
        bool written = false;
        const std::uint32_t side_px = std::min(capture_w_, capture_h_);
        if (side_px > 0 && capture_w_ >= side_px && capture_h_ >= side_px &&
            capture_pixels_.size() ==
                static_cast<std::size_t>(capture_w_) * capture_h_ * 4u) {
            const std::uint32_t left_px = (capture_w_ - side_px) * 0.5f;
            const std::uint32_t top_px = (capture_h_ - side_px) * 0.5f;
            std::vector<std::uint8_t> square(
                static_cast<std::size_t>(side_px) * side_px * 4u);
            for (std::uint32_t y = 0; y < side_px; ++y) {
                const std::size_t src_off =
                    (static_cast<std::size_t>(top_px + y) * capture_w_ + left_px) * 4u;
                const std::size_t dst_off = static_cast<std::size_t>(y) * side_px * 4u;
                std::memcpy(&square[dst_off], &capture_pixels_[src_off],
                            static_cast<std::size_t>(side_px) * 4u);
            }
            auto scaled = downscale_premultiplied(square, side_px, side_px,
                                                  job.size, job.size);
            written = encode_png_bgra(std::move(scaled), job.size, job.size,
                                      job.output);
        }
        window_.reset();
        capture_done_ = false;
        capture_pixels_.clear();
        ++index_;
        if (!written) {
            std::fprintf(stderr, "jing-icon: failed to write %s\n",
                         job.output.c_str());
            ok_ = false;
            (void)app_->stop();
            return;
        }
        std::printf("wrote %s\n", job.output.c_str());
        std::fflush(stdout);
        if (index_ >= jobs_.size()) {
            (void)app_->stop();
        }
    }

    std::unique_ptr<Application> app_;
    std::optional<Window> window_;
    std::vector<RenderJob> jobs_;
    std::vector<std::uint8_t> capture_pixels_;
    std::uint32_t capture_w_ = 0;
    std::uint32_t capture_h_ = 0;
    std::size_t index_ = 0;
    std::size_t current_frames_ = 0;
    bool capture_done_ = false;
    bool capture_failed_ = false;
    bool ok_ = true;
};

void print_usage(const char *argv0) {
    std::fprintf(stderr,
                 "用法: %s --all --out-dir DIR\n"
                 "   或: %s --kind app|tray --size N --out FILE.png\n",
                 argv0, argv0);
}

} // namespace

int main(int argc, char **argv) {
    bool all = false;
    bool tray = false;
    bool have_kind = false;
    bool have_size = false;
    std::uint32_t size = 512;
    std::string out;
    std::string out_dir;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--all") {
            all = true;
        } else if (arg == "--kind" && i + 1 < argc) {
            const std::string_view kind(argv[++i]);
            if (kind != "app" && kind != "tray") {
                print_usage(argv[0]);
                return 2;
            }
            tray = kind == "tray";
            have_kind = true;
        } else if (arg == "--size" && i + 1 < argc) {
            const long parsed = std::strtol(argv[++i], nullptr, 10);
            if (parsed < 4 || parsed > 2048) {
                print_usage(argv[0]);
                return 2;
            }
            size = static_cast<std::uint32_t>(parsed);
            have_size = true;
        } else if (arg == "--out" && i + 1 < argc) {
            out = argv[++i];
        } else if (arg == "--out-dir" && i + 1 < argc) {
            out_dir = argv[++i];
        } else {
            print_usage(argv[0]);
            return 2;
        }
    }

    std::vector<RenderJob> jobs;
    if (all) {
        if (out_dir.empty()) {
            print_usage(argv[0]);
            return 2;
        }
        std::error_code ec;
        std::filesystem::create_directories(out_dir, ec);
        if (ec) return 1;
        for (int s : kAppSizes) {
            jobs.push_back(RenderJob{
                false, static_cast<std::uint32_t>(s),
                out_dir + "/libliui-jing-" + std::to_string(s) + ".png"});
        }
        for (int s : kTraySizes) {
            jobs.push_back(RenderJob{
                true, static_cast<std::uint32_t>(s),
                out_dir + "/libliui-jing-tray-" + std::to_string(s) + ".png"});
        }
    } else {
        if (!have_kind || !have_size || out.empty()) {
            print_usage(argv[0]);
            return 2;
        }
        jobs.push_back(RenderJob{tray, size, out});
    }

    BatchRenderer renderer;
    return renderer.run(jobs) ? 0 : 1;
}
