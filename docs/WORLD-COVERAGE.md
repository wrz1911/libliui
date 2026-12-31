# World 投影覆盖清单

> 状态：参考应用清单（2026-12-19，原则 v0.2 / B-550）。
> 语义来源：[`WORLD-COVERAGE.json`](WORLD-COVERAGE.json)；静态检查：
> `python3 scripts/check-world-coverage.py`。这不是运行时证明，也不自动发现
> 应用没有声明的对象。

## 覆盖的定义

“进入 World”表示：

1. 应用创建了 `libliui_agency_host` / `libliui_agency_world`；
2. UI 或 Canvas 的状态通过投影模块、或应用手工 `world_set_node` 同步；
3. 对象的 action、应用的 command、输入 handler 至少有一个已注册路径；
4. 对 Agent 可见的对象都经过同一 `World` 快照，而不是另一棵 Agent 专用树。

**不在覆盖内**：应用没有投影的内部状态、未声明的 Canvas 对象、未被声明的
原始像素、未注册的 render provider。World 不会读心，`observe` 不能读到
这些内容。

## 参考应用

### Notepad

- 来源：`examples/notepad/main.cpp`
- 对象：UI accessibility 节点树（窗口、编辑器、按钮、菜单、对话框等）通过
  `AutoProjection` 自动进入 World：`Ui::end()` 触发观察者，由
  `libliui_ui_agency_sync` 同步；应用不再手工逐帧调用同步；不是像素级 World
  对象。
- 动作：UI projection 提供的 `invoke`、`toggle`、`set_value`、
  `set_text_selection`、`scroll`、`set_text`，按节点声明的 action 暴露。
- 命令：`document.new`、`document.save`。
- 输入：`libliui_agency_world_set_input_handler` 接收 Agent 输入并走应用
  输入路径；Agency host / AT-SPI 与 UI 共享 World tick。
- 时间：frame 时钟使用 `libliui_agency_world_time`。
- render：通过共享 provider 注册 `render.snapshot`；支持按请求选择
  `bgra8`/可选 `png` 与 `inline`/`artifact`，PNG 编码和 blob 存储按需发生。
- 测试：`ui_agency.notepad`、`ui_agency.notepad_atspi`。

### UI preview

- 来源：`examples/ui-preview/main.cpp`
- 对象：UI accessibility 节点树，经 `AutoProjection` 在每帧 `Ui::end()`
  自动同步。
- 动作：同上。
- 命令：无。
- 输入：World input handler → 应用 UI。
- 时间：World time 作为 frame 时钟。
- render：通过共享 provider 注册 `render.snapshot`；按需 PNG/artifact。
- 测试：`ui_agency.preview`、`ui_agency.preview_atspi`。

### Qimen 原生切片（可选构建）

- 来源：`examples/qimen/main.cpp`
- 对象：UI accessibility 节点树，经 UI projection。
- 动作：同上；另有应用自身声明的高亮/菜单等 UI 状态。
- 命令：`time.shift`、`history.save`。
- 输入：World input handler；应用动画/菜单时间使用 `qimen_now()`，
  Agency 存在时取 World time。
- render：通过共享 provider 注册 `render.snapshot`；按需 PNG/artifact。
- 测试：`qimen.agency`、`qimen.atspi`（需启用 Qimen 构建）。

### Canvas public acceptance

- 来源：`examples/canvas-acceptance/main.cpp`
- 对象：Canvas 状态/对象通过 `libliui_canvas_agency_sync` /
  `libliui_canvas_agency_set_objects` 发布；当前场景显式声明
  `acceptance:object:blur` slider。未声明的 Path/绘制对象不进入 World。
- 动作：声明的 canvas object action，测试覆盖 `set_value`。
- 命令：无。
- 输入：注册了最小 World input handler，支持把 `input.inject` 的 pointer
  press 映射为 blur slider 值；它是公开 Canvas/World 验收程序，不宣称
  完整的人机输入状态机。
- 时间：没有把 Canvas 场景动画接到 World time。
- render：通过共享 provider 注册 `render.snapshot`；按需 PNG/artifact；
  场景自身的像素验收仍用公开窗口捕获。
- 测试：`acceptance.canvas_public`、`acceptance.canvas_agency`、
  `acceptance.canvas_atspi`。

### 景（Jing）

- 来源：`examples/jing/app_world_projection.cpp`（`sync_world` 节点/命令/host/
  input/render 接线）、`examples/jing/app_window_core.cpp`（World time）与
  `examples/jing/main.cpp`（事件循环）；静态检查清单的 `sources` 字段覆盖这三处。
