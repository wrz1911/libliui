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
| 其他 | `GENERIC` | `unknown` |

## 3. 动作与文本桥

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
- AT-SPI DoAction/Value/Text 请求只改变 World，不建立第二棵 UI 树。

## 4. 验证

- `agency.atspi_api`：适配器 API、同步、无总线时 start 失败路径；
- `agency.atspi`：真实 AT-SPI 客户端验证角色（含 `generic`）、Description、
  HelpText、Value 读写、文本选区/滚动、多动作 Action 索引与 World 同步、
  `text.rects` 的字符矩形；
- 应用侧另由 `jing.atspi`、`qimen.atspi`、Notepad/UI preview 的真实 AT-SPI
  测试覆盖同一 World 投影。
