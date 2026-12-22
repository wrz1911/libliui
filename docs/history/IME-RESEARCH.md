# Wayland IME 协议调研（2026-12-22）

范围：Linux/Wayland 的 `text-input` / `input-method` 协议族，以及 Fcitx5、IBus
两个 IME 框架的协议支持。不统计 X11/XIM、输入法引擎和具体桌面面板实现。

本机核对条件：Arch Linux；`kwin_wayland 6.8.4`；`wayland-protocols 1.50`；
`fcitx5 5.1.25`；仓库里的 IBus 是 1.5.35（本机未安装）。上游源码检查时间
2026-12-22：wayland-protocols `main`；Fcitx5 `master`（bb831a7，2026-12-21）；
IBus `main`（29831cd，2026-11-30）。

## 1. 先给结论

1. 应用侧的生产标准仍是 **`text-input-unstable-v3`**，当前接口 version 2。
   本机 KWin 6.8.4 在虚拟会话中实际宣告 `zwp_text_input_manager_v3` version 2
   （另有私有 `zwp_text_input_manager_v2` version 1）。本项目绑定 v3 的
   version 2 是正确方向。
2. **`text-input-v1` / `v2` / `v3` 不是同一个协议连续发布的稳定版本**：
   v1 是早期上游协议；v2 从未合入 wayland-protocols，是 QtWayland/KWin 私下
   发布的协议；v3 是重新设计后进入上游的协议。v3 的“v3”与接口 version 1/2
   还是两回事。
3. wayland-protocols 正在 `experimental/xx-input-method` 与
   `experimental/xx-text-input` 下开发新一代协议族（**`xx-input-method-v2`**、
   **`xx-text-input-v3`**）。1.45 开始，1.50（2026-10-29）仍是 experimental，
   接口 version 分别是 4 和 3；KWin 6.8.4、Fcitx5 5.1.25、IBus 1.5.35
   均未实现它们。
4. Fcitx5 与 IBus 都是 **IME 侧**客户端：它们通过合成器的
   `input-method` 协议接入，不直接实现应用侧的 `text-input-v3`。两者都支持
   `input-method-unstable-v1` 和 wlroots 私有的 `zwp_input_method_v2`；
   **KWin 6.8.4 只使用 `input-method-unstable-v1`**。因此当前
   KWin+Fcitx5/KWin+IBus 的链路是：
   `应用 --text-input-v3(v2)--> KWin --input-method-v1--> Fcitx5/IBus`。
5. 对本项目：不做 text-input-v1/v2 回退，不接 X11；暂不实现 experimental xx。
   下一步需要按手测结果补齐 text-input-v3 version 2 的公共语义：
   content hint/purpose、`text_change_cause`、`action`/`language`/
   `preedit_hint`、`show/hide_input_panel`、`set_available_actions`。

## 2. 版本族谱（为什么有 v1、v2、v3）

| 名称 | 位置/状态 | 角色 | 备注 |
|---|---|---|---|
| `text-input-unstable-v1` | wayland-protocols `unstable/`，接口 1 | 应用侧 | 旧协议；Weston 等仍用；KWin 6.8.4 不宣告 manager v1 |
| `text-input-unstable-v2` | **从未进入 wayland-protocols** | 应用侧（私有） | QtWayland/KWin 私有实现；KWin 仍宣告 manager v2 version 1；Qt5/6 使用 |
| `text-input-unstable-v3` | wayland-protocols `unstable/`，接口 **2** | 应用侧 | 当前生产标准；version 2 增加 action/language/preedit_hint/show/hide_input_panel/内容提示和 cursor rectangle 同步语义 |
| `input-method-unstable-v1` | wayland-protocols `unstable/`，接口 1 | IME 侧 | KWin 6.8.4 的输入法链路；Fcitx5/IBus 实现 |
| `input-method-unstable-v2` | **wlroots 私有协议**，非 wayland-protocols | IME 侧 | Fcitx5/IBus 自己打包；Sway/Hyprland 等 wlroots 系合成器使用；KWin 不使用 |
| `xx-input-method-v2` / `xx-input-method` | wayland-protocols `experimental/`，接口 4 | IME 侧（新草案） | 新输入法协议族；含 popup surface/positioner、`move_cursor`、`perform_action` 等 |
| `xx-text-input-v3` | wayland-protocols `experimental/`，接口 3 | 应用侧（新草案） | 与 `xx-input-method-v2` 配套；`move_cursor`、actions、features、serial 语义放宽等 |

