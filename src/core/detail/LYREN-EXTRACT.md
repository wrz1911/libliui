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

`Clipboard::set_text` 改为返回 `bool`，供公开剪贴板 ABI 区分设置失败；其余
剪贴板行为保持原实现。

### Vulkan 图形（`gfx/`）

- `gfx/context.cpp/.hpp`
- `gfx/renderer.cpp/.hpp`
- `gfx/image.hpp`

改动：

- 去掉对 Lyren `sys/config.hpp` 的依赖，`GpuChoice` 改为本层定义；
- `LIBLIUI_VALIDATION` 替代 `LYREN_VALIDATION`，应用名改为 `libliui`；
- 无可用 Vulkan 1.3 设备时抛异常而不是 `std::exit`；
- 图像编解码实现最初不提取；2026-12-17 起从同一 Lyren 提交的
  `src/gfx/image.cpp` 提取 PNG 编解码所需的 alpha 预乘/反预乘语义到可选模块
  [`src/image/image.cpp`](../../image/image.cpp)，改用 libpng 简化内存 API，
  仅支持 PNG；JPEG/WebP/GIF、裁剪、缩放、调色板与封面取色未提取。
  `gfx/image_support.cpp` 仍是本项目按 `gfx::Image` 接口写的纯缩放实现，供
  字形图集使用。

### 文本（`text/`）

- `text/fonts.cpp/.hpp`
- `text/shaper.cpp/.hpp`
- `text/atlas.cpp/.hpp`
- `text/style.hpp`

改动：

- 提取 `text/icons.cpp/.hpp`，保留通用图标栅格化路径；`app_icon_svg()` 与
  Lyren 应用图标不提取；
- `Atlas::icon` 和 `Painter::icon` 已恢复，图标数据来自通用 SVG 子集；
- 通用图标集位于 [`assets/icons`](../../../assets/icons)，使用 ISC License
  （Copyright (c) 2026 Lyren Contributors）；`nanosvg` 作为 vendored 依赖放在
  [`third_party/nanosvg`](../../../third_party/nanosvg)，使用 zlib 风格许可；
  Lyren 应用图标、服务/平台 logo、音乐与歌词 transport 图标未包含；
- 运行时图标注册表（`register_icon`/`unregister_icon`）是 libliui 新增的
  扩展，不属于 Lyren 原实现；
- `Fonts::face_for` 中依赖 `this` 的 `static_assert` 改成 `sizeof` 断言，以兼容
  本机 Clang 23.1.7。
- 找不到可用字体时抛异常而不是 `std::exit`。

### 2D 绘制（`ui/`）

- `ui/painter.cpp/.hpp`
- `ui/types.hpp/.cpp`（从 `ui/theme.hpp` 拆出的 `Color`/`TextStyle` 类型）

改动：

- `Painter::icon` 已恢复，使用通用图标集；
- Lyren 的音乐主题/封面取色/歌词字段/配置加载不提取；通用主题和 UI
  控件层已迁移到 [`src/ui/detail`](../../ui/detail/LYREN-EXTRACT.md)。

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
- `core/system_appearance.hpp/.cpp`：基于 sd-bus 读取 XDG portal Settings
  的本项目实现（reduced-motion/contrast）；
- `gfx/image_support.cpp`：仅实现字形缩放所需的 `downscale`;
- `src/image/image.cpp`：可选 `libliui_image` 模块的 PNG 编解码实现，基于
  Lyren `src/gfx/image.cpp` 的 PNG alpha 语义改用 libpng 简化内存 API，
  C ABI/C++26 封装和错误映射为本项目新增；
- `ui/types.hpp/.cpp`：从 Lyren 类型拆分并实现的通用 `Color`/`TextStyle` 类型。
- `text/grapheme.hpp/.cpp`：本项目新增的 UAX #29 grapheme cluster 分段，
  使用系统 libunibreak；
- `Painter::wrap_into` 改为使用系统 libunibreak 的 UAX #14 行断机会，
  保留 Lyren 的字形宽度与平衡换行算法；
- `src/core/application.cpp`、`src/core/window.cpp`、`src/core/canvas.cpp`、
  `include/libliui/core/{window,canvas}.{h,hpp}`、C++26 `Window`/`Canvas`
  封装：本项目的公开 C ABI 与封装层。
- `xdg-toplevel-icon-v1` 协议绑定与窗口图标名称支持：本项目新增的可选
  Wayland 扩展；像素图标通过 wl_shm ARGB8888 缓冲提供。

## 未提取内容

Lyren 的六套主题/TOML 主题加载、`core/i18n.*` 完整应用词库、
`ui/shortcuts.*` 应用动作表、JPEG/WebP/GIF 图片解码、音频/PipeWire、网络/provider、
`app/view`、`app/model`、播放器应用外壳均未进入本次提取；UI 通用层的提取见
[`src/ui/detail/LYREN-EXTRACT.md`](../../ui/detail/LYREN-EXTRACT.md)。后续导入
时必须逐项补充本记录、`NOTICE.md`、`docs/PROVENANCE.md` 和依赖许可。

## 文件级说明

每个提取的 C++ 文件和 Wayland 协议头文件顶部都保留了 Lyren 的版权、来源提交和
MIT 许可指引；无需逐文件重复的许可证全文在
[`licenses/lyren-MIT.txt`](../../../licenses/lyren-MIT.txt)。
