# Canvas 公开使用导航

> 状态：公开使用说明（2026-12-19）。这不是契约；语义以
> [`CANVAS-CONTRACT.md`](CANVAS-CONTRACT.md) 为准。本文补足 Fresh-Agent
> 验收中暴露的使用顺序、坐标与编译入口问题，不新增 API。

## 1. 公开入口

只包含公共头文件：

```cpp
#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "libliui/core/canvas.hpp"
#include "libliui/core/path.hpp"
#include "libliui/core/gradient.hpp"
#include "libliui/core/image.hpp"
#include "libliui/core/layer.hpp"
#include "libliui/core/text.hpp"
#include "libliui/core/text_layout.hpp"
#include "libliui/core/material.hpp"
```

调用方可以用 pkg-config 找到编译/链接参数：

```sh
clang++ -std=c++26 $(pkg-config --cflags libliui_core libliui_ui) \
  scene.cpp $(pkg-config --libs libliui_core libliui_ui) -o scene
```

`examples/canvas-acceptance/main.cpp` 是完整的公开契约示例；它可以使用构建期
`glslc` 编译自定义着色器，并读取真实窗口捕获。

## 2. 生命周期顺序

一个最小帧循环通常按下面的顺序建立：

```cpp
auto application = Application::create(Backend::Wayland);
Window::Callbacks callbacks{};
callbacks.frame = [&](Canvas &canvas) {
    // 每帧在这里绘制；Path/Text 可以提前创建，Image/Material/Layer 需要在
    // Canvas 存活期间创建并由调用方保存到后续帧。
};
auto window = Window::create(
    *application, Window::Options{960, 640, "Canvas"}, std::move(callbacks));
(void)window->request_frame();
(void)application->run();
```

- `Canvas` 只在帧回调内有效；
- `Image`、`Gradient`、`Material`、`Layer` 的公开创建函数需要当前活动 `Canvas`；
- GPU texture/材质资源销毁是延迟的：`Gradient`/`Image`/旧式 `Texture`/`Layer`
  的句柄在最后一次绘制调用返回后即可销毁，renderer 会把实际 texture 释放推迟
  到本帧提交/读回之后；但销毁后不要再使用该 CPU 句柄。`Material` 句柄也可以
  在最后一次引用它的绘制调用后销毁，其 uniform slot 在 GPU 提交完成后释放；
  `Layer` 保存的是 MaterialId，如果该 Layer 之后还要绘制，必须先清除或替换
  材质再销毁 Material。静态资源跨帧复用仍是性能选择，不是避免悬空引用的唯一
  方法；
- `Layer` 在 `begin_layer`/`end_layer`（或对应 C++ helper）之间使用；销毁前
  不能提前丢弃正在 begin/end 中使用的句柄；`end_layer` 返回后可以销毁句柄，
  GPU texture 的实际释放会延迟到帧边界。

## 3. 对象与 C++ 入口对应

| 契约对象 | 公开 C++ 入口 | 说明 |
|---|---|---|
| Canvas | `libliui::core::Canvas` | 帧内绘制、变换、clip、状态栈；`from_native` 可从帧内原始句柄构造非拥有视图，供 custom leaf 等桥接 |
| Path | `libliui::core::Path` + `fill_path` / `fill_path_paint` / `stroke_path*` | 路径本身可提前构造；绘制函数是自由函数 |
| Paint | `libliui::core::Paint`，`Paint::solid` / `linear_gradient` / `radial_gradient` / `from_image` / `image_pattern` | 可通过 `fill_path_paint`、`stroke_path_paint` 使用 |
| Gradient | `Gradient::create(canvas, stops)` | Paint 的多 stop 渐变色标资源；需要活动 Canvas，绘制调用返回后句柄即可销毁，GPU texture 释放延迟到帧边界 |
| Layer | `Layer::create`、`begin_layer`/`end_layer` | 离屏组、alpha、blend、blur、mask、clip |
| Image | `Image::create(canvas, width, height, premultiplied_rgba, ...)`、`Image::create_ex` | 需要活动 Canvas；输入为预乘像素；`create_ex` 可设置颜色空间、wrap 与 mipmap |
| Text | `Text::create(...)`、`Text::draw(canvas, x, y)` | `create` 不需要 Canvas；`draw` 需要 Canvas |
| Material | `Material::create(canvas, fragment_spirv)`、`create_with_vertex` | SPIR-V 由调用方编译或预编译；需要活动 Canvas |

