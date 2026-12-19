# 原生 Wayland 桌面捕获与输入控制（可选模块设计）

状态：**设计提案，待用户确认**；尚未实现，不新增当前 0.1.0 公共 ABI。

目标是在 Linux/Wayland 下提供一个可选的、用户显式授权后才能工作的桌面
捕获与输入控制模块。核心原则是 **portal-first**：屏幕内容走 XDG Desktop
Portal ScreenCast，输入走 RemoteDesktop，两者通过用户熟悉的 portal
授权对话框取得权限；不把 `uinput`、合成器私有协议或 root 权限当作默认
路径。

## 1. 结论

推荐新增可选模块 `libliui_desktop_portal`（CMake 开关
`LIBLIUI_BUILD_DESKTOP_PORTAL`，默认 `OFF`），先交付捕获，再交付输入：

- **捕获**：`org.freedesktop.portal.ScreenCast` 创建会话、选择 source、
  启动并取得 PipeWire stream；经 `OpenPipeWireRemote` 连接 PipeWire，
  消费 frames。默认隐藏光标，默认不持久化。
- **输入**：`org.freedesktop.portal.RemoteDesktop` 创建会话、选择
  keyboard/pointer/touchscreen，启动后优先用 `ConnectToEIS` 取得 EIS
  fd，再经 libei 发送输入事件。EIS 不可用时输入不可用；不默认回退到
  D-Bus `Notify*`，更不回退到 uinput 或合成器私有 fake-input。
- **一次授权**：捕获和输入都请求时，使用**同一个 RemoteDesktop session**，
  在该 session 上调用 ScreenCast 的 `SelectSources`/`OpenPipeWireRemote`，
  `Start` 仍通过 RemoteDesktop；这样一个对话框即可同时看到屏幕内容和
  输入设备。只做捕获时使用 ScreenCast session；只做输入时使用
  RemoteDesktop session。
- **数据面**：PipeWire 首期消费 memfd/shared-memory（或可映射的 buffer）并
  以 CPU 可读帧交付；DMA-BUF 作为后续优化，不假设 libliui 当前渲染器可以
  直接导入外部 DMA-BUF。Profile 按版本追加，旧调用方不受影响。
- **模块边界**：模块独立于 `libliui_core`/`libliui_ui`，拥有自己的
  worker 线程和生命周期；不进入 core，不依赖 UI 事件循环，不给现有
  `libliui_agency` 新增能力位。应用/Agent 必须显式调用并经用户授权。

## 2. 范围与非目标

### 2.1 范围

- Wayland 会话下，用户通过 portal 选择的一个或多个 monitor/window/virtual
  source 的屏幕帧；
- 用户通过 portal 授权的 keyboard、pointer、touchscreen 输入；
- 会话建立、取消、拒绝、关闭、EIS/PipeWire 断开、帧释放和错误上报；
- 与 portal 版本的兼容降级；
- 一个可在 CI 中用 mock portal/mock EIS/mock PipeWire 验证的状态机。

### 2.2 非目标

- 不使用 X11、XTEST 或 Xvfb；
- 不使用 `/dev/uinput`、`evdev` 设备、root、polkit 提权或 logind 特权；
- 不默认使用 `wlr-screencopy`、`wlr-virtual-pointer`、
  `zwp_virtual_keyboard`、`org_kde_kwin_fake_input` 等合成器私有协议；
- 不绕过 portal 的权限询问，不在后台静默捕获、不持久化用户选择；
- 不实现剪贴板共享、音频捕获、文件传输或桌面录制编码；
- 不把屏幕帧自动变成 `libliui_agency` 的输入/观察能力，也不自动
  写入 Agent 会话或持久化存储。

## 3. 调研事实与边界

### 3.1 XDG Desktop Portal 是当前唯一的跨桌面合法入口

portal 文档的核心约束与安全模型如下：

