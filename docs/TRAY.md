# libliui 托盘模式与景的后台运行

状态：**首版实现**。新增可选 `libliui_tray` 模块，并为景接入关闭到托盘、
托盘恢复/退出和 Agent 窗口隐藏/恢复。

## 1. 目标

托盘是应用在窗口不可见时仍能保持后台运行的入口，不是 GUI 核心能力：

- 景是高频工具，关闭按钮默认不应结束进程；
- 关闭后用户仍能通过系统托盘恢复窗口或明确退出；
- 景执行桌面捕获/键鼠操作时，Agent 可以判断自己的窗口是否遮挡目标，
  在工作期间缩进托盘，工作完成后恢复；
- 托盘不新增 root/uinput 或合成器私有输入通道，桌面控制权限仍由 portal
  授权。

## 2. 模块边界

| 项 | 值 |
| --- | --- |
| 目标 | `libliui_tray`（可选共享库） |
| CMake 选项 | `LIBLIUI_BUILD_TRAY`，默认 `OFF` |
| 公共头文件 | [`include/libliui/tray/tray.h`](../include/libliui/tray/tray.h) |
| 后端 | StatusNotifierItem + `com.canonical.dbusmenu`，通过 sd-bus 实现 |
| 依赖 | `libsystemd`、线程；不依赖 GLib、Qt、GTK |
| 不负责 | 窗口隐藏、最小化、退出应用、桌面捕获授权 |

选择 SNI 而不是 XEmbed：当前目标环境是 Wayland；KDE Plasma 的
StatusNotifierWatcher/Host 直接支持 SNI，GNOME 通常经 AppIndicator 扩展
支持；XEmbed 需要 X11/XWayland 或合成器兼容层，不是 Wayland 的系统托盘
协议。实现没有引入 libayatana-appindicator 或 libdbusmenu-glib，避免把
GLib 事件循环带进可选模块。

### 2.1 C API

- `libliui_tray_create(options, &tray)`：同步导出 SNI 对象、注册 watcher，并
  启动内部 D-Bus worker；没有 watcher 时返回
  `LIBLIUI_RESULT_UNSUPPORTED`，宿主应回退到普通关闭行为；
- `libliui_tray_destroy(tray)`：注销并等待 worker 结束；
- 选项提供 `id`、`title`、`icon_name`、`activate` 和菜单项
  （`id`/`label`/`flags`）；
- `libliui_tray_set_menu` 在运行期替换菜单项并发出 DBusMenu
  `LayoutUpdated`；`libliui_tray_set_icon_pixmaps` 用 ARGB32 网络字节序
  像素替换 SNI `IconPixmap` 并发出 `NewIcon`；
- SNI 提供 `ToolTip`（当前 title=景、description=点击恢复窗口）；
  `libliui_tray_set_tooltip` 可在运行期更新并发出 `NewToolTip`；
- `activate`（左键点击）与 `menu`（菜单项点击）回调从 tray worker 线程触发，
  宿主负责转发到自己的 UI 线程；回调里不能调用 `libliui_tray_destroy`，
  也不能从回调里调用动态更新函数。

DBusMenu 内部节点 ID 从 1 开始，根节点 ID 为 0；宿主 `id` 字段只用于回调，
由宿主自行定义。`GetLayout`、`GetGroupProperties`、`Event`、`EventGroup`、
`AboutToShow(Group)`、`GetProperty` 已实现。动态菜单更新由 worker 应用；
测试覆盖 `LayoutUpdated`、新菜单项以及动态 `NewIcon`/`IconPixmap`。

## 3. 景的关闭、恢复与退出

1. 窗口创建后调用 `initialize_tray()`；tray 创建成功才启用关闭到托盘；
2. 标题栏关闭请求进入 `handle_window_close()`：
   - 有 tray：隐藏到托盘，不结束进程；首次用户隐藏会发送一次性
     `org.freedesktop.Notifications.Notify` 后台运行通知，Agent 自隐藏不通知；
   - 没有 tray（例如没有 StatusNotifierWatcher）：保持原来的关闭退出行为；
3. tray 左键请求恢复；菜单项按当前窗口状态显示“显示窗口”或“隐藏到托盘”
   并切换窗口，菜单项“退出”请求 shutdown；Agent 回合进行中首次点击
   “退出”只切换为“确认退出”，再次点击才真正退出，回合结束会清除确认态；
4. 恢复窗口调用 `libliui_core_window_request_activation`；当前只声明
   **KWin（KDE Plasma 6）**为已验证/支持路径，其他 Wayland 合成器尚未评估，
   不承诺行为。当前实现验证了 KWin 的“最小化 → 激活恢复”路径。

