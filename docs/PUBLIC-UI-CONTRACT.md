# 公开 UI 交互与无障碍边界

状态：**实验性**（作者：wrz，2026-12-21）。当前采用 ABI 方法论，不设冻结
目标；公开 UI 边界不是冻结承诺，接口、事件分发和控制器语义仍可调整。
每次变化必须同步快照、索引、文档、示例、测试与迁移记录。原审计作为历史
证据归档在
[`history/ABI-COMPATIBILITY-AUDIT.md`](history/ABI-COMPATIBILITY-AUDIT.md)；
ABI 快照、ASan/UBSan 与安装 smoke 等方法继续保留为测试。

## 1. 当前公开边界

`libliui_ui` 的公开 C ABI/C++26 封装不是单一的 draw-only 子集，而是以下三
类能力的组合：

- **无状态测量/绘制与几何辅助**：控件描述符、主题、Canvas/测量/绘制接口，
  以及 Splitter、List、DocumentTable、DateTimePicker、Scrollbar、ScrollArea、
  Menu、文本/文档位置与选择等无状态几何/命中结果。hovered/focused/pressed/
  checked 等状态仍由调用方传入；
- `ui::DocumentBuilder`（C++26 便捷器，不新增 C ABI 符号）把多行文本拆成
  `DocumentBlock` 并生成 `DocumentDesc`；`add`/`add_owned` 生成单 run 块，
  `add_runs`/`add_owned_runs` 生成多 run 段落（粗体、行内代码、链接），
  `add_empty_block` 生成 `RULE` 等无 run 块；块可带
  `LIBLIUI_UI_DOCUMENT_BLOCK_*` 样式（CODE 底色/描边/圆角、QUOTE 左侧
  竖条、RULE 细线）与 `pad_x`/`pad_y`；`add` 借用文本，`add_owned`/
  `add_owned_runs` 保留副本，builder 与 blocks 必须在 descriptor 使用期间
  存活；
- **显式有状态控制器**：调用方持有对象并决定何时调用；它们不打开窗口：
  - `ui::TextEdit` 管理文本、grapheme 选区、撤销/重做、IME preedit 和按键
    文本回退，不包含视觉布局、主题、滚动或全局键位映射（B-419）；
  - `ui::TextLayout` 借用主题与 TextEdit 当前文本，提供离屏折行、caret、
    选区和 position_at 几何，不绘制、不修改编辑状态（B-460）；
  - `ui::DocumentFlow` 通过调用方回调管理多条目高度/偏移、viewport/scroll、
    pointer hit 和跨条目 selection/drag 状态，不拥有文档文本、不绘制、不处理
    焦点/键盘/剪贴板（B-461）；另提供 `update_anchored` 锚定视口顶部条目并
    在后续可见/后台测量中保持其视口偏移（B-466）；
  - 可选 `libliui_ui_file_picker` 管理文件浏览器状态并在调用方给定的 bounds
    内绘制；应用向它显式转发 pointer/key/text-input，调用方仍拥有窗口、指针
    捕获和焦点路由（B-463）；
- **无障碍节点快照**：`libliui_ui_a11y_*` 接收应用提供的扁平节点/角色/名称/
  矩形/状态，发布 AT-SPI 节点并取回 DoAction、Value、Text 请求；它不接管
  应用焦点、键盘或控件状态。`libliui_ui_internal` 和 `libliui_ui_atspi` 是
  不安装、不导出的内部目标；World 的 UI 投影由可选 `libliui_ui_agency` 完成。

全局焦点、焦点可见性、键盘遍历、默认取消、浮层/模态焦点陷阱和 roving focus
仍不属于公开 UI 的状态机；它们由应用或 World 持有。公开层只提供局部、显式
的事件入口无状态辅助。

## 2. B3 方向决定

用户于 2026-12-18 确认：

- **状态权威**：应用/UI 是焦点、文本、选区与 Canvas 状态的唯一写入者和状态
  机所有者；World 保存共享语义快照并路由 action/command/input；
  `libliui_agency_host` 只作为 World/server/AT-SPI/tick 的组合根，不拥有应用
  事件循环、handler 安装或状态路由（B-464）；
- **公共 UI 事件分发**：已增加 `libliui_ui_event_*` 通用事件分发（B-464）：
  `libliui_ui_event` 信封携带 core pointer/key/text-input 指针，
  `libliui_ui_event_target` 是处理回调，`libliui_ui_event_dispatch` 按调用方
  给定的目标顺序分发；`TextEdit` 与可选 `FilePicker` 提供事件适配器。全局
  焦点、键盘遍历和浮层语义仍由应用/World 持有，分发不定义焦点状态机；
