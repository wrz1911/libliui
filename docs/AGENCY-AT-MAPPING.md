# Agency AT Profile 到 Linux AT-SPI 的字段映射

状态：Linux AT-SPI2 映射已实现（`libliui_agency_atspi`，0.1.0）。
Windows UI Automation 与 macOS AX 不在当前平台范围内，尚未立项。

链路是 `World` 快照 → `libliui_agency_atspi` 适配器 → `libliui_ui_a11y`
桥 → AT-SPI2 D-Bus。适配器源码在 `src/agency/atspi.cpp`，桥在
`src/ui/detail/a11y/atspi_bridge.cpp`。

## 1. 字段映射

| World 节点字段 | 适配层 | AT-SPI 暴露 |
| --- | --- | --- |
| `id`/`parent`/`children` | 分配稳定数字 id，按 parent 建树 | 对象路径、`GetChildren` |
| `role` | `map_role` 映射到 `libliui_ui_a11y_role` | `GetRole`/`GetRoleName` |
| `name` | `name`/`name_length` | `Name` 属性 |
| `description` | `description`/`description_length` | `Description` 属性 |
| `value` | `value`/`value_length` | `Value`/文本内容接口 |
| `bounds` | `rect`（x/y/w/h） | Component `Extents` |
| `state.focused` | `FOCUSED` | `STATE_FOCUSED` |
| `state.focus_visible` | `FOCUS_VISIBLE` | `STATE_FOCUS_VISIBLE` |
| `state.disabled` | `DISABLED` | `STATE_DISABLED` |
| `state.focusable` | `FOCUSABLE` | `STATE_FOCUSABLE` |
| `state.checked` | `CHECKED` | `STATE_CHECKED` |
| `state.selected` | `SELECTED` | `STATE_SELECTED` |
| `state.active` | `ACTIVE` | `STATE_ACTIVE` |
| `numeric` | `HAS_NUMERIC` + value/min/max/increment | Value 接口及 normalized 写回 |
| `text.editable` | `HAS_TEXT` + `TEXT_EDITABLE` | 文本可编辑状态 |
| `text.caret`/`text.anchor` | `text_caret`/`text_anchor` | Text 接口选区 |
| `help_text` | `help_text`/`help_text_length` | `HelpText` 属性 |
| `actions` | 显式动作名按顺序映射到 AT-SPI Action；每个动作路由回 World | AT-SPI Action 接口（可多动作） |
| `text.rects` | 每字符矩形传到 `text_rects`（x/y/w/h，窗口坐标） | Text 字符几何（`GetCharacterExtents`/`GetRangeExtents`） |
| `extensions` | 忽略 | 不投影 |

旧描述符缺少 `help_text` 等追加字段时按缺省处理；`generic` 角色保留为
AT-SPI 的 `unknown`，不会误作 `grouping`。

## 2. 角色表

| Agency role | `libliui_ui_a11y_role` | AT-SPI2 role |
| --- | --- | --- |
| `window` | `WINDOW` | `window` |
| `label` | `LABEL` | `label` |
| `button` | `BUTTON` | `button` |
| `link` | `LINK` | `link` |
| `toggle_button`/`switch` | `TOGGLE_BUTTON`/`SWITCH` | `toggle button` |
| `check_box` | `CHECK_BOX` | `check box` |
| `slider` | `SLIDER` | `slider` |
| `text_field`/`entry` | `TEXT_FIELD` | `entry`/text field |
| `text_area`/`text` | `TEXT_AREA` | `text` |
| `password_text`/`password` | `PASSWORD_TEXT` | `password text` |
| `tab_list` | `PAGE_TAB_LIST` | `page tab list` |
| `tab` | `PAGE_TAB` | `page tab` |
| `radio_button`/`radio` | `RADIO_BUTTON` | `radio button` |
| `group`/`grouping` | `GROUPING` | `panel`/grouping |
| `generic` | `GENERIC` | `unknown` |
| `scroll_pane` | `SCROLL_PANE` | `scroll pane` |
| `menu` | `MENU` | `menu` |
| `menu_item` | `MENU_ITEM` | `menu item` |
| `dialog` | `DIALOG` | `dialog` |
| `terminal` | `TERMINAL` | `terminal`（AT-SPI role 60，`ATSPI_ROLE_TERMINAL`） |
| 其他 | `GENERIC` | `unknown` |

