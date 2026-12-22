# 来源与原作者决定

本文件记录 `libliui` 引用了谁的设计、导入了哪些源码，以及哪些内容是本项目新
确定的。目前仓库已经从 Lyren 导入了部分 MIT 源码用于内部实现；公开 C ABI
现在已包装 Wayland/Vulkan 窗口、Canvas 绘制、输入/IME 事件与中文文本基础，
剪贴板等接口仍待后续扩展。

## 1. 原始项目

| 项 | 值 |
|---|---|
| 项目 | Lyren（弦间） |
| 原作者 | huxint |
| 上游仓库 | <https://github.com/huxint/lyren> |
| 复制基线 | 本地参考仓库 `main` 的 `f1760fbb8da774f95e0cb39ff081160d7a2abad6`（远端 `origin` 为 `huxint/lyren`，本地 fork 为 `wrz1911/lyren`） |
| 许可证 | MIT，Copyright (c) 2026 huxint |
| 本地许可证副本 | [`../licenses/lyren-MIT.txt`](../licenses/lyren-MIT.txt) |
| 详细文件清单 | [`../src/core/detail/LYREN-EXTRACT.md`](../src/core/detail/LYREN-EXTRACT.md) |

`libliui` 未获得 Lyren 原作者的官方背书，也不是上游的官方继任项目或分支。
所有导入文件都在文件头保留了版权、来源提交和许可指引；未以任何方式隐瞒
对 Lyren 源代码的使用。

## 2. 已导入的 Lyren 源码

2026-12-16 从上述固定提交提取了内部实现需要的模块：

- `src/core` 的日志、UTF-8、字符串表工具；
- `src/wl` 的 Wayland display、input、clipboard、surface、window 与协议头；
- `src/gfx` 的 Vulkan context、renderer 与 Image 类型；
- `src/text` 的 Fonts、Shaper、Atlas、样式定义；
- `src/ui` 的 Painter；
- `src/ui` 的即时模式 `Ui`、控件（按钮/输入框/菜单/模态/提示/滑块/标签页/
  开关/tooltip/toast/滚动等）、单行/多行文本编辑、cubic-bezier 与 spring
  动画、`Frames` 帧调度、通用快捷键解析/录制/匹配，以及通用化重写的
  `Theme`；
- 通用图标集（Lyren `assets/icons` 的 ISC 子集）、`text/icons` 和 vendored
  `nanosvg`（zlib 风格许可）；
- 可选 `libliui_image` 模块的 PNG alpha 预乘/反预乘语义（Lyren
  `src/gfx/image.cpp`；改用 libpng 简化内存 API，仅 PNG）；
- `shaders/ui.vert`、`ui.frag`、`prim.glsl`；
- `cmake/Shaders.cmake`、`cmake/WaylandProtocols.cmake`；
- `protocols/wlr-layer-shell-unstable-v1.xml`（该 XML 自身版权为 Drew DeVault，
  其许可文本在 [`../licenses/wlr-layer-shell-unstable-v1.txt`](../licenses/wlr-layer-shell-unstable-v1.txt)）。

放置位置是 `src/core/detail/...`，清单和逐项修改见
[`LYREN-EXTRACT.md`](../src/core/detail/LYREN-EXTRACT.md)；UI 层放置位置是
`src/ui/detail/ui`，清单见
[`src/ui/detail/LYREN-EXTRACT.md`](../src/ui/detail/LYREN-EXTRACT.md)。主要修改为：

- `lyren` 命名空间/注释改为 `libliui`，保持内部 include 路径；
- 图片编解码器最初不导入；2026-12-17 起可选 `libliui_image` 模块提取 Lyren
  PNG 子集，JPEG/WebP/GIF、音频和播放器仍未导入；通用图标资源与 nanosvg
  作为单独许可登记的资产/依赖导入；
- 六套主题、TOML 主题加载、封面取色、舞台/歌词配色字段没有导入；`Theme`
  按 Lyren API 重写为通用版本，只保留 Paper/Obsidian；