注意：C++ `Canvas` 类没有包装全部对象模型函数。Path/Paint 的绘制入口是
`path.hpp` 中的自由函数和 helper，不是 `Canvas` 的成员。Layer 的 C++ API
使用类型化 `LayerBlend` / `LayerState`；C 枚举和结构体仍保留在公共 C ABI 中。
`Path` 优先用 `Path::create()` 获取 `std::expected` 失败结果，默认构造的失效
句柄可用 `valid()` 检查。

## 4. 坐标与文字

- Canvas 绘制使用窗口内容逻辑坐标；逻辑尺寸见 `Canvas::size()`，物理捕获
  缓冲尺寸为逻辑尺寸乘以窗口 scale；
- `Text::draw(canvas, x, y)` 的 `(x, y)` 是段落布局框左上角；
- 旧式 `Canvas::draw_text(...)` 的 `y` 是文字基线；同一个场景混用两者时
  需要显式换算；
- 渐变端点、径向中心/半径、Image Paint 的矩形都在 **path-local** 坐标，
  随当前 Canvas 变换；
- `Paint::from_image(..., tint)` 的 tint 是乘色参数；矩形外透明。

### 4.1 虚线描边

C ABI 的 `libliui_core_stroke_style` 末尾追加 `dashes`、`dash_count` 和
`dash_offset`。`dashes` 指向调用期间有效的正有限长度数组，奇数次数组按
Canvas 2D 习惯重复成偶数模式，offset 在每个 subpath 开头重新生效：

```c
const float dashes[] = {10.0f, 5.0f};
libliui_core_stroke_style style = {
    .struct_size = sizeof(style),
    .width = 2.0f,
    .cap = LIBLIUI_CORE_STROKE_CAP_BUTT,
    .join = LIBLIUI_CORE_STROKE_JOIN_MITER,
    .miter_limit = 4.0f,
    .dashes = dashes,
    .dash_count = 2,
    .dash_offset = 0.0f};
libliui_core_canvas_stroke_path_style(canvas, path, color, &style);
```

C++ 直接使用 `StrokeStyle::dashes` / `dash_offset`：

```cpp
libliui::core::StrokeStyle style;
style.width = 2.0f;
style.cap = libliui::core::StrokeCap::butt;
style.dashes = {10.0f, 5.0f};
style.dash_offset = 0.0f;
libliui::core::stroke_path_style(canvas, path, color, style);
```

`dashes` 只在该次调用期间借用；旧 `struct_size` 不包含这些字段时保持实线。
虚线描边复用同一套 cap/join 几何；闭合轮廓跨接缝的虚线段会合并。

### 4.2 多 stop 渐变

`Gradient` 是可复用的不可变 stop 集合，由活动 `Canvas` 创建；创建时复制
stop 并按其 offset 稳定排序，offset 必须在 `[0, 1]`，至少需要两个 stop。
首 stop 之前取首 stop 颜色，末 stop 之后取末 stop 颜色。线性/径向 Paint
的端点、中心和半径，以及 conic 的中心与 `start_angle`，仍在 path-local 坐标：

```c
libliui_core_gradient_stop stops[] = {
    {0.0f, {1.0f, 0.0f, 0.0f, 1.0f}},
    {0.5f, {0.0f, 1.0f, 0.0f, 1.0f}},
    {1.0f, {0.0f, 0.0f, 1.0f, 1.0f}},
};
libliui_core_gradient_desc gradient_desc = {
    .struct_size = sizeof(gradient_desc),
    .stops = stops,
    .stop_count = 3,
};
libliui_core_gradient *gradient = NULL;
libliui_core_gradient_create(canvas, &gradient_desc, &gradient);

libliui_core_paint paint = {
    .struct_size = sizeof(paint),
    .kind = LIBLIUI_CORE_PAINT_LINEAR_GRADIENT,
    .x0 = 0.0f, .y0 = 0.0f, .x1 = 80.0f, .y1 = 0.0f,
    .gradient_object = gradient,
};
libliui_core_canvas_fill_path_paint(canvas, path, &paint);
/* 可以在这里销毁句柄；GPU LUT 的实际释放会延迟到本帧提交之后。
   销毁后不要再使用 gradient。 */
libliui_core_gradient_destroy(gradient);
```