要点：

- v2 的“跳过”是历史原因：v2 被 QtWayland/KWin 先行使用但从未提交到
  wayland-protocols；2018 年 v3 提案时明确选择跳过 v2，直接使用 v3 名字，
  避免与已经发布的私有 v2 接口冲突。v3 是对状态流转/消息简化的重写，不是
  在 wayland-protocols 内从 v2 逐步演进的结果。
- 因此 `zwp_text_input_v3` 的 **接口 version 2** 是 2026-03 合入的一批特性
  （`action`、`language`、`preedit_hint`、`show_input_panel`/
  `hide_input_panel`、`set_available_actions`、内容提示新增项、cursor
  rectangle 与 `wl_surface.commit` 同步），不是“协议 v2”。
- 新实验协议的名字也容易混：wlroots 的 `zwp_input_method_v2` 与上游
  `xx_input_method_v*` 不是同一个接口。前者是稳定的私有事实标准，后者是
  上游重新标准化的实验草案。

参考：wayland-devel 2018 年关于跳过 v2 的讨论、Qt/Wayland v2 系列 patch、
wlroots issue #717 以及 KWayland Server 对 `zwp_text_input_v2` 的实现记录。

## 3. 官方当前状态与进度（wayland-protocols）

截至 wayland-protocols 1.50（2026-10-29）：

- `unstable/text-input/text-input-unstable-v3.xml` 仍在 `unstable/`，**没有
  stable/staging 版本**；接口与 manager 都是 version 2。2026-03-23 合入了
  `preedit` hints、language、actions、show/hide input panel 和 cursor
  rectangle 同步说明等改动后，1.50 已包含这些内容。
- `experimental/xx-input-method/xx-input-method-v2.xml` 与
  `experimental/xx-text-input/xx-text-input-v3.xml` 仍在 `experimental/`。
  XML 自带警告：实验阶段可以有向后不兼容的改动，不建议在无 opt-in 的
  情况下暴露。上游当前接口 version 4 / 3。
- 进度线索：
  - 1.45（2025-06-13）宣布开始新的 input-method 协议探索；
  - 1.46（2025-11-23）把 xx-input-method 与新的实验 text-input 纳入构建；
  - 2025-12 到 2026-02 合入 `actions`（含移动端 finish/selection）、
    `move_cursor`、`supported_features`、serial 放宽（best-effort 应用）和
    切换输入框时的同步；2026-02 还有 selection 删除的澄清；
  - 2026-03-23 的上一代稳定候选 `text-input-v3` 补入了上述 v2 特性；
  - 1.50 发布，实验协议仍未转正。
- 本机 Arch 的 1.50 包含 `unstable/` 的 text-input v1/v3 与
  input-method v1 XML；`experimental/` 的 xx 协议只看到生成的枚举头，
  没有 XML，也没有任何本机合成器宣告 xx 全局接口。

## 4. Fcitx5 与 IBus 的支持情况

| 项目 | 上游/本机版本 | IME 侧协议 | KWin/Plasma | wlroots 系 | 新实验 xx | 应用侧 text-input |
|---|---|---|---|---|---|---|
| Fcitx5 | 5.1.25（本机；master 2026-12-21） | `input-method-v1` + wlroots `input-method-v2` | 用 v1；KDE 虚拟键盘启动 | 用 v2 | 无引用/未实现 | 由合成器负责；Fcitx5 只吸收 text-input-v3 枚举常量 |
| IBus | 1.5.35（本机包，未安装；main 2026-11-30） | `input-method-v1`（1.5.29 起）+ wlroots `input-method-v2`（1.5.32 起） | 用 v1；“IBus Wayland”虚拟键盘入口 | 用 v2（`--type wayland`） | 无引用/未实现 | 由合成器负责；仅包含 text-input 头/注释，没有作为应用侧客户端 |