- **无障碍**：继续以公共节点/动作/Value/Text 请求快照和可选 World 投影为
  公开边界；内部即时模式 UI 的 AT-SPI 实现不进入公开实验性 ABI；
- **v0.1 ABI 状态**：当时完成了完整 ABI/API 兼容性审计和事件分发增量审计，
  并据此作出过冻结结论；作者于 2026-12-20 明确推翻该冻结决策并认定为错误。
  当前公开边界为实验性，采用 ABI 方法论，不设冻结目标。

## 3. 应用层目前负责什么

如果使用当前公开 UI API，应用需要自己负责：

- 指针/键盘/触摸/数位板事件到控件状态的映射；
- 命中测试的目标选择、焦点管理、键盘遍历、默认动作和取消；
- 模态/浮层焦点陷阱、嵌套滚动、roving focus；
- 应用级无障碍节点和 AT-SPI/屏幕阅读器投影；
- 把应用语义状态同步进可选 World，并处理 World 发回的动作/命令/输入。

组件级控制器可以处理被明确转发给它的事件（例如 TextEdit 的 text-input、
DocumentFlow 的 pointer selection、FilePicker 的 pointer/key/text-input），
但不会因为收到事件而自行取得全局焦点或改变其他控件状态。

## 4. 公共事件分发（已实现首版）

首版公开 API 在 `libliui/ui/event.h` / `event.hpp`：

- `libliui_ui_event` 以 `struct_size` 版本化，`type` 选择 pointer/key/text-input，
  并通过相应指针引用公共 core 事件；调用期间由调用方保证事件存活；
- `libliui_ui_event_target` 包含 `handler` 与 `userdata`；回调返回 OK 并设置
  `handled`，返回 false 则交给下一个目标，非 OK 结果停止分发并返回；
- `libliui_ui_event_dispatch` 先校验目标和事件，再按调用方顺序调用；
  `target_count == 0` 合法；不保存目标列表或焦点；
- 首批适配器：
  - `libliui_ui_text_edit_event_target` 处理 TEXT_INPUT 和按下且带可打印文本
    的 KEY（通过 `insert_key_text`）；不新增方向/Home/End/Backspace/Delete/
    撤销重做等特殊键映射，这些键和指针事件报告未处理；
  - `libliui_ui_file_picker_event_target` 转发 pointer/key/text-input 到已有
    文件选择器处理函数；
  - `DocumentFlow` 不提供事件适配器，继续使用已有的 pointer/selection API；
- 焦点、目标选择、指针捕获、Tab 遍历和浮层焦点陷阱继续由应用/World 持有；
  事件分发不默认接管 Escape/Enter。

已确定的边界：

1. 事件以公共 core 的 pointer/key/text-input 类型为语义基础；公共 UI 只
   定义转发/目标约定，不复制输入设备状态；
2. 应用决定焦点和目标顺序，事件转发不拥有焦点、不做 Tab 遍历、不实现
   浮层焦点陷阱、不默认接管 Escape/Enter；
3. 控制器只处理被明确发给它的事件并报告 handled；不消费的事件仍由应用
   路由到其他目标；
4. 无障碍动作和 World 动作继续走各自已有的快照/动作路径，不用 UI 事件
   分发替代 World 投影。

## 5. 实验性接口复核方法（保留验证，不设冻结目标）

原冻结前要求、仍需保留的复核方法（取消冻结不等于取消测试）：

- [x] 公共 C ABI 符号与头文件快照自动化；
- [x] C11 头文件编译、C++26 封装和静态/共享链接测试；
- [x] 安装到临时前缀并构建外部 C/C++ 消费者（含新增可选模块）；
- [x] 可选模块独立开关、共享/静态目标声明；
- [x] ASan/UBSan、坏输入和公开枚举边界回归；
- [x] 运行时压力/性能基线记录；
- [x] 明确公开 UI 交互/无障碍的边界决策（B-464）；
- [x] 完整 ABI/API 兼容性审计（首轮及事件分发增量，见审计报告）；
- [x] 版本承诺发布前的用户确认、最终公共契约相容性评审和迁移说明（如作者
  另行宣布版本承诺）。

结论：原审计方法与证据保留；**作者已放弃 ABI 冻结目标**，当前公开边界是
实验性设计口径，以本文件和 `include/libliui/*/*.h` 为准。当前不设冻结
时点；变化必须同步公共头、快照、索引、契约、示例、测试与迁移记录。内部
UI/A11y 状态机、未公开事件分发细节和未交付的 World 投影能力仍不属于公开
接口。