- 控件内置的 `More`/`Close`/`Cancel` 标签暂用英文文本；Lyren 的完整
  `core/i18n` 应用词库没有导入；
- `Frames` 帧调度已迁移到 `libliui_ui_internal`，并改用本项目的 sd-event
  `Loop`；
- 图标系统恢复：`text/icons`、`Atlas::icon`、`Painter::icon`；只带通用图标集；
- `wl::Window` 的 `app_id` 改为 `libliui`；
- `Clipboard::set_text` 改为返回 `bool`，让公开剪贴板 ABI 区分设置失败；
- `Display`/`Window` 构造失败、Wayland 连接丢失、无可用字体或 Vulkan 设备等
  原来会 `std::exit` 的内部路径改为抛异常，由公开 C ABI/`Application` 捕获；
- `gfx::Context` 不再依赖 Lyren 的 `sys/config.hpp`；环境变量改为
  `LIBLIUI_VALIDATION`，应用名改为 `libliui`；
- `gfx/image_support.cpp` 是本项目编写的最小缩放实现，用来满足字形图集对
  `gfx::downscale` 的调用；
- `Fonts::face_for` 中依赖 `this` 的静态断言改为 `sizeof` 断言，适配本机
  Clang 23.1.7；
- **没有复制 Lyren 的自研 `Loop`**：`src/core/detail/core/loop.*` 是本项目基于
  systemd `sd-event` 的新实现。

当前内置主题色值只有 Paper/Obsidian 两套；没有导入六套主题、封面取色、
歌词/舞台配色或 TOML 主题加载。

## 3. 沿用自 Lyren 原作者的架构决定

以下决定来自 Lyren 的实现/公开文档，`libliui` 沿用或作为参考：