支持细节：

- **Fcitx5**：`src/frontend/waylandim` 同时有 `WaylandIMServer`（v1）和
  `WaylandIMServerV2`（v2）。v2 使用 `zwp_input_method_manager_v2`、
  `zwp_input_method_keyboard_grab_v2`、`zwp_input_popup_surface_v2` 和
  virtual-keyboard-v1；v1 使用 `zwp_input_method_v1` 与
  `zwp_input_method_context_v1`。Fcitx5 自己带有 wlroots 的
  `input-method-unstable-v2.xml`。KWin 6.8.4 只宣告 v1，所以 KWin 上走 v1。
  它的 GTK/Qt IM module 是应用侧的回退/备选，不是本项目这种原生 Wayland
  客户端应走的路。
- **IBus**：`client/wayland` 实现 input-method v1/v2、virtual-keyboard v1，
  并带 `ibus-wayland`/`ibus start --type wayland` 入口。IBus Wiki 明确写
  Plasma Wayland 支持 input-method v1、IBus 从 1.5.29 起支持，
  并通过 `org.freedesktop.IBus.Panel.Wayland.Gtk3.desktop`
  （`X-KDE-Wayland-VirtualKeyboard=true`）被 Plasma 加载。Sway/Hyprland/
  COSMIC/Labwc 等使用 v2；Fedora 1.5.35 变更说明增加了 v2 下键事件转发和
  XKB latch/shift 支持。IBus 当前源码没有 `xx-input-method`/`xx-text-input`
  引用。
- 两者在 KWin 上都通过 `input-method-v1` 接入，应用侧看到的仍是 KWin 的
  `zwp_text_input_v3`。所以对 libliui 而言，**关键不是 Fcitx5/IBus 直接懂
  不懂 text-input-v3，而是 KWin 是否正确实现 text-input-v3 v2，并把状态
  转给当前 IME**。
- KWin 必须通过“虚拟键盘”机制启动 IME 进程；仅把 Fcitx5/IBus 设为普通
  自启动，可能没有建立 input-method 连接。KDE 的系统设置 → 键盘 → 虚拟键盘
  中选择 Fcitx5（或 IBus Wayland）是 KWin 的接入口。KWin 6.8.4 本机实测：
  虚拟 KWin 的 `wayland-info` 宣告
  `zwp_text_input_manager_v2` version 1 和
  `zwp_text_input_manager_v3` version 2；`libkwin.so` 只有
  `zwp_input_method_v1`，没有 wlroots 的 `zwp_input_method_v2` 或 xx 接口。

## 5. 对本项目的具体影响

已做（B-751，`512a779`）：

- 绑定 `zwp_text_input_manager_v3` 环境中的 version 2（旧合成器自动回退
  version 1）；
- 按 surface/窗口保存输入上下文，leave 清 preedit/pending，surrounding 做
  UTF-8 安全窗口截断；
- 接受协议 v2 的 `action`/`language`/`preedit_hint` 事件但目前忽略它们。

当前与 text-input-v3 version 2 的差距（等手测结果决定优先级）：

| 协议能力 | 当前状态 | 可能表现 |
|---|---|---|
| `set_content_type` 的 hint/purpose | 固定发送 `NONE/NORMAL`；公共 `TextInputState` 无字段 | IME 不知道多行/密码/隐藏文本/敏感数据；OSK 回车键、拼写、敏感输入处理不准确 |
| `set_text_change_cause` | 从不发送，默认 `input_method` | 鼠标点击、方向键、按键回退等外部编辑后，IME 可能不取消/及时更新 preedit |
| `action` | 监听器忽略 | OSK/IME 的 submit 等动作不会触发应用行为（桌面 Enter 仍走按键路径） |
| `language` | 忽略 | IME 语言/RTL/字体提示不可用 |
| `preedit_hint` | 忽略 | preedit 分段样式（拼写错误、选中段、预测）无法呈现 |
| `show/hide_input_panel` | 公共 API 没有 | 应用不能显式控制 OSK 显示/隐藏 |
| `set_available_actions` | 未发送 | IME 不知道可执行 action（例如 submit） |

