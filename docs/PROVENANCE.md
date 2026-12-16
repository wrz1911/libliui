# 来源与原作者决定

本文件记录 `libliui` 引用了谁的设计、具体引用了什么，以及哪些内容是本项目新
确定的。当前仓库尚未包含 Lyren 的源码，只包含设计文档；后续导入源码时，本文件
和 `NOTICE.md` 必须同步更新。

## 1. 原始项目

| 项 | 值 |
|---|---|
| 项目 | Lyren（弦间） |
| 原作者 | huxint |
| 上游仓库 | <https://github.com/huxint/lyren> |
| 许可证 | MIT，Copyright (c) 2026 huxint |
| 本地许可证副本 | [`../licenses/lyren-MIT.txt`](../licenses/lyren-MIT.txt) |

引用依据为上游公开代码与文档；具体实现提取前会固定一个已构建通过的 Lyren
提交，并记录该提交号。`libliui` 未获得 Lyren 原作者的官方背书，也不是上游的
官方继任项目或分支。

目前本仓库**没有复制或私下使用 Lyren 的源代码**；已引用的内容只有公开的
架构决定和默认主题配色数值（Paper/Obsidian，见
[`THEMING.md`](THEMING.md)）。配色数值来自 Lyren 的
[`src/sys/config.hpp`](https://github.com/huxint/lyren/blob/main/src/sys/config.hpp)
和
[`src/ui/theme.cpp`](https://github.com/huxint/lyren/blob/main/src/ui/theme.cpp)，
按 MIT 许可保留原作者归属。后续每次导入代码都会单独记录来源提交和修改内容。

## 2. 沿用自 Lyren 原作者的架构决定

以下决定在 Lyren 中已经由原作者采用，`libliui` 计划沿用；引用位置用于审计
来源，不代表当前仓库已经复制了这些代码。

| 决定 | Lyren 中的依据 | libliui 的处置 |
|---|---|---|
| 原生 Wayland 客户端，不用另一套窗口框架 | [src/wl](https://github.com/huxint/lyren/tree/main/src/wl)、[CMakeLists.txt](https://github.com/huxint/lyren/blob/main/CMakeLists.txt) 中的 Wayland 协议列表 | Linux 后端直接沿用其协议集成方式 |
| 自研 Vulkan 渲染与即时模式 UI | [src/gfx](https://github.com/huxint/lyren/tree/main/src/gfx)、[src/ui/ui.hpp](https://github.com/huxint/lyren/blob/main/src/ui/ui.hpp)、[README](https://github.com/huxint/lyren/blob/main/README.md) | 作为 `libliui_core` / `libliui_ui` 的基础 |
| HarfBuzz + FreeType + Fontconfig 文本栈，字形图集与 CJK 排版 | [src/text](https://github.com/huxint/lyren/tree/main/src/text) | 沿用文本实现思路；Fontconfig 只用于 Linux 后端 |
| xdg-decoration、fractional-scale、viewport、text-input-v3 等 Wayland 集成 | [CMakeLists.txt](https://github.com/huxint/lyren/blob/main/CMakeLists.txt)、[src/wl/window.hpp](https://github.com/huxint/lyren/blob/main/src/wl/window.hpp) | Linux 第一平台直接采用，不回退 X11 |
| 客户端装饰（CSD）、窗口阴影与缩放手柄 | [src/wl/window.cpp](https://github.com/huxint/lyren/blob/main/src/wl/window.cpp) | 纳入 core 窗口模型的设计参考 |
| 帧调度与按需重绘 | [src/ui/frames.hpp](https://github.com/huxint/lyren/blob/main/src/ui/frames.hpp) | 作为运行时帧调度参考 |
| 把可复用 UI 代码独立编译成目标 | `lyren_ui`（[CMakeLists.txt](https://github.com/huxint/lyren/blob/main/CMakeLists.txt)） | 扩展为公共库的 `libliui_core` / `libliui_ui`，但先解除对 `lyren_base` 的依赖 |

## 3. 不继承到 GUI 核心的 Lyren 内容

这些内容属于 Lyren 的音乐播放器或特定视觉设计，不进入 `libliui` 核心；其中
媒体相关能力可以在后续作为可选模块保留。

- 六套主题色板（Obsidian/Mocha/Twilight/Espresso/Paper/Ivory）、TOML 配色、
  封面感知取色与歌词/桌面歌词专用配色；
- 音乐专用快捷键枚举、`lyrics` 字体角色、播放器舞台/歌词/歌单界面；
- 音频/视频解码、音频输出、网络平台适配、本地音乐库、MPRIS、托盘等；
- `app/view`、`app/model` 和播放器应用外壳。

GUI 核心只保留两套通用主题（Light/Dark）和通用控件；播放器相关模块另行设计
成可选编译模块。音频/视频/播放器等模块的源码、许可证和第三方编解码器义务
必须在真正导入时逐项登记。

Lyren 的事件循环是自研实现；`libliui` 按用户要求改用 systemd `sd-event`/
`sd-bus` 是新的平台决定，不归为原作者已有设计。Lyren 没有设计公共 C ABI、
跨平台后端或两层公共库边界，这些均是本项目的新工作。

## 4. 本项目的原创决定

`libliui` 在 Lyren 之上新增的设计——例如两层公共 API、C ABI 稳定边界、
Clang/C++26 统一基线、Linux Wayland/systemd 优先策略、跨平台预留、模块开关、
Light/Dark 主题和公开文档体系——由本项目负责，不冒充 Lyren 原作者的决定。
完整清单见 [`DECISIONS.md`](DECISIONS.md)。

## 5. 许可与代码导入规则

1. 导入 Lyren 源码前，先记录源仓库、提交、文件路径、原作者和许可证；
2. 保留上游 Copyright 和 MIT 许可文本；修改过的文件要记录修改；
3. 不把上游应用专用代码未经说明地混入公共核心；
4. 复核每个被带入模块的第三方依赖许可证；
5. 没有原始作者背书时，不在文档、包名或宣传中暗示官方隶属关系。
