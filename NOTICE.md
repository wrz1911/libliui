# 来源与许可说明

## Lyren（弦间）

`libliui` 的 GUI 架构来自 **Lyren（弦间）**，并已提取部分 MIT 源码用于内部
Wayland/Vulkan/文本/即时模式 UI 实现：

- 原作者：huxint
- 上游仓库：<https://github.com/huxint/lyren>
- 复制基线：本地参考 fork 的 `main` 提交
  `f1760fbb8da774f95e0cb39ff081160d7a2abad6`（远端 `origin` 为
  `huxint/lyren`）
- 许可证：MIT，Copyright (c) 2026 huxint
- 许可证全文：[`licenses/lyren-MIT.txt`](licenses/lyren-MIT.txt)
- 核心文件清单、具体修改及未提取内容：[`src/core/detail/LYREN-EXTRACT.md`](src/core/detail/LYREN-EXTRACT.md)
- UI 层文件清单与通用化改动：[`src/ui/detail/LYREN-EXTRACT.md`](src/ui/detail/LYREN-EXTRACT.md)

已提取的内容主要在 `src/core/detail/{core,wl,gfx,text,ui}`、
`src/ui/detail/ui`、通用图标集 `assets/icons`，以及
`cmake/{Shaders,WaylandProtocols}.cmake`、`shaders/` 和
`protocols/wlr-layer-shell-unstable-v1.xml`。每个提取文件顶部都记录了原作者
版权、来源提交和许可位置；本项目没有隐藏这些来源。

提取时没有导入 Lyren 的音频/网络/播放器、应用外壳、音乐专用主题/歌词/
歌单、六套主题与 TOML 主题加载、应用词库和 shortcut 动作表。图片编解码器
最初未提取，当前可选 `libliui_image` 模块仅从 Lyren `src/gfx/image.cpp`
提取 PNG alpha 预乘/反预乘语义，改用系统 libpng；JPEG/WebP/GIF 仍未导入。
通用 SVG 图标集和 nanosvg 已作为单独登记的资产/依赖导入，见下文。Lyren 的 MIT 版权和
许可证始终归 huxint 所有；`libliui` 不是 Lyren 官方分支，也不代表原作者对
本项目背书。

## 通用图标资产（Lyren icons）

`assets/icons/` 中的 85 个通用 SVG 图标提取自 Lyren
`assets/icons/`（提交 `f1760fbb8da774f95e0cb39ff081160d7a2abad6`），许可为
**ISC License，Copyright (c) 2026 Lyren Contributors**：

- 许可证副本：[`assets/icons/LICENSE`](assets/icons/LICENSE)、
  [`licenses/lyren-icons-ISC.txt`](licenses/lyren-icons-ISC.txt)；
- 说明与筛选范围：[`assets/icons/README.md`](assets/icons/README.md)；
- Lyren 应用图标、服务/平台 logo 和音乐/歌词 transport 图标没有导入。

## nanosvg

