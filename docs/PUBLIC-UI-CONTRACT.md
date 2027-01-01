# 公开 UI 交互与无障碍边界

状态：**实验性**（作者：wrz，2026-12-22）。当前采用 ABI 方法论，不设冻结
目标；公开 UI 边界不是冻结承诺，接口、事件分发和控制器语义仍可调整。
实验期零兼容直接重构：破坏性变化只升 `libliui_ui` 自身 `SOVERSION`（不改 `project(VERSION)` major）
并全仓重编，同步快照、索引、文档、示例、测试与变更说明（非 SQL 迁移）。原审计作为历史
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
- **控件无障碍生成（B-794）**：`accessibility.h/.hpp` 追加控件描述符到公开
  a11y 节点数组的生成器。button/toggle/slider 生成单节点；select 生成 BUTTON、
  MENU/MENU_ITEM；tabs 生成 PAGE_TAB_LIST/PAGE_TAB；segmented 生成 GROUPING/
  RADIO_BUTTON。稳定 id、选中/数值、动作和父子几何均可投影到现有 AT-SPI 与
  `ui_agency_sync`，支持容量查询，不新增角色或绘制侧隐式状态；
- **公开滚动行为（B-793）**：`scroll_behavior.h/.hpp` 提供调用方持有状态的单轴
  reducer，支持 wheel、键盘翻页、滚动条拖动、touch 拖动与 fling、惯性推进和
  边界停止。touch 通过独立输入指针接入，不改变现有 UI event ABI；偏移始终
  clamp 到内容范围，不伪造 overscroll/bounce。二维平移使用两个实例；
- **公开 measured 布局（B-792）**：`layout.h/.hpp` 追加 measured item、纯测量
  回调及 `flow_measured/grid_measured`，直接复用内部二次测量算法；保留 min/max、
  grow/shrink、wrap、自适应等宽 grid 和最小命中目标。C++ 支持 move-only
  回调，异常/非法尺寸转为错误，现有无测量 API 与结果结构不变；
- **公开行为归约器（B-791）**：`ui/behavior.h` / `behavior.hpp` 复用现有
  `libliui_ui_event`，为 button/toggle/slider/select/tabs/segmented 提供无分配的
  `behavior_reduce`。调用方持有 hovered/pressed/dragging/focused 状态和
  checked/open/selected/value；返回值只提出 clicked、drag 和值变化，不创建
  保留控件树，也不改变现有绘制描述符。slider 使用 0..1，select popup 可由
  宿主传入命中项索引；
- **缩放绘制辅助（B-822）**：`scaled_surface.hpp` 提供 header-only、无状态的
  `ui::ScaledSurface`（无新 C ABI 符号）：把设计稿/页面坐标按
  `offset + page × scale` 映射到窗口坐标，`fill` 与 `text_baseline`/
  `text_top`/`text_row` 复用 `core::Canvas` 的同一绘制与文字度量，
  `measure_width` 返回页面坐标宽度，`text_style` 按页面字号乘 scale 设置
  粗体，锚点支持 start/center/end；`create` 校验 scale 有限且大于 0、
  offset 有限；非拥有、无状态，不改变 Canvas 变换或主题，也不做布局、
  裁切、输入或滚动；测试 `ui.scaled_surface` 用公共绘制观察器核对换算与
  文字定位；
- **民用日期时间工具（B-821）**：`civil_datetime.h` / `civil_datetime.hpp`
  提供与历法后端、时区、locale 无关的民用日期时间解析
  （`YYYY-MM-DDTHH:MM:SS` 或空格分隔，秒可带小数）、格式化（小数秒保留
  三位）、按小时平移与 `localtime_r` 当前本地时间；1582-10-15 起格里历、
  此前儒略历，1582-10-05..14 不存在。解析只校验语法、不校验字段范围；
  平移校验输入并限定年份 1..9999。字符串由库分配并由
  `libliui_ui_civil_datetime_text_destroy` 释放；不做 UTC/UT1/TT/TDB、闰秒或
  ΔT 换算，也不绘制任何控件；
- `ui::DocumentBuilder`（C++26 便捷器，不新增 C ABI 符号）把多行文本拆成
  `DocumentBlock` 并生成 `DocumentDesc`；`add`/`add_owned` 生成单 run 块，
  `add_runs`/`add_owned_runs` 生成多 run 段落（粗体、斜体、行内代码、链接；
  `LIBLIUI_UI_DOCUMENT_RUN_ITALIC`，B-757），
  `add_empty_block` 生成 `RULE` 等无 run 块；块可带
  `LIBLIUI_UI_DOCUMENT_BLOCK_*` 样式（CODE 底色/描边/圆角、QUOTE 左侧
  竖条、RULE 细线）与 `pad_x`/`pad_y`；`add` 借用文本，`add_owned`/
  `add_owned_runs` 保留副本，builder 与 blocks 必须在 descriptor 使用期间
  存活；