另外，`done` 的 serial 语义在稳定 v3 上一直有歧义（协议要求 serial 不匹配时
仍应用文本变更，部分合成器在不产生文本事件时不发 done）；实验 xx 协议已在
2026-02 放宽为 best-effort 并以 `protocol_compat` 区分。当前实现按 done
批次应用文本、不依赖 serial 门控状态发送，这个策略与手测结果无关，但需要
继续跟踪上游是否最终统一。

## 6. 手测记录

### 2026-12-22 第一轮（KWin 6.8.4 + Fcitx5 5.1.25，用户手测）

已确认：

- Notepad：preedit 显示与光标正常；候选窗跟随折行位和滚动后的 caret，
  提交、Esc 取消行为正常；preedit 中 Backspace/Delete、选中文本后输入、
  撤销/重做、IME 提交与按键回退未发现重复或功能异常；
- 景：对话输入框、搜索框、重命名对话框、host 输入框之间切换焦点不残留
  preedit；Alt-Tab 与多窗口切换正常；鼠标点击移动 caret 后继续输入正常；
- 长文本：用户更正，超过 3800 字节时未折行/超出编辑区的是**景的会话
  输入框**，不是 Notepad（Notepad 的 `word_wrap` 仍保持原来的默认 false）。
  景输入框使用公共 `ui::TextLayout`；core 原逻辑对 UAX #14 无断点的超长词
  （长 URL、标识符、连续字符）直接放入超宽行，带空格的长段落则正常折行
  （4000 字节测试已验证）。B-755 已在 core 补按扩展字素边界回退折行，并
  补 core/`ui::TextLayout` 的 4000 字节测试；用户复测景输入框长文本换行
  已解决（2026-12-22），IME surrounding 截断路径仍未单独验证。

- 用户总结（2026-12-22）：当前常用 IME 管理、输入状态管理和编辑功能均已
  实现，手测判断问题不大；下面的 v2 扩展与 IBus 仍属后续完善，不阻塞当前
  常用路径。

本次结果没有单独确认的项目：content hint/purpose（multiline/password/
hidden/sensitive、preedit_shown）、`text_change_cause`、`action`/`language`/
`preedit_hint`、show/hide input panel、available actions、同一窗口内字段切换
的重新 enable、done serial 状态同步、IBus（本机未安装）、真实 OSK 提交动作。
这些仍按第 7 节的优先级和 [INPUT-STATE.md](../INPUT-STATE.md) 的实现矩阵跟踪。

本机环境：

- KWin：`kwin_wayland 6.8.4`；Wayland 协议库：`wayland-protocols 1.50`；
- IME：`fcitx5 5.1.25`（本机已安装）；系统设置 → 虚拟键盘需选择 Fcitx5
  以让 KWin 启动并连接它；
- 应用：`libliui_notepad_demo`、景（`examples/jing` 构建产物）。

后续补充建议按以下顺序记录（每项写：应用、场景、预期、实际、是否稳定复现、
是否与 preedit/commit/删除/焦点切换/候选窗位置有关）：

1. 启动方式：Fcitx5 由 KWin 虚拟键盘启动还是仅用户自启动；`fcitx5-diagnose`
   是否显示 Wayland 前端已连接；应用是否只走 `text-input-v3`（不设
   `GTK_IM_MODULE`/`QT_IM_MODULE`）。
2. 单行输入：中文/英文切换、preedit 内显示与光标、候选窗位置、提交、
   取消（Esc）、切回英文后 preedit 清零。
3. 编辑操作：preedit 中 Backspace/Delete、移动 caret、选中文本后输入、
   长文本提交、光标在文末/文首、鼠标点击切 caret 后再输入。