图标 SVG 栅格化使用 vendored 的
[nanosvg](https://github.com/memononen/nanosvg)，固定提交
`239e102ec2c691f2902e20ace2ed36ee4a35cfe6`，zlib 风格许可，Copyright (c)
2013-14 Mikko Mononen：

- 源码与说明：[`third_party/nanosvg`](third_party/nanosvg)；
- 许可证副本：[`third_party/nanosvg/LICENSE.txt`](third_party/nanosvg/LICENSE.txt)、
  [`licenses/nanosvg-zlib.txt`](licenses/nanosvg-zlib.txt)。

可选 `libliui_icons` 模块也复用同一份 nanosvg 头文件做 SVG 栅格化；它不导入
额外图标资产或 Lyren 应用图标。

## md4c

Markdown 解析使用 vendored 的 [md4c](https://github.com/mity/md4c)
0.6.0（tag `v0.6.0`），MIT License，Copyright (c) 2016-2026 Martin Mitáš：

- 源码与说明：[`third_party/md4c`](third_party/md4c)（`md4c.c`/`md4c.h`、
  `entity.c`/`entity.h`）；
- 许可证副本：[`third_party/md4c/LICENSE.md`](third_party/md4c/LICENSE.md)、
  [`licenses/md4c-MIT.txt`](licenses/md4c-MIT.txt)。

它编译进 `libliui_ui`，不导出为公开符号，也不要求使用方单独链接 md4c；
本项目的 Markdown 渲染和 Markdown 输入辅助由该解析器与公开 C ABI 桥提供。

## nlohmann_json

内部 Agency Core 的 JSON-RPC 编解码使用系统
[nlohmann_json](https://github.com/nlohmann/json)（3.12.0），MIT License，
Copyright (c) 2013-2022 Niels Lohmann。它只作为头文件构建依赖，不修改源码；
许可证副本见 [`licenses/nlohmann-json-MIT.txt`](licenses/nlohmann-json-MIT.txt)。

## wlr-layer-shell 协议

`protocols/wlr-layer-shell-unstable-v1.xml` 内嵌的 `<copyright>` 块归
Drew DeVault（2017），其许可文本副本见
[`licenses/wlr-layer-shell-unstable-v1.txt`](licenses/wlr-layer-shell-unstable-v1.txt)。
该文件当前仅用于生成 Wayland 协议绑定，不启用桌面歌词/浮层功能。

## KWin fake-input 测试协议

`protocols/fake-input.xml` 来自 KDE Plasma Wayland Protocols
（`https://invent.kde.org/libraries/plasma-wayland-protocols`，提交
`81f22d75443d225e50d797f3888e2a6a3c308331`），其内嵌 `<copyright>` 归
Martin Gräßlin（2015），SPDX 标识为 LGPL-2.1-or-later，许可文本副本见
[`licenses/LGPL-2.1-or-later.txt`](licenses/LGPL-2.1-or-later.txt)。
该文件仅用于 `tests/integration` 的 KWin 触控端到端测试与协议注入器构建，
不链接进 `libliui_core`、`libliui_ui`、`libliui_image` 或 `libliui_net`
产品库，也不作为公开依赖。

## 本项目

本仓库原创文档、`core/loop.*`、公开 C ABI 实现、演示和后续原创实现由地天泰以
MIT 许可发布，见 [`LICENSE`](LICENSE)。导入文件保留各自原许可，不因本项目
MIT 许可而改变。

## FriBidi

Unicode 双向算法分析使用系统 [FriBidi](https://github.com/fribidi/fribidi)
（1.0.18+），LGPL-2.1-or-later，Copyright (C) 2004 Sharif FarsiWeb, Inc. 等。
核心只链接系统动态库，不复制其源码；许可证文本副本见
[`licenses/fribidi-LGPL-2.1-or-later.txt`](licenses/fribidi-LGPL-2.1-or-later.txt)。

## ICU

内部 UI 的本地化格式化使用系统 [ICU](https://icu.unicode.org/)
（Unicode-3.0，动态链接），不复制其源码；许可证文本副本见
[`licenses/icu-UNICODE-LICENSE.txt`](licenses/icu-UNICODE-LICENSE.txt)。

## 可选网络模块

`libliui_net` 是本项目基于系统 libcurl easy API 的新实现（同步 HTTP(S)
请求），不从 Lyren 导入网络/provider 源码。libcurl 保持系统动态链接，
使用 curl 许可证，副本见 [`licenses/curl.txt`](licenses/curl.txt)；
模块只支持 `http,https` 协议，不提供异步事件循环、cookie 持久化、账号或
媒体 provider 语义。

## 可选音频解码模块

`libliui_media_audio_decode` 使用系统 libsndfile 读取音频文件并输出交错
float32 PCM；libsndfile 保持动态链接，许可证为 LGPL-2.1-or-later，副本见
[`licenses/libsndfile-COPYING.txt`](licenses/libsndfile-COPYING.txt)。
模块本身是新实现，不从 Lyren 导入解码器或应用媒体库。

## 可选本地媒体扫描模块

`libliui_media_local` 使用系统 TagLib 读取本地音频文件元数据；TagLib 保持
动态链接，许可证为 LGPL-2.1-only 与 MPL-1.1，副本见
[`licenses/taglib-COPYING.LGPL.txt`](licenses/taglib-COPYING.LGPL.txt) 与
[`licenses/taglib-COPYING.MPL.txt`](licenses/taglib-COPYING.MPL.txt)。
模块本身是新实现，不从 Lyren 导入应用媒体库。

## 可选音频输出模块

`libliui_media_audio_output` 使用系统 PipeWire 的 stream API 输出
浮点 PCM；PipeWire 保持动态链接，许可证为 MIT，副本见
[`licenses/pipewire-MIT.txt`](licenses/pipewire-MIT.txt)。
模块本身是新实现，不从 Lyren 导入音频输出或应用媒体库。

## 可选传统历法模块（tyme4cpp）

`libliui_ui_calendar` 链接独立的 C++26 历法库
[tyme4cpp](https://github.com/wrz1911/tyme4cpp)（公共 CMake 包
`tyme::tyme`），使用其公历/农历、节气、八字四柱与黄历日数据，不复制或修改
其源码。tyme4cpp 是 `6tail/tyme4cpp` 的独立 fork，许可证为 MIT
（Copyright (c) 2025 6tail），IAU 2000B 章动部分改编自 ERFA
（BSD-3-Clause）。副本见
[`licenses/tyme4cpp-MIT.txt`](licenses/tyme4cpp-MIT.txt)、
[`licenses/tyme4cpp-erfa-BSD-3-Clause.txt`](licenses/tyme4cpp-erfa-BSD-3-Clause.txt)
与 [`licenses/tyme4cpp-NOTICE.md`](licenses/tyme4cpp-NOTICE.md)。
第五柱“刻”与年上取月/日上取时/时上取刻候选由本项目基于 tyme 规则与
`yinpanqimen-qt` 已有刻柱公式实现，未迁入奇门应用专属界面、盘面或神煞
文本。模块只在 `LIBLIUI_BUILD_UI_CALENDAR=ON` 时构建；关闭时基础
`libliui_ui` 不依赖 tyme。

## 当前构建/运行依赖（截至 2026-12-17）

内部实现链接以下系统库（未静态复制其源码）：

| 库 | Arch 包 | 包声明的许可证 |
|---|---|---|
| libwayland-client | `wayland` | MIT |
| libxkbcommon | `libxkbcommon` | MIT |
| libfreetype | `freetype2` | FTL OR GPL-2.0-or-later |
| libharfbuzz | `harfbuzz` | MIT |
| libunibreak | `libunibreak` | custom:zlib/libpng（见 [`licenses/unibreak-zlib.txt`](licenses/unibreak-zlib.txt)） |
| libfribidi | `fribidi` | LGPL-2.1-or-later（见 [`licenses/fribidi-LGPL-2.1-or-later.txt`](licenses/fribidi-LGPL-2.1-or-later.txt)） |
| libicuuc/libicui18n | `icu` | Unicode-3.0（见 [`licenses/icu-UNICODE-LICENSE.txt`](licenses/icu-UNICODE-LICENSE.txt)） |
| libfontconfig | `fontconfig` | HPND AND Unicode-DFS-2016 |
| libvulkan | `vulkan-icd-loader` | Apache-2.0 |
| libsystemd | `systemd-libs` | LGPL-2.1-or-later、CC0-1.0、GPL-2.0-or-later WITH Linux-syscall-note |
| nlohmann_json | `nlohmann-json`（仅 Agency Core 协议实现构建依赖） | MIT（见 [`licenses/nlohmann-json-MIT.txt`](licenses/nlohmann-json-MIT.txt)） |
| libpng | `libpng`（可选 `libliui_image`） | libpng-2.0（见 [`licenses/libpng-2.0.txt`](licenses/libpng-2.0.txt)） |
| libcurl | `curl`（可选 `libliui_net`） | curl（见 [`licenses/curl.txt`](licenses/curl.txt)） |
| libsndfile | `libsndfile`（可选 `libliui_media_audio_decode`） | LGPL-2.1-or-later（见 [`licenses/libsndfile-COPYING.txt`](licenses/libsndfile-COPYING.txt)） |
| TagLib | `taglib`（可选 `libliui_media_local`） | LGPL-2.1-only、MPL-1.1（见 [`licenses/taglib-COPYING.LGPL.txt`](licenses/taglib-COPYING.LGPL.txt)、[`licenses/taglib-COPYING.MPL.txt`](licenses/taglib-COPYING.MPL.txt)） |
| PipeWire | `libpipewire`（可选 `libliui_media_audio_output`） | MIT（见 [`licenses/pipewire-MIT.txt`](licenses/pipewire-MIT.txt)） |
| tyme4cpp | 独立 CMake 包 `tyme::tyme`（可选 `libliui_ui_calendar`） | MIT + ERFA BSD-3-Clause（见 `licenses/tyme4cpp-*`） |
| libstdc++ | `libstdc++` | GPL-3.0-or-later WITH GCC-exception-3.1、GFDL-1.3-or-later |
| libc | `glibc` | GPL-2.0-or-later、LGPL-2.1-or-later |

这里记录当前链接事实和 Arch 包元数据；正式分发前仍需随包提供或链接相应许可
文本并复核传递依赖。后续导入任何第三方代码或字体、图标、媒体资源时必须继续
更新本文件和文档。