## 3. 固定网格文本表面（G10）

终端式固定网格文本统一经 `libliui_agency` 导出
`libliui_agency_text_surface_measure` / `_project` / `_offset` / `_position`
（`include/libliui/agency/text_surface.h`）。投影本身不绘制、不修改 World；
宿主把得到的 `libliui_agency_node_desc` 交给
`libliui_agency_world_set_node`，因此 LAP 快照与 AT-SPI 观察同一个 terminal
节点。完整规则写在头文件注释里，要点：

- 输入是**可见窗口**的行与 cell 簇：每个簇是 UTF-8 文本，带零起始列号与跨列数
  （宽字符用 2）；同行簇必须按列递增且不重叠，未覆盖的列按空格补入。可空簇是
  占 `span` 列的空白格。
- 几何契约：`(origin_x, origin_y)` 是 cell (0,0) 左上角，每格
  `cell_width x cell_height`（窗口坐标/逻辑像素）。每行第 n 行 y 为
  `origin_y + n * cell_height`。
- `value` 以 `\n` 连接各行（末尾无换行）；`text.rects` 数量等于 value 的
  **码点数**。一个簇的所有码点（宽字符、组合序列、emoji ZWJ 序列）共享该簇的
  跨列矩形；补位空格每列一个矩形；`\n` 是行尾的零宽矩形（高度为格高）。
- `caret`/`anchor` 沿用 World 约定，是 value 的 **UTF-8 字节偏移**，必须落在
  码点边界上（可以等于 value 长度）；AT-SPI 桥负责在字节偏移与字符偏移之间
  转换。
- `_offset` 把 (行, 列) 映射到字节偏移（宽簇尾列与行尾外列按契约回退）；
  `_position` 把字节偏移映射回 (行, 首列, 跨列数)，组合码点/簇内码点落到同一
  格，换行或 value 末尾得到行尾列且 span 0。
- 投影节点固定使用 `role="terminal"` 并置 `HAS_TEXT`；其余 flags/actions 由
  宿主给出。默认不置 `EDITABLE`：终端内容只读，输入走输入意图与显式动作。
- 为防止巨大节点，value 上限 16 MiB、码点上限 4,194,304、cell 不得越过列
  1,048,575；应投影可见窗口而不是整个回滚缓存。
- 未变化的投影重复调用 `set_node` 不产生新事件（World 既有语义）；窗口滚动后
  重新投影会改变 value 与矩形位置并产生新 revision。

AT-SPI 侧：`role="terminal"` 经 `map_role` → `LIBLIUI_UI_A11Y_ROLE_TERMINAL`
→ `AccessibleRole::terminal` → `ATSPI_ROLE_TERMINAL`，Text 接口的字符几何使用
同一份 `text.rects`；`HAS_TEXT` 使 Text 接口存在，但节点未置 `EDITABLE` 时
只读，AT-SPI 的写入请求只会路由到宿主声明的显式动作。

## 4. 动作与文本桥

- World 节点有显式 `actions` 时，适配器把全部动作按顺序交给
  `libliui_ui_a11y_node.actions`，AT-SPI Action 的 `NActions`/`GetName`/
  `GetActions`/`DoAction` 使用同一索引并路由回对应 World action；回调携带
  动作名后再经 `libliui_agency_world_invoke_action` 执行。客户端不得假定索引
  0 是 `click`：例如 UI 投影可显式提供 `focus, click`，需要主激活时应先以
  `GetName` 找到目标动作，再把对应索引传给 `DoAction`；`focus` 只移动焦点，
  不代表点击。
- UI 无障碍桥对没有显式动作的旧节点仍保留按角色推导的单动作路径
  （`click`/`invoke`/`activate`/`toggle` 的旧规则），用于兼容既有 UI 控件；
  这不是 World 动作数量的限制。
- AT-SPI Value 写入会把归一化值映射回节点 `numeric.min..max`，调用 World
  `set_value`。
- 文本选区调用 `set_text_selection`；滚动调用 `scroll`。World 节点提供
  `text.rects`（每个字符一个 x/y/width/height 矩形，窗口坐标）时，桥用它们
  返回字符/范围矩形；缺少时仍回退到按文本长度均分的近似矩形，不能用于精确
  的逐字符命中或选区。