C++ 使用同一资源。下面用帧外 `Background` 演示跨帧缓存；如果只在本帧使用，
最后一次绘制调用之后销毁句柄也是安全的（销毁后不要再用）：

```cpp
#include <array>
#include <optional>
#include "libliui/core/gradient.hpp"

struct Background {
    std::optional<libliui::core::Gradient> gradient;

    void draw(libliui::core::Canvas &canvas,
              const libliui::core::Path &path) {
        if (!gradient) {
            static constexpr std::array<libliui::core::GradientStop, 3>
                stops{{
                    {0.0f, {1.0f, 0.0f, 0.0f, 1.0f}},
                    {0.5f, {0.0f, 1.0f, 0.0f, 1.0f}},
                    {1.0f, {0.0f, 0.0f, 1.0f, 1.0f}},
                }};
            auto created = libliui::core::Gradient::create(canvas, stops);
            if (!created) {
                return;
            }
            gradient.emplace(std::move(*created));
        }
        auto paint = libliui::core::Paint::linear_gradient(
            *gradient, 0.0f, 0.0f, 80.0f, 0.0f);
        libliui::core::fill_path_paint(canvas, path, paint);

    // 以 (64, 64) 为中心、从 +x 顺时针 0 弧度开始。
        auto conic = libliui::core::Paint::conic_gradient(
            *gradient, 64.0f, 64.0f, 0.0f);
        libliui::core::fill_path_paint(canvas, path, conic);
    }
};
```

`Paint::gradient_object`（C++ 字段同名）存在时忽略 `color`/`color2`；没有它时
保持原两色渐变。当前支持 linear、radial 与 conic；conic 用 `x0`/`y0` 作为
中心、`start_angle` 作为从 +x 顺时针的 path-local 弧度。也可以不创建
Gradient，使用两色重载 `Paint::conic_gradient(Color start, Color end, cx, cy, start_angle)`。
渐变颜色在引擎工作空间内按**预乘 alpha** 插值；这是 libliui 的既定语义，
与 Canvas 2D 的不预乘插值规范有意偏离，不承诺浏览器级逐像素一致。

### 4.3 Path 便捷构造

`Path` 提供 rect、ellipse、circle、rounded_rect 与中心 arc，全部生成普通
Path 命令，走现有的填充/描边/clip/命中与几何缓存管线。前四个形状追加新的
闭合 subpath，`arc` 在已有开 subpath 时连接、否则新建，并保持开放：

```cpp
libliui::core::Path shape;
shape.rect({10.0f, 20.0f, 80.0f, 40.0f});
shape.ellipse(120.0f, 40.0f, 30.0f, 20.0f);
shape.circle(40.0f, 100.0f, 18.0f);
shape.rounded_rect({70.0f, 80.0f, 80.0f, 40.0f}, 12.0f);
shape.arc(60.0f, 150.0f, 20.0f, 0.0f, 1.5707963f);
libliui::core::fill_path(canvas, shape, {1.0f, 1.0f, 1.0f, 1.0f});
```

对应的 C ABI 入口为 `libliui_core_path_rect`、`libliui_core_path_ellipse`、
`libliui_core_path_circle`、`libliui_core_path_rounded_rect` 和
`libliui_core_path_arc`。参数均使用逻辑像素/弧度：

- rect 的宽高、ellipse/circle 的半径、arc 的半径必须为正；rounded_rect 的
  半径必须非负，并 clamp 到短边的一半；