- Document inline code（B-784）：`LIBLIUI_UI_DOCUMENT_RUN_INLINE_CODE` /
  `DocumentRun::inline_code` 是独立于 MONO 的 draw-only 标志，使用主题 FILL
  绘制圆角底色；它不进入核心 shaping，不改变测量、命中、选区或链接字节
  偏移，代码块继续只使用 MONO；
- Document 表格（B-785）：`LIBLIUI_UI_DOCUMENT_BLOCK_TABLE` 把块委托给
  DocumentTable；追加 `STRETCH`/`available_width` 支持按列权值适应视口，
  `cell_alignments` 支持左/中/右对齐。表格没有直接文本 run，不能进入 RULE
  的空块分支；正常与离屏测量/链接命中共用单元格布局，Builder 提供深拷贝；
- Markdown 可选扩展与图片（B-786）：FOOTNOTES/ADMONITIONS/IMAGES 默认关闭；
  脚注引用/定义使用对应编号，admonition 复用 QUOTE。IMAGE 块通过应用
  resolver 提供固有尺寸和借用核心 Image，离屏时 canvas=null；无隐式文件/网络
  I/O，加载失败回退 alt/link，真实图片与回退链接均可命中；
- Markdown（B-758）：`ui::markdown` 使用 vendored md4c 0.6（CommonMark
  0.31.2 + GFM 表格/任务列表/删除线/自动链接），通过公开 C ABI
  `libliui_ui_markdown_render`/`libliui_ui_markdown_code_blocks` 输出
  `libliui_ui_document_block`，C++ `Options` 保留 `code_copy_link`；
  HTML 禁用并按字面文本，图片为 alt+链接回退，不加载网络资源；
  `libliui/ui/markdown_edit.hpp` 提供常用 Markdown 输入辅助（Ctrl+B/I
  强调包裹、列表/引用 Enter 续行），不承诺完整 Markdown 编辑器；
- **显式有状态控制器**：调用方持有对象并决定何时调用；它们不打开窗口：
  - `ui::TextEdit` 管理文本、grapheme 选区、撤销/重做、IME preedit 和按键
    文本回退，不包含视觉布局、主题、滚动或全局键位映射（B-419）；
  - `ui::TextLayout` 借用主题与 TextEdit 当前文本，提供离屏折行、caret、
    选区和 position_at 几何，不绘制、不修改编辑状态（B-460）；无可断点的
    超长词按扩展字素边界回退折行（B-755），与核心文本布局一致；
  - `ui::DocumentFlow` 通过调用方回调管理多条目高度/偏移、viewport/scroll、
    pointer hit 和跨条目 selection/drag 状态，不拥有文档文本、不绘制、不处理
    焦点/键盘/剪贴板（B-461）；另提供 `update_anchored` 锚定视口顶部条目并
    在后续可见/后台测量中保持其视口偏移（B-466）；
  - 可选 `libliui_ui_file_picker` 管理文件浏览器状态并在调用方给定的 bounds
    内绘制；应用向它显式转发 pointer/key/text-input，调用方仍拥有窗口、指针
    捕获和焦点路由（B-463）；目录/树扫描在后台 worker 执行，应用在 UI 循环
    调用 `libliui_ui_file_picker_poll` 获取 changed/scanning（draw 也会应用
    已完成的扫描结果），不再在 UI 线程同步遍历目录；
  - `ui::InteractionContext`（`interaction.hpp`，C++26 header-only，不新增
    C ABI 符号）：可选的、调用方持有的交互法层；管理稳定 Id、指针
    hover/press/release/click/drag、focus/focus-visible、Tab/Shift+Tab、
    Enter/Space 激活、默认/取消动作、模态/浮层焦点陷阱与 roving focus。
    它不绘制、不测量、不布局、不拥有控件值或文本，不依赖 World/LAP；
    调用方每帧 begin_frame/interact/end_frame，并决定是否以及如何转发事件
    （B-749）；