| 决定 | Lyren 中的依据 | libliui 的处置 |
|---|---|---|
| 原生 Wayland 客户端，不用另一套窗口框架 | [src/wl](https://github.com/huxint/lyren/tree/main/src/wl)、[CMakeLists.txt](https://github.com/huxint/lyren/blob/main/CMakeLists.txt) 中的 Wayland 协议列表 | 已提取 display/window/input/clipboard/surface 并接入 |
| 自研 Vulkan 渲染与即时模式 UI 基础 | [src/gfx](https://github.com/huxint/lyren/tree/main/src/gfx)、[src/ui/ui.hpp](https://github.com/huxint/lyren/blob/main/src/ui/ui.hpp) | 已提取 context/renderer/painter 作为内部实现；公共 ABI 尚待包装 |
| HarfBuzz + FreeType + Fontconfig 文本栈，字形图集与 CJK 排版 | [src/text](https://github.com/huxint/lyren/tree/main/src/text) | 已提取 Fonts/Shaper/Atlas，Fontconfig 仅用于 Linux |
| xdg-decoration、fractional-scale、viewport、text-input-v3 等 Wayland 集成 | [CMakeLists.txt](https://github.com/huxint/lyren/blob/main/CMakeLists.txt) | 已生成这些协议绑定并用于窗口创建 |
| 客户端装饰（CSD）、窗口阴影与缩放手柄 | [src/wl/window.cpp](https://github.com/huxint/lyren/blob/main/src/wl/window.cpp) | 已提取窗口模型并公开 decoration mode、阴影边距/缩放带与有效模式状态；标题栏仍由应用绘制 |
| 帧调度与按需重绘 | [src/ui/frames.hpp](https://github.com/huxint/lyren/blob/main/src/ui/frames.hpp) | 已导入为 `libliui_ui_internal`，使用本项目 sd-event `Loop` |
| 把可复用 UI 代码独立编译成目标 | `lyren_ui`（[CMakeLists.txt](https://github.com/huxint/lyren/blob/main/CMakeLists.txt)） | 已扩展为内部静态目标 `libliui_ui_internal`；公共 `libliui_ui` ABI 尚待包装 |

Lyren 的事件循环是自研 epoll 实现，`libliui` 按用户要求改用 systemd
`sd-event`，这不属于原作者决定。Lyren 没有公共 C ABI、跨平台后端或两层公共
库边界，这些是本项目的新工作。

## 4. 不继承到 GUI 核心的 Lyren 内容

这些内容属于 Lyren 的音乐播放器或特定视觉设计，不进入 `libliui` 核心；其中
媒体相关能力以后可以作为可选模块保留。

- 六套主题色板（Obsidian/Mocha/Twilight/Espresso/Paper/Ivory）、TOML 配色、
  封面感知取色与歌词/桌面歌词专用配色；
- 音乐专用快捷键枚举、`lyrics` 字体角色、播放器舞台/歌词/歌单界面；
- 音频/视频解码、音频输出、网络平台适配、本地音乐库、MPRIS、托盘等；
- `app/view`、`app/model` 和播放器应用外壳；图标资源已提取通用子集，图片
  编解码器当前仅在可选 `libliui_image` 模块中提取 PNG 子集。

GUI 核心只保留两套通用主题（Light = Paper、Dark = Obsidian）和通用控件；
播放器相关模块另行设计成可选编译模块。音频/视频/播放器等模块的源码、许可证
和第三方编解码器义务必须在真正导入时逐项登记。

## 5. 本项目的原创决定

`libliui` 在 Lyren 之上新增的设计——两层公共 API、公共 C ABI 边界（实验性）、
Clang/C++26 统一基线、Linux Wayland/systemd/Vulkan 硬基线、Windows 仅评估与
macOS 无限期延后、模块开关、
Light/Dark 主题、systemd `sd-event` 循环和公开文档体系——由本项目负责，不
冒充 Lyren 原作者的决定。完整清单见 [`DECISIONS.md`](history/DECISIONS.md)。

## 6. 许可与代码导入规则

1. 导入源码前，固定源仓库和提交，记录到本文件和
   [`LYREN-EXTRACT.md`](../src/core/detail/LYREN-EXTRACT.md)；
2. 保留原作者 Copyright 和 MIT 许可文本；每个修改过的文件要保留来源指引，
   并记录修改；
3. 不把上游应用专用代码未经说明地混入公共核心；
4. 复核每个被带入模块的第三方依赖许可证；
5. 每次导入都在 `NOTICE.md`、本文件、源码文件头和构建依赖清单中同步登记；
6. 没有原始作者背书时，不在文档、包名或宣传中暗示官方隶属关系。

## 7. 前期探索

[`yinpanqimen-qt`](https://github.com/wrz1911/yinpanqimen-qt) 是 libliui 之前的
思想与工程探索：它把传统规则拆进 C++26 领域核心、Qt 自绘前端、Wayland/Vulkan
桌面与可验证的测试，并实践了“许愿式编程”和硬平台基线。它不是 libliui 的
代码上游；libliui 沿用 Lyren 来源与自身新增代码，奇门盘面仍作为应用层的
参考与原生切片存在。前期探索留下的是问题、方法和边界，见
[`README.md`](../README.md) 开头与 [`PRINCIPLES.md`](PRINCIPLES.md)。

## 8. md4c（B-758）

Markdown 解析使用 [md4c](https://github.com/mity/md4c) 0.6.0（固定 tag
`v0.6.0`，MIT License，Copyright (c) 2016-2026 Martin Mitáš）：

- 导入文件：`third_party/md4c/md4c.c`、`md4c.h`、`entity.c`、`entity.h`；
- 原因：CommonMark 0.31.2 合规和 GFM 表格/任务列表/删除线/自动链接已经由
  上游实现并持续 fuzz，避免继续扩展行级自研解析器；
- 修改：未修改解析器源码；只新增 `src/ui/public/markdown.cpp` 把 md4c 回调
  映射到现有 `DocumentBuilder`/`DocumentDesc`；
- 许可证与构建登记：`NOTICE.md`、`third_party/md4c/LICENSE.md`、
  `licenses/md4c-MIT.txt`；
- 公开边界：md4c 符号在 `libliui_ui` 内隐藏，对外只暴露
  `libliui_ui_markdown_*` C ABI 与 C++ `markdown.hpp` 包装。
