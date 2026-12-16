# 平台基线

> 状态：Linux 为第一平台和当前支持目标；Windows 与 macOS 是预留方向。

## 1. Linux（第一平台）

Linux 目标不是“尽量兼容各种旧桌面”，而是直接采用当前 Wayland/systemd/Vulkan
生态的现代基线。

### 1.1 已验证的开发环境

| 项 | 当前基线 |
|---|---|
| 系统 | Arch Linux rolling |
| systemd | 262+（本机 systemd 262.2-1-arch，libsystemd 262） |
| Wayland | wayland-client 1.26.0+、wayland-protocols 1.50+ |
| 编译器 | Clang 23+（本机 23.1.7） |
| 标准 | C++26，强制 |
| 构建 | CMake 4.x、Ninja、LLD |
| 渲染 | Vulkan |

系统不保留旧发行版、旧 glibc 或旧编译器的兼容承诺。GCC 不是支持的编译基线；
MSVC 不是任何平台的基线。

### 1.2 运行要求

- **Wayland**：唯一支持的显示协议；不支持 X11、XWayland 或其它窗口系统；
- **systemd**：Linux 平台后端使用 `sd-event` 管理事件循环，使用 `sd-bus` 管理
  D-Bus/portal；不保留非 systemd 或 GLib/libdbus 回退；
- **Vulkan**：唯一支持的渲染器；不提供 OpenGL/D3D 回退；
- **现代 Wayland 协议**：至少覆盖窗口、输入、IME、剪贴板、缩放、装饰、激活和
  光标形态；
- 不引入 SDL、GLFW、Qt、GTK、GLib、ImGui 等 UI/窗口框架。

### 1.3 Wayland 协议目标

核心支持范围：

- `xdg-shell`：窗口、尺寸、最小/最大化、全屏、关闭；
- `xdg-decoration`：装饰模式；
- `xdg-activation`：激活/焦点请求；
- `fractional-scale` + `viewporter`：分数缩放与精确表面尺寸；
- `text-input-v3`：IME 预编辑、提交和候选位置；
- `cursor-shape`：系统光标形状；
- `wl_seat`、指针、键盘、触摸、`wl_output`；
- `wl_data_device` / 剪贴板及拖放；
- `xdg-output` 或等价的显示器信息接口。

可选扩展：

- `wlr-layer-shell`（桌面歌词、浮层等）；
- `tablet-v2`、指针约束、相对指针等。

协议缺失时的规则：

- 核心支持所需的协议缺失：报告不支持，不退回 X11 或 XWayland；
- 可选扩展缺失：只禁用对应扩展能力；
- 不把任何平台能力伪装成“跨平台通用行为”。

### 1.4 Linux 媒体/桌面模块

音频输出、媒体解码、网络 provider、托盘等均是可选模块，不属于 GUI core。
Linux 第一版可选媒体播放器可使用 PipeWire；相关模块可以关闭而不影响 core/ui。
是否要求某个可选模块与 systemd 完全绑定，按模块单独定义。

## 2. Windows（预留，当前不承诺）

Windows 当前不在实现和验证范围内，也不做兼容性声明。保留的未来基线：

| 项 | 未来基线 |
|---|---|
| 系统 | Windows 11 26H2+（具体运行时边界在实施时复核） |
| SDK | Windows SDK 26H2（只允许该基线；旧 SDK 不支持） |
| 编译器 | Clang 23+，`clang-cl`，x86_64-pc-windows-msvc |
| 链接器 | LLD |
| 后端 | Win32 窗口 + 输入；TSF IME；DirectWrite 字体枚举；DWM/DPI |
| 渲染 | Vulkan |
| 不支持 | MSVC 编译器、Windows 10 及更早版本、WinUI/XAML/GDI 渲染路径 |

将来加入 Windows 时，只增加平台后端，不修改 core/ui 公共头或 C ABI 的基本
模型。C++ 标准库差异由 C ABI 边界隔离；Windows 仍需要 Windows SDK、UCRT 和
一个兼容的 C++ 标准库实现（通常为 `clang-cl` 搭配最新系统工具链）。

需要区分：Windows SDK 包含 Win32 头文件/库和 UCRT，但不单独提供 C++ 标准库。
`clang-cl` 常规仍搭配 MSVC STL（不使用 `cl.exe`）；如果要求连 MSVC STL 也排除，
需要转入 Clang + libc++ 的 Windows 构建路线，这增加了构建与验证成本，需单独立项。

## 3. macOS（以后评估）

macOS 不进入当前范围。未来通过 Cocoa 窗口后端和 MoltenVK（`VK_EXT_metal_surface`）
接入；公共 API 与 ABI 不变。文档中不承诺时间表。

## 4. 测试/无头平台

`headless` 后端只用于测试、离屏渲染和持续集成，不是对用户承诺的替代显示后端。
它不构建 Wayland 或 systemd 依赖。

## 5. 明确不支持

- X11 / Xlib / XCB / XWayland；
- Windows 10 及更早版本；
- 32 位目标（草案：64 位是唯一目标）；
- GCC/MSVC 作为验证基线；
- Qt、GTK、GLib、SDL、GLFW、ImGui 等框架或兼容层；
- 旧式 OpenGL/D3D 渲染回退。

## 6. Vulkan 基线

Lyren 当前要求 Vulkan 1.3 的现代特性，至少包括 dynamic rendering、
synchronization2、descriptor indexing、buffer device address 等。`libliui`
先以此作为能力基线；是否把最低 API 版本提高到 1.4，见
[`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)。无论版本如何确定，都不保留旧式
渲染路径。