- `arc` 的 `start_angle` 和 `sweep_angle` 以 path-local 的 +x 为 0、正
  sweep 为顺时针；sweep 不能为 0，幅值 clamp 到 2π；
- `arc_to` 仍用于从当前点到角点的相切圆角；旋转椭圆可由 Canvas 变换或
  `arc_to` 组合实现。

### 4.4 Image tile/重复图案

Image Paint 默认只在 `x0,y0,x1,y1` 指定的 path-local 矩形内采样。设置
`LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE`（C++ `Paint::set_image_tile()`）后，
忽略该矩形的裁剪，矩形外按 Image 自身的 wrap 采样：

（下面的 `TileScene` 由帧外对象持有；`width`/`height`/`pixels`/`pitch` 来自
资源所有者的像素数据。）

```cpp
struct TileScene {
    std::optional<libliui::core::Image> image;

    bool draw(libliui::core::Canvas &canvas,
              const libliui::core::Path &path) {
        if (!image) {
            auto created = libliui::core::Image::create_ex(
                canvas, width, height, pixels, pitch,
                libliui::core::ImageFilter::linear,
                libliui::core::ColorSpace::srgb,
                libliui::core::PixelFormat::rgba8,
                libliui::core::ImageWrap::repeat);
            if (!created) {
                return false;
            }
            image.emplace(std::move(*created));
        }
        auto paint = libliui::core::Paint::from_image(
            *image, {0.0f, 0.0f, width, height});
        paint.set_image_tile();
        return libliui::core::fill_path_paint(canvas, path, paint)
            .has_value();
    }
};
```

- `ImageWrap::repeat` / `mirror_repeat` 形成重复图案；`clamp_to_edge` 则把
  边缘像素延伸到矩形外；
- tile 的起点和逻辑尺寸由 Paint 的 image 矩形决定，并随 Canvas 变换；
- `Paint::set_image_tile_x()` / `set_image_tile_y()` 或 C flags
  `LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE_X/Y` 只重复一个轴；未选择轴保持矩形
  裁剪并在外侧透明，符合 repeat-x/repeat-y “非重复轴无像素” 的语义；
- CanvasPattern 模式（B-764）：`Paint::image_pattern(image, matrix, repeat)`
  或 C 端 `flags |= LIBLIUI_CORE_PAINT_FLAG_PATTERN`。图案隐式锚定在 Canvas
  逻辑原点 (0,0)，不随当前 `translate/scale/rotate` 变换；`pattern_matrix`
  的 2×3 行主序映射是“pattern 图像像素 → Canvas 逻辑坐标”，默认单位矩阵
  （1 像素 = 1 逻辑像素）；`pattern_repeat` 取
  `PatternRepeat::repeat`/`repeat_x`/`repeat_y`/`no_repeat`，图案重复由
  shader 直接处理，图像 Texture wrap 使用 `clamp_to_edge` 即可；
- C ABI 直接设置 `paint.flags |= LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE`；旧
  Texture 的采样器是 clamp，因此使用旧 Texture 时 tile 表现为边缘延伸；
  `IMAGE_TILE_X/Y` 同样要求 Image wrap 为 repeat/mirror 才形成重复图案。

### 4.5 文本装饰

C++ `TextStyle` 和 C `libliui_text_style.flags` 支持额外两种装饰：

```cpp
libliui::core::TextStyle style{.size = 20.0f, .color = {1.0f, 1.0f, 1.0f, 1.0f}};
style.strikethrough = true;
style.overline = true;
auto text = libliui::core::Text::create("decorated", style, 320.0f);
```

C ABI 使用 `LIBLIUI_TEXT_STYLE_STRIKETHROUGH` 和
`LIBLIUI_TEXT_STYLE_OVERLINE`，与已有的 `LIBLIUI_TEXT_STYLE_BOLD`、
`LIBLIUI_TEXT_STYLE_UNDERLINE` 组合。装饰线属于视觉样式：不改变
measure/hit-test/selection/caret，也不扩展布局高度。`LIBLIUI_TEXT_STYLE_MONO`
（bit 4）选择配置的等宽字体面（代码、日志、对齐列），只改变字形选择，
不改变字号与布局接口，可与上面的装饰位组合。渲染位置优先使用 glyph
字体的度量：underline 取 FreeType `underline_position/thickness`，strikethrough
取 HarfBuzz OS/2 strikeout offset/size，overline 取字体 ascender；字体缺少对应
度量时回退到 `0.45*descent`、`size*6/21`、`ascent`。