- **无障碍节点快照**：`libliui_ui_a11y_*` 接收应用提供的扁平节点/角色/名称/
  矩形/状态，发布 AT-SPI 节点并取回 DoAction、Value、Text 请求；它不接管
  应用焦点、键盘或控件状态。`libliui_ui_internal` 和 `libliui_ui_atspi` 是
  不安装、不导出的内部目标；World 的 UI 投影由可选 `libliui_ui_agency` 完成。
  主动公告用 `libliui_ui_a11y_announce`：向 AT-SPI 发 `Announcement`，只做
  呈现，不改 UI 节点或 World。polite 在桥内按目标对象合并到固定时间窗
  （`libliui_ui_a11y_desc.announce_window_ms`，0/缺省 100 ms，最大 60000 ms；
  最后一条胜出），assertive 立即；消息须为非空合法 UTF-8 且不超过 4096 字节。
  desc 旧尺寸（不含窗口字段）仍合法并使用默认窗口。C++ 封装为
  `ui::AccessibilityBridge::announce`。

全局焦点、焦点可见性、键盘遍历、默认取消、浮层/模态焦点陷阱和 roving focus
不属于 World 的强制状态。应用/UI 始终是这些状态的唯一所有者；可以选择使用
可选的 `ui::InteractionContext` 托管交互法，也可以继续自行实现。未使用该
对象时，公开层仍只提供局部、显式的事件入口无状态辅助（B-749）。

## 1.1 Itemized 控件行为与几何（B-815/B-817/B-820）

- `behavior_desc.item_rects` 与 `a11y_control_desc.item_rects` 都有
  `item_count` 个矩形，使用与 `bounds` **相同的绝对/surface 坐标空间**，不是
  相对 `bounds.x/y` 的偏移。巽为风从 SolvedNode 子项 box 直接提供这些矩形。
- 命中优先级：真实 `item_rects`；宿主显式 `item_index`；只有显式
  `LIBLIUI_UI_BEHAVIOR_GEOMETRY_EQUAL_WIDTH` /
  `LIBLIUI_UI_A11Y_CONTROL_GEOMETRY_EQUAL_WIDTH` 才允许默认等分。单项可直接
  使用 bounds。多项缺几何时，behavior 不猜测选择，a11y 生成返回
  `INVALID_ARGUMENT`；键盘导航不依赖指针几何。
- 巽为风 select/tabs/segmented 的 `item_count=0` 表示自动使用直接非 exempt
  子项数，非零必须精确一致。B-820 起 itemized 绑定禁止 `layout_exempt` 子项，
  parse/solve/patch 返回 `interaction_invalid`；指示条和装饰应移到控件外或
  overlay，不能混作可选 item。
- 虚拟化只输出可见 SolvedNode，但父节点保留 `source_child_count`，可见子项
  保留 `source_index`。`reduce_item_interaction` 和 a11y selected 使用原始索引，
  不把压缩数组下标当作 item id，也不为 offscreen 项伪造节点。
- Enter/KP Enter/Space/Escape 的 auto-repeat 被忽略；方向键/Home/End/Page
  保留，因此 slider 连续调整及 tabs/select/segmented 导航可重复。宿主持有
  BehaviorState 和 checked/open/selected/value，reducer 不创建控件树。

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
  B-749 补充：应用/UI 可选用公开 header-only `InteractionContext` 托管这些
  交互法；状态所有权不变，World 仍只保存快照并路由动作；
- **无障碍**：继续以公共节点/动作/Value/Text 请求快照和可选 World 投影为
  公开边界；内部即时模式 UI 的 AT-SPI 实现不进入公开实验性 ABI；
- **v0.1 ABI 状态**：当时完成了完整 ABI/API 兼容性审计和事件分发增量审计，
  并据此作出过冻结结论；作者于 2026-12-20 明确推翻该冻结决策并认定为错误。
  当前公开边界为实验性，采用 ABI 方法论，不设冻结目标。

## 3. 应用层目前负责什么

使用公开 UI 绘制原语或可选交互控制器时，应用仍需负责：

- 产品语义与控件值（checked/selected/disabled/value/text 等）、绘制与布局；
- 选择使用 `InteractionContext` 时的初始焦点、programmatic focus、scope 的
  打开/关闭、默认/取消动作 id，以及把哪些 key event 交给该对象解释；不选择
  它时，命中测试、焦点管理、键盘遍历、默认动作和取消由应用自己实现；
- 文本输入/IME、滚动/滚轮、触摸、数位板、拖放等未被 `InteractionContext`
  覆盖的输入；
- 应用级无障碍节点和 AT-SPI/屏幕阅读器投影；需要把交互状态同步进 World 时
  由应用负责投影；
- 把应用语义状态同步进可选 World，并处理 World 发回的动作/命令/输入。