- 只读的 `terminal` 文本表面也接受 AT-SPI Text 滚动请求（`ScrollSubstringTo` /
  `ScrollSubstringToPoint` 归一到 World `scroll` 动作）；Text 选区/光标写入仍要求
  `editable`，只读终端不通过 AT-SPI 编辑文本。2026-12-27 修复桥只允许 `text_field`/
  `text_area` 而拒绝 `terminal` 的问题，`agency.atspi` 的 fixture 已覆盖 terminal 滚动。
- AT-SPI DoAction/Value/Text 请求只改变 World，不建立第二棵 UI 树。

## 5. 主动公告（Announcement）与合并

AT-SPI 以 `org.a11y.atspi.Event.Object` 的 `Announcement` 信号发出主动播报
（D-Bus 签名 `siiva{sv}`）：首参 `"announcement"`，`detail1` 是 politeness
（1 polite / 2 assertive），variant 承载 UTF-8 消息，末参为空 `a{sv}`。

公开入口按层转发：

- `libliui_ui_a11y_announce(bridge, node_id, message, length, priority)`：
  无障碍桥入口；`node_id` 必须是最近一次 `update()` 的节点 id，0 表示应用根；
  bridge 未 `start()` 返回 `INVALID_STATE`，消息为空/非法 UTF-8/超过 4096 字节
  或优先级不是 1/2 返回 `INVALID_ARGUMENT`。
- `libliui_agency_atspi_announce(adapter, world_node_id, ...)`：World 节点 id
  映射到适配器已分配的数字 AT 对象（空/NULL 表示应用根）；不在最近同步快照中
  返回 `INVALID_ARGUMENT`。
- `libliui_agency_host_announce(host, ...)`：转发到宿主拥有的适配器；宿主没有
  可用适配器返回 `INVALID_STATE`。

合并/节流策略在桥内按目标对象 path 分键实现：

- **polite**：在固定时间窗内合并，后到消息替换先到消息（last wins），窗口结束时
  只发一次；窗口按第一条消息的时间起算（`announce_window_ms`，0 或缺省 =
  100 ms，最大 60000 ms）。若窗口到期后、事件循环尚未发走时又收到新消息，同样
  只发最新内容。高频输出不会逐块发信号，最终内容不丢。
- **assertive**：不合并，在无障碍事件循环中立即发出；用于模式/警报等需要即时
  朗读的变化。
- 窗口由桥自己的 sd-event 定时器驱动，不依赖应用帧；`stop()` 清空待发公告。
- 公告是**呈现语义**：不改变 World、不产生 LAP 事件。LAP/Agent 仍读同一份
  World 快照，写回仍走 World action；应用可根据系统 reduced-motion/用户偏好
  决定不公告或选择更长的窗口。

## 6. 验证

- `agency.atspi_api`：适配器 API、同步、无总线时 start 失败路径；
- `agency.atspi`：真实 AT-SPI 客户端验证角色（含 `generic`）、Description、
  HelpText、Value 读写、文本选区/滚动、多动作 Action 索引与 World 同步、
  `text.rects` 的字符矩形；fixture 的 Terminal 节点由文本表面投影生成，
  同时验证 `terminal` 角色、宽字符/组合字符矩形、caret/选区与文本内容；
- `agency.text_surface`：投影的定向单元测试：宽字符、组合序列、emoji ZWJ
  序列、补位空格、换行矩形、caret/anchor 字节偏移与码点边界、`offset`/
  `position` 双向往返、窗口滚动后的值/矩形更新、重复发布不产事件，以及非法
  cluster/UTF-8/控制字符/重叠/越界/缓冲区不足的拒绝路径；
- `agency.atspi` 的 Terminal 节点另验证公告：触发 50 条 polite 突发 + 1 条
  assertive 后，真实 AT-SPI 监听器只收到 2 条 `Announcement`（`immediate`
  politeness 2 与 `chunk-49` politeness 1），即合并与最终状态不丢；
  `ui.a11y_announce_api` 覆盖参数/UTF-8/长度/窗口范围与旧描述符兼容，
  `agency_host.c_abi` 覆盖宿主无适配器时返回 `INVALID_STATE`；
- 应用侧另由 `jing.atspi`、`qimen.atspi`、Notepad/UI preview 的真实 AT-SPI
  测试覆盖同一 World 投影。
