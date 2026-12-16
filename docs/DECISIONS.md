# 决策记录

本文件把决定按来源和确定程度分开：

- **已定**：用户已经明确的项目约束，按当前目标执行；
- **继承**：Lyren 原作者已经采用的架构决定，`libliui` 沿用并标注来源；
- **草案**：为公共库可维护性提出的设计建议，冻结前可以讨论。

Lyren 来源的完整依据见 [`PROVENANCE.md`](PROVENANCE.md)。未决的技术细节在
[`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md) 跟踪。

## 已定

| ID | 决定 | 来源 |
|---|---|---|
| A-01 | 项目名 `libliui`（离为火），作为独立的通用 GUI 库，不是某个应用的内部模块 | 用户 |
| A-02 | Linux 是第一平台；当前只承诺 Linux，Windows 以后补齐 | 用户 |
| A-03 | Linux 只支持原生 Wayland，完全不要 X11；不保留 X11/XWayland 回退 | 用户 |
| A-04 | Linux 直接绑定最新 Wayland + systemd + Vulkan 基线，不做旧框架兼容；systemd 作为 Linux 平台基线的一部分 | 用户 |
| A-05 | C++26 是强制语言基线；不维护 C++20/23 回退 | 用户 |
| A-06 | 编译器基线统一为 Clang 23+：Linux 用 `clang++`，Windows 未来用 `clang-cl`；不以 GCC/MSVC 编译器为基线 | 用户 |
| A-07 | Windows 当前不保证兼容，待 Linux 基础完成后再补；未来基线为 Windows 11 26H2、Windows SDK 26H2、Win32、Vulkan；运行时下限实施时复核 | 用户 |
| A-08 | macOS 暂不做，只预留平台后端接口 | 用户 |
| A-09 | 框架分为库层 `libliui_core` 与 UI 层 `libliui_ui`；依赖只能从 UI 指向库 | 用户 |
| A-10 | UI 采用即时模式；只对应用、窗口、事件循环等资源使用保留对象 | 用户 + Lyren 既有方向 |
| A-11 | 内置主题只保留 Light、Dark 两套；自定义主题由用户以后扩展 | 用户 |
| A-12 | 模块化从一开始成立：媒体、播放器、网络等作为可选模块，可编译也可不编译 | 用户 |
| A-13 | 不引入 Qt、GTK、SDL、GLFW、GLib、ImGui 等外部 UI/窗口框架；不保留旧框架支持 | 用户 |
| A-14 | 渲染统一使用 Vulkan；不保留旧渲染路径 | 用户 |
| A-15 | 先写文档并写清对 Lyren 原作者决定的引用，再开始实现 | 用户 |
| A-16 | 奇门 App 作为该库的第一个实验性应用；Lyren 为参考来源和可选媒体模块来源 | 用户 |

## 继承自 Lyren

| ID | 决定 | 依据 |
|---|---|---|
| I-01 | 直接用原生 Wayland 客户端协议，不用另一套窗口抽象 | [src/wl](https://github.com/huxint/lyren/tree/main/src/wl) |
| I-02 | 即时模式 UI 与自研 Vulkan 2D/文本渲染 | [src/ui](https://github.com/huxint/lyren/tree/main/src/ui)、[src/gfx](https://github.com/huxint/lyren/tree/main/src/gfx) |
| I-03 | HarfBuzz + FreeType + Fontconfig（Linux）文本栈，字形图集与 CJK 换行 | [src/text](https://github.com/huxint/lyren/tree/main/src/text) |
| I-04 | 支持文本输入法、剪贴板、分数缩放和客户端装饰，不退回 X11 | [src/wl](https://github.com/huxint/lyren/tree/main/src/wl) |
| I-05 | 以 `lyren_ui` 作为可复用 UI 代码的初步边界 | [CMakeLists.txt](https://github.com/huxint/lyren/blob/main/CMakeLists.txt) |

## 草案

| ID | 设计提案 | 说明 |
|---|---|---|
| P-01 | 公共二进制边界采用稳定 C ABI，主要 C++ 使用 C++26 封装 | 跨编译器/跨语言与长期 ABI 稳定性；细节见 [`ABI-POLICY.md`](ABI-POLICY.md) |
| P-02 | CMake package 以 `libliui_core` / `libliui_ui` 导出，模块独立 target | 目标名和选项在 [`MODULES.md`](MODULES.md) |
| P-03 | 结构体带 `struct_size` / `abi_version`，字段只追加；对象使用不透明句柄 | 未来扩展需要 |
| P-04 | Linux 事件循环使用 systemd `sd-event`，D-Bus 使用 `sd-bus`，不回退 GLib/libdbus | 对齐 systemd 原生基线 |
| P-05 | 以 Lyren 已验证的 Vulkan 1.3 现代特性集作为起点，不保留旧式渲染路径 | 是否把最低版本抬到 1.4 见待确认清单 |
| P-06 | 主题语义 token 使用可追加的 token 标识；未来允许用户自建主题，但核心只随附 Light/Dark | 用户主题是扩展能力，不是内置预设 |
| P-07 | 文档先行；公共头、ABI 规则和决策记录随实现同步维护 | 用户要求 |
| P-08 | 先用 headless 后端和真实 Linux Wayland 会话验收，再接奇门 App | 降低 UI/平台耦合风险 |

后续新增或更改决定时追加新条目并写明原因，不修改已有决定的来源归属。
