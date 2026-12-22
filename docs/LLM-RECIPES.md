# LLM 可执行 recipe 索引

> 目标是给模型一组“从意图到最小程序”的可复制起点，而不是再建一个组件库。
> 每个 recipe 都应能用公开头文件编译，并能用 LAP 或公开测试观察结果。
> 现有完整示例和测试是这些片段的真源。
> 当前公共 ABI/API 是实验性的：采用 ABI 方法论，不设冻结目标；
> 0.1.0 不是兼容承诺，recipe 需随当前公开头文件与快照更新。

## 1. 先跑通观察闭环

不需要先写程序：用现有 reference app 验证 LAP 客户端和环境。

```sh
# 启动、握手、describe、observe，并保存真实窗口帧
scripts/lap probe --app build/libliui_ui_preview_demo \
    --capture /tmp/libliui-preview.png --pretty

# 查看应用口头提供的接口（角色、命令、方法与 schema）
scripts/lap call describe --app build/libliui_ui_preview_demo --pretty

# 已有 --agency SOCKET 的进程：只观察
scripts/lap call observe.snapshot --socket /tmp/app.sock --pretty
```

`probe` 返回的 JSON 包含：

```text
protocol / app / capabilities / describe / snapshot / capture
```

若 `capture` 存在，`/tmp/libliui-preview.png` 就是该窗口的直通 alpha PNG。
应用没有 `render` capability 时，不要请求 capture。

### 1.1 可执行 recipe 场景

`examples/llm-recipes/main.cpp` 是这些词和用法的可运行组合：主题化卡片/按钮、
Canvas Path + Paint + Shadow 渐变面板，以及 CanvasAgency 发布的语义对象。
构建后的 target 是 `libliui_llm_recipes_demo`：

```sh
scripts/lap probe --app build/libliui_llm_recipes_demo \
    --capture /tmp/libliui-recipes.png --pretty
```

它的 `snapshot.nodes` 包含 `recipe:object:recipe-card`（panel）和
`recipe:object:recipe-button`（button）；`render.snapshot` 可以被 `lap`
转成 PNG。CTest `core.lap_recipe` 覆盖这条闭环。

### 1.2 最小 LAP starter

[`examples/lap-starter/README.md`](../examples/lap-starter/README.md) 是更小的起点：
保留 LAP host、CanvasAgency、render provider，画布和语义对象留空，**不规定视觉
风格**。它面向“有一个景愿，然后落成自己的程序”的场景，而不是让所有人使用
同一套控件或配色。

```sh
cmake --build build --target libliui_lap_starter
scripts/lap probe --app build/libliui_lap_starter \
    --capture /tmp/lap-starter.png --pretty
```

要在同一个应用/World 上做多步 observe → act → observe，继续使用
`lap run`/`session`/`capture`/`stop`。CTest `core.lap_starter` 验证这个最小
起点能被 `lap probe` 观察、渲染和截图。

## 2. Recipe：用 Canvas 画一张圆角卡片

**意图**：画一块深色圆角卡片，带投影。

**规范词**：`Path::rounded_rect`、`Paint::solid`、`Shadow`、
`Paint::set_shadow`、`fill_path_paint`。

_在帧回调内、`Canvas &canvas` 已有效的上下文中：_

```cpp
auto card = libliui::core::Path::create();
if (card) {
    (void)card->rounded_rect(
        libliui::core::Rect{24.0f, 24.0f, 320.0f, 180.0f}, 16.0f);
    auto paint = libliui::core::Paint::solid(
        {0.07f, 0.09f, 0.14f, 1.0f});
    paint.set_shadow(libliui::core::Shadow{
        .color = {0.0f, 0.0f, 0.0f, 0.35f},
        .offset_x = 4.0f,
        .offset_y = 8.0f,
        .blur = 18.0f});
    (void)libliui::core::fill_path_paint(canvas, *card, paint);
}
```

更完整的同层 recipe 见
[`examples/canvas-acceptance/main.cpp`](../examples/canvas-acceptance/main.cpp)；
它同时覆盖渐变、Path、Material、Layer、Text 与真实窗口捕获。

## 3. Recipe：用 UI 快速元素画按钮/卡片