`decoration_color`（alpha 0 用文字色）与 `decoration_thickness`
（0 用字体度量，逻辑像素）只覆盖装饰线外观；`italic` 使用 Fontconfig
斜体字面，字体族无斜体时按 Fontconfig 回退（不做合成倾斜）；`family` 与
`weight` 是 run 级选择，`line_height` 是最小行盒高度（逻辑像素，0 自动），
`letter_spacing` 是字素簇之间的额外逻辑像素（>=0），见 B-757。

### 4.6 文本轮廓 Path

`Text::outline(canvas, x, y)` / `libliui_core_text_outline` 使用文本 shaping
结果和字体轮廓生成一个 `Path`，可继续用任意 Paint、描边或 clip：

```cpp
auto text = libliui::core::Text::create(
    "Hello", libliui::core::TextStyle{.size = 48.0f,
                                      .color = {1.0f, 1.0f, 1.0f, 1.0f}},
    320.0f);
if (text) {
    if (auto outline = text->outline(canvas, 20.0f, 40.0f)) {
        libliui::core::fill_path_paint(
            canvas, *outline,
            libliui::core::Paint::solid({0.9f, 0.2f, 0.2f, 1.0f}));
    }
}
```

- `(x, y)` 是段落 top-left，和 `Text::draw` 相同；输出 Path 的几何坐标在
  当前逻辑/path-local 空间，Canvas 变换在填充/描边 Path 时施加；
- 输出 Path 的填充规则设为 non-zero；字形计数为零的空文本产生空 Path；
- 只包含矢量 glyph 轮廓，不包含 underline/strikethrough/overline、阴影；
  颜色字形或位图字形返回 `LIBLIUI_RESULT_UNSUPPORTED`；
- 成功时替换 `out_path` 的几何，失败时 `out_path` 保持不变。

### 4.7 文本布局缓存

同一 `Fonts` 实例内，`measure`/`draw`/`hit_test`/`position`/selection/caret
与 outline 共享内部 BuiltLayout 线程局部 LRU 缓存（上限 16 项）。缓存键包含
完整文本、全部 run 样式（含颜色/装饰/tag/features/face/fallback）和
`max_width`，因此不同宽度、样式或文本不会命中同一布局；缓存只存 glyph
身份与位置，不保存 atlas UV 或 GPU 资源。窗口每帧会新建 Painter，但仍会
命中同一 Fonts 的布局缓存；改变文本、样式或宽度会重新布局。字体族可在
运行期通过 `Application::set_fonts` 切换（B-738，下一帧生效）；调用方需请求
一帧并重建/丢弃旧 LayoutCache（或更换 Fonts 实例）使缓存失效。

## 5. Paint flags

C++ `Paint` 用类型化字段和 setter 表达 blend/filter：

```cpp
Paint paint = Paint::solid({1.0f, 1.0f, 1.0f, 1.0f});
paint.set_blend(PaintBlend::add).set_filter(PaintFilter::blur);
paint.set_blend(PaintBlend::destination_over);
```

支持 normal、additive、multiply、screen、destination-over、destination-out、
source-atop、xor（C++ 枚举名为 `PaintBlend::xor_mode`，避免 C++ 关键字冲突），
以及 source-in/source-out/destination-in/destination-atop/copy（B-596）。
0..7 使用固定混合管线，适用于单个图元 quad 内；8..12 会自动创建临时
full-canvas Layer，在层合成时用固定 blend factor 执行清理源外目标的
Porter-Duff 语义。`LayerBlend` 也支持全部 13 个值（B-595），但只作用于
Layer 的合成区域；需要 Canvas 级语义时优先直接用 Paint，或使用
full-content Layer。

