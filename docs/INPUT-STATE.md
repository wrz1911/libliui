# 输入、焦点与覆盖层状态表

适用模型：`libliui_ui_internal` 内部帧模型（初版记录于 2026-12-17）。
本文记录内部帧模型的指针按压、点击、键盘焦点与覆盖层（菜单/模态/popover）
状态转换，并标出对应实现与测试。坐标均为窗口内容逻辑坐标。
> **边界提示**：本文描述内部帧模型，不是公共 C ABI 契约；公开 UI 行为归约、
> 事件分发与无障碍边界见 [`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md)，
> 可选 header-only 交互上下文见 `ui::InteractionContext`（B-749）。

## 1. 指针按压状态

```text
 idle
   │ press（命中启用控件）
   ▼
 pressed（active_ = 控件 id）
   ├─ 位移超过 6 逻辑像素 ─────────────► dragged
   ├─ 同控件释放且未达到拖拽阈值 ───────► clicked ──► idle
   ├─ 其他位置释放 ────────────────────► canceled ─► idle
   ├─ modal / menu 打开 ───────────────► canceled ─► idle
   └─ 输入层失去指针焦点 ──────────────► cancelled release（应用侧清除按压）
```

| 事件/条件 | 状态效果 | 实现与证据 |
|---|---|---|
| 启用控件命中左键按下 | `active_ = pressed_id_ = id`，记录按下点与点击计数（1–4），开始拖拽计时 | `Ui::interact`；`ui.focus` 指针聚焦、`ui.input` 点击计数 |
| 指针移动但仍在控件上 | 位移超过 6 逻辑像素后 `press_dragged_ = true` | `Ui::begin`/`interact`；`ui.input` 拖拽阈值、越界回返不点击 |
| 释放到同一控件且未拖拽 | `released=true`、`clicked=true`，清除 active | `Ui::interact`；`ui.focus`、`ui.input` |
| 拖拽后释放或释放到其他控件 | 不合成 clicked，最终清除 active | `ui.input` |
| 模态或菜单打开 | 立即取消当前活动按压，后续释放不会命中底层控件 | `open_modal`/`open_menu`/`close_modal`/`close_menu`；`ui.focus` 的 modal/menu pointer-press 用例 |
| `wl_pointer.leave`（按钮仍按下） | core `Input` 为每个按下按钮合成带 `cancelled=true` 的 release，然后发 leave | `core.input_wayland`；应用层应据此清除按压 |
| 控件被禁用 | `disabled=true` 时 `interact` 直接返回空 Interaction，不抢占 active | `Ui::interact` |

同一帧内，活动按压只归 `active_` 指向的控件；其他控件不会收到同一释放
事件。`Ui::has_active()` 暴露当前是否有活动按压，供测试与上层调度判断。

当前阈值仍为常量：双击 0.4s/6 逻辑像素、拖拽 6 逻辑像素；系统设置来源
核实见 `history/UI-FOUNDATION.md` 的 B2b/B-456，尚未接入系统读取。

## 1.1 指针约束

窗口通过 `set_pointer_constraint` 请求持久化 `CONFINED` 或 `LOCKED`，`NONE`
清除；`zwp_pointer_constraints_v1` 对象按窗口保存，compositor 的
locked/unlocked/confined/unconfined 经公开回调报告。锁定时
`wl_pointer.motion` 停止，`wp_relative_pointer_v1.relative_motion` 以独立
`RELATIVE_MOVE` 事件和 `relative_x/y` 增量交付。请求不要求 pointer focus，
但实际激活由 compositor 决定；KWin 虚拟会话的 seat 只有 keyboard
capability，公开 API 在该会话返回 INVALID_STATE，真实锁/约束端到端需有
pointer 的会话。

## 2. 焦点

| 事件/条件 | 焦点效果 | 实现与证据 |
|---|---|---|
| Tab / Shift-Tab | 在可见焦点项间循环，跳过完全裁剪项与不可用项；设置 `focus_visible_=true` | `Ui::focus_keys`；`ui.focus` |
| 方向键 | 依据上一帧焦点项几何做 `focus_move` | `ui.focus` |
| Enter / Space | 可激活焦点项产生一次点击；文本框消费 Enter 优先 | `ui.focus`、`ui.core_state` 文本消费 |
| 指针按在可聚焦控件 | 焦点切到该控件，`focus_visible_=false` | `Ui::interact`；`ui.focus` |
| 指针按下但焦点不在按压目标上 | 本帧结束时清除旧焦点与 focus-visible | `Ui::begin` 尾部清理；`ui.focus` 焦点项消失清理 |
| 焦点项本帧没有绘制 | 清除悬空焦点，不保留不可见 stop | `Ui::begin` 尾部；`ui.focus` |
| 模态打开/关闭 | 打开时保存并清空焦点，关闭时恢复焦点与 focus-visible | `open_modal`/`close_modal`；`ui.focus` |
| 菜单打开/关闭 | 打开时保存焦点与可见性并禁用 base 焦点键；焦点组进入菜单停靠点；关闭时恢复打开前的焦点与可见性 | `open_menu`/`close_menu`/`focus_keys`；`ui.focus` |
| popover 焦点陷阱 | 保存打开前焦点，焦点限制在 popup stop，关闭/取消后恢复 | `set_popover(..., focus_trap=true)`；`ui.focus` |
| 默认/取消按钮 | 无控件消费时 Enter 激活 default，Escape 激活 cancel；模式按钮与文本编辑优先 | `Ui::begin`；`ui.focus` |

## 3. 覆盖层与指针模态

| 状态 | 指针/键盘路由 | 退出条件 | 证据 |
|---|---|---|---|
| base | 只命中 base 层当前可见交点；文字编辑可持有焦点与文本输入 | 打开 menu/modal/popover | `ui.input`、`ui.focus` |
| menu | 指针只在 popup 区域命中菜单项；悬停可激活的父项自动打开子菜单；多层菜单焦点作用域只包含最深一层；打开聚焦首个可聚焦项（含 disabled）；Up/Down 循环跳过 label-only 项、Home/End、Enter/Space 激活（disabled 不激活）、文本键 typeahead；Right/Enter 打开子菜单、Left 返回父项；Tab 关闭并交回 base 焦点键；菜单外左键按下关闭并消费 | Escape、外部左键、Tab、选中动作 | `Ui::begin`/`focus_keys`/`draw_menu`；`ui.focus`/`ui.accessibility` |
| modal | 打开时保存焦点、清空焦点并取消活动按压；modal 层停靠点形成焦点作用域，打开聚焦首个 body 控制（confirm 初始聚焦 OK）；Tab 在模态内循环，方向键/Enter/Space 走统一导航/激活；所有指针/键盘命中 modal 层，base 不接收 | 关闭按钮、背景点击、Escape；关闭恢复焦点 | `open_modal`/`draw_modal`/`draw_focus_ring`/`close_modal`；`ui.focus` |
| popover | popup 层；`focus_trap` 打开时焦点限制在 popup stop，否则不形成键盘模态 | 关闭 popover 或触发动作 | `Ui::end` popover 收尾；`ui.focus` |
| disabled | `Ui::disabled` 期间控件忽略指针与键盘交互 | 上层清除 disabled | `Ui::interact`、`Ui::focus_keys` |

## 4. 触控到指针/滚动映射

`ui::TouchPointer` 在生成 `FrameInput` 前消费窗口内容坐标的
`wl::TouchEvent`，其转换如下：

```text
 idle
   │ 首指 down ────────────────────────► pointer（left press）
   │                                      ├─ move（left_down）──► dragged
   │                                      ├─ up ───────────────► release/click ─► idle
   │                                      └─ cancel ───────────► 丢弃按压（不 release）─► idle
   │ 第二指 down（pointer 中）──────────► scroll（撤销尚未生效的 press）
   │                                      ├─ 双指 move ─────────► 质心位移取反后的 scroll_x/y
   │                                      └─ 全部手指抬起 ─────► scroll_stop ─► idle
```

单指触摸沿用 Ui 的 6 逻辑像素拖拽阈值；触摸取消不会合成 release，Ui 在
下一次 `begin` 末尾清除活动按压。进入双指滚动后，即使只剩一指也不恢复
指针，直到所有手指抬起。`ui.input` 覆盖 tap、drag、cancel、同帧 tap、
第二指取消按压与双指滚动；预览通过 `wl::Window::Callbacks::touch` 接入，
并在传入前减去 CSD 边距。

## 5. 数位板工具事件

`wl::Input` 在 tablet-v2 路径上按 tool 维护独立的 proximity 状态，不与
指针按压或 `ui::TouchPointer` 共用活动状态。每个 tool 的轴、按钮与
proximity 事件先进入该 tool 的 pending 队列，收到
`zwp_tablet_tool_v2.frame` 后统一填入 frame 时间戳并按到达顺序分发给
窗口回调；`down`/`up` 表示工具与 surface 的逻辑接触，`button` 携带原始
Linux 按钮代码，压力/距离、倾斜/旋转、slider、wheel 作为独立轴事件到达。
当已有 focus 的工具又收到新的 `proximity_in` 时，Input 先向旧 focus 补发
`proximity_out`；surface 销毁会清除对应 tool 的 focus 与 pending 事件。
`ui::TabletPointer` 到 `FrameInput` 的映射见下一节。

## 5.1 数位板 pad

pad 不在 `FrameInput` 中映射为控件事件，而是从 core 路由到窗口：pad
enter/leave 记录当前 surface；ring/strip/dial 状态按各自对象累积，在
`zwp_tablet_pad_ring_v2.frame`/`strip.frame`/`dial.frame` 时填入时间并
分发；button 根据 group 的 buttons 列表归组；group mode_switch 更新当前
mode。事件带稳定的 pad id、零起始 group/control 索引、mode、source、
ring 角度、strip 归一位置、dial value120 与 stop 标志。pad removed 时先
销毁子对象。

## 5.2 拖放接收

`Clipboard` 的 `wl_data_device` 监听把 drag enter/motion/leave/drop 路由到
目标 surface 的 `SurfaceSink`；窗口注册 drag 回调后，接受的 MIME 优先为
`text/uri-list`，否则为 offer 提供的最佳文本类型。enter/motion 带窗口内容
坐标、enter serial 与接受 MIME；drop 异步读取 offer，读到原始 payload 后
交付，并调用 `wl_data_offer.finish`；surface 销毁会清除目标并丢弃未完成
交付。

## 5.3 拖放源

窗口 `start_drag` 要求指针焦点落在该窗口且当前有按下的指针按钮，使用
该按压的 implicit-grab serial 创建单 MIME 数据源并调用
`wl_data_device.start_drag`；无按压、无指针焦点、已有拖放源时返回
INVALID_STATE。数据源的 send 请求复用 Clipboard 写管道的异步机制；
cancelled/drop_performed/finished 经 `SurfaceSink::on_drag_source` 路由到
公开 C/C++ `drag_source` 回调。origin surface 销毁会销毁数据源并取消
会话。

## 6. UI 指针与数位板适配器

`ui::PointerInput` 把窗口内容坐标的 `wl::PointerEvent` 转换为
`FrameInput`：enter/leave 维护 `inside`，左/右键按放追加
`PointerAction`，左键状态写入 `left_down`，滚轮/触控板增量写入
`scroll_x/scroll_y/wheel/scroll_stop`。当 release 带 core 的
`cancelled` 标记（指针焦点丢失）时，适配器不追加 release 动作，移除同一帧
尚未生效的对应 press，并清除 `left_down`，因此不会把焦点丢失误判为点击。
`ui::TabletPointer` 把 proximity 映射为 hover、tip down/up 映射为左键
press/release、motion 更新坐标、pressure 写入 `FrameInput::pressure`；
proximity-out 会取消尚未生效的 tip press。工具侧按钮仍通过 core 事件
处理，pad 见上一节。

多个适配器共用同一个 `FrameInput` 时，**空闲的触摸/数位板适配器不得写入
`x/y/inside/left_down/pressure`**：这些字段属于已经生效的指针设备。否则
一个空闲触摸屏或笔会在每个鼠标按压帧结束时把 `left_down` 覆盖成 false，
`Ui` 随即清掉 active，释放时不会产生点击。`TouchPointer::apply` 仅在
`down_` 或滚动激活时写入，`TabletPointer::apply` 仅在 proximity、按下、
待生效按压或非零压力时写入；`ui.input` 增加了“鼠标按下经空闲
TouchPointer/TabletPointer 后仍能点击”的回归断言。

### text-input-v3 的 preedit 清空语义

`zwp_text_input_v3` 的 preedit/commit/delete 状态是双缓冲的，每次 `done`
都会用 pending 状态替换当前状态并复位。因此一个 `done` 批次里的空
`preedit_string`（或根本没有新的 preedit）表示**清空合成文本**，不是
“没有更新”。应用层把空的 `wl::TextInputEvent::preedit` 转成
`FrameInput::preedit.reset()` 会保留内部编辑器旧的 `box.preedit`，表现为
输入法切回英文后输入框仍停留在中文合成态。Notepad 现在始终把事件值写入
`FrameInput::preedit`（包括空串），`ui.accessibility` 也覆盖了空 preedit
清空文本区合成几何的回归。

### text-input-v3 焦点与状态

- 每个 surface 保存自己的输入法状态：窗口 A 的 surrounding/cursor 不会在
  焦点切到窗口 B 时被发给 B；`enter` 时恢复该 surface 上次的状态，`leave`
  只清当前焦点；
- `leave` 时向旧焦点发送一个空的 `TextInputEvent`（preedit 为空），并清掉
  pending 事件和 preedit，避免切走窗口后合成文本残留；空批次不产生文档
  编辑；
- 协议绑定版本 2（没有 v2 时仍绑定 1）。v2 的 `set_cursor_rectangle` 会在
  `text-input.commit` 后等待下一个 `wl_surface.commit` 才生效；核心在帧
  callback 内发送状态，渲染器随后进入 `vkQueuePresentKHR`（Wayland WSI 此时
  提交 surface），顺序是 text-input commit → surface commit。应用在帧外
  改变状态时应随后 `request_frame()`；
- surrounding 超过 3800 字节时按 UTF-8 边界取光标附近的窗口并重映射
  cursor/anchor，不再跳过请求而留下旧状态；
- `done` 批次中的 preedit/commit/delete 按协议顺序应用；未按 done serial
  过滤或重发状态请求（协议要求 serial 不匹配时仍应用文本变更，已确认的
  已知合成器问题与 serial 歧义见 AGENTS.md）；B-756 已把
  `text_change_cause`、content purpose/hint 以及 v2 的
  action/language/preedit_hint 接入公共状态/事件；preedit 出现时既有选区
  仍不会先单独删除（P2，公开 TextEdit 与内部 Ui 都在 commit 时替换选区）；
  KWin+Fcitx5 第一轮手测已覆盖 Notepad/景的 preedit、候选窗、提交/取消、
  焦点切换与多窗口（见 `history/IME-RESEARCH.md` §6），B-756 扩展项仍需
  按 §9 的手测清单验证。

### text-input-v3 version 2 实现矩阵

范围是应用侧 `zwp_text_input_v3` version 2（不含 IME 侧的 input-method
协议；本库不是 IME）。结论：**基础链路之外，P0/P1 的 version 2 状态与
事件已实现（B-756）**；仍保留的 P2 边界（preedit 出现时先清既有选区、
超大选区 surrounding、done serial 完整同步、多 seat、内部直连坐标）见
`history/IME-RESEARCH.md` §9，当前主动不做。下面的“已实现”仍只表示代码
路径存在；B-756 新增项还需真实 KWin+Fcitx5 手测。

请求（不计 `destroy`；行为请求共 10 项）：

| 请求 | 状态 | 说明 |
|---|---|---|
| `enable` / `disable` | 已实现 | enabled 切换或 focus enter 时发送；`TextInputState.field_id` 变化时核心先 disable+commit 再 enable（清 pending），同一 surface 内切换字段也会让 IME reset；Notepad 内部 Ui 用控件 id、景四个输入字段用稳定 id |
| `set_surrounding_text` | 已实现（有截断） | 3800 字节 UTF-8 窗口；超过窗口的选区会被裁到窗口边界；空字符串与“不支持 surrounding”的协议歧义未特别处理 |
| `set_cursor_rectangle` | 已实现（内部直连路径有坐标缺口） | 公开 `window.set_text_input` 已把内容区坐标加 CSD margin 转成 surface-local；内部 Ui 直连 `wl::Input` 的 Notepad 调用没有加 margin（Notepad 当前 margin=0，暂未触发；其他内部调用者开 CSD shadow 时会偏移） |
| `set_content_type` | 已实现，未单独确认（B-756） | `TextInputState` 追加 `content_hint`/`content_purpose`；每次 enabled commit 发送；version 1 会屏蔽 v2-only hint；Notepad 单行/多行/密码字段对应 hidden/sensitive/password/multiline，景会话输入框多行、搜索/重命名/host 单行，全部声明 `preedit_shown`；本轮用户未单独报告该语义，不能算已验证 |
| `set_text_change_cause` | 只实现，未实际测试/未验证（B-756） | `TextInputState.change_cause` 由应用按本次更新语义设置；核心在值为 `OTHER` 时发送。Notepad 内部 Ui 与景的按键/指针/粘贴入口会标记外部变化；当前 KWin 6.8 的 input-method-v1 桥接未见转发，**用户在 KWin 环境没有测到实际效果**，不能记为已验证 |
| `set_available_actions` | 只实现，未实际测试/未验证（B-756） | `TextInputState.available_actions` 的 submit bit 映射为协议 action 数组并随 commit 发送；当前参考应用默认 0。`action` 事件在公共/内部事件中已接通；**用户在 KWin 环境没有测到触发**，实际转发需等上游实现 |
| `show_input_panel` / `hide_input_panel` | 只实现，未实际测试/未验证（B-756） | 新增 `libliui_core_window_set_input_panel_visible(window, bool)` / C++ `Window::set_input_panel_visible`；要求 version>=2 且窗口是当前 text-input focus，否则 `UNSUPPORTED`/`INVALID_STATE`。当前参考应用不主动调用，**未实际手测输入面板** |
| `commit` | 已实现 | 与状态变化一起提交；状态按需重发依赖 `ti_want_`/`ti_sent_` 比较 |

事件（v3 version 2 共 9 项）：

| 事件 | 状态 | 说明 |
|---|---|---|
| `enter` / `leave` | 已实现 | 按 surface 保存/恢复状态；leave 清 preedit/pending，并向旧焦点送空批次 |
| `preedit_string` | 已实现，范围手测通过（B-756；选区清理仍 P2） | 保存 `cursor_begin`/`cursor_end`；公共事件、`ui::TextEdit`（含 getter）和内部 Ui 均保留范围；preedit hints 与范围一起按 done 批次应用，景范围下划线已由用户手测通过。preedit 首次出现时先删除既有选区仍未单独做（P2） |
| `commit_string` | 已实现 | 经 `TextEdit::apply_text_input` 按批处理提交 |
| `delete_surrounding_text` | 已实现 | 公开 TextEdit 按 UTF-8 字节删除并覆盖选区，一次批次一次撤销快照 |
| `done` | 已实现（serial 简化） | 文本变更按 done 批次应用；serial 被忽略，未实现“serial 不匹配时不改当前状态并重发 pending”的完整同步策略 |
| `action` / `language` / `preedit_hint` | 部分手测通过（B-756） | `preedit_hint` 范围已由用户手测通过（景按范围画下划线，内部 Ui 保留数据并维持整段下划线）；`action`/serial 进 done 批次事件、`language` 经新增公开回调 `text_input_language` 即时转发（另提供注入 hook），但这两项**只是实现，当前 KWin 环境没有实际测到触发，未验证** |

状态与协议边界：

- manager 绑定 version 2，旧合成器回退 version 1；`destroy` 在 Input 析构
  时完成；
- version 2 的 cursor rectangle 在 text-input commit 后等待下一个
  `wl_surface.commit`；核心渲染路径满足这一点，帧外调用
  `set_text_input` 仍需应用随后 `request_frame()`；
- `ti_want_`/`ti_sent_` 是“已发送”乐观跟踪，不等 done；配合绝对状态请求
  通常可用，但没有实现协议文本要求的完整 serial 状态机；
- 只有一个 seat / 一个 text-input 对象；项目当前不处理多 seat；
- 键盘事件无论 text-input 是否 enabled 都带文本；应用靠按键回退和
  `key_text_history` 去重，这不是 text-input-v3 标准的一部分，IME 直接
  commit、无 preedit 的路径仍是风险点；
- 自动化测试覆盖了 TextEdit 的 IME 文本语义与键位；没有协议级的真实
  合成器/IME 端到端自动化，`core.input_wayland` 是事件注入；真实
  KWin+Fcitx5 第一轮手测已覆盖 Notepad/景的 preedit、候选窗、提交/取消、
  焦点切换与多窗口（见 `history/IME-RESEARCH.md` §6）；v2 扩展项与 IBus
  仍待验证。

高优先级发现及处理（按影响排序）：

1. **content hint/purpose 与 `preedit_shown`**：B-756 已增加公共字段与
   Notepad/景字段映射，核心每次 enabled commit 发送；待真实 IME 手测确认
   多行/单行/密码语义。
2. **preedit 范围/hint**：B-756 已把 `cursor_end`、`preedit_hint` 接入
   公共事件、TextEdit 和内部事件；景按范围画下划线，内部 Ui 保留数据并
   维持整段下划线；待手测视觉与组合高亮。
3. **字段切换**：B-756 增加 `TextInputState.field_id`，核心在字段变化时
   disable+commit 再 enable；Notepad/景已设置稳定字段 id；待手测“合成中
   切换字段”无残留。
4. **change cause、可用 action、输入面板、language/action 事件**：
   B-756 已实现公共 API/核心收发（Notepad/景的 change cause 与内部单行
   submit 已接）；当前 KWin 6.8 的 Fcitx5 v1 桥接对 cause/action 转发不足，
   需按上游版本重新验证。
5. 仍主动不做（P2/实验性）：完成态 serial 状态机、preedit 出现时先清选区、
   超大选区 surrounding、多 seat、内部直连坐标统一，以及
   `xx-text-input-v3`/`xx-input-method-v2`；原因见
   `history/IME-RESEARCH.md` §9。

另外有一个中等优先级的内部路径不一致：公开 API 已把内容区光标矩形加
CSD margin；内部 Ui 直连 `wl::Input::set_text_input` 的 Notepad 调用没有
这一步。Notepad 当前 `margin()==0`，所以现有手测不受影响；将来内部应用
启用 CSD shadow 或把内部 Ui 直连接口开放给新调用方时需要补齐（建议统一在
`wl::Window` 侧做 content→surface 转换，或在接口注释中强制调用方传
surface-local）。

### 按键 press/release 与编辑重复

Wayland 的 `wl_keyboard.key` 会给 press 和 release 两个事件；Notepad 把它们
都放进内部 `FrameInput::keys`，而内部 Ui 的焦点/文本处理此前没有检查
`KeyEvent::pressed`。普通字符的 release 不带 `text`，所以文字输入不明显；
Enter、方向键、Backspace/Delete 等控制键的 release 仍带 keysym，会被当成
第二次按键动作（表现为回车提交两次、光标移动两步、删除两个字素）。Jing 与
公开 `TextEdit::handle_key` 已经自行过滤 release；`Ui::begin` 现在统一过滤
`pressed=false`，并保留 repeat（`pressed=true, repeat=true`）事件。
Notepad 仍转发原始 press/release 流，内部 Ui 入口丢弃 release。

## 7. 明确不在本表内

- 显式指针捕获、跨窗口/越界拖拽：Wayland 没有客户端可用的显式 grab，
  受 compositor 隐式收集约束；
- 真实触控设备/compositor 路径的端到端验证；
- 真实拖放端到端验证（tool/pad 输入、UI 笔/指针映射、拖放源与接收已在
  本表）；
- 屏幕阅读器/AT-SPI 事件（见无障碍相关文档）。

这些能力分别由输入状态后续项和公开 UI 边界跟踪；本表覆盖的是当前
`FrameInput` 与 `Ui` 已实现的状态转换。

## 工程易错点：IME 与文本输入（自原 AGENTS 迁入）

- **IME / Wayland / 文本铁律**：只走 `text-input-unstable-v3` v2（不回退 v1、私有 v2 或 X11）；`delete_surrounding_text` 长度是**字节**且选区存在时删除范围覆盖选区；
  `done` 批次应用顺序 preedit 清 → delete → commit → 新 preedit；v2 光标矩形随下一次 `wl_surface.commit` 生效（帧外改 `set_text_input` 需 `request_frame`）；
  `Ui::begin` 过滤 `pressed=false`（release 不当第二次按键）；`wrap_paragraph` 在 UAX #14 无断点超宽时按扩展字素边界回退折行；
  定位源码函数必须读到闭合 `}`（曾因漏读文件末尾 10 行的外扩焦点环多查数轮）；`string_view` 结构字段绝不赋临时 `std::string`（留意 `-Wdangling-assignment-gsl`）；