组件级控制器（例如 TextEdit 的 text-input、DocumentFlow 的 pointer
selection、FilePicker 的 pointer/key/text-input）和 `InteractionContext`
只处理被明确交给它的事件，不会自行取得全局焦点或改变其他控件状态；它们
由调用方持有。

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
    撤销重做等特殊键映射，这些键和指针事件报告未处理。需要完整键位时改用
    下面的调用方驱动助手；
  - `libliui_ui_text_edit_key`（C++：`TextEdit::handle_key`）是可选的键位
    映射助手：把调用方明确转发的 `KeyEvent` 映射为方向/Home/End（逻辑行，
    Ctrl 按词或文档边界）、Backspace/Delete（Ctrl 删词）、Ctrl+A、撤销/重做、
    Enter（多行换行/单行 SUBMIT）、Escape（CANCEL）、可打印文本插入，以及
    Ctrl+C/X/V 的 COPY/CUT/PASTE 请求；不取焦点、不路由事件、不请求重绘，
    COPY/CUT 保留选区，剪贴板由调用方处理。它不处理 IME preedit/commit，
    文本输入仍由 `apply_text_input` 按 text-input-v3 的 done 批次顺序应用
    （删除长度按字节、覆盖选区，再 commit，最后 preedit）；preedit 的
    cursor_end 与 preedit hints 会保留并通过 `get_preedit_range`/
    `get_preedit_hints`/C++ `preedit_cursor_end`/`preedit_hints` 暴露
    （B-756），不改变文本几何；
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

## 4.1 可选交互法层（InteractionContext，B-749）

`include/libliui/ui/interaction.hpp` 提供 C++26 header-only 的
`ui::InteractionContext`（无新 C ABI 符号、无新共享库）：

- 每帧 `begin_frame({pointer_events, key_events})` → 按由前到后的顺序为每个
  目标 `interact(id, rect, flags, scope)` → `end_frame()`；`interact` 返回
  `InteractionState`（hovered/pressed/held/released/clicked/double_clicked/
  right_clicked/dragged/focused/focus_visible/click_count/mods/press/drag
  坐标）；
- Id 由调用方给出，必须非零且同帧唯一；`focusable` 目标进入焦点链，
  `activatable` 允许 Enter/Space，`disabled` 完全忽略交互；
- 指针按调用顺序仲裁：先调用的目标优先；通常浮层先于内容、子控件先于父容器；
  焦点顺序按同一注册顺序；
- 键盘法：Tab/Shift+Tab 遍历；Enter 激活焦点目标的 activatable 或回退到
  `set_default_action`；Space 只激活焦点目标；Escape 激活
  `set_cancel_action`；带 Ctrl/Alt/Super 的键忽略；只处理传入 `key_events`
  的按键，文本编辑需要的按键由应用过滤；文本输入/IME 不在此层；
- `open_scope(id, flags, parent)` / `close_scope(id)` 声明模态、浮层或
  roving 组；`focus_trap` 限制焦点与键盘激活并在关闭时恢复打开前焦点；
  `block_pointer` 使下层目标对指针失效；`roving` 使组成为单一 Tab 停靠点并
  支持方向/Home/End；活动子 scope 存在时父 scope 不能关闭；
- `request_focus` / `request_activate` 供程序化/无障碍路径使用；
  `focus()`/`focus_visible()` 可读；`scope_open()` 可查；
- 不绘制、不测量、不布局、不拥有控件值、无全局状态、不依赖 World/LAP。
  需要时可把 `InteractionState` 和 Id 经现有投影发布到 World/AT-SPI；
- ABI：header-only C++26，新增公开头但无新 C 符号；C ABI 封装另行决定。
  实现见 [`interaction.hpp`](../include/libliui/ui/interaction.hpp)，测试为
  `ui.interaction`，最小示例在
  [`examples/ui-interaction/main.cpp`](../examples/ui-interaction/main.cpp)。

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
- [x] 版本承诺发布前的用户确认、最终公共契约相容性评审和兼容说明（**仅当未来作者
  另行宣布版本承诺时**才适用；当前实验期不承诺旧二进制兼容）。

结论：原审计方法与证据保留；**作者已放弃 ABI 冻结目标**，当前公开边界是
实验性设计口径，以本文件和 `include/libliui/*/*.h` 为准。当前不设冻结
时点；变化必须同步公共头、快照、索引、契约、示例、测试与变更说明（破坏性变更升
`libliui_ui` 的 `SOVERSION`）。公开
`ui::InteractionContext`（B-749）是可选公开交互法，不是内部 `Ui` 状态机；
内部 UI/A11y 实现、未公开事件分发细节和未交付的 World 投影能力仍不属于
公开接口。
