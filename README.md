# libliui（离为火）

> **状态：阶段 1 内部实现已验证，公开窗口 ABI 仍待封装。**
>
> libliui 是从 Lyren（弦间）的自研 GUI 架构中提炼、重新设计公共边界的原生
> C++26 GUI 库。当前已完成 `libliui_core` 的版本/错误、headless
> `Application`、sd-event 运行时，以及内部的 Wayland/Vulkan/文本栈和原生窗口
> 演示；`libliui_ui` 和公开 Window/Canvas ABI 尚未实现。

## 定位

`libliui` 是一个原生即时模式 GUI 库，面向需要直接控制窗口、输入、渲染和
界面行为的桌面程序。它把“库层”和“UI 层”分开，并提供可独立开关的模块。

| 项 | 设计基线 |
|---|---|
| 名称 | libliui（离为火） |
| 语言 | C++26，强制，不降级 |
| 编译器 | Clang 23+；Linux 使用 `clang++`；未来 Windows 也使用 Clang（target 实施时确定） |
| C++ 标准库 | libstdc++ |
| C++ 接口 | 强制 C++26；公共接口只使用标准 C++26，不依赖 GCC/MSVC 私有扩展 |
| CPU 基线 | x86-64-v3；更低 CPU 不支持，不保留运行时回退 |
| 第一平台 | Linux（仅滚动发行版；当前基线 Arch Linux rolling）：Wayland + systemd + Vulkan |
| Linux 回退 | 无 X11、无旧框架、无旧事件循环回退；不支持非滚动发行版 |
| Windows | 当前不实现、不承诺；仅定义最低支持：Windows 11 26H2+、Windows SDK 26H2、Clang + libstdc++、Win32、Vulkan；低于 26H2 不支持 |
| macOS | 以后评估，预留 Cocoa + MoltenVK 后端 |
| 公共层 | `libliui_core`（库层）与 `libliui_ui`（UI 层） |
| UI 模型 | 即时模式；保留对象只用于应用、窗口等资源生命周期 |
| ABI | 稳定 C ABI + C++26 封装；句柄和版本化选项 |
| 主题 | 仅内置 Light（Paper）、Dark（Obsidian） |
| 可选模块 | image、icons、media、player、network 等，可按需编译 |
| 许可证 | MIT，见 [`LICENSE`](LICENSE) |

## 当前实现（0.1.0）

**公开库 `libliui_core`**

- 共享库，C ABI + 头文件式 C++26 封装；
- 已公开：`libliui_core_get_version`、`libliui_core_result_message`、
  `libliui_core_application_create/destroy/run/stop/post`；
- headless 后端使用 systemd `sd-event` + eventfd，支持从任意线程 post/stop；
  `Backend::Wayland` 已保留，但公开 `Application` 的 Wayland 分支尚未接入；
- 共享库只导出 `libliui_core_*` 符号；C ABI 头用 C11 编译测试，C++26 封装
  用 Clang 测试；安装导出 `libliui::core`。

**内部实现 `libliui_core_internal`（尚不安装、不属于公共 ABI）**

- 从 Lyren 固定提交提取的 Wayland、Vulkan、HarfBuzz/FreeType/Fontconfig 文本
  和 Painter，清单见
  [`src/core/detail/LYREN-EXTRACT.md`](src/core/detail/LYREN-EXTRACT.md)；
- 本项目用 systemd `sd-event` 重写的事件循环；
- 原生窗口演示程序 `libliui_wayland_text_demo`，已在 KWin 虚拟 Wayland 会话中
  显示 960×600 窗口并用 Vulkan 1.3 渲染 Obsidian/Paper 两套主题与中文文本；
- 尚未完成：把内部 Window/Canvas/Input/文本接口稳定地封装成公共 C ABI，
  以及 `libliui_ui`、可选模块、Windows。

![libliui 阶段 1 Wayland 窗口](docs/images/stage1-wayland-window.png)

上图是 KWin 虚拟 Wayland 会话中的实际窗口截图；深色面板为 Obsidian 色值，
浅色面板为 Paper 色值，中文由 HarfBuzz/FreeType/Fontconfig 渲染。

构建与测试：

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

在现有 Wayland 会话中运行演示（窗口打开后可用 Escape 退出）：

```sh
./build/libliui_wayland_text_demo --quit-after-ms 5000
```

当前唯一验收环境是 Arch Linux rolling + Clang 23+ + C++26 + libstdc++ +
x86-64-v3 + libsystemd 262+。`dev` preset 已固定使用 Clang/Clang++ 与 Ninja；
CMake 会拒绝非 Linux、非 Clang、非 x86-64-v3、非 C++26/libstdc++ 或不满足
systemd 版本的配置。

## 边界

明确不做：

- 不引入 Qt、GTK、SDL、GLFW、GLib、ImGui 等 UI 或窗口框架；
- 不支持 X11，不提供 X11/XWayland 后端；
- 不提供 OpenGL、D3D 渲染回退；
- 不支持低于 x86-64-v3 的 CPU，也不支持非滚动 Linux 发行版；
- 不支持 Windows 11 26H2 以下版本，也不以 MSVC 编译器为基线；
- 不把播放器或某个应用的专属界面写进 GUI 核心。

`libliui` 不是 Lyren 的官方分支，也不代表 Lyren 原作者对本项目背书。两者的
来源关系、继承的架构决定和许可义务见
[`docs/PROVENANCE.md`](docs/PROVENANCE.md) 与 [`NOTICE.md`](NOTICE.md)。
目前已提取的 Lyren 源码来自提交
`f1760fbb8da774f95e0cb39ff081160d7a2abad6`，MIT 许可和 huxint 版权已随源码
保留；不是原作者背书。

## 文档

- [文档索引](docs/README.md)
- [决策记录](docs/DECISIONS.md)
- [来源与原作者决定](docs/PROVENANCE.md)
- [架构](docs/ARCHITECTURE.md)
- [平台基线](docs/PLATFORMS.md)
- [ABI 策略](docs/ABI-POLICY.md)
- [API 风格](docs/API-STYLE.md)
- [模块](docs/MODULES.md)
- [主题](docs/THEMING.md)
- [测试](docs/TESTING.md)
- [路线图](docs/ROADMAP.md)
- [待补充与实现清单](docs/OPEN-QUESTIONS.md)

## 与现有项目的关系

- **Lyren**：原始架构来源和可选媒体模块来源；媒体、播放器、网络等模块可作为
  可选组件保留。见 `docs/PROVENANCE.md`。
- **libqimen / tyme**：独立的领域库，不依赖 `libliui`；未来的奇门原生 App
  将组合它们。
- **yinpanqimen-qt**：现有 Qt 实现保留为参照，不因本库的设计而改动。

## 当前阶段

阶段 0（设计与归属）已完成；阶段 1（库层骨架）进行中。本轮已完成 CMake/
ABI 基础、sd-event 事件循环、headless 后端及测试。下一步接入原生 Wayland
窗口与 Vulkan 渲染，再补文本、Canvas 和最小示例。
