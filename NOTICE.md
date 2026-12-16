# 来源与许可说明

## 原始架构来源

`libliui` 的 GUI 架构设计和实现计划参考了 **Lyren（弦间）**：

- 项目：Lyren（弦间）
- 原作者：huxint
- 上游仓库：<https://github.com/huxint/lyren>
- 许可证：MIT，Copyright (c) 2026 huxint
- 本仓库保留的许可证全文：[`licenses/lyren-MIT.txt`](licenses/lyren-MIT.txt)

具体引用到的架构决定、对应源码位置，以及哪些内容不继承到 `libliui` 核心，
见 [`docs/PROVENANCE.md`](docs/PROVENANCE.md)。

`libliui` 是独立设计的新项目，不是 Lyren 的官方分支；原作者未参与也未因此
对本项目作出背书。若后续导入 Lyren 的源码或修改后的源码，将逐项保留版权声明、
许可证，并记录来源提交与修改内容。

## 本项目

本仓库当前只引用了 Lyren 的公开架构决定和默认配色数值，**没有复制或私下使用
Lyren 的源代码**。Lyren 的版权和许可证始终归原作者所有；后续每次导入代码都会
更新本文件和 `docs/PROVENANCE.md`。

本仓库当前的所有文档及后续原创代码由地天泰以 MIT 许可发布，见
[`LICENSE`](LICENSE)。

## 第三方依赖

当前仓库没有复制任何第三方代码或依赖。实现阶段引入的每个第三方库、字体、
图像/音频解码器等，都必须补充来源、许可证文本和分发义务。

## 当前实现链接的运行库（截至 2026-12-16）

`libliui_core` 动态链接系统提供的运行库，未静态复制第三方源码：

- `libsystemd`（Arch 包 `systemd-libs 262.2-1`，包声明
  `LGPL-2.1-or-later`、`CC0-1.0`、`GPL-2.0-or-later WITH Linux-syscall-note`）；
- `libstdc++`（Arch 包 `libstdc++ 16.2.1+...`，包声明
  `GPL-3.0-or-later WITH GCC-exception-3.1`、`GFDL-1.3-or-later`）。

这里仅记录当前链接事实和包元数据；正式分发前仍需复核并随包提供相应许可文本
与通知。当前没有把 Lyren 源码复制到这个仓库。