- 用户桌面会话是可信边界；portal 是应用与可信后端之间的信任边界；
- 敏感操作必须取得用户明确许可，遵守最小权限、隔离和 fail-safe；
- 请求通常以 `Request` 对象和 `Response` signal 异步返回：
  `0` 成功、`1` 用户取消、`2` 其他结束方式；调用方应先订阅 signal，
  再发出请求，避免竞态；
- 会话由 `Session` 对象管理，可通过 `Close()` 关闭，也会收到
  `Closed` signal；应用必须处理 portal 主动关闭。

来源：[Security Model](https://flatpak.github.io/xdg-desktop-portal/docs/security-model.html)、
[Requests](https://flatpak.github.io/xdg-desktop-portal/docs/requests.html)、
[Sessions](https://flatpak.github.io/xdg-desktop-portal/docs/sessions.html)。

### 3.2 ScreenCast

当前 ScreenCast 文档为版本 6：

- 生命周期：`CreateSession` → `SelectSources` → `Start` →
  `OpenPipeWireRemote`；
- `AvailableSourceTypes`：`1` monitor、`2` window、`4` virtual；
- `AvailableCursorModes`：`1` hidden、`2` embedded、`4` metadata；
  默认是 hidden；
- `Start` 返回 PipeWire streams；版本 6 起推荐用
  `pipewire-serial` + `PW_KEY_TARGET_OBJECT` 定位 stream，node id 仅作
  兼容回退；
- `persist_mode`/`restore_token` 默认不持久化；持久 token 单次使用，
  失效应重新询问用户。

来源：[ScreenCast](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.ScreenCast.html)。

### 3.3 RemoteDesktop 与输入

当前 RemoteDesktop 文档为版本 2：

- `SelectDevices` 的 `AvailableDeviceTypes`：`1` keyboard、
  `2` pointer、`4` touchscreen；
- `Start` 通常弹出一个对话框，返回用户实际授予的 `devices`；如果该
  session 同时选择了 ScreenCast source，则返回 stream 列表；
- 捕获与输入可以在**同一个 RemoteDesktop session** 上组合：
  用 RemoteDesktop `CreateSession`，调用 ScreenCast
  `SelectSources`/`OpenPipeWireRemote`，`Start`/关闭仍通过
  RemoteDesktop；组合 session 的持久化只通过 RemoteDesktop 管理，
  ScreenCast 的 `persist_mode`/`restore_token` 不得用于组合 session；
- 输入有两条路径：
  - **EIS（推荐）**：`Start` 后调用 `ConnectToEIS`，取得 fd 交给
    libei sender；一旦建立 EIS 连接，不得再使用 `Notify*` D-Bus 方法；
  - D-Bus `Notify*`：相对/绝对 pointer、button、axis、keycode/keysym、
    touch；语义较窄，且无法获得 libei 的设备区域/服务端暂停控制。

来源：[RemoteDesktop](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.RemoteDesktop.html)。

### 3.4 libei/EIS 与“合法”的输入

libei 是 Wayland 栈的 Emulated Input 库：KDE/GNOME/Wayland 合成器内的
EIS server 与客户端 libei 通过 fd 通信；EIS 可以暂停、丢弃或过滤
emulated input，输入设备与物理输入分离，服务端始终知道哪个客户在请求
输入。libei README 特别说明：

- `uinput` 需要 `/dev/uinput` 写权限，通常只有 root，且会伪装成物理设备；
  这不是本项目应当走的默认路径；
- libei 是分离的、可区分、可被服务端控制的通道；
- 客户端可以使用 `ConnectToEIS` 经 portal 建立 EIS。

因此输入选择：**RemoteDesktop + ConnectToEIS + libei**；不选择 uinput，
不选择合成器私有 fake-input 作为默认。

来源：[libei README](https://gitlab.freedesktop.org/libinput/libei/-/raw/main/README.md)。

### 3.5 PipeWire 与权限

portal 的 PipeWire 模块会给来自 portal 的连接设置
`PW_KEY_ACCESS=xdg-desktop-portal`，由 portal 限制可见 stream；客户端
通过 `OpenPipeWireRemote` 返回的 fd 使用 `pw_context_connect_fd`
连接，而不是直接连接用户会话 PipeWire。Capture 模块应只消费
`Start` 返回的 stream，不枚举其他节点。

来源：[PipeWire](https://flatpak.github.io/xdg-desktop-portal/docs/pipewire.html)。

### 3.6 合成器直接协议不是默认方案

- `ext-image-copy-capture-v1` 和 `ext-image-capture-source-v1` 在
  wayland-protocols 的 **staging/testing** 阶段；协议提供 compositor
  copy 能力，但本身没有 portal 那样的用户授权对话框和持久授权模型；
- `wlr-screencopy-unstable-v1` 是 wlroots 的实验性协议；不同合成器支持
  范围和行为不同，且没有统一的用户授权流程；
- `wlr-virtual-pointer` / `zwp_virtual_keyboard` / KWin fake-input 是
  合成器私有的测试/自动化协议；可用不代表应当作为默认权限模型。

因此 v0 不做直接 compositor fallback。若未来某些受信任的部署需要
`ext-image-copy-capture` 作为优化路径，应单独立项、独立构建开关、显式
用户开关，并且不能自动替代 portal 授权。

来源：[ext-image-copy-capture](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml)、
[ext-image-capture-source](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/ext-image-capture-source/ext-image-capture-source-v1.xml)、
[wlr-screencopy](https://gitlab.freedesktop.org/wlroots/wlroots/-/blob/master/protocol/wlr-screencopy-unstable-v1.xml)。

### 3.7 本机只读探测（2026-12-19）

在 KWin 会话中通过 session bus 只读查询，未触发任何 portal 对话框：

| 项目 | 实测 |
| --- | --- |
| `xdg-desktop-portal` / `xdg-desktop-portal-kde` | 1.22.2 / 6.8.4 |
| ScreenCast `version` | 6 |
| RemoteDesktop `version` | 2 |
| ScreenCast `AvailableSourceTypes` | 7（monitor/window/virtual 全部） |
| ScreenCast `AvailableCursorModes` | 7（hidden/embedded/metadata 全部） |
| RemoteDesktop `AvailableDeviceTypes` | 7（keyboard/pointer/touchscreen 全部） |
| `ConnectToEIS` | 接口版本 2 中存在 |

这只是本机能力探测，不等价于端到端授权测试；实际授权必须在真实 portal
对话框中由用户确认。测试计划见 §8。

## 4. 模块与构建边界

### 4.1 目标与依赖

建议一个可选模块目标，避免把“捕获”和“输入”拆成两套 portal 状态机：

| 项 | 值 |
| --- | --- |
| CMake 选项 | `LIBLIUI_BUILD_DESKTOP_PORTAL`，默认 `OFF` |
| 目标 | `libliui_desktop_portal`（可选静态归档按现有模块惯例另行评估） |
| 头文件 | `include/libliui/desktop_portal/portal.h`、`portal.hpp` |
| C 前缀 | `libliui_desktop_portal_` |
| 依赖 | `libsystemd`（sd-bus/sd-event）、`libpipewire-0.3`、`libei-1.0` |
| 不依赖 | `libliui_core`、`libliui_ui`、`libliui_agency`、GLib/Qt/GTK |

输入和捕获共用会话状态机；如果首期只实现捕获，输入相关函数仍返回
`LIBLIUI_RESULT_UNSUPPORTED`，而不是编译出两套 ABI。是否将输入做成
编译期子开关，作为实现前待确认项。

### 4.2 线程模型

模块拥有一个内部 worker 线程，负责 sd-bus、sd-event、PipeWire loop 和
libei 上下文：

- 所有回调在 worker 线程触发，且同一会话的回调串行；
- 公开的 open/close/input/frame_release 方法线程安全，内部投递到
  worker；调用者不持有 D-Bus/PipeWire 锁；
- 回调禁止重入 `close` 等待自身；`close` 幂等，返回后不再回调；
- 不做全局单例；每个 session 独立，不同 session 之间不共享 World 或
  屏幕帧。

## 5. 会话流程

### 5.1 捕获 only

```text
ScreenCast.CreateSession
  -> Request/Response(session_handle)
  -> ScreenCast.SelectSources(types, multiple, cursor_mode, persist_mode)
  -> Request/Response
  -> ScreenCast.Start(parent_window)
  -> Request/Response(streams, restore_token?)
  -> ScreenCast.OpenPipeWireRemote -> fd
  -> pw_context_connect_fd -> pw_stream -> frames
```

### 5.2 输入 only

```text
RemoteDesktop.CreateSession
  -> SelectDevices(types, persist_mode)
  -> Request/Response
  -> RemoteDesktop.Start(parent_window)
  -> Request/Response(devices, restore_token?)
  -> RemoteDesktop.ConnectToEIS -> fd
  -> libei sender context
```

### 5.3 捕获 + 输入（一次授权）

```text
RemoteDesktop.CreateSession
  -> RemoteDesktop.SelectDevices(types)
  -> ScreenCast.SelectSources(types, multiple, cursor_mode)
  -> RemoteDesktop.Start(parent_window)
  -> Request/Response(devices, streams, restore_token?)
  -> RemoteDesktop.ConnectToEIS -> fd -> libei
  -> ScreenCast.OpenPipeWireRemote -> fd -> PipeWire
```

组合 session 的持久化选项只用 RemoteDesktop 的
`persist_mode`/`restore_token`；不向 ScreenCast 传持久化选项。

### 5.4 拒绝与清理

- 用户取消：丢弃 session，返回 `cancelled` 错误事件，不创建 PipeWire/EIS
  对象；
- 用户只授予部分设备：接受实际 `devices`/`streams`，未授予能力对应方法
  返回 `INVALID_STATE`/`UNSUPPORTED`；不重复弹窗；
- portal 主动 `Session.Closed`、EIS 断开、PipeWire stream 结束、PipeWire
  remote 断开：关闭剩余对象，向调用方发送 `closed`/`error` 事件一次；
- 请求超时或 D-Bus 错误：关闭 session，清理 token/回调；错误信息不回显
  内部路径或敏感数据。

## 6. 捕获数据面

### 6.1 首期

- 消费 `Start` 返回的 stream；连接 PipeWire remote 后按
  `pipewire-serial`（存在时）或 node id 定位节点；
- 协商后接受常见 raw video 格式，模块内部规范化为 **BGRA8 预乘/straight
  标记明确的格式**（具体规范见实现前 API 评审）；不把 PipeWire
  `spa_video_format` 泄漏到公共 ABI；
- 优先 `SPA_DATA_MemFd`/可映射内存，帧内存在 worker 完成必要的 stride/
  格式整理；`DmaBuf` 作为后续版本追加，不假装当前 core 可导入；
- 帧回调使用 borrowed frame + 显式 `frame_release`；未释放上一帧前不
  无限堆积新帧，使用有界策略并上报丢弃计数；
- 默认 cursor hidden；只有 portal `AvailableCursorModes` 声明且请求的
  mode 可用时才启用 embedded/metadata；请求不可用 mode 返回明确错误，
  不静默降级；
- 不把原始捕获帧写入日志、会话或磁盘。

### 6.2 性能与颜色

- 不在每个回调拷贝整帧以外的额外副本；非规范化格式的转换成本必须
  明确计入实现；
- 不承诺 HDR/宽色域端到端正确性，除非 PipeWire/portal stream 提供了
  明确的颜色信息并纳入后续协议；首期按 SDR sRGB 语义记录，未知颜色
  信息不冒充已知；
- 帧尺寸变化、stream 重建、display scale/hotplug 以新帧 metadata 或
  session 重建处理，不缓存过期尺寸。

## 7. 输入数据面

### 7.1 事件模型

- 指针：相对 motion、绝对 motion（以选定的 stream index 和
  stream logical size 为坐标系）、button（Linux evdev button code）、
  smooth axis/discrete steps；
- 键盘：evdev keycode 与 keysym 两种入口中只选一种作为主 API，避免
  双重合成；按键状态显式 press/release，不修改用户键盘布局；
- 触摸：slot、stream、x/y 的 down/motion/up；
- 首期 API 不提供“输入文本”或“修改焦点”的合成捷径；文本必须由
  keycode/keysym 语义构成。

### 7.2 libei 细节

- `ConnectToEIS` 后，libei sender 只发送 EIS 设备接受的事件；
- 绝对设备与 stream 通过 `mapping_id` 关联；多 stream 时调用方必须
  指定目标 stream，模块不猜测屏幕；
- EIS 服务端可能暂停、过滤或丢弃输入，或在锁屏时关闭会话；模块只
  上报断开/状态，不尝试绕过；
- 不在 EIS 建立后再调用 D-Bus `Notify*`；也不回退到 uinput/合成器
  私有协议。

## 8. 公共 API 草案（待确认）

不是最终 ABI，只给出足以评审的边界：

```c
typedef enum libliui_desktop_portal_capability {
    LIBLIUI_DESKTOP_PORTAL_CAPTURE = 1u << 0,
    LIBLIUI_DESKTOP_PORTAL_INPUT_POINTER = 1u << 1,
    LIBLIUI_DESKTOP_PORTAL_INPUT_KEYBOARD = 1u << 2,
    LIBLIUI_DESKTOP_PORTAL_INPUT_TOUCH = 1u << 3
} libliui_desktop_portal_capability;

typedef struct libliui_desktop_portal_session_desc {
    uint32_t struct_size;
    uint32_t capabilities;      /* capture / pointer / keyboard / touch */
    uint32_t source_types;      /* monitor / window / virtual */
    uint32_t cursor_mode;       /* hidden / embedded / metadata */
    uint32_t persist_mode;      /* default 0; never auto-save tokens */
    const char *parent_window;  /* optional, e.g. wayland:<handle> */
    const char *restore_token;  /* optional; caller owns storage */
} libliui_desktop_portal_session_desc;
```

回调至少区分 `ready`（实际授予能力、stream 列表、devices）、`frame`、
`error`、`closed`；`frame_release` 必须显式调用。输入方法按 capability
逐项提供，未授权时返回错误而不是静默丢弃。会话关闭后所有输入/释放
方法返回 `INVALID_STATE`，不再触发回调。

`parent_window` 使用 portal 的 `wayland:<handle>` 约定；当前 libliui
core 没有 `xdg-foreign` 导出路径，所以首期建议允许空字符串，将来如需
对话框精确挂到应用窗口，再单独评估 core 的 `xdg-foreign` 支持，而不是
把该协议塞进本模块。

## 9. 权限、隐私与合规边界

1. 任何捕获和输入都必须由用户在 portal 对话框中确认；模块不自动启动、
   不后台常驻、不在应用启动时请求权限；
2. 默认 `persist_mode=0`；模块不保存 `restore_token`，只通过返回事件把
   单次 token 交给调用方，调用方必须自行承担存储与撤销责任；
3. 捕获默认 hidden cursor；不绕过锁屏/权限对话框，不实现密码框屏蔽逻辑，
   由 portal/合成器控制；
4. 输入必须逐 capability 请求；拒绝 keyboard/pointer 时相应方法立即
   不可用；不生成未被授予的 document/stream 事件；
5. 不提供 root/uinput、合成器私有 fake-input、`wlr-screencopy` 或
   `ext-image-copy-capture` 自动 fallback；portal 不可用即返回明确错误；
6. 捕获帧只交付调用方，不写入 World/日志/持久化存储，不用于训练或
   遥测；若未来由 Agent 使用，必须新增独立、显式、可撤销的桌面权限，
   不能复用当前 Agency 的 `observe`/`input`；
7. 模块不把“用户点了分享”扩大为持久信任；关闭/退出时释放 PipeWire、
   EIS、D-Bus 对象和 fd。

## 10. 验证计划

| 层 | 验证 | 是否进入 CI |
| --- | --- | --- |
| Portal 状态机 | `dbus-run-session` 中 mock `org.freedesktop.portal.Desktop`：请求 token/path、Response 0/1/2、CreateSession/SelectDevices/SelectSources/Start/OpenPipeWireRemote/ConnectToEIS 顺序、permission 拒绝、session Closed、引用清理 | 是 |
| PipeWire 捕获 | 私有 PipeWire runtime 下用测试 producer 提供固定格式帧；验证 stream 定位、格式转换、帧释放与有界队列 | 是 |
| EIS 输入 | libei 自带的 `libeis` test server 或等价 mock EIS：验证 pointer/keyboard/touch 事件与断开处理 | 是 |
| 权限与错误 | 无效字段、版本不支持、无 portal、用户取消、无设备授权、EIS 断开、回调关闭后不再触发 | 是 |
| 真实桌面 smoke | KWin（本机）真实 portal 授权：捕获单屏 + optional input；手动交互，结果记录到测试文档 | 否（需人确认对话框） |

真实 portal 对话框无法安全自动化；mock portal 覆盖状态机，真实 smoke
覆盖 backend、PipeWire 与 EIS 协商。任何真实 smoke 必须由用户在场确认。

## 11. 分期建议

**P0（本次）**：完成调研、边界、流程和 API 评审；不写代码、不新增 ABI。

**P1**：模块骨架 + ScreenCast 捕获 only（systemd + PipeWire），mock portal
与私有 PipeWire 测试；默认 hidden cursor、无持久化。

**P2**：RemoteDesktop + `ConnectToEIS`/libei 输入（键盘/指针/touch），
EIS mock 测试；输入 capability 不能覆盖捕获之外的任何权限。

**P3**：组合 session（一次授权），DMA-BUF/零拷贝（只在有消费者时）、
cursor metadata、持久化 token 的可选转发与真实 KWin 手动验收。

## 12. 待用户确认

1. 模块名/目标：`libliui_desktop_portal` 是否合适？是否要有一个更宽的
   `libliui_desktop` 壳层？
2. 输入是否只走 EIS/libei，还是也要 D-Bus `Notify*` 兼容路径？
3. 首期是否只做 ScreenCast 捕获；输入作为独立阶段？
4. 公共 API 是否接受“一个 session 同时有 capture/input + 回调事件”，
   还是更偏好两个显式对象？
5. DMA-BUF 是否放到 P3，首期只交付 CPU 可读帧？
6. 是否允许后续单独为 core 增加 `xdg-foreign` 窗口句柄支持以改善
   `parent_window` 定位？
7. 若未来由 Agent 使用，是否新增独立 desktop capability（推荐），而不是
   复用 Agency 现有 `observe`/`input`？

## 13. 来源

- XDG Desktop Portal: [ScreenCast](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.ScreenCast.html)、
  [RemoteDesktop](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.RemoteDesktop.html)、
  [Requests](https://flatpak.github.io/xdg-desktop-portal/docs/requests.html)、
  [Sessions](https://flatpak.github.io/xdg-desktop-portal/docs/sessions.html)、
  [Window Identifiers](https://flatpak.github.io/xdg-desktop-portal/docs/window-identifiers.html)、
  [Security Model](https://flatpak.github.io/xdg-desktop-portal/docs/security-model.html)、
  [PipeWire](https://flatpak.github.io/xdg-desktop-portal/docs/pipewire.html)；
- [libei README](https://gitlab.freedesktop.org/libinput/libei/-/raw/main/README.md)；
- [ext-image-copy-capture-v1](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml)、
  [ext-image-capture-source-v1](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/ext-image-capture-source/ext-image-capture-source-v1.xml)、
  [xdg-foreign-v2](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/unstable/xdg-foreign/xdg-foreign-unstable-v2.xml)、
  [wlr-screencopy-unstable-v1](https://gitlab.freedesktop.org/wlroots/wlroots/-/blob/master/protocol/wlr-screencopy-unstable-v1.xml)；
- 本机 KWin/xdg-desktop-portal 只读属性探测（2026-12-19）。
