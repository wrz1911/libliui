# Lyren 源码提取记录

本目录和同仓库的 Wayland/Shader 相关文件包含从 Lyren（弦间）提取的源码。

| 项 | 值 |
|---|---|
| 原作者 | huxint |
| 上游仓库 | <https://github.com/huxint/lyren> |
| 复制基线 | 本地参考仓库 main 的 `<code>f1760fbb8da774f95e0cb39ff081160d7a2abad6</code>`（远端 `origin` 为 `huxint/lyren`，本地 fork `wrz1911/lyren`） |
| 许可证 | MIT，Copyright (c) 2026 huxint |
| 许可证副本 | [`licenses/lyren-MIT.txt`](../../../licenses/lyren-MIT.txt) |
| 提取日期 | 2026-12-16 |

## 已提取文件

大多数文件只做了命名空间/路径清理；下列差异按文件类型记录。

### 核心工具

- `core/log.cpp`、`core/log.hpp`
- `core/string_map.hpp`
- `core/utf8.cpp`、`core/utf8.hpp`

### Wayland 客户端（`wl/`）

- `wl/display.cpp/.hpp`
- `wl/input.cpp/.hpp`
- `wl/clipboard.cpp/.hpp`
- `wl/surface.cpp/.hpp`
- `wl/window.cpp/.hpp`
- `wl/protocols.hpp`

未提取 `wl/layer.cpp/.hpp`；本阶段不做桌面歌词/浮层表面。窗口的 `app_id` 改为
`libliui`。`Display` 和 `Window` 的构造/连接失败路径从 `std::exit` 改为抛出
`std::runtime_error`，由公开 C ABI 捕获并返回错误；丢失连接的回调路径抛异常，
由公开 `Application::run` 捕获，而不是直接退出进程。

### Vulkan 图形（`gfx/`）

- `gfx/context.cpp/.hpp`
- `gfx/renderer.cpp/.hpp`
- `gfx/image.hpp`

改动：

- 去掉对 Lyren `sys/config.hpp` 的依赖，`GpuChoice` 改为本层定义；
- `LIBLIUI_VALIDATION` 替代 `LYREN_VALIDATION`，应用名改为 `libliui`；
- 无可用 Vulkan 1.3 设备时抛异常而不是 `std::exit`；
- 图像编解码实现不提取；`gfx/image_support.cpp` 是本项目按 `gfx::Image` 接口
  写的纯缩放实现，供字形图集使用。

### 文本（`text/`）

- `text/fonts.cpp/.hpp`
- `text/shaper.cpp/.hpp`
- `text/atlas.cpp/.hpp`
- `text/style.hpp`

改动：

- 去掉图标栅格化路径（不提取 `text/icons.cpp/.hpp`、`icons` 数据、nanosvg 依赖）；
- `Atlas::icon` 和 `Painter::icon` 不再提供；
- `Fonts::face_for` 中依赖 `this` 的 `static_assert` 改成 `sizeof` 断言，以兼容
  本机 Clang 23.1.7。
- 找不到可用字体时抛异常而不是 `std::exit`。

### 2D 绘制（`ui/`）

- `ui/painter.cpp/.hpp`
- `ui/theme.hpp`（新写的最小类型层：只保留 `Color`/`TextStyle` 所需字段）

改动：

- 去掉图标绘制入口；
- 不提取 Lyren 的音乐主题、封面取色、歌词字段、配置加载、帧调度和控件层。

### 构建/着色器/协议

- `cmake/Shaders.cmake`、`cmake/WaylandProtocols.cmake`
- `shaders/ui.vert`、`shaders/ui.frag`、`shaders/prim.glsl`
- `protocols/wlr-layer-shell-unstable-v1.xml`

`wlr-layer-shell-unstable-v1.xml` 的 `<copyright>` 块归 Drew DeVault（2017），
许可文本副本见
[`licenses/wlr-layer-shell-unstable-v1.txt`](../../../licenses/wlr-layer-shell-unstable-v1.txt)。

### 不来自 Lyren 的新实现

- `core/loop.hpp/.cpp`：本项目基于 systemd `sd-event` 写的新事件循环，不是
  Lyren 的自研 epoll `Loop`；
- `gfx/image_support.cpp`：仅实现字形缩放所需的 `downscale`；
- `ui/theme.hpp`：最小颜色/文本样式类型。
- `src/core/application.cpp`、`src/core/window.cpp`、`src/core/canvas.cpp`、
  `include/libliui/core/{window,canvas}.{h,hpp}`、C++26 `Window`/`Canvas`
  封装：本项目的公开 C ABI 与封装层。

## 未提取内容

Lyren 的 `src/ui/ui.*`、控件与 shortcut、`frames`、`theme.cpp`、图标资源、
图片解码、音频/PipeWire、网络/provider、`app/view`、`app/model`、播放器应用外壳
均未进入本次提取；后续导入时必须逐项补充本记录、`NOTICE.md`、
`docs/PROVENANCE.md` 和依赖许可。

## 文件级说明

每个提取的 C++ 文件和 Wayland 协议头文件顶部都保留了 Lyren 的版权、来源提交和
MIT 许可指引；无需逐文件重复的许可证全文在
[`licenses/lyren-MIT.txt`](../../../licenses/lyren-MIT.txt)。