4. Notepad：多行编辑、折行后的候选窗位置、滚动后的 caret 矩形、
   撤销/重做、IME 提交与按键回退是否重复。
5. 景：对话输入框、搜索框、重命名对话框、host 输入框之间切换；焦点切换
   是否残留 preedit；窗口失焦/重新聚焦；多窗口。
6. 特殊键：Enter/Shift+Enter、IME 提交动作（若有 OSK）、数字/标点、
   中文组合取消、复制/粘贴后继续输入。
7. 日志：出现问题时记录应用版本/命令、`WAYLAND_DEBUG=client` 尾部、
   `fcitx5-diagnose`、`journalctl --user -b` 中 KWin/Fcitx5 相关时间段。

## 7. 来源

官方协议与发布：

- [wayland-protocols `unstable/` text-input v3](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/unstable/text-input/text-input-unstable-v3.xml)
- [wayland-protocols `unstable/` text-input v1](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/unstable/text-input/text-input-unstable-v1.xml)
- [wayland-protocols `unstable/` input-method v1](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/unstable/input-method/input-method-unstable-v1.xml)
- [experimental/xx-text-input](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/tree/main/experimental/xx-text-input)
- [experimental/xx-input-method](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/tree/main/experimental/xx-input-method)
- [wayland-protocols 1.45 release](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/releases/1.45)、
  [1.46 release](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/releases/1.46)、
  [1.50 release](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/releases/1.50)
- [cursor rectangle 同步提交](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/commit/e1e1ce5e6e8ca1f3324957c93c508b932926705c)；
  [preedit hints 提交](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/commit/9c488a0b109b7f0bba84978f9b7993f70f0c1dc2)
- [xx 协议 serial 放宽提交](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/commit/e1b195d3d5c3be1874f07aec9fbc2333719b4ad3)

历史与 IME：

