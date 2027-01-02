# 平台基线

> 状态：Linux 是唯一支持目标与硬基线；Windows 仅保留评估，不承诺支持；macOS 无限期延后。
>
> 当前阶段（用户 2026-12-19 锁定）：只依赖并验收本机 Arch Linux / KDE
> Plasma / KWin 6.8.4 / Wayland 环境，目标是先把产品做出来；具体发行版适配、
> 其他桌面/硬件环境和跨环境测试留到后期，不提前改变本基线。

## 1. Linux（唯一支持目标与硬基线）

Linux 目标不是“尽量兼容各种旧桌面”，而是直接采用当前 Wayland/systemd/Vulkan
生态的现代基线。

### 1.1 已验证的开发环境

| 项 | 当前基线 |
|---|---|
| 系统 | Arch Linux rolling（唯一验证基线；非滚动发行版不支持） |
| systemd | 262+（本机 systemd 262.2-1-arch，libsystemd 262） |
| Wayland | wayland-client 1.26.0+、wayland-protocols 1.50+ |
| 编译器 | Clang 23+（本机 23.1.7） |
| C++ 标准库 | libstdc++ |
| CPU | x86-64-v3（AVX2/FMA/BMI2 等基线；更老 CPU 不支持） |
| 标准 | C++26，强制 |
| 构建 | CMake 4.x、Ninja、LLD |
| 渲染 | Vulkan |
| Unicode 分段 | libunibreak 7.0+（grapheme/UAX #29、行断/UAX #14） |
| Unicode 双向 | FriBidi 1.0.18+（UAX #9 级别分析） |
| 本地化格式化 | ICU 78+（MessageFormat、NumberFormat、DateFormat） |

系统不保留旧发行版、旧 glibc 或旧编译器的兼容承诺。GCC 不是支持的编译基线；
MSVC 不是任何平台的基线。

Linux 只支持滚动发行版；当前唯一验收环境是 Arch Linux rolling。非滚动发行版
不在支持或测试范围内。

### 1.2 CPU 基线

- 目标架构为 x86-64；最低微架构等级为 **x86-64-v3**；
- 核心代码可以直接使用 x86-64-v3 基线能力（AVX2、FMA、BMI1/BMI2 等），
  不为更早 CPU 保留运行时降级分支；
- 更高的 CPU 特性可以通过显式的构建选项或运行时分派利用，但不作为最低运行
  前提；
- 低于 x86-64-v3 的 CPU 直接放弃支持；
- 当前不把 ARM64 等其它架构列为支持目标。

代码实现应优先利用 x86-64-v3 提供的现代指令和向量能力，而不是继续沿用为
极老 CPU 设计的保守写法。

### 1.3 运行要求

- **Wayland**：唯一支持的显示协议；不支持 X11、XWayland 或其它窗口系统；
- **systemd**：Linux 平台后端使用 `sd-event` 管理事件循环，使用 `sd-bus` 管理
  D-Bus/portal；不保留非 systemd 或 GLib/libdbus 回退；
- **Vulkan**：唯一支持的渲染器；不提供 OpenGL/D3D 回退；
- **现代 Wayland 协议**：至少覆盖窗口、输入、IME、剪贴板、缩放、装饰、激活和
  光标形态；
- 不引入 SDL、GLFW、Qt、GTK、GLib、ImGui 等 UI/窗口框架。

### 1.4 链接模型

- 默认构建共享库；`LIBLIUI_BUILD_STATIC=ON` 额外生成自包含的
  `liblibliui_core.a`，并安装 `libliui::core_static` 与静态 pkg-config 元数据；
- 静态归档只包含 libliui 自身对象；libsystemd、glibc、Wayland、Vulkan loader、
  文本栈等系统依赖保持动态链接；
- 不把完全静态可执行文件作为 Linux 基线的要求；LGPL 静态再链接义务和
  Vulkan ICD 运行时加载是直接原因；