C ABI 的 `libliui_core_paint.flags` 低 2 位是 blend 低两位、bits 2..4 是
filter、bit 5 是 Image tile（`LIBLIUI_CORE_PAINT_FLAG_IMAGE_TILE`）、bit 6
是扩展 blend 位（`LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH`）、bit 7 是第二扩展
blend 位（`LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2`）。模式 4..12 的 flags
编码为 `(mode & 3) | ((mode & 4) ? HIGH : 0) | ((mode & 8) ? HIGH2 : 0)`；
C++ `Paint::c_flags()` 自动完成：

```c
uint32_t mode = LIBLIUI_CORE_PAINT_BLEND_COPY;
paint.flags = (mode & 3u) |
              ((mode & 4u) ? LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH : 0u) |
              ((mode & 8u) ? LIBLIUI_CORE_PAINT_FLAG_BLEND_HIGH2 : 0u);
```

需要直接传 C 结构时，可按 C 头文件注释手算 flags。

颜色矩阵使用行主序 4×5 矩阵：

```cpp
Paint paint = Paint::solid({1.0f, 1.0f, 1.0f, 1.0f});
paint.set_color_matrix({
    0.5f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.5f, 0.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.5f, 0.0f, 0.0f,
    0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
```

每一行是 `(r,g,b,a,offset)`；矩阵作用于工作空间（线性 BT.2020）的 straight
RGBA，clamp 后重新预乘。

阴影/发光使用 `Shadow` 参数（颜色、偏移、模糊半径）：

```cpp
Paint paint = Paint::solid({0.0f, 0.0f, 1.0f, 1.0f});
Shadow shadow{};
shadow.color = {1.0f, 0.0f, 0.0f, 0.5f};
shadow.offset_x = 8.0f;
shadow.blur = 4.0f;
paint.set_shadow(shadow); // 或 paint.set_glow(shadow)，偏移被忽略
```

glow 和 shadow 都先形成染色轮廓，再通过 Layer blur 合成到内容后方。

## 6. 窗口捕获

公共 C ABI 的捕获约定见 `window.h`：

- 调用 `capture_next` 请求下一帧的一次性读回；
- `capture_next_async`（B-764）返回后不阻塞当前帧，回调在后续拥有者帧上
  递送同一份一次性 BGRA8；在途期间其他 capture 请求返回 `INVALID_STATE`；
- 回调收到的是**整窗口、紧密排列的预乘 BGRA8**；
- 回调在线程拥有者上执行，`bgra` 指针仅在回调期间有效；
- 已有一个 capture pending 或窗口尚未 ready 时返回 `INVALID_STATE`；
- 非默认内置颜色模式下，捕获会先转换回 SDR sRGB。

在真实 KWin/本机测试中，第一次 `capture_next` 可以从 frame 回调内发起，并在
后续呈现后收到；仍建议保留 `INVALID_STATE` 重试逻辑。捕获缓冲的宽高要用
`Canvas::size()` 的 scale 换算，不能直接当逻辑尺寸。

## 7. Material shader 最小接口

下面是最小 fragment shader，描述了公开文档之前缺少的 location/push
constant 约定。`glslc --target-env=vulkan1.3 -fshader-stage=frag` 编译为
SPIR-V 后传给 `Material::create(canvas, spirv)`：

```glsl
#version 460
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 0) uniform sampler2D textures[];

layout(push_constant) uniform Push {
    vec4 params; uint source_index;
    float extra0; float extra1; float extra2;
    uint extra_texture0; uint extra_texture1;
    uint extra_texture2; uint extra_texture3;
    vec4 uniform0; vec4 uniform1; vec4 uniform2; vec4 uniform3;
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    vec4 src = texture(textures[nonuniformEXT(pc.source_index)], v_uv);
    out_color = vec4(src.bgr, src.a);
}
```

- 默认顶点阶段已经把 UV 放在 location 0，片元输出在 location 0；
- push_constant 按 `material.h` 的字段顺序和 std430 偏移读取；
- `textures[]` 是绑定在 set 0 / binding 0 的未定长纹理数组；
- 这仍是当前实现约定；若要支持其他语言或更方便的材质入口，需要新的公开
  设计，不能从内部接口猜测。