- 对象：手工构建的 World 节点树，包括 `jing.window` 及按钮、标签页、
  会话列表、搜索、审批、状态等交互节点；不是完整视觉树。
- 动作：窗口 `hide_to_tray`/`restore_from_tray`，按钮 `invoke`，以及应用
  为交互节点声明的动作；经 World action handler 回到应用 UI。
- 命令：`wish.*`、`approval.*`、`permission.set`、`model.set`、`session.*`、
  `artifact.read`、`desktop.windows`、`desktop.activate_window`；
  完整清单以 `WORLD-COVERAGE.json` 为准。
- 输入：World input handler；桌面输入另通过 `observe.desktop`/
  `input.desktop` 并行来源，不把它伪装成 World 节点。
- 时间：滚动动画在 World 存在时使用 `libliui_agency_world_time`，无 Agency
  时回退到 steady clock；grant 现含 `time`，`time.control` 的暂停/步进会
  冻结或推进该动画。其他后台线程的调度/超时仍使用墙钟，不属于可暂停的 UI
  时间。
- render：通过共享 provider 注册 `render.snapshot`；支持 BGRA8 原始帧与
  PNG 编码输出（`scripts/lap capture` 可直接保存 PNG，见 `test_jing_agency.py`
  与 `test_jing_contract.py`）。外部 Agent 可见的桌面帧仍走
  `observe.desktop`/artifact。
- 测试：`jing.agency`、`jing.agency_remote`、`jing.atspi`；运行时覆盖见
  `world.runtime_coverage`。

### Agency window render example

- 来源：`examples/agency-window-render/main.cpp`
- 对象：只做窗口帧 provider；没有 UI/World 语义树或命令。
- 动作/输入：无。
- render：注册 `libliui_agency_world_set_render_handler`，验证
  `render.snapshot` 的公开帧通道。
- 测试：`acceptance.agency_render`。

## 已知覆盖缺口

- **render.snapshot**：Notepad、UI preview、Qimen、Canvas acceptance、Jing
  都通过共享 provider 提供按需 `render.snapshot`；大帧走
  `artifact` + `blob.read` 分段读取，或请求可选 PNG。按需 provider 在
  首次缓存前返回可重试的就绪错误，并刷新下一帧。
- **PNG 可选性**：PNG 编码要求参考应用在 `LIBLIUI_BUILD_IMAGE=ON` 时链接
  `libliui_image`；未启用时 `format:"png"` 返回错误，不静默伪造 PNG。
  景已接入 PNG-only 路径，不扩展其他格式（B-771）。
- **运行时验收**：`world.runtime_coverage` 启动真实参考应用，按本清单的
  `runtime` 字段校验 capabilities、commands、必需节点/动作、input、
  time.control、render artifact 与 blob.read；静态 marker 检查不能替代它。
- **时间**：Notepad/UI preview/Qimen/Jing 的 UI 计时已接入 World time；
  Canvas acceptance 仍未接入。Jing 的后台线程调度/超时仍使用墙钟，不能
  声称 `time.control` 会暂停所有后台工作。
- **自动投影范围**：`AutoProjection` 覆盖 `Ui` 的无障碍节点树；应用自定义
  World 节点（Qimen、Jing）和 Canvas 语义对象仍需应用声明/同步，因为它们的
  语义不能从绘制调用自动推断。
- **Canvas 对象**：Canvas 对象进入 World 依赖应用显式声明；不是所有绘制
  对象自动成为语义对象。
- **输入**：Canvas acceptance 现在有最小 World input handler（pointer 映射到
  blur）；它只用于契约验收，不宣称完整人机输入。
- **Jing 节点**：Jing 手工维护 World 节点，节点集合是 App 声明，不代表
  所有内部状态；节点与 UI 的同步由应用负责。
- **静态检查边界**：`check-world-coverage.py` 验证上述源文件中的接线
  marker、命令名和测试名；它不启动应用，也不能证明运行时快照内容。

## 维护规则

- 修改参考应用的投影入口、命令、输入、render provider 或测试名时，同步
  更新本文件和 `WORLD-COVERAGE.json`；
- 运行 `python3 scripts/check-world-coverage.py`；CI 的 docs 阶段也会执行；
- 新增参考应用必须至少列出：对象来源、动作、命令、输入、时间、render、
  测试，以及未覆盖项；
- 不要为了“看起来完整”把未投影的内部状态写进清单；它必须先从所有者
  进入 World。