> 这些快速元素是 demo/reference，不是强制视觉规范；需要自己的风格时，用
> Canvas 原语、Theme token 或自己的绘制 helper 替换它们，但继续遵守同一个
> World/LAP 语义边界。

**意图**：在主题化界面中放一个按钮和一张卡片，而不是手写每个颜色。

```cpp
libliui::ui::Canvas ui(canvas, theme);
(void)libliui::ui::draw_button(
    ui, {24.0f, 24.0f, 140.0f, 40.0f}, "保存",
    libliui::ui::ButtonKind::primary);
const libliui::ui::CardDesc card{
    .title = "卡片", .message = "正文", .footer = "底部"};
if (const auto size = libliui::ui::measure_card(ui, card)) {
    (void)libliui::ui::draw_card(
        ui, {24.0f, 88.0f, size->width, size->height}, card);
}
```

完整控件集合见
[`examples/ui-gallery/main.cpp`](../examples/ui-gallery/main.cpp)；公开交互法
（点击/Tab/Enter）示例见
[`examples/ui-interaction/main.cpp`](../examples/ui-interaction/main.cpp)；
内部控件实现参考
[`examples/ui-preview/main.cpp`](../examples/ui-preview/main.cpp)。

### 3.1 Prototype recipe：巽为风 headless solve → 真实窗口

```cpp
const auto plan = engine.solve(*theme, scene,
                               {size->width, size->height});
if (plan) {
    (void)libliui::xun::draw_plan(canvas.native_handle(), *plan);
}
```

这是可选 prototype：`Engine` 只在调用时存在，`solve` 不需要窗口/GPU；
`draw_plan` 只是把 Plan 映射到公开 Canvas，不建立第二渲染路径。完整真实
窗口例子是 [`examples/xun-card/main.cpp`](../examples/xun-card/main.cpp)
（target `libliui_xun_card_demo`）。

### 3.2 Recipe：公开交互法（InteractionContext）

```cpp
libliui::ui::InteractionContext interaction;
// 每帧：传入自上一帧以来收集的 pointer/key 事件
interaction.begin_frame({pointer_events, key_events});
const auto state = interaction.interact(
    1, {24.0f, 24.0f, 140.0f, 40.0f},
    libliui::ui::InteractionFlags::focusable |
        libliui::ui::InteractionFlags::activatable);
if (state.clicked) { /* 触发动作 */ }
// 绘制仍用 draw_button(...)；state.hovered/pressed/focused/focus_visible 决定外观
interaction.end_frame();
```

- 对象由调用方持有，不绘制、不拥有控件值、不接 World；Tab/Shift+Tab、
  Enter/Space、默认/取消和焦点陷阱见
  [`interaction.hpp`](../include/libliui/ui/interaction.hpp) 与
  [`examples/ui-interaction/main.cpp`](../examples/ui-interaction/main.cpp)。
- 模态/浮层用 `open_scope(id, libliui::ui::InteractionScopeFlags::modal)` 等；
  文本编辑器需要的按键先过滤，文本输入/IME 不交给此层。

### 3.3 Recipe：TextEdit 键位映射

```cpp
// edit 由应用持有；event 是应用已经决定转发给编辑器的 KeyEvent。
auto result = edit.handle_key(event);
if (!result) { /* handle Error */ }
switch (result->action) {
    case libliui::ui::TextEditKeyAction::handled:
        if (result->changed) request_redraw();
        break;
    case libliui::ui::TextEditKeyAction::copy:
        clipboard.set_text(edit.selection());
        break;
    case libliui::ui::TextEditKeyAction::cut:
        clipboard.set_text(edit.selection());
        (void)edit.erase_selection();
        request_redraw();
        break;
    case libliui::ui::TextEditKeyAction::paste:
        // 从剪贴板异步取得文本后调用 edit.insert_text(text)。
        break;
    case libliui::ui::TextEditKeyAction::submit:
        submit(); break;
    case libliui::ui::TextEditKeyAction::cancel:
        clear_focus(); break;
    case libliui::ui::TextEditKeyAction::ignored:
        // 继续交给应用的其他路由（例如 Tab/上下文的快捷键）。
        break;
}
```