- 同一进程禁止混用静态版和共享版核心。细节见
  [`STATIC-LINKING.md`](STATIC-LINKING.md)。

### 1.5 Wayland 协议目标

核心支持范围：

- `xdg-shell`：窗口、尺寸、最小/最大化、全屏、关闭；
- `xdg-decoration`：装饰模式；
- `xdg-activation`：激活/焦点请求；
- `fractional-scale` + `viewporter`：分数缩放与精确表面尺寸；
  缺少 `wp_fractional_scale_manager_v1` 时回退到 1x 整数比例并继续运行；
- `text-input-v3`：IME 预编辑、提交和候选位置；绑定版本 2（旧合成器回退
  1），v2 光标矩形随下一个 `wl_surface.commit` 生效；按 surface 保存状态，
  leave 清 preedit，surrounding 按 UTF-8 安全窗口限制在 4000 字节内。
  B-756 已把 content purpose/hint、`text_change_cause` 与 v2 action/language/
  preedit_hint、available actions、输入面板请求和字段重新 enable 接入
  公共状态/事件；P2 边界与实验性 xx 协议主动不做，见
  `history/IME-RESEARCH.md` §9。用户手测只确认基础回归、字段切换和
  preedit 范围；`text_change_cause`、action/language、available actions
  与输入面板仅实现，KWin 环境下未测到/未实际测试，不能记为已验证；
- `cursor-shape`：系统光标形状；
- `wl_seat`、指针、键盘、触摸、`wl_output`；
- `tablet-v2`：数位板工具事件、压力/距离/倾斜/旋转/slider/wheel/button；
  pad/group/ring/strip/dial 事件与 mode_switch；真实硬件端到端仍待补；
- `pointer-constraints-v1`/`relative-pointer-v1`：显式 pointer lock/confine
  与相对运动；KWin 虚拟 seat 无 pointer capability 时公开 API 返回
  INVALID_STATE；
- `wl_data_device`：剪贴板、主选区、拖放接收（text/uri-list/文本）与
  拖放源（start_drag）；真实 DnD 端到端待补；

协议基线以本机 Arch rolling 的 `wayland-protocols 1.50` 和 Lyren 当前使用的
协议列表为准；不为了旧发行版增加旧协议路径或替代实现；缺少
`fractional-scale` 时回退到 1x 整数比例属于可选能力降级。

可选扩展：

- `wlr-layer-shell`（桌面歌词、浮层、输入法浮动工具栏等）：绑定版本上限 4，公开窗口角色
  `libliui_core_window_create_layer` 已落地，见 [`LAYER-SHELL.md`](LAYER-SHELL.md)；
- `ext-background-effect-v1`（staging；合成器背景模糊。仅在窗口
  `set_transparent(true)` 且合成器声明 blur capability 时请求，缺失或能力变化时
  静默退化为纯透明；能力变化会自动请求重绘）；
- `xdg-toplevel-icon`（窗口图标名称，KWin 已支持）；
- `wl_shm`（像素窗口图标的 ARGB8888 共享内存缓冲）；
- `primary-selection-unstable-v1`（主选区复制与异步读取，KWin 已支持）；
- `org.freedesktop.portal.Settings` 的 `org.freedesktop.appearance`
  `reduced-motion`/`contrast` 与 `color-scheme`（0 无偏好 / 1 暗 / 2 亮）。
  reduced-motion/contrast 由 UI 层内部读取（缺失时保持默认主题）；
  color-scheme 另通过公开 API `libliui_core_color_scheme_read` 与
  `libliui_core_application_watch_color_scheme` 提供给应用，库本身不自动切换
  主题；portal 或相关键缺失时读取返回 `LIBLIUI_RESULT_PLATFORM`，应用保持
  自己的默认主题；
- `xdg-output`、指针约束、相对指针等。

协议缺失时的规则：

