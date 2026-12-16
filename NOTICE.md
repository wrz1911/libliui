# 来源与许可说明

## Lyren（弦间）

`libliui` 的 GUI 架构来自 **Lyren（弦间）**，并已提取部分 MIT 源码用于内部
Wayland/Vulkan/文本实现：

- 原作者：huxint
- 上游仓库：<https://github.com/huxint/lyren>
- 复制基线：本地参考 fork 的 `main` 提交
  `f1760fbb8da774f95e0cb39ff081160d7a2abad6`（远端 `origin` 为
  `huxint/lyren`）
- 许可证：MIT，Copyright (c) 2026 huxint
- 许可证全文：[`licenses/lyren-MIT.txt`](licenses/lyren-MIT.txt)
- 文件清单、具体修改及未提取内容：[`src/core/detail/LYREN-EXTRACT.md`](src/core/detail/LYREN-EXTRACT.md)

已提取的内容主要在 `src/core/detail/{core,wl,gfx,text,ui}`，以及
`cmake/{Shaders,WaylandProtocols}.cmake`、`shaders/` 和
`protocols/wlr-layer-shell-unstable-v1.xml`。每个提取文件顶部都记录了原作者
版权、来源提交和 MIT 许可位置；本项目没有隐藏这些来源。

提取时没有导入 Lyren 的音频/网络/播放器、应用外壳、音乐主题、图标资源、
图片编解码与控件层。Lyren 的版权和许可证始终归 huxint 所有；`libliui` 不是
Lyren 官方分支，也不代表原作者对本项目背书。

## wlr-layer-shell 协议

`protocols/wlr-layer-shell-unstable-v1.xml` 内嵌的 `<copyright>` 块归
Drew DeVault（2017），其许可文本副本见
[`licenses/wlr-layer-shell-unstable-v1.txt`](licenses/wlr-layer-shell-unstable-v1.txt)。
该文件当前仅用于生成 Wayland 协议绑定，不启用桌面歌词/浮层功能。

## 本项目

本仓库原创文档、`core/loop.*`、公开 C ABI 实现、演示和后续原创实现由地天泰以
MIT 许可发布，见 [`LICENSE`](LICENSE)。导入文件保留各自原许可，不因本项目
MIT 许可而改变。

## 当前构建/运行依赖（截至 2026-12-16）

内部实现链接以下系统库（未静态复制其源码）：

| 库 | Arch 包 | 包声明的许可证 |
|---|---|---|
| libwayland-client | `wayland` | MIT |
| libxkbcommon | `libxkbcommon` | MIT |
| libfreetype | `freetype2` | FTL OR GPL-2.0-or-later |
| libharfbuzz | `harfbuzz` | MIT |
| libfontconfig | `fontconfig` | HPND AND Unicode-DFS-2016 |
| libvulkan | `vulkan-icd-loader` | Apache-2.0 |
| libsystemd | `systemd-libs` | LGPL-2.1-or-later、CC0-1.0、GPL-2.0-or-later WITH Linux-syscall-note |
| libstdc++ | `libstdc++` | GPL-3.0-or-later WITH GCC-exception-3.1、GFDL-1.3-or-later |
| libc | `glibc` | GPL-2.0-or-later、LGPL-2.1-or-later |

这里记录当前链接事实和 Arch 包元数据；正式分发前仍需随包提供或链接相应许可
文本并复核传递依赖。后续导入任何第三方代码或字体、图标、媒体资源时必须继续
更新本文件和文档。