### 3.1 Wayland 的限制

xdg-shell 没有通用的 `hide`/`unminimize` 请求。当前实现用
`xdg_toplevel_set_minimized` 隐藏窗口，再用 `xdg_activation_v1` 请求恢复；
当前**只支持并验证 KWin**；其他合成器没有评估，不能据此推断它们的最小化、
托盘恢复或任务栏语义。KWin 上当前也**不保证从任务栏彻底移除条目**。
如果要求“关闭后任务栏完全没有景”，可选方案只有：

- 销毁并在恢复时重建 xdg 窗口（会失去原窗口身份/位置）；
- 使用合成器私有窗口管理接口或 KWin 脚本（KDE 专用，需用户安装/启用）；
- 将整个桌面控制放进独立会话或独立合成器（隔离最强，但不是托盘窗口的
  轻量语义）。

本项目当前选择最小化 + 托盘，不把合成器私有接口带进 libui；任务栏条目
是否隐藏由合成器/桌面设置决定。IMP-39 本轮只做 KWin-only 口径声明，
不实现 KWin 专用脚本、窗口重建或其他合成器路径；这些都需要单独评估和
明确需求后再做。

## 4. Agent：自己决定是否缩进托盘

景在 `desktop_control_status` 中返回（下面示例为已授权但当前还没有可用帧/输入设备的运行状态）：

```json
{"enabled":true,"state":"已授权","authorization":"granted","data_plane":"unavailable","ready":false,"capabilities":[],"authorized_capabilities":["capture","pointer","keyboard"],"capture_ready":false,"input_ready":false,"window":"visible"}
```

- `enabled`/`authorization=granted` 只表示 portal 授权已授予；`data_plane` 为 `unavailable`/`partial`/`ready`，`capture_ready`/`input_ready` 表示当前运行时是否真有帧或已恢复的 EIS 设备，`capabilities` 只列已就绪的数据面能力；
- `desktop_hide_window`：要求 tray 可用且 `enabled` 为 true；由 UI 线程执行
  景窗口最小化，并记住这是 Agent 发起；
- `desktop_restore_window`：恢复窗口并清除 Agent 发起标记；
- Agent 的回合结束（`turn_finished`，包括取消）时，如果窗口仍是 Agent 隐藏
  的，宿主自动恢复；用户手动关闭到托盘的窗口不会被自动弹出；
- World 的 `jing.window` 节点提供 `hide_to_tray` / `restore_from_tray` 动作，
  外部 Agent 也走同一路径；内部 Agent 工具走同步的 UI 动作请求，避免在
  worker 线程直接操作 Wayland 窗口。

设计意图：捕获授权是能否隐藏的前置条件；隐藏不是权限绕过，而是 Agent
为了不遮挡目标窗口而使用的窗口管理动作。按钮的绿色状态点当前只表示
portal 授权已激活，不代表帧捕获/输入数据面已经可用。

### 4.1 窗口状态同步

`jing.window` 的 `value`（显示/托盘）来自景自己的隐藏状态；`state.active`
来自窗口焦点和 configure 的 `activated` 状态。关闭到托盘时两者都会同步
为隐藏/非活跃；真实的托盘/任务栏激活会通过焦点/configure 恢复为显示/活跃。

Wayland 的 xdg-shell 不暴露“被合成器取消最小化但没有激活”的事件：如果
外部脚本只把窗口 `minimized` 设为 false 而不激活它，客户端可能收不到任何
通知，World 无法凭空知道窗口已经可见。这是协议层限制；真实任务栏点击
会激活窗口，走上述同步路径。如果产品要求连无语义事件的无焦点恢复也同步，
需要合成器私有窗口管理接口，不作为默认依赖。

## 5. 后续

- 数字/开关菜单属性、watcher 重启后的重新注册；
- 如果确实需要任务栏完全消失，再评估“窗口重建”模式，默认保留最小化语义；
- 真实 KDE/Plasma 托盘菜单与通知的交互测试。

## 6. 参考

- StatusNotifierItem 规范：
  <https://freedesktop.org/wiki/Specifications/StatusNotifierItem/>
- StatusNotifierWatcher 规范：
  <https://freedesktop.org/wiki/Specifications/StatusNotifierItem/StatusNotifierWatcher/>
- DBusMenu 接口：
  <https://sources.debian.org/src/libdbusmenu-qt/0.9.2-1/src/com.canonical.dbusmenu.xml/>
- xdg-shell 最小化/激活讨论与 Wayland 限制：
  <https://github.com/expo/exact/issues/2660>
- KWin minimize-to-tray 脚本（合成器侧而非应用侧实现）：
  <https://github.com/luisbocanegra/kwin-minimize2tray>