- 核心支持所需的协议缺失：报告不支持，不退回 X11 或 XWayland；
- 可选扩展缺失：只禁用对应扩展能力；
- 不把任何平台能力伪装成“跨平台通用行为”。

### 1.5 Linux 媒体/桌面模块

音频输出、媒体解码、网络 provider、托盘等均是可选模块，不属于 GUI core。
Linux 第一版可选媒体播放器可使用 PipeWire；相关模块可以关闭而不影响 core/ui。
是否要求某个可选模块与 systemd 完全绑定，按模块单独定义。

## 2. Windows（评估，不承诺）

Windows 当前不在实现和验证范围内，也不做兼容性声明。未来可能探索把
Canvas/UI 的某些层移植到一个 Windows 后端，但功能可能残缺：依赖 systemd、
UNIX 能力、Agency host、部分 Wayland / 输入 / IME 行为的特性可能缺失或降级。
不承诺时间表、二进制、功能等价或完整移植。

若未来真的立项，下面的表只作为**候选评估基线**，不是支持承诺：

| 项 | 候选评估基线 |
|---|---|
| 系统 | Windows 11 26H2+；更低版本不支持、不测试 |
| SDK | Windows SDK 26H2（只允许该基线；旧 SDK 不支持） |
| 编译器 | Clang 23+；C++ 标准库 libstdc++；Windows target/ABI 路线在实施 Windows 前确定 |
| 链接器 | 计划使用 LLD（与 target/ABI 路线一起确定） |
| 后端 | Win32 窗口 + 输入；TSF IME；DirectWrite 字体枚举；DWM/DPI |
| 渲染 | Vulkan |
| 不支持 | MSVC 编译器、Windows 11 26H2 以下版本、WinUI/XAML/GDI 渲染路径 |

当前只定义候选评估基线，不做实现，也不开始兼容性验证；Linux 是唯一当前
支持目标。

即便未来加入 Windows 评估，也只增加平台后端，不修改 core/ui 公共头或 C ABI
的基本模型。用户要求使用 Clang + libstdc++；在 Windows 上这通常指向
MinGW-w64/GNU ABI 路线，而不是 `clang-cl` + MSVC STL。如何与 Windows SDK
26H2 组合需要在开始 Windows 后端前确定，不阻塞当前 Linux 实现。

## 3. macOS（无限期延后）

macOS 不进入当前范围，无限期延后，也不设时间表。当前 libliui 以
libstdc++ / GNU C++26 工具链和 Linux ABI 为硬基线；macOS 默认生态是
libc++，libstdc++ 在 macOS 上并不是自然、低成本的选择。再加上 Cocoa、
MoltenVK、输入法、D-Bus/systemd 等系统集成差异，当前没有可承诺的路线。
即使未来重开评估，也必须先重新论证工具链、ABI 与后端；这不影响当前
Linux 硬基线，也不改变公共 API/ABI 的基本模型。

## 4. 测试/无头平台

`headless` 后端只用于测试、离屏渲染和持续集成，不是对用户承诺的替代显示后端。
它不构建 Wayland 或 systemd 依赖。

## 5. 明确不支持

- X11 / Xlib / XCB / XWayland；
- Windows 与 macOS 当前不支持（Windows 仅保留评估）；
- x86-64-v3 以下的 CPU、非 64 位目标；
- 非滚动 Linux 发行版；
- GCC/MSVC 作为验证基线；
- Qt、GTK、GLib、SDL、GLFW、ImGui 等框架或兼容层；
- 旧式 OpenGL/D3D 渲染回退。

## 6. Vulkan 基线

**Vulkan 最低版本确定为 1.3**，沿用 Lyren 的现代特性基线，至少包括
dynamic rendering、synchronization2、descriptor indexing、buffer device
address 等。不要求 1.4；1.4 特性以后可以作为可选能力使用，但不作为最低前提，
也不保留旧式渲染路径。