- [2018 年 wayland-devel：v2 未提交到上游、建议跳过 v2](https://lore.freedesktop.org/wayland-devel/20180401153921.GA20442@homearch.localdomain/)
- [Qt/Wayland v2 系列 patch](https://patchwork.freedesktop.org/patch/90148/?series=2894&rev=7)
- [wlroots issue #717：v1/v2/v3 的混用历史](https://github.com/swaywm/wlroots/issues/717)
- [Fcitx5 waylandim 前端](https://github.com/fcitx/fcitx5/blob/master/src/frontend/waylandim/waylandim.cpp)、
  [v1 server](https://github.com/fcitx/fcitx5/blob/master/src/frontend/waylandim/waylandimserver.cpp)、
  [v2 server](https://github.com/fcitx/fcitx5/blob/master/src/frontend/waylandim/waylandimserverv2.cpp)、
  [Fcitx5 自带的 input-method-v2 XML](https://github.com/fcitx/fcitx5/tree/master/src/lib/fcitx-wayland/input-method-v2)
- [在 Wayland 上使用 Fcitx5](https://fcitx-im.org/wiki/Using_Fcitx_5_on_Wayland)、
  [中文镜像](https://www.fcitx.cn/docs/Using_Fcitx5_on_Wayland/)
- [IBus client/wayland](https://github.com/ibus/ibus/tree/main/client/wayland)、
  [IBus Wiki: WaylandDesktop](https://github.com/ibus/ibus/wiki/WaylandDesktop)、
  [Fedora Changes/IBus 1.5.35](https://fedoraproject.org/wiki/Changes/IBus_1.5.35)

本机核对命令（2026-12-22）：虚拟 KWin + `wayland-info` 检查全局接口；
对 `libkwin.so`、`/usr/lib/fcitx5/libwaylandim.so` 的协议接口名做字符串核对；
读取 `/usr/share/wayland-protocols/unstable/{text-input,input-method}/*.xml`。

## 8. 下一轮实现优先级（2026-12-22）

判定依据除协议文本外，还包括本机 KWin 6.8（Plasma/6.8）的桥接源码：

- [textinput_v3.cpp](https://invent.kde.org/plasma/kwin/-/raw/Plasma/6.8/src/wayland/textinput_v3.cpp)
  把 `content_hint/content_purpose` 转成内部的 `TextInputContentHint/
  Purpose`，并在 commit 后发出 `contentTypeChanged`；
  `set_text_change_cause` 只保存到 state，`inputmethod.cpp` 里没有看到转发给
  `input-method-v1` 的路径；`set_available_actions`/`perform_action` 在 v3
  接口存在，但当前 Fcitx5 的 `input-method-v1` 桥接没有看到对应转发。
- [inputmethod.cpp](https://invent.kde.org/plasma/kwin/-/raw/Plasma/6.8/src/inputmethod.cpp)
  在 `contentTypeChanged` 时调用 `sendContentType`；Fcitx5 的
  `preedit_styling` 被映射为 text-input 的 `preedit_hint`，`preedit_string`
  的 highlight 被映射为 `cursor_begin/cursor_end`；IM 的 `language` 会转给
  v3 的 `language`；v3 的 show/hide input panel 被转发到 `InputMethod::show/
  hide`；`enabledChanged` 会向 IM 发 `sendReset()`。

因此，按“当前 KWin+Fcitx5 能看到什么”和“协议完整度”排序如下。P0 是下一轮
建议直接补的；P1 是有明确协议/兼容价值但当前栈可见收益较小或依赖 OSK 的；
P2 是边界/长期项。B-756 已实施 P0/P1，P2 与实验性项的决定见 §9。

| 优先级 | 项目 | 当前缺口 | 在当前栈的实际意义 |
|---|---|---|---|
| **P0** | `content_hint` / `content_purpose` 与 `preedit_shown` | 固定 `NONE/NORMAL`；公共 `TextInputState` 无字段；只有 enable 时发一次 | KWin 会真正转发给 Fcitx5；多行、密码/隐藏、敏感数据、拼写/大小写、preedit 显示语义目前全部丢失 |
| **P0** | preedit 光标范围 `cursor_end` 与 `preedit_hint` | 只保存 `cursor_begin`；事件里的 range/hint 全被丢弃；TextEdit/UI 只画单光标、单样式 | KWin 会把 Fcitx5 的 preedit highlight/styling 转成这些事件；丢的是组合高亮和 preedit 分段样式；需与 `preedit_shown` 同批设计 |
| **P0** | 同一窗口字段切换重新 `enable` | `enabled` 跨字段保持 true；应用字段 A→B 只变 surrounding/cursor | 协议要求；KWin 的 enable 状态变化会向 IM 发 reset，这是终止旧字段合成态的可靠路径 |
| **P1** | `language` 事件 | 监听器接收但丢弃；公共事件无字段 | KWin 会把 IM language 转给应用；影响 RTL/字体/IME 提示；实现成本低 |
| **P1** | `show_input_panel` / `hide_input_panel` | 无公共入口 | KWin 会转给 InputMethod::show/hide；桌面键盘收益小，OSK/触控时需要 |
| **P1** | `text_change_cause` | 从不发送 | 协议要求外部编辑后通知 IME；但本机 KWin 6.8 的 `input-method-v1` 路径未看到 cause 转发，优先于长期兼容而非当前可见 bug |
| **P1** | `action` / `set_available_actions` | 接收后丢弃/不宣告 | v3 version 2 的 OSK/finish 动作；KWin v3 接口有实现，但当前 Fcitx5 v1 桥接未见转发，实际触发依赖 compositor/IME 版本 |
| **P2** | preedit 出现时清除既有选区、超大选区 surrounding、preedit 显示细节 | 当前只覆盖常见路径 | 协议边界；大选区无法完整装入 4000 字节；与 P0 preedit 批次一起更自然 |
| **P2** | `done` serial、完整 pending 状态同步 | 当前按批次应用、忽略 serial | 稳定 v3 语义有歧义、部分 compositor 不发 done；实验协议已改 best-effort；先观不先改 |
| **P2** | 多 seat、内部 Ui 直连 `wl::Input` 的 content→surface 坐标统一 | 当前单 seat；Notepad margin=0 暂未触发 | 非当前目标；内部入口长期应统一 |
| **暂缓** | `xx-text-input-v3` / `xx-input-method-v2` 实验客户端 | 仅上游 `experimental/`；KWin 6.8.4、Fcitx5 5.1.25、IBus 1.5.35 均未实现 | 现在做是死代码且无法在目标栈验证；等至少 KWin + 一个 IME 实现后再做 opt-in |
| **不做** | `text-input-v1` / 私有 `text-input-v2` | 都是 Wayland 协议，不是 X11 回退；目标 KWin 已提供 v3 | 对本项目原生 Wayland 客户端没有收益；Qt 的 v2 由 Qt 自己处理 |

建议下一轮的公共 API/ABI 增量（都按现有 `struct_size` 版本化，旧调用方保持
默认值）：

- `libliui_core_text_input_state` 追加 `content_hint`、`content_purpose`、
  `change_cause` 和字段身份（例如 `field_id`）；核心在字段切换时自动
  disable/enable，发送 `set_content_type`/`set_text_change_cause`；
- `libliui_core_text_input_event` 追加 `preedit_cursor_end`、`action`（及
  可选 serial）、`language`、preedit hints 的数组（start/end/hint）；
- 新增 `libliui_core_window_show_input_panel(window, bool)`（或完整输入
  面板 API）；`available_actions` 可在 state 中作为 bitmask 追加；
- 对应更新 C++ `TextInputState`/`TextInputEvent`、核心监听器、Notepad：
  编辑器多行、路径框单行，景：会话输入框多行、搜索/重命名/host 单行、
  密码类字段 hidden/sensitive；全部本地绘制 preedit 的字段按
  `preedit_shown` 处理；
- 测试分两层：C ABI/状态映射和 TextEdit/preedit 几何单测；真实
  KWin+Fcitx5 手测覆盖多行/密码/焦点切换/选中文本/OSK。ABI 头/符号快照、
  `docs/LLM-API-INDEX.md`、`PUBLIC-UI-CONTRACT.md`/`INPUT-STATE.md` 同步。

## 9. B-756 实施与未做项（2026-12-22）

### 已实现（§8 的 P0/P1）

- **输入语义**：`TextInputState` 追加 `content_hint`、`content_purpose`、
  `change_cause`、`available_actions`、`field_id`；核心每次 enabled
  commit 发送 content type（version 1 屏蔽 v2-only hint）与 available
  actions，`change_cause=other` 时发送 cause。Notepad 内部 Ui 的单行/
  多行/密码字段、景的会话输入框（multiline）与搜索/重命名/host（单行）
  已映射，且本地绘制 preedit 的字段声明 `preedit_shown`。
- **字段重置**：`field_id` 改变时核心先 disable+commit 再 enable+commit，
  并清 pending；Notepad 用内部控件 id，景用 1/2/3/4 四个稳定字段 id。
- **preedit 范围/hint**：`preedit_string` 保存 `cursor_begin/cursor_end`；
  `preedit_hint` 按 done 批次累积并进入公共 `TextInputEvent`、C++
  `TextInputEvent`、`ui::TextEdit` getter 和内部 Ui；景在 preedit 范围
  画下划线，内部 Ui 保留范围/hint 数据并维持整段 preedit 下划线。
- **剩余 v2 事件/请求**：`action`/`action_serial` 进入 done 批次事件，
  内部单行框按 submit 触发提交；`language` 经新增公开回调
  `text_input_language` 即时转发，并提供
  `libliui_core_window_inject_text_input_language` 注入 hook；
  `libliui_core_window_set_input_panel_visible(window, bool)` 控制输入面板。
- **公开 ABI 兼容**：旧 `struct_size` 的 state/event 仍被接受，新字段只在
  `struct_size` 覆盖时读取；旧回调表前缀仍可创建窗口；TextEdit 的
  `apply_text_input` 也接受旧事件大小。新增符号使公开 C 符号数为 741。

### P2 主动不做（原因）

- **preedit 出现时先清既有选区**：协议要求，但当前路线是在 commit 时
  用提交替换选区，现有手测未出现残留；单独清除会改变“组合中选区”的
  产品语义，需先决定光标/撤销行为，留 P2。
- **超大选区 surrounding**：协议上限约 4000 字节，完整选区无法同时放入；
  现有实现取光标附近 3800 字节窗口并重映射 cursor/anchor，裁剪选区是
  不可避免的折中；要做完整选区必须定义分片/重同步策略，风险高，留 P2。
- **done serial 完整状态机**：当前 KWin+Fcitx5 按 done 批次应用可用；稳定
  v3 的 serial 语义有歧义，实验协议已放宽为 best-effort；改状态机可能
  引入新的 IME 竞态，先观察，留 P2。
- **多 seat**：项目当前只有一个 seat 和一个 text-input 对象，没有多 seat
  目标；需要会话/焦点模型才能设计，留 P2。
- **内部 Ui 直连 `wl::Input` 的 content→surface 坐标统一**：Notepad 当前
  `margin()==0`，没有可见 bug；统一需要内部接口改造，留 P2。
- **preedit hint 的逐样式视觉**：已把数据接到事件/TextEdit/内部 Ui，并在
  景用下划线表达范围；spelling/compose error 的不同颜色或其他装饰需要
  主题与无障碍设计，当前不猜，留 P2。

### 实验性/旧协议不做的原因

- `xx-text-input-v3` / `xx-input-method-v2` 仍只在 wayland-protocols
  `experimental/`，本机 KWin 6.8.4、Fcitx5 5.1.25、IBus 1.5.35 均未实现；
  现在接会是无目标栈可验证的死代码，等至少 KWin + 一个 IME 支持后再做
  opt-in。
- `text-input-v1` / 私有 `text-input-v2` 都是 Wayland 协议，不是 X11 回退；
  目标 KWin 已提供 v3；对本项目原生客户端无收益。
- 我们不实现 IME 侧 `input-method` 服务；本项目是应用侧 text-input
  客户端。

### B-756 手测清单与结果（用户复测，2026-12-22）

1. **基础回归**：Notepad 与景的 preedit、候选窗跟随、提交、Esc、preedit 中
   Backspace/Delete、选中文本后输入、撤销/重做、焦点切换、多窗口。
   **结果：通过，用户确认全部正常。**
2. **字段切换**：在一个字段组合中（例如景搜索框有 preedit）直接点击另一
   字段；应结束旧合成、不残留 preedit。Notepad 内对话框/编辑区切换也试。
   **结果：通过（用户确认）。**
3. **content hint**：Notepad 单行路径框 vs 多行编辑区、景搜索/重命名/host
   vs 会话输入框；观察输入法行为（特别是多行/回车/密码类语义）是否更符合
   预期且无退化。
   **结果：本轮用户未单独报告，暂记为未单独确认（代码已实现，不能算已验证）。**
4. **preedit 范围/hint**：景的 Fcitx5 选中段应出现下划线（Fcitx5 不发送
   hint 时不会出现，属正常）；Notepad 仍为整段下划线；确认无 caret/
   折行回归。
   **结果：通过（用户确认）。**
5. **change cause**：组合中点击鼠标/移动 caret/按方向键/英文键入；观察
   IME 是否取消或更新 preedit。
   **结果：已实现，但我在 KWin 环境下没有测到实际效果，未实际测试/未验证。**
   当前桌面 Fcitx5 v1 路径本来就没有观察到 cause 的转发；不要把它记为
   “已验证”，只剩协议实现和 KWin 桥接推断。
6. **language / action / 输入面板**：当前桌面 Fcitx5 v1 未必触发
   action/available actions；若使用 OSK 或其他 IME，观察输入面板/提交
   动作。
   **结果：已实现（public API/核心收发），但我在 KWin 环境下没有测到触发，
   未实际测试/未验证。** 当前参考应用默认不宣告 available actions，也没有
   主动调用 show/hide input panel，因此本轮没有实际手测路径。
