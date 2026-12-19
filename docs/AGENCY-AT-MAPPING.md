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
| `actions` | 选择单一首选动作并路由回 World | AT-SPI Action 接口 |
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

- AT-SPI Action 接口每节点只暴露一个动作；适配器按
  `click`/`invoke`/`activate`/`toggle` 优先、否则取首个 World action 的规则
  选择。其余 World action 仍通过 Agency `act` 调用；这是当前
  `libliui_ui_a11y` 单动作桥的边界，不表示 World 缺少动作。
- AT-SPI Value 写入会把归一化值映射回节点 `numeric.min..max`，调用 World
  `set_value`。
- 文本选区调用 `set_text_selection`；滚动调用 `scroll`；World 节点没有
  `text_rects` 时 Text 接口不提供字符矩形。
- AT-SPI DoAction/Value/Text 请求只改变 World，不建立第二棵 UI 树。

## 4. 验证

- `agency.atspi_api`：适配器 API、同步、无总线时 start 失败路径；
- `agency.atspi`：真实 AT-SPI 客户端验证角色（含 `generic`）、Description、
  HelpText、Value 读写、文本选区/滚动、DoAction 与 World 同步；
- 应用侧另由 `jing.atspi`、`qimen.atspi`、Notepad/UI preview 的真实 AT-SPI
  测试覆盖同一 World 投影。