### 7.1 公开验收中的组合用法（2026-12-22）

[`examples/canvas-acceptance/main.cpp`](../examples/canvas-acceptance/main.cpp)
现在只使用公开头文件，并在真实窗口中同时覆盖：

- Layer filter Material（fragment shader）；
- `Material::create_with_vertex` + vertex/fragment 共享 UBO 镜像几何；
- `paint_from_material` 的 Material Paint（fill，带额外 Image 纹理槽）；
- 上述结果的真实捕获像素断言。

最小组合方式如下（完整程序和 shader 在示例中）：

```cpp
auto filter = libliui::core::Material::create(canvas, fragment_spv);
auto paint_material = libliui::core::Material::create(canvas, paint_frag_spv);
auto vertex_material = libliui::core::Material::create_with_vertex(
    canvas, mirror_vert_spv, sample_frag_spv);

const std::array<float, 4> mirror_ubo{1.0f, 0.0f, 0.0f, 0.0f};
if (vertex_material) {
    (void)vertex_material->set_uniform_buffer(
        std::span<const float>(mirror_ubo));
}
if (paint_material) {
    (void)paint_material->set_texture(0, tint_image);
}

libliui::core::Layer layer;
auto created = libliui::core::Layer::create(canvas);
if (created && filter) {
    layer = std::move(*created);
    (void)libliui::core::set_layer_material(layer, *filter);
}

Paint paint = libliui::core::paint_from_material(*paint_material);
(void)libliui::core::fill_path_paint(canvas, path, paint);
```

当前 v0 的硬限制（最多 4 个额外纹理槽、最多 256 个活跃 Material、112 字节
push constant、256 字节 UBO、RGBA16F 单一输出、Material filter 只接受
`LINEAR_BT2020` Layer）写在 `material.h` 的注释中；完整盘点与后续计划见
[MATERIAL.md](MATERIAL.md)。Material filter 只读取当前 Layer 的内容，
不直接读取 backdrop/其他 Layer/路径 mask；额外输入必须由调用方绑定为
Image 纹理槽（C0 决策见 [`history/MATERIAL-C-DECISIONS.md`](history/MATERIAL-C-DECISIONS.md)）。

## 8. Fresh-Agent 验收记录

2026-12-19 的一次受控验收中，一个全新的外部 Agent只拿到本文档写成的公开
材料子集（`PRINCIPLES`、`CANVAS-CONTRACT`、`AGENT-ACCEPTANCE`、`API-STYLE`
与公开头文件），未读取 `src/`、已有示例或测试，独立写出了一个约 1100 行的
程序；它只使用公开头文件，链接公共库后在真实 Wayland 窗口运行，捕获
1440x960 帧，21/21 项场景/像素检查通过，包含 Path/Paint/Layer/Image/Text/
clip/transform 与一个自定义 Material。

这次验收确认了基本可学习闭包；仍留下一个语义推断点：Material 的
location/push_constant 约定此前只在头文件注释和内部经验里，本文档已补上
最小公开声明。完整的 Fresh-Agent 程序没有进入仓库，以免把演示代码误当
核心 API；验收方法和缺口记录见 [`AGENT-ACCEPTANCE.md`](AGENT-ACCEPTANCE.md)。

## 9. 当前公开 API 已知缺口

- 没有在公开材料中承诺 `capture_next` 可以在 frame 回调内首次发起，只是实测
  可用；
- 公开文档没有提供完整的“最小可编译示例”；本文和
  `examples/canvas-acceptance` 补足基本导航，但完全零推断仍建议使用完整公开
  示例。

这些是 API/文档闭合问题，不是新增功能；`Path::create`、typed Paint/Layer
已补齐（B-573）。


Layer 可以选择离屏编码空间：

```cpp
auto layer = Layer::create(canvas);
if (layer) {
    (void)layer->set_color_space(ColorSpace::srgb);
}
```

`LayerState::color_space` 回报当前空间；blur/mask 合成会解码回工作空间，
Material filter 要求 `linear_bt2020`。