- 助手只处理调用方转发的按键，不取焦点、不请求重绘、不做 Tab 遍历；
  `COPY`/`CUT` 保留选区，剪贴板由应用处理；文本输入/IME 仍走
  `apply_text_input`（TextEdit 提供 `event_target()` 时事件适配器只处理
  TEXT_INPUT 与可打印键，不映射特殊键）。
- 方向/Home/End 按逻辑行（`\n`），Ctrl 移动按词或文档边界，Up/Down 在单行
  edit 上返回 ignored；软换行的视觉行移动由 `ui::TextLayout`/应用负责。
  每次调用后按 `changed` 决定是否重绘；IME 状态仍由应用按窗口调用
  `Window::set_text_input`（B-751：帧外修改后要 `request_frame()`）。

## 4. Recipe：多 stop 渐变背景

```cpp
// Background 由帧外对象持有；Canvas/GPU 设备重建时 gradient 需要重建。
struct Background {
    std::optional<libliui::core::Gradient> gradient;

    bool draw(libliui::core::Canvas &canvas) {
        if (!gradient) {
            const libliui::core::GradientStop stops[] = {
                {0.0f, libliui::core::Color{0.05f, 0.08f, 0.18f, 1.0f}},
                {0.6f, libliui::core::Color{0.18f, 0.10f, 0.32f, 1.0f}},
                {1.0f, libliui::core::Color{0.75f, 0.25f, 0.20f, 1.0f}}};
            auto created = libliui::core::Gradient::create(canvas, stops);
            if (!created) {
                return false;
            }
            gradient.emplace(std::move(*created));
        }
        auto paint = libliui::core::Paint::linear_gradient(
            *gradient, 0.0f, 0.0f, 960.0f, 640.0f);
        auto rect = libliui::core::Path::create();
        if (!rect) {
            return false;
        }
        if (!rect->rect({0.0f, 0.0f, 960.0f, 640.0f})) {
            return false;
        }
        return libliui::core::fill_path_paint(canvas, *rect, paint)
            .has_value();
    }
};
```

> 生命周期与性能：`Gradient` 在最后一次绘制调用返回后即可销毁句柄，renderer
> 会把实际 GPU texture 销毁推迟到帧边界（B-611）；销毁后不能再使用该句柄。
> 静态背景仍应跨帧缓存（如上例），逐帧变化的资源可放帧作用域 arena（如
> `std::deque<Gradient>`），因为每帧重建 GPU 资源有成本。第三轮隔离测试曾用
> 局部 Gradient 触发 `VK_ERROR_DEVICE_LOST`，该模式现由延迟 texture 销毁和
> 离屏瞬态资源回归覆盖。

坐标、stop 排序、预乘插值等细则见 [Canvas Usage §4.2](CANVAS-USAGE.md)
和 [Canvas Contract](CANVAS-CONTRACT.md)。

## 5. Recipe：Image tile 与 repeat-x/repeat-y

下面的 `TileScene` 应由帧外对象持有；`width`/`height`/`pixels`/`pitch` 来自
资源所有者的像素数据。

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
            *image, {0.0f, 0.0f, 2.0f, 2.0f});
        paint.set_image_tile_x(); // 或 set_image_tile() / set_image_tile_y()
        return libliui::core::fill_path_paint(canvas, path, paint)
            .has_value();
    }
};
```

`image_tile` 让两轴 tile；`image_tile_x/y` 只让所选轴 tile，未选择轴保持
裁剪且外侧透明。tile 轴按 Image 的 wrap 模式采样。

`Image` 同样是 GPU 资源：在最后一次绘制调用返回后即可销毁句柄，GPU texture
实际释放会延迟到帧边界；销毁后不要继续使用句柄。频繁重复的静态图片仍应跨帧
缓存，以减少重复分配。

## 6. Recipe：给一段文字测量、装饰并转轮廓

```cpp
auto text = libliui::core::Text::create(
    "Hello", libliui::core::TextStyle{
        .size = 48.0f,
        .color = {1.0f, 1.0f, 1.0f, 1.0f},
        .strikethrough = true,
        .overline = true},
    320.0f);
