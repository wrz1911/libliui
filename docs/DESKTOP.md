# libliui_desktop：原生 Wayland 桌面捕获与输入控制（可选模块设计）

状态：**P1/P2 代码与 Agency 协议入口已落地**。`libliui_desktop` 已有
XDG portal 权限会话、自动能力探测/缓存、PipeWire 捕获、EIS 输入与
Agency `observe.desktop`/`input.desktop` 入口；真实 KWin/EIS 手动
端到端验收仍待后续；DMA-BUF 与桌面音频捕获归入未来原生多模态方向，
当前不实现、不承诺（见 [`MULTIMODAL.md`](https://github.com/wrz1911/jing/blob/main/docs/MULTIMODAL.md)）。

目标是在 Linux/Wayland 下提供一个可选的、用户显式授权后才能工作的桌面
捕获与输入控制模块。核心原则是 **portal-first**：屏幕内容走 XDG Desktop
Portal ScreenCast，输入走 RemoteDesktop，权限由用户在 portal 对话框中
决定；不把 `uinput`、合成器私有协议或 root 权限当作默认路径。

## 1. 结论

已确定的边界：

- 模块名为 **`libliui_desktop`**，不是只服务于 portal 的窄壳层；`portal`
  是实现的首个内部 backend，后续可以评估其他 backend，但不暴露“直接
  compositor 注入”的默认路径；
- 首个可运行切片先完成 portal 权限会话（同时请求屏幕与键鼠授权）；
  数据面先接入 ScreenCast 帧观察（P1），输入事件放到 P2；P1 不发送
  EIS 输入事件；
- 输入事件平面尽量不经过 D-Bus：在 P2 使用 RemoteDesktop 的
  `ConnectToEIS` 取得 EIS fd，经 libei 发送事件；不使用 D-Bus `Notify*`
  作为事件通道。**portal 的授权、会话创建和 `ConnectToEIS` 交接仍必须
  经过 D-Bus**；如果连这一次 D-Bus 也不要，就只能走合成器私有协议或
  uinput，跨桌面和用户授权都不成立，不作为方案；
- 这是 **Agent 工具库**，不是截图工具或录屏工具：不提供保存图片、录制
  视频、编码/封装或人工预览 UI；Agent 需要的是“观察最新状态 → 执行动作 →
  再观察”的低延迟、有界接口；
- 捕获和输入使用**同一个 session 对象**。一次用户授权、一个生命周期、
  一个能力掩码、一个关闭/错误域；捕获 stream 与 EIS 区域的坐标关系也由
  同一个 session 维持。捕获-only、输入-only 只是 capability 掩码不同；
- 模块独立于 `libliui_core`/`libliui_ui`/`libliui_agency`，是可选实现
  backend；**对 Agent 的协议能力并入 `libliui_agency`**：桌面捕获/输入
  复用 LAP 的 `observe`/`input` 能力，与现有应用 World 观察/输入作为
  同一协议里的并行来源，不另设独立 desktop capability 或 desktop
  session，也不把 portal 授权自动变成 Agency grant；

待确认：

- 输入是否以 libei 作为客户端库（推荐），还是需要连 EI 协议也自行实现；
- Agent-first API 的具体形状见 §8；
- `parent_window`/`xdg-foreign` 支持方式。

已落地的第一阶段：新增可选模块 `libliui_desktop`，通过 RemoteDesktop
session 组合 ScreenCast source，完成 `CreateSession → SelectDevices →
SelectSources → Start`，把授权状态暴露给景的“屏幕和键鼠控制”开关与
World 节点；Agent 可通过 World 快照或内部工具读取开关状态。当前不消费
PipeWire 帧，也不发送 EIS 输入事件。

架构方向（已确认）：桌面观察和桌面输入不再是 Agency 之外的第二套
Agent 协议。`observe`/`input` 的桌面来源与现有应用 World 来源在协议中
平行，外部 Agent 不单独持有一个 desktop capability/session；portal
授权、Agency grant 的 `observe`/`input` capability 仍是两道独立门槛。
具体 source 选择参数与返回形状在 P1/P2 接入时按 LAP 兼容扩展。

## 2. 范围与非目标

### 2.1 范围

- Wayland 会话下，用户通过 portal 选择的一个或多个 monitor/window/virtual
  source 的屏幕帧；
- 用户通过 portal 授权的 keyboard、pointer、touchscreen 输入（P2）；
- 会话建立、取消、拒绝、关闭、EIS/PipeWire 断开和错误上报；
- **最新帧观察**和按序列等待新帧，而不是逐帧录像交付；
- Agent 调用节奏下的稳定坐标、stream 标识和输入队列；
- 可在 CI 用 mock portal/mock EIS/私有 PipeWire 验证的状态机。

### 2.2 非目标

- 不是截图工具：不提供保存文件、PNG 编码、相册或“一键截图”语义；
- 不是录屏工具：不提供帧回调队列、编码、封装、音频或录制文件；
- 不提供人类用的 source picker/预览 UI；来源选择与授权由 portal 完成；
- 不使用 X11、XTEST 或 Xvfb；
- 不使用 `/dev/uinput`、root、polkit 提权或 logind 特权；
- 不默认使用 `wlr-screencopy`、`wlr-virtual-pointer`、
  `zwp_virtual_keyboard`、`org_kde_kwin_fake_input` 等合成器私有协议；
- 不绕过 portal 权限询问，不在后台静默捕获，不默认持久化用户选择；
- 不实现剪贴板共享、音频捕获、文件传输；
- 不把屏幕帧自动写入日志、World 或 Agent 会话，也不自动赋予 Agent
  捕获/输入能力。

### 2.3 窗口免干扰与 root 模式边界

“AI 调用桌面模块时不被其他窗口干扰、可以自由控制”不能靠 `root` 解决，
也不应该进入默认路径：

- portal 授予的是**用户的屏幕/输入权限**，不是“独占桌面”。其他窗口仍可能
  覆盖目标、抢走焦点或拦截键盘；root/uinput 只改变设备和权限入口，仍无法
  让合成器把焦点/顶层关系交给某个窗口；
- root 注入会绕过用户对 portal 对话框的明确同意，可能在锁屏或其他安全
  上下文中生效；这是比“窗口被挡住”严重得多的边界；
- `uinput` 在 Wayland 下也只能生成 seat 级输入事件，目标仍由焦点决定，
  不能保证“指哪打哪”；它还会破坏与合成器、辅助功能和其他应用的协作；
- 当前模块、景入口和托盘模式都不新增 root、uinput 或合成器私有 fake-input
  路径。`root` 不是可配置的后端开关，而是安全模型变化，需要单独立项、
  单独授权和单独审计。

可落地的免干扰路径按优先级：

1. Agent 通过 `desktop_hide_window` 把自己的景窗口缩进托盘（见
   [`TRAY.md`](TRAY.md)），避免自己成为遮挡源；
2. ScreenCast 选择 **window source**，而不是整个 monitor，让捕获流只包含
   目标窗口；模块接受 `source_types` 并校验 portal 返回的 stream
   `source_type`（窗口请求不会接受 monitor stream），
   `libliui_desktop_session_streams_json` 暴露选中的 stream/source_type/
   `mapping_id`；景默认仍请求 monitor，可由宿主选择 window；
3. 绝对坐标通过 stream 的 `mapping_id` 关联 EIS 绝对设备 region；输入前
   检查对应 region 仍 ready，窗口 source 的映射失效或 EIS 暂停时返回错误，
   不偷偷改用其它 stream 或 root 注入；
4. 如果确实需要“没有任何其他窗口”的环境，使用独立的专用桌面/独立
   compositor/VM，并由用户明确启动；这是产品隔离模式，不是 root 模式。

> **已知限制（B-767）**：window source 只隔离**捕获**，不隔离输入焦点。
> portal 不暴露被选窗口的 UUID/KWin window id；当前只校验
> `source_type`、`mapping_id` 与 EIS ready/mapping 存活，不做 KWin
> active-window 身份比对。输入仍是 seat 级事件，由合成器当前焦点窗口
> 接收；焦点切走后不能保证仍只进入原目标窗口。若需要窗口级输入隔离，
> 必须另行设计所有者声明的 target window + KWin active-window 校验，或
> 使用独立会话。

因此结论是：**root 模式不合理，也不采纳**；需要的是“隐藏自己 + 选对
capture source + mapping/EIS 校验”，以及在必要时由用户主动进入独立会话。

## 3. 调研事实与边界

### 3.1 XDG Desktop Portal 是跨桌面的授权入口

portal 文档的核心约束与安全模型：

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

**输入事件不走 D-Bus 的边界**：授权/会话/`ConnectToEIS` 的 D-Bus 调用
是 portal 流程，无法绕过；EIS fd 建立后的 pointer/keyboard/touch 事件
直接走 libei/EIS，不经过 D-Bus。这样保留标准用户授权和跨桌面性，同时
让事件热路径保持原生。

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
不选择合成器私有 fake-input 作为默认，也不以 D-Bus `Notify*` 作为事件
兼容回退。

来源：[libei README](https://gitlab.freedesktop.org/libinput/libei/-/raw/main/README.md)。

### 3.5 PipeWire 与权限

portal 的 PipeWire 模块会给来自 portal 的连接设置
`PW_KEY_ACCESS=xdg-desktop-portal`，由 portal 限制可见 stream；客户端
通过 `OpenPipeWireRemote` 返回的 fd 使用 `pw_context_connect_fd`
连接，而不是直接连接用户会话 PipeWire。捕获模块只消费 `Start` 返回的
stream，不枚举其他节点。

来源：[PipeWire](https://flatpak.github.io/xdg-desktop-portal/docs/pipewire.html)。

### 3.6 合成器直接协议不是默认方案

- `ext-image-copy-capture-v1` 和 `ext-image-capture-source-v1` 在
  wayland-protocols 的 **staging/testing** 阶段；协议提供 compositor
  copy 能力，但本身没有 portal 那样的用户授权和持久授权模型；
- `wlr-screencopy-unstable-v1` 是 wlroots 的实验性协议；不同合成器支持
  范围不同，且没有统一的用户授权流程；
- `wlr-virtual-pointer` / `zwp_virtual_keyboard` / KWin fake-input 是
  合成器私有的测试/自动化协议；可用不代表应当作为默认权限模型。

因此 v0 不做直接 compositor fallback。若未来某些受信任的部署需要
`ext-image-copy-capture` 作为优化路径，应单独立项、独立构建开关、显式
用户开关，且不能自动替代 portal 授权。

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
对话框中由用户确认。测试计划见 §10。

### 3.8 Host app 身份

portal 对话框的申请者名称不能只靠 `app_id`/desktop 文件：xdg-desktop-portal
1.22 从 systemd user unit 名推导 host app id，直接启动或
`app-libliui-jing@…` launcher 单元会得到空 id 或截断的 `jing`。
景在打开会话的同一条 D-Bus 连接上、第一次 portal 请求之前调用
`org.freedesktop.host.portal.Registry.Register("libliui-jing", {})`；
同时用户级 `~/.local/share/applications/libliui-jing.desktop`（Name=景）
必须可被 desktop 数据库找到。当前 `libliui_desktop` 仍以景为 host 应用。

### 3.9 KWin 窗口枚举与激活

Wayland 没有通用的跨客户端窗口枚举/激活协议，本机 KWin 6.8.4 也没有
`ext-foreign-toplevel-list`；因此窗口管理走 KWin scripting D-Bus：
临时生成 JS，在 `org.kde.kwin.Scripting.loadScript/start` 中读取
`workspace.windowList()`，通过临时 D-Bus callback 把 JSON 送回库，随后
`unloadScript` 并删除临时文件。

公共 API：

- `libliui_desktop_windows_json(char **out_json)`；
- `libliui_desktop_activate_window_json(const char *window_id, char **out_json)`。

窗口报告包含：

- `desktop`：`virtualScreenGeometry` 逻辑矩形；
- `screens[]` / `active_output`：输出名、逻辑 geometry、
  `device_pixel_ratio`；
- `active_window_id` 与 `windows[]`；
- 每个窗口的 `id`（KWin UUID）、`internal_id`、标题、`app_id`/`wm_class`、
  PID、`active`/`minimized`/`normal`/`dock`/`desktop_window`/`skip_taskbar`、
  `frame_geometry`、`client_geometry`、`buffer_geometry`。

几何全部是 KWin **逻辑坐标**；`active_output.device_pixel_ratio` 是逻辑到
物理的 scale。点击节点/窗口内容时应使用 `client_geometry` 原点 + 内容
坐标；`frame_geometry` 包含标题栏。没有 KWin scripting 时返回
`UNSUPPORTED`。能力报告中的 `kwin_windows` 机制当前 `available=true,
implemented=true`。

### 3.10 高层键盘与文本输入

在原始 evdev keycode 之上追加：

- `libliui_desktop_keycode_from_name`：把 `enter`/`ctrl`/`shift`/`f12`/
  单字符/标点等名字映射为物理 keycode；
- `libliui_desktop_session_key`：按名字发送 press/release；
- `libliui_desktop_session_keycombo`：解析 `ctrl+shift+a` 一类组合，按
  修饰键、主键、逆序释放执行；
- `libliui_desktop_session_text`：
  - `KEYBOARD` 模式按 US 布局输入 ASCII（大小写和常见符号自动处理
    Shift），非 ASCII 返回 `UNSUPPORTED`；
  - `TEXT` 模式通过 EIS text-capable 设备发送 UTF-8 文本事件（等价于
    文本 commit，不是完整 IME composition）；不读写用户剪贴板，后端没有
    text 能力时返回 `UNSUPPORTED`；
  - `CLIPBOARD` 模式是旧 ABI 值，现固定返回 `UNSUPPORTED`，不再写
    Klipper/用户剪贴板；`mode=0` 对 ASCII 选 `KEYBOARD`，对非 ASCII 选
    `TEXT`（无 text 能力则 `UNSUPPORTED`，不回退剪贴板）。

文本输入要求 EIS 键盘/text 设备已 ready；`input.desktop` 也接受
`key`、`keycombo`、`text` 三种高层事件，`text` 的 `mode` 取
`keyboard`/`text`。真正的输入法候选/组合状态仍由目标应用与输入法控制，
不在本模块内伪造。

### 3.11 内部 Agent 桌面工具

景的内部 Agent 现在直接拥有四个桌面工具，不再只有外部 Agency Agent：

- `desktop_windows`：KWin 窗口、逻辑几何、active_output 与 DPR；
- `desktop_activate_window`：按 window_id 激活；
- `desktop_observe`：默认 JPEG 1280x720 预览、强制 artifact、默认 OCR；
  返回 `ocr_text`、媒体与 `artifact_id`，图像字节不进入文本模型上下文；
- `desktop_input`：`key`/`keycombo`/`text`/`pointer`/`touch` 高层事件。

工具始终可在工具列表中发现，但必须先用 `desktop_control_status` 检查
`capture_ready`/`input_ready`；未授权时内部 Agent 只暴露
`desktop_control_status` 等基础工具，不会暴露无法使用的窗口/观察/输入
工具；授权后按当前消息和相关历史裁剪。未授权或数据面未就绪时由底层
返回错误，不会伪造结果。`desktop_observe` 的默认参数针对当前文本
Agent；未来 DeepSeek 原生多模态 adapter 可以重新把 artifact 变成
真正的媒体输入。`desktop_observe` 的 OCR 结果还会按原始帧内容 hash、
尺寸和语言做进程内缓存，命中时返回 `ocr_cache_hit=true`；响应同时带
`frame_hash` 和 `frame_changed`，后者相对上一次成功观察的原始帧内容。

## 4. 模块与构建边界

### 4.1 目标与依赖

| 项 | 值 |
| --- | --- |
| CMake 选项 | `LIBLIUI_BUILD_DESKTOP`，默认 `OFF` |
| 目标 | `libliui_desktop`（可选静态归档后续按模块惯例评估） |
| 公共头文件 | `include/libliui/desktop/desktop.h`（C++ 封装后续评估） |
| C 前缀 | `libliui_desktop_` |
| 当前依赖 | `libsystemd`（sd-bus/sd-event）、`nlohmann_json`（能力报告 JSON，私有） |
| 捕获数据面追加依赖 | `libpipewire-0.3` |
| 输入数据面追加依赖 | `libei-1.0`（仅输入阶段；是否需要可选子开关待定） |
| 帧编码追加依赖 | `libpng`、`libturbojpeg`（PNG/JPEG 预览，私有链接） |
| OCR 追加依赖 | `tesseract`（C API，私有链接；语言数据来自本机 tessdata） |
| 不依赖 | `libliui_core`、`libliui_ui`、`libliui_agency`、GLib/Qt/GTK |

`portal` 是内部 backend；公共 API 不出现 `portal` 专有类型名或 D-Bus
对象路径。当前公共 API 包含 session 生命周期、授权状态、只读能力探测
与 P1 捕获帧观察（`*_observe`/`*_wait_frame`、BGRA8 快照、`frame_release`）；
帧编码提供 `libliui_desktop_frame_encode` / `encode_bgra8`，PNG/JPEG 可
按 `max_width`/`max_height` 做等比 box 降采样预览，编码结果用
`libliui_desktop_encoded_image_free` 释放；
OCR 提供 `libliui_desktop_frame_ocr` / `ocr_bgra8`，语言串如
`chi_sim+eng`，文本由 `libliui_desktop_string_free` 释放；
输入函数在 P2 阶段以实验性接口追加；当前公共 ABI 采用 ABI 方法论，不设
冻结目标；0.1.0 不是兼容承诺。

### 4.2 线程模型与调用节奏

模块拥有一个内部 worker 线程，负责 sd-bus 和后续的 PipeWire/libei
上下文：

- **Agent-first 的目标是 pull/await，不是 callback**：当前增量先提供
  `state_changed` 可选回调和状态查询，景用回调唤醒 UI、Agent 读状态；
  后续目标 API 是 `wait_ready(timeout)` + `observe()`/`wait_frame()`，
  不要求调用方维护事件队列；
- 所有公开方法线程安全；`wait_*` 可以被另一个线程的 `close` 打断；
- 回调（如果后续为宿主 UI 添加）不得超过一层或在内部锁内触发；
- 不做全局单例；每个 session 独立，不同 session 不共享 World 或帧；
- `observe`/`wait_frame` 返回的帧是**不可变、引用计数快照**，不把
  PipeWire 的可回收 buffer 裸指针暴露给调用方；显式 `frame_release`。

### 4.3 能力探测与缓存（已落地）

`libliui_desktop_probe_capabilities_json(flags, &json)` 只读探测环境，不
打开 portal session、不弹授权框。开关打开时景会主动调用它，报告给
`desktop_control_status.capabilities_report` 与 World
`jing.desktop.capabilities`；Agent 据报告选择机制，用户不需要选择后端。

报告分为：

- `environment`：Wayland/桌面、KWin 名称/版本/模式；
- `portal`：ScreenCast、RemoteDesktop 的版本、来源/光标/设备能力、
  `pipewire_remote` 与 `connect_to_eis`；
- `mechanisms`：`portal_pipewire`、`portal_eis`、`kwin_direct`、
  `kwin_windows`、`pipewire_audio`、`dma_buf`，每项带 `available`、`implemented`、
  `reason`（以及适用的 sources/devices）；`pipewire_audio` 当前是未来
  音频源的保留项，available/implemented 均为 false；
- `modalities`：当前 video=true、audio=false；
- `transports`：cpu=true、artifact=true（大帧观察走 artifact）、
  dma_buf=false；
- `implementation`：当前已实现的 capture/input/audio/DMA；当前
  capture/input 为已实现、audio/DMA 为 false；运行期是否真的出帧或已有
  EIS 设备仍由 session 的 data-plane readiness 单独报告；
- `cache`：`hit`、`age_ms`、`ttl_ms`。

缓存为进程级：成功探测默认 5 分钟，portal 不可用等失败结果 30 秒；
`LIBLIUI_DESKTOP_PROBE_REFRESH` 可强制刷新。缓存只保存环境/协议能力，
不保存帧、凭据或授权 token；环境变量变化会使缓存失效。当前
`portal_pipewire`/`portal_eis` 报告协议 available 且当前代码
implemented；Agent 还必须读取 session 的 `capture_ready`/`input_ready`
或 data-plane readiness，不能仅凭 implemented 认为当前已有帧或输入。

## 5. 会话流程

### 5.1 捕获 only（P1）

```text
ScreenCast.CreateSession
  -> Request/Response(session_handle)
  -> ScreenCast.SelectSources(types, multiple, cursor_mode, persist_mode)
  -> Request/Response
  -> ScreenCast.Start(parent_window)
  -> Request/Response(streams, restore_token?)
  -> ScreenCast.OpenPipeWireRemote -> fd
  -> pw_context_connect_fd -> pw_stream -> latest frame
```

### 5.2 输入 only（P2）

```text
RemoteDesktop.CreateSession
  -> SelectDevices(types, persist_mode)
  -> Request/Response
  -> RemoteDesktop.Start(parent_window)
  -> Request/Response(devices, restore_token?)
  -> RemoteDesktop.ConnectToEIS -> fd
  -> libei sender context
```

### 5.3 捕获 + 输入（P3，一次授权）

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

- 用户取消：丢弃 session，`wait_ready` 返回 `CANCELLED`，不创建
  PipeWire/EIS 对象；
- 用户只授予部分设备：接受实际 `devices`/`streams`，未授予能力对应方法
  返回 `UNSUPPORTED`/`INVALID_STATE`；不重复弹窗；
- portal 主动 `Session.Closed`、EIS 断开、PipeWire stream 结束、PipeWire
  remote 断开：关闭剩余对象，后续 `observe`/`wait_frame`/输入返回
  `CLOSED`；
- 请求超时或 D-Bus 错误：`wait_ready` 返回 `TIMEOUT`/`ERROR`；调用方
  可以再次等待或 `close`；关闭时清理 token、buffer 和回调状态；
- 错误信息不回显内部路径或敏感数据。

## 6. 捕获数据面

### 6.1 Agent 观察语义

- 模块消费 portal stream，但**不把每一帧都交给 Agent，也不保留完整帧
  队列**；它维护最新帧状态，Agent 只观察或等待自己关心的时刻；
- `observe(session)` 返回当前最新帧的不可变快照；无帧时返回
  `WOULD_BLOCK`/`UNAVAILABLE`；
- `wait_frame(session, after_seq, timeout)` 等待一个 `seq > after_seq`
  的新帧，返回该时刻最新快照；中间帧可被丢弃，`dropped` 计数用于诊断；
- 帧对象包含 `seq`、`stream_index`、像素尺寸、逻辑尺寸、stride、格式、
  时间戳和像素内存；它不包含文件名、编码或录制状态；
- 调用方释放前，快照保持有效；模块不要求调用方持有 PipeWire buffer。

### 6.2 首期格式与内存

- 协商后接受常见 raw video 格式，模块内部转换为规范化的 **BGRA8**
  （alpha 语义在 API 中明确；不把 PipeWire `spa_video_format` 泄漏到公共
  ABI）；
- 首期优先 `SPA_DATA_MemFd`/可映射内存；`DmaBuf` 是否在 P3 引入待定，
  不假设 libliui 当前渲染器能导入外部 DMA-BUF；
- 不把原始捕获帧写入日志、会话或磁盘；
- 默认 cursor hidden；只有 portal `AvailableCursorModes` 声明且请求的
  mode 可用时才启用 embedded/metadata；请求不可用 mode 返回明确错误，
  不静默降级；
- 尺寸变化、stream 重建、display scale/hotplug 以新帧 metadata 或
  session 重建处理，不缓存过期尺寸；
- 首期不承诺 HDR/宽色域端到端正确性；未知颜色信息不冒充已知，按 SDR
  sRGB 记录，颜色扩展留待后续协议。

## 7. 输入数据面（P2）

### 7.1 Agent 输入语义

- 指针：相对 motion、绝对 motion、button（left/right/middle 或明确
  evdev code）、smooth axis/discrete steps；
- **绝对坐标**以选定 stream 的**当前帧像素坐标**为主入口，模块把
  stream 的 pixel/logical 比例与 EIS region 换算好；Agent 从图像挑点
  不需要自己算 HiDPI 缩放；
- 键盘：以 evdev keycode + press/release 为稳定低层接口；不修改用户
  键盘布局，不偷偷合成 modifier 序列；
- 若 EIS 设备声明 text 能力，`text` 通过该设备发送 UTF-8 文本事件；
  不支持时返回 `UNSUPPORTED`，不以 D-Bus `NotifyKeyboardKeysym` 或
  Klipper 剪贴板作为隐藏回退；不把“输入文本”伪装成跨布局的通用能力；
- 触摸：stream + slot + x/y 的 down/motion/up；
- 输入调用只负责把事件排入 EIS/worker，不返回远程确认；Agent 通过下一次
  `observe`/`wait_frame` 验证效果。

### 7.2 事件平面与权限边界

- `ConnectToEIS` 后只走 EIS/libei；不再调用 D-Bus `Notify*`；
- 绝对设备与 stream 通过 `mapping_id` 关联；多 stream 时必须指定
  stream，模块不猜测屏幕；窗口 source 要求 portal stream 的
  `source_type == window`，并在输入前检查映射仍 ready；
- window source 只保证捕获和 mapping 配对，不提供窗口级输入焦点隔离，
  也不做 UUID/KWin active-window 身份比对；输入仍是 seat 级、受合成器
  当前焦点影响；
- EIS 服务端可能暂停、过滤或丢弃输入，或在锁屏时关闭会话；模块只返回
  状态/错误，不尝试绕过；
- 授权、`Start` 和 `ConnectToEIS` 本身仍需要 portal D-Bus；输入事件
  不经过 D-Bus；
- 不提供无 session 的全局输入函数；没有用户授权就没有可用的输入对象。

## 8. Agent-first 公共 API 草案（待确认）

**一个 session，Pull/Await 模型**。不是两个 capture/input 对象，也不是
以 frame 回调为中心的录屏 API。理由：

- 一个 portal 授权对话框、一个关闭和错误生命周期；
- capture stream 与 input region 的坐标/`mapping_id` 始终绑定；
- Agent 工具一次持有句柄，能力掩码说明用户实际授予了什么；
- API 可以与 Agent 的 loop 同步：`open/wait_ready → observe/wait_frame →
  pointer/keyboard → observe`。

已落地的 C ABI 在 [`desktop.h`](../include/libliui/desktop/desktop.h)：
`libliui_desktop_session_open`（通过 `open_options.state_changed` 通知）、
`libliui_desktop_session_close`、
`libliui_desktop_session_get_state`、
`libliui_desktop_session_granted_capabilities` 和
`libliui_desktop_session_error`；选中 stream 的只读描述为
`libliui_desktop_session_streams_json`（source_type/mapping_id）；能力探测为
`libliui_desktop_probe_capabilities_json` / `libliui_desktop_string_free`；
捕获帧为 `libliui_desktop_session_observe` / `wait_frame` /
`frame_release` / `frame_get_info` / `frame_pixels`；P2 模块层输入为
pointer absolute/relative、button、scroll、keycode 与 touch 函数；运行期
数据面 readiness 为 `libliui_desktop_session_data_plane_capabilities`。
下面仍是后续目标 API 的评审边界：

当前景的 Agent/World 状态会把“portal 授权”和“数据面就绪”分开：
`enabled`/`authorization=granted` 只说明用户授予了权限；`data_plane`
是 `unavailable`/`partial`/`ready` 的运行期值，`capture_ready`/
`input_ready`/`capabilities` 只反映当前真实可用的数据面；
`authorized_capabilities` 列出用户授权的 capture/pointer/keyboard/touch。
Agent 仍不得仅凭授权就把能力当成当前可用的屏幕观察或输入。

`libliui_desktop_*` 是宿主/backend 使用的低层接口；外部 Agent 的桌面
观察/输入不另走一套 desktop 协议，而是复用 Agency `observe`/`input` 的
桌面来源。这个分工保留用户授权的可审计边界，同时避免协议出现第二套
会话与权限模型。

```c
typedef enum libliui_desktop_capability {
    LIBLIUI_DESKTOP_CAPTURE = 1u << 0,
    LIBLIUI_DESKTOP_INPUT_POINTER = 1u << 1,
    LIBLIUI_DESKTOP_INPUT_KEYBOARD = 1u << 2,
    LIBLIUI_DESKTOP_INPUT_TOUCH = 1u << 3
} libliui_desktop_capability;

typedef struct libliui_desktop_open_options {
    uint32_t struct_size;
    uint32_t capabilities;
    uint32_t source_types;      /* monitor / window / virtual */
    uint32_t cursor_mode;       /* hidden / embedded / metadata */
    uint32_t persist_mode;      /* default 0; never auto-save tokens */
    const char *parent_window;  /* optional; empty allowed */
    const char *restore_token;  /* optional; caller owns storage */
} libliui_desktop_open_options;

typedef enum libliui_desktop_wait_status {
    LIBLIUI_DESKTOP_READY = 0,
    LIBLIUI_DESKTOP_TIMEOUT,
    LIBLIUI_DESKTOP_CANCELLED,
    LIBLIUI_DESKTOP_CLOSED,
    LIBLIUI_DESKTOP_ERROR
} libliui_desktop_wait_status;
```

核心调用：

```text
session_open(options)                 # 发起 portal 请求，立即返回 session
session_wait_ready(timeout_ms)        # Agent/宿主等待授权结果
session_granted_capabilities()
session_stream_count() / stream_info()
session_observe(&frame)               # 最近帧快照
session_wait_frame(after_seq, timeout_ms, &frame)
session_close()
frame_release(frame)
# P2:
session_pointer_motion_absolute(stream, x_px, y_px)
session_pointer_button(button, pressed)
session_pointer_scroll(dx, dy, finish)
session_keycode(keycode, pressed)
session_text(utf8)                     # 仅 EIS text 能力可用时
```

帧快照至少包含 `seq`、`stream_index`、像素尺寸、逻辑尺寸、格式、stride、
像素内存和捕获时间；Pixel 数据由 frame 对象拥有，在 `frame_release` 前
有效。`observe` 只返回最新值，不排队历史帧；`wait_frame` 可跳过中间帧，
并返回最新快照和 `dropped` 计数。

`open` 可以由宿主 UI 或 Agent 宿主触发，但**真正弹出授权对话框的是
portal**；模块不绕过授权。Agent 通常只拿宿主已经打开的 session/句柄，
而不是自行静默创建。`wait_*` 可以阻塞，但不应在 UI 线程调用；模块内部
worker 仍负责 D-Bus/PipeWire/EIS。

`parent_window` 使用 portal 的 `wayland:<handle>` 约定；当前 libliui
core 没有 `xdg-foreign` 导出路径，所以 P1 允许空字符串，将来如需对话框
精确挂到应用窗口，再单独评估 core 的 `xdg-foreign` 支持。

## 9. 权限、隐私与合规边界

1. 任何捕获和输入都必须由用户在 portal 对话框中确认；模块不自动启动、
   不后台常驻、不在应用启动时请求权限；
2. 宿主/应用从用户界面发起授权；Agent 使用已授权 session，不自行弹窗或
   绕过；Agent 工具只应暴露观察/输入原语，不暴露静默截屏；
3. 默认 `persist_mode=0`；模块不保存 `restore_token`，只把单次 token
   交给调用方，调用方自行承担存储与撤销责任；
4. 捕获默认 hidden cursor；不绕过锁屏/权限对话框，不实现密码框屏蔽逻辑，
   由 portal/合成器控制；
5. 输入逐 capability 请求；拒绝 keyboard/pointer 时相应方法不可用；不
   生成未被授予的 document/stream 事件；
6. 不提供 root/uinput、合成器私有 fake-input、`wlr-screencopy` 或
   `ext-image-copy-capture` 自动 fallback；portal 不可用即返回明确错误；
7. 捕获帧只交付调用方，不写入 World/日志/持久化存储，不用于训练或
   遥测；不实现截图/录屏文件产品；
8. 桌面捕获/输入通过 Agency 的 `observe`/`input` 能力暴露，与现有
   应用 World 观察/输入平行；Agent 会话仍须具备对应 grant capability，
   并额外取得显式、可撤销的 portal 桌面权限。portal 授权只作用于本次
   桌面 source，不自动扩大为其他 World 或后台权限；
9. 模块不把“用户点了分享”扩大为持久信任；关闭/退出时释放 PipeWire、
   EIS、D-Bus 对象和 fd。

## 10. 验证计划

| 层 | 验证 | 是否进入 CI |
| --- | --- | --- |
| Portal 状态机 | `dbus-run-session` 中 mock `org.freedesktop.portal.Desktop`：请求 token/path、Response 0/1/2、CreateSession/SelectDevices/SelectSources/Start/OpenPipeWireRemote/ConnectToEIS 顺序、permission 拒绝、session Closed、引用清理 | 是 |
| 捕获观察 | 私有 PipeWire runtime 下用测试 producer 提供固定格式帧；验证 stream 定位、BGRA8 规范化、`observe`/`wait_frame`、seq、latest-wins、frame_release、有界内存 | 是 |
| EIS 输入 | mock portal + libeis fixture（B-769）：验证 pointer/button/keyboard/UTF-8 text/touch、绝对坐标与 mapping 校验 | 是（`desktop.portal_eis`） |
| 权限与错误 | 无效字段、版本不支持、无 portal、用户取消、无设备授权、EIS 断开、close/等待中断 | 是 |
| 真实桌面 smoke | KWin（本机）真实 portal 授权：捕获单屏 + optional input；手动交互，结果记录到测试文档 | 否（需人确认对话框） |

真实 portal 对话框无法安全自动化；mock portal 覆盖状态机，libeis
fixture 覆盖 EIS 输入，真实 smoke 覆盖 backend、PipeWire 与 EIS 协商。
任何真实 smoke 必须由用户在场确认；真实 KWin 半自动 smoke 仍列为后期
待办，不进入 CI。

## 11. 分期

**P0（已完成）**：调研、边界、Agent-first API 评审。

**初版第一切片（历史）**：`libliui_desktop` 壳层 + portal 权限会话
（RemoteDesktop + ScreenCast `SelectSources`）、景的“屏幕和键鼠控制”
开关、World 节点和内部 Agent 状态工具；mock portal 覆盖授权成功、取消、
部分授权、portal 主动关闭；不消费 PipeWire 帧/不发送输入。

已落地能力探测层：开关打开时自动探测 KWin/portal/PipeWire/EIS/DMA
协议可用性并缓存（B-496）；报告明确区分协议 available、实现
implemented 与运行期 readiness；当前 capture/input 已实现、DMA 为 false，
Agent 从报告和 agent status 选择机制。

**P1**：在现有权限会话上接入 PipeWire，交付 ScreenCast 帧观察；经
Agency `observe` 的桌面来源对齐现有观察语义（`wait_frame` 供宿主/backend
使用），不另设独立 desktop capability/session；默认 hidden cursor、
无持久化。

当前模块层已加入 PipeWire 捕获流与不可变 BGRA8 帧快照 API，Agency
`observe.desktop` 已接入，能力报告 `implementation.capture=true`；
真实 KWin portal 帧验收仍待后续。

**P2**：RemoteDesktop + `ConnectToEIS`/libei 输入（键盘/指针/touch）；
经 Agency `input` 的桌面来源与现有输入语义平行；只走 EIS 事件平面，
不引入 D-Bus `Notify*`；EIS mock 测试；追加实现 backend API。

当前模块层已加入 `ConnectToEIS` + libei 输入线程与 pointer/keyboard/
scroll/touch 输入 API，Agency `input.desktop` 已接入；真实 EIS 验收
仍在后续增量。

**P3**：组合 session（一次授权）、cursor
metadata、持久化 token 的可选转发与真实 KWin 手动验收。

DMA-BUF/零拷贝与桌面音频源不列入当前 P3 交付；它们和原生多模态一起在
未来评估，当前不承诺。

**不承诺**：直接 `ext-image-copy-capture` 或 wlroots 私有 backends；如果
将来要做，需再次确认其安全边界。

## 12. 仍需确认

1. 输入事件平面计划使用 EIS/libei；`ConnectToEIS` 与授权仍需 D-Bus
   一次交接。这个“D-Bus 只做 portal 控制、不承载输入事件”的边界是否
   符合你的“尽量不走 D-Bus”？
2. 是否接受依赖 libei 作为客户端库，还是希望连 EI 协议也自己实现？
   （建议 libei；自写 EI 协议不是本项目的合理成本。）
3. Agent-first API：单 session + `wait_ready`/`observe`/`wait_frame` 的
   pull/await 形状是否认可？是否要额外的 Agent JSON 工具适配层另行设计？
4. P1 捕获实验的公共 API 只含捕获；输入函数 P2 追加，是否接受？
5. 已决定：DMA-BUF、桌面音频与原生多模态同批留到未来，当前不承诺；
   `xdg-foreign` 句柄支持是否纳入后续 core 仍待确认。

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