if (text) {
    if (auto measure = text->measure(canvas)) {
        // 用 measure->width / height 做布局
    }
    (void)text->draw(canvas, 40.0f, 80.0f);
    if (auto outline = text->outline(canvas, 40.0f, 80.0f)) {
        // outline 是 Path，可继续 fill_path_paint / stroke_path_paint
    }
}
```

文字装饰位置优先使用 glyph 字体度量；颜色/位图字形无法生成轮廓，会返回
`UNSUPPORTED`。

## 7. Recipe：由 LAP 观察、动作、时间

1. 启动支持 Agency 的参考应用：

```sh
WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/1000 \
  build/libliui_ui_preview_demo --agency /tmp/preview.sock
```

2. 用同一个客户端执行：

```sh
scripts/lap call describe --socket /tmp/preview.sock --pretty
scripts/lap call observe.snapshot --socket /tmp/preview.sock --pretty
```

3. 先读 `describe` 中公开的方法/命令和节点 `actions`，再调用 `act`、
   `input.inject`、`time.control` 或 `command`。不要根据截图坐标猜节点
   id；截图用于验证，不是唯一的语义来源。

### 动作之后怎么观察

- `act`/`command` 返回成功只说明请求被接受或执行；状态变化要再用
  `observe.snapshot` 检查；
- `render.snapshot` 可能先返回最近一次缓存帧并安排下一帧捕获。动作之后若要
  验证视觉结果，应循环请求直到画面/`frame_changed` 变化，不能拿第一次响应
  就断定动作没生效；真实例子见
  [`AGENT-ACCEPTANCE.md`](AGENT-ACCEPTANCE.md) 的动作链验收；
- 多步入口：`scripts/lap run --app ... --socket SOCKET --pid-file PID`
  保留同一个应用进程/World；`scripts/lap session --socket SOCKET
  --script steps.jsonl` 在**同一个 LAP Session** 中按顺序执行 JSONL 步骤，
  步骤可以是 `{"method":"observe.snapshot"}` 或
  `{"capture":"/path.png"}`；`scripts/lap call --socket SOCKET METHOD` 每次
  新建 Session（仍操作同一个 World），`scripts/lap capture --socket ...`
  用于单次截图，最后用 `scripts/lap stop --pid-file PID` 收尾；未指定
  `--socket` 时可用 `lap stop --pid-file PID --cleanup-temp` 删除自动创建的
  临时目录（成功停止默认保留日志）；`lap run` 启动失败会打印日志尾部并
  清理自动目录，需要完整日志时显式传 `--log`。

```sh
scripts/lap run --app build/libliui_ui_preview_demo \
    --socket /tmp/app.sock --pid-file /tmp/app.pid --pretty

scripts/lap session --socket /tmp/app.sock <<'EOF'
# node/action 必须从当前应用的 describe/snapshot 里选，不要猜。
{"method":"observe.snapshot"}
{"capture":"/tmp/before.png"}
{"method":"act","params":{"node":"<node-id>","action":"<action>","args":{}}}
{"method":"observe.snapshot"}
{"capture":"/tmp/after.png"}
EOF

scripts/lap stop --pid-file /tmp/app.pid
```

## 7.1 Recipe：LAP 不够时，做一次原生调试

```sh
# 先在另一个终端/后台启动（或由你自己的服务启动）：
build/libliui_llm_recipes_demo --agency /tmp/recipes.sock &
PID=$!

scripts/lap debug --pid "$PID" --socket /tmp/recipes.sock \
    --capture /tmp/debug.png --pretty
```

异常退出、线程/GPU 同步、Vulkan/Wayland 层问题时，看返回的 `gdb.backtrace`
和 `process`；普通状态/像素问题仍先用 `observe.snapshot` / `render.snapshot`。
`lap debug` 是可选 sidecar，不是新的协议，也不进入核心 ABI。

## 8. 验收方式

- Canvas/UI 片段：优先落到公开测试，如 `core.canvas_core_offscreen`、
  `acceptance.canvas_public`；
- 窗口/LAP 片段：`core.lap_client`（`scripts/lap probe` 对 UI preview 做
  真实握手、snapshot 和 PNG 捕获）；
- 不要为了 recipe 新增内部头依赖；需要新增公开 API 时，按
  [LLM-native 验收](LLM-NATIVE.md) 和 ABI 兼容规则处理。
