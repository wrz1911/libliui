# libliui 项目记忆

## 目标与硬约束

- GitHub 远端为 `wrz1911/libliui`（`origin`，分支 `main`）。用户授权
  **每轮完成后直接提交并推送**，无需再询问；提交前仍必须构建、测试、更新相关
  文档并保证不是半成品。
- **2026-12-17 新总纲（用户确认）**：`libliui`（离为火）定位为 Vulkan 原生
  图像与交互框架，不是 Qt/GTK 式预设控件库。World 为本体，Canvas（像）与
  Agency（义，Agent+无障碍同一协议）为两扇同级门，Time 为脉，用户授权为礼。
  权威文档：`README.md`、`docs/PRINCIPLES.md`、`docs/AGENCY-PROTOCOL.md`、
  `docs/CANVAS-CONTRACT.md`。**2026-12-17 用户澄清**：现有
  `libliui_core`/`libliui_ui` 与默认控件不抛弃，原地改造成 World/Canvas/
  Agency 语义；现有 UI、Notepad、奇门、预览是新理念的首批真实应用与验收载体，
  仍不是唯一设计中心。新内核通过旧层改造和增量模块形成，不是并行替换的另
  一套产品。先写规范，再实现；通用能力先进入内核，再回到真实应用验证。
  UI 既有清单和长期目标见 `docs/IMPLEMENTATION-STATUS.md` 与
  `docs/LONG-TERM-GOALS.md`。
- `libliui`（离为火）是独立通用 GUI 库；现有实现以 `libliui_core` /
  `libliui_ui` 两层存在，依赖只能从 UI 指向 core（当前结构，持续原地改造；
  新语义以 `PRINCIPLES.md` 为准）。
- 当前只做 Linux；Linux 完成后才处理 Windows。Windows 仅定义最低支持：
  Windows 11 26H2、Windows SDK 26H2、Clang + libstdc++。
- Linux：仅滚动发行版，当前验收基线 Arch Linux rolling；Wayland only，无 X11；
  systemd 262+（`sd-event` / `sd-bus`）；Vulkan 最低 1.3；不引入 Qt/GTK/SDL/
  GLFW/GLib/ImGui 或旧渲染回退。
- 编译基线：Clang 23+、C++26、libstdc++、x86-64-v3；公共 ABI 边界是稳定
  C ABI，C++26 封装是主要调用方式。细节以 `docs/DECISIONS.md`、
  `docs/ABI-POLICY.md`、`docs/PLATFORMS.md` 为准。
- 内置主题只有 Light=Paper、Dark=Obsidian。
- 许可证 MIT。Lyren（huxint，MIT）是架构参考和部分源码来源；已按固定提交导入
  的代码及其修改记录在 `src/core/detail/LYREN-EXTRACT.md`。之后再导入代码必须
  同时更新 `NOTICE.md`、`docs/PROVENANCE.md`，并保留版权/许可证。
- 开发方式是**事件驱动、需求型**：保留可扩展基础，按真实 issue/PR 和奇门 App
  的缺口增量开发；进入 core/ui 的功能必须通用化。见 `docs/DEVELOPMENT.md`。

## 2026-12-17 方向澄清：旧核心原地改造

- 用户明确：旧 `libliui_core`/`libliui_ui` 不用抛弃，原地改造；之前实现的
  UI（控件、Notepad、奇门、预览）是新设计理念的实际应用和验收载体，不是
  被绕开的旧物。新模块是同一工程的增量，不是与现有核心并行的另一套产品。
- 记录到 `README.md`、`docs/PRINCIPLES.md`、`docs/ARCHITECTURE.md`、
  `docs/MODULES.md`、`docs/README.md`、`docs/IMPLEMENTATION-STATUS.md`、
  `docs/LONG-TERM-GOALS.md`、`docs/CANVAS-CONTRACT.md` 与决策 A-28。
- 后续改造优先级：旧 Canvas 绘制路径接入新状态/对象；现有 UI 控件改用 Canvas
  Core；现有无障碍/语义树与新 Agency World 合流；Notepad/奇门作为持续验收
  应用，而不是设计中轴。

## 2026-12-17 Material 自定义顶点 shader 调研（Round 50）

- 来源：Vulkan 规范三角形条带图元定义 <https://registry.khronos.org/vulkan/specs/latest-ratified/pdf/vkspec.pdf#212>；
  全屏 quad/三角用 gl_VertexIndex 生成、无顶点缓冲的常见做法参考
  <https://docs.rs/crate/rafx-plugins/0.0.14/source/glsl/postprocess.vert#1>。
- 结论：现有材质 pass 用 4 顶点 triangle strip 且无顶点缓冲；自定义顶点 shader
  可继续从 gl_VertexIndex 派生位置/uv，不需要引入 vertex buffer；为让自定义
  顶点能使用材质参数，filter push constant range 必须包含 vertex 阶段且
  vkCmdPushConstants 同时指定 VERTEX|FRAGMENT。
- 对本项目：新增 create_with_vertex；默认仍用内置固定顶点；测试用 mirror
  vertex + sample fragment 证明自定义顶点确实经管线执行。

## 2026-12-17 Layer blend 调研（Round 57）

- 来源：Vulkan 规范 blend state/混合系数 <https://docs.vulkan.org/spec/latest/chapters/framebuffer.html#4>；
  Vulkan 管线状态讲解 <https://www.volcengine.com/article/1500526#1>。
- 结论：混合因子/操作不同即需要不同管线；一次 draw 内切换 blend 需按图元顺序分成连续批次切换 pipeline；预乘 source-over 使用 ONE/ONE_MINUS_SRC_ALPHA，multiply/screen 使用对应颜色因子、alpha 仍按 source-over。
- 对本项目：Layer composite prim 用 Prim flags 编码 blend；Renderer 按连续段绑定 normal/additive/multiply/screen pipeline，保持原图元顺序。

## 2026-12-17 Canvas 验收接入外部 Agent（Round 64）

- `examples/canvas-acceptance` 新增 `--agency SOCKET`：创建 World，节点
  `acceptance.paint_blur`（slider 0..16，set_value），action handler 更新
  Paint blur 半径并调用 `Window::capture_next`；安装 `Application::post` 驱动的
  server_poll 线程；非 agency 模式仍自动捕获。
- 新增 `tests/core/test_canvas_acceptance_agency.py` + CTest
  `acceptance.canvas_agency`：外部 Agent hello/observe/act，设置 12，程序 exit 0
  并输出 1350×780 PPM；无 Wayland 时 SKIP。
- 文档 AGENT-ACCEPTANCE / AGENCY-PROTOCOL / Canvas contract / 实现状态、
  决策 B-380；dev 全量 57/57（新增 acceptance.canvas_agency）。
- 未做：任意场景由 Agent 生成/控制；GPU stencil、旧 Canvas 状态变换、设备丢失
  重建。

## 2026-12-17 公开契约验收扩展（Round 63）

- `examples/canvas-acceptance` 增加 Paint additive、Paint blur、Layer
  additive、Path clip 区域；窗口改为 900×520 逻辑像素；新增按捕获缩放换算的
  像素断言（additive 品红、blur 蓝色核心、layer additive 青色、clip 内外红/绿）。
- 运行环境捕获 1350×780（HiDPI 1.5x），验收通过；继续只包含公开头文件。
- 文档 AGENT-ACCEPTANCE / Canvas contract / 实现状态、决策 B-379；CTest
  `acceptance.canvas_public` 已在 Wayland 手工验证；dev 全量 56/56。
- 未做：外部 Agent 自主生成/控制该场景（仍是固定 fixture）；GPU stencil、
  旧 Canvas 状态变换、Material Paint 的验收覆盖。

## 2026-12-19 Qimen World 命令（新目标 Round 25）

- 奇门注册并设置 `time.shift`/`history.save` command result handler：time.shift
  解析整数 hours、清理 xinpan 编辑、shift_time + rebuild，结果返回时间字段；
  history.save 调用现有 save_history_entry 并返回条目数；grant 加 COMMAND。
- Qimen 真实 Agent 验收：describe 可见两命令；command time.shift hours=1 返回
  hour=1；capabilities 为 observe/act/input/command/time。
- 文档、决策 B-405；dev 61/61，Qimen 3/3，真实 Agent 验收通过。
- 未做：Qimen 文本选区/滚动；World 唯一真源；设备丢失重建。

## 2026-12-19 Qimen 接入 World Time（新目标 Round 24）

- Qimen 增加 frame_world 与 qimen_now()：AnimatedFloat、菜单高亮、动画起始
  在 Agency 存在时读取 World time；Agency pump 每 16ms 以真实耗时推进 World；
  grant 增加 TIME；无 server/AT-SPI 时 qimen_now 仍回退 steady clock。
- Qimen Agent 验收 capabilities 变为 observe/act/input/time；新增 pause、
  150ms 稳定性、step 250ms、resume 后继续增长的断言。
- 文档、决策 B-404；dev 61/61，Qimen 3/3，真实 Agent 时间控制验收通过。
- 未做：Qimen 文本选区/滚动；World 唯一真源；设备丢失重建。

## 2026-12-19 Canvas AT-SPI 写回（新目标 Round 23）

- `acceptance.canvas_atspi` 扩展：AT Value 写 12 -> World 的 set_value ->
  宿主 apply_blur 更新 numeric/自定义节点 -> 触发 capture；watchdog 改为
  捕获即停；无动作仍按 quit-after 结束观察模式。
- 新验收断言写回成功、应用在 4s 内因捕获退出、stdout 标明 action applied and
  captured；保留读取 min/max/current 的断言。
- 文档、决策 B-403；dev 61/61，Qimen 3/3，真实 AT-SPI 写回验收通过。
- 未做：Canvas 其他 action 经 AT 写回；World 唯一真源；设备丢失重建。

## 2026-12-19 Canvas AT-SPI 门（新目标 Round 22）

- Canvas 公开验收增加 `--atspi`/`--quit-after-ms` 观察模式；验收内部创建
  World、CanvasAgency 与 AT-SPI adapter，poll 线程经 application.post 做
  atspi sync/process；无 bus 时打印 unavailable。
- 新增真实 AT-SPI 测试：按应用名找到 “Blur sample” slider，读取 role、
  min=0/max=16/current=6；CTest `acceptance.canvas_atspi`。
- 文档、决策 B-402；dev 61/61，Qimen 3/3，真实 AT-SPI 验收通过。
- 未做：AT-SPI 对 Canvas 对象 action 的写回验收；World 唯一真源；设备丢失重建。

## 2026-12-19 Qimen focus 与 UI 节点过滤（新目标 Round 21）

- UI bridge desc 追加可选 focus_filter；在 FOCUS_ACTIONS 下可按 ui id/role 裁定
  focus 声明，旧调用方无字段时保持原行为。奇门启用 FOCUS_ACTIONS + filter，
  只对 toolbar/时间/宫位/分栏/历史行声明 focus，编辑器按钮不声明；focus action
  映射到现有自定义焦点状态，不触发激活。
- 真实 Agent 验收：年字段 focus 后 World focused=true，year actions 为
  ["focus","set_text"]，slider actions 为 ["focus","set_value"]。
- 文档、决策 B-401、UI Agency ABI 头快照已更新；dev 60/60，Qimen 3/3，真实
  Agent focus 验收通过。
- 未做：奇门文本选区/滚动真实实现；Qimen 编辑器 focus；World 唯一真源。

## 2026-12-19 UI 文本动作与 preview 输入（新目标 Round 20）

- UI bridge 新增 `LIBLIUI_UI_AGENCY_DESC_NO_TEXT_SELECTION_SCROLL`：文本角色保留
  set_text，未设置 flag 时行为不变；奇门启用，year 节点 actions 变为 ["set_text"]。
- UI preview text_input 回调将 commit/preedit/delete 写入 FrameInput，input
  handler 支持 text/ime，render_frame 末尾 consumed；真实 Agent focus + inject
  " typed" 后 value 读回。
- 文档、决策 B-400、UI Agency ABI 头快照已更新；dev 60/60，Qimen 3/3，UI
  preview/Qimen 手工验收通过。
- 未做：奇门 focus 与选区真实实现；输入 API 结果；设备丢失重建。

## 2026-12-17 Server 运行期授权钩子（新目标 Round 19）

- `libliui_agency_server_desc` 追加 `authorize`/`authorize_userdata`；accept 在
  SO_PEERCRED、容量检查后、创建 Session 前调用授权回调，传 peer uid/pid 和
  请求 grant（开发期全权路径为 NULL）；仅 OK 放行，拒绝立即关闭连接。
- 夹具按 `LIBLIUI_AUTHORIZE` 允许/拒绝；新增真实 socket 测试验证拒绝无 hello
  响应、允许正常 hello；CTest 新增 agency.authorize。
- 文档、决策 B-399、Agency ABI 头快照已更新；dev 60/60，Qimen 3/3，真实
  socket 授权测试通过。
- 未做：授权粒度到 capability/hello；授权 UI；设备丢失重建。

## 2026-12-17 handler JSON 结果（新目标 Round 18）

- 新增 action/command result handler（`char **out_result_json`），与普通
  route 共用顺序与 token；结果必须为 JSON object，NULL 为空对象，UNSUPPORTED
  继续路由；C ABI 测试通过协议验证 `result:{"routed":"action"}` /
  `{"saved":true}`。
- Notepad document.* 改走 command result handler，返回 path/document/saved/
  status；真实 Agent 验收断言 document.new 的结果。
- 文档、决策 B-398、Agency ABI 快照已更新；dev 59/59，Qimen 3/3，Notepad 手工验收通过。
- 未做：input handler 结果；handler 结果类型约束/错误细分；World 唯一真源。

## 2026-12-17 World 多 handler 路由（新目标 Round 17）

- Agency World 的 action/command/input 新增 add/remove handler（token），
  新 handler 先于旧 set_*_handler；UNSUPPORTED 表示继续，首个 OK 生效，其他
  错误直接返回。分发器在 C ABI wrapper 层组合，不改变内部 World 语义。
- C ABI 测试覆盖：两个 action/command/input route 的第一个 decline、第二个
  accept；移除 accept 后旧 handler 回退；token 移除。
- 文档、决策 B-397、Agency ABI 快照已更新；dev 59/59，Qimen 3/3。
- 未做：handler 返回结果 JSON；按节点/命令前缀自动路由；World 唯一真源。

## 2026-12-17 Path/Image 进入 Canvas 对象模型（新目标 Round 16）

- CanvasAgency 对象新增 `path`/`image` 载体，text/layer/path/image 最多一个；
  Path 自动用精确路径 bounds 发布 role=path，Image 用显式放置 bounds 或内在
  尺寸发布 role=image 与宽高 JSON。
- 离屏测试建 opened path (0,0)-(10,20) 与 4x8 Image：World 节点 role/name/
  bounds（变换后）和 Image 宽高 value 均匹配。
- 文档、决策 B-396、CanvasAgency ABI 头快照；dev 59/59，Qimen 3/3。
- 未做：World 唯一真源；设备丢失重建；GPU stencil。

## 2026-12-17 Layer 进入 Canvas 对象模型（新目标 Round 15）

- Core 新增 `libliui_core_layer_get_state`（bounds/alpha/blur/blend/flags）；
  CanvasAgency 对象新增 `layer` 字段，与 `text` 互斥；sync 自动发布
  role=layer、变换后 bounds，以及 alpha/blur/blend/flags 的 value JSON。
- 离屏测试创建真实 Layer（alpha 0.75 / blur 1.5 / ADD），绑定对象后检查节点
  role/name/bounds；Layer 销毁前清理对象。
- 文档、决策 B-395；Core/CanvasAgency ABI 快照已更新；dev 59/59，Qimen 3/3。
- 未做：Image/Path 内建对象；World 唯一真源；设备丢失重建。

## 2026-12-17 Canvas 对象 action 真实闭环（新目标 Round 14）

- `canvas-acceptance` 的 `acceptance:object:blur` 升级为 slider 语义对象，
  声明 numeric 0..16 与 `set_value` action；宿主 action handler 先调用
  `libliui_canvas_agency_dispatch_action_args`，回调经 `apply_blur` 更新对象
  numeric、原自定义节点、触发捕获。
- 外部 Agent 验收改为对对象节点执行 `set_value`，并断言 role/action/numeric/
  bounds；PPM 捕获成功。既有 `acceptance.paint_blur` 节点保留。
- 文档、决策 B-394；dev 59/59，Canvas 验收外部 Agent 手工通过。
- 未做：World 作为 Canvas/UI 唯一真源；设备丢失重建；GPU stencil。

## 2026-12-17 text/ime 输入注入（新目标 Round 13）

- 公共 `libliui_core_window_inject_text_input` 与内部 wl Window
  `inject_text_input` 增加，调用已有 text_input 回调。
- Notepad/Qimen input handler 支持 `text` / `ime` 事件：commit、preedit、
  preedit_cursor、delete_before/after；Notepad 真实 Agent 先 focus 编辑器，
  注入 `Agent typed` 后由 World value 读回一致（UI preview 的 text_input 回调
  仍为空实现）。
- 文档、决策 B-393、Core ABI 快照更新；dev 59/59，Qimen 3/3，Notepad 手工验收通过。
- 未做：touch 注入、指针 mods、IME 组合的完整回放；设备丢失重建。

## 2026-12-17 输入注入接通旧窗口（新目标 Round 12）

- Core 公共 Window 新增 `libliui_core_window_inject_pointer/key`；内部
  `libliui::wl::Window` 增加 `inject_pointer/key` 调用既有回调。
- Notepad/UI preview 实现 World input handler：解析 pointer/key v0 JSON，
  pointer 坐标补窗口 margin 后注入内部 wl Window；Qimen 用公共 Window 注入。
  三者 grant 加 INPUT capability；Notepad 键注入 Ctrl+N 清空文本、UI preview
  指针点击 slider 改值、Qimen 'h' 打开历史面板均通过真实 Agent 验收。
- 文档、决策 B-392、Core ABI 快照更新；dev 59/59，Qimen 3/3，Notepad/UI
  preview/Qimen 手工验收通过。
- 未做：text/ime/touch 输入类型；pointer mods/click_count；命令结果 JSON；
  设备丢失重建。

## 2026-12-17 Notepad World 命令（新目标 Round 11）

- Notepad runtime 保存 state/save/new_document，World 注册 `document.new` /
  `document.save` 命令并设置 command handler；grant 增加 COMMAND。
- 真实 Agent 验收：`describe` 可见两命令；`command document.new` 清空编辑器并由
  World text_area value 读回；UI preview 不授予 command（无命令）。
- 文档、决策 B-391；dev 59/59，Qimen 3/3，Notepad 真实 Agent 验收通过。
- 未做：更多应用命令、命令参数/结果 JSON、输入注入；设备丢失重建。

## 2026-12-17 奇门 set_text 写回（新目标 Round 10）

- Qimen action handler 增加 set_text：130..134 时间字段解析整数、范围校验后经
  activate_a11y_value 重排；604 历史备注 / 605 命理姓名直接写 buffer；其他
  text role 返回 unsupported。选区/滚动仍未接入。
- 验证：`qimen.agency` 外部 Agent 将“年”字段 set_text 为 2031，World 节点
  value 读回一致；原有滑块/AT-SPI 验收保持；dev 与 Qimen 回归待确认。
- 文档、决策 B-390。
- 未做：奇门 focus/选区/滚动；World 作为 UI 真源；设备丢失重建。

## 2026-12-17 World Time 接入真实 UI（新目标 Round 9）

- Agency 新增 `libliui_agency_world_is_paused` / `world_rate`；Notepad 与 UI
  preview 引入 `frame_world`，Ui 时间源改为 World time（无 World 时退回墙钟）；
  16ms poll 用 `world_advance` 推进时间，并在 pause/time 变化后 schedule_render；
  Agent grant 增加 `TIME` 能力。
- 测试：UI preview Agent 调用 time.control pause，World time 冻结；step 250ms
  精确推进；resume 后时间继续增长；Notepad/UI preview 的 hello capabilities
  更新为 `observe/act/time`；既有 UI/Canvas/Agency 测试保持。
- 文档、决策 B-389；dev/Agency ABI 快照更新；dev 59/59，Qimen 3/3。
- 未做：World 作为 UI 唯一真源；Qimen 时间接入；replay；设备丢失重建。

## 2026-12-17 UI focus 进入 World（新目标 Round 8）

- `libliui_ui_agency_desc` 末尾追加 `flags`；新增
  `LIBLIUI_UI_AGENCY_DESC_FOCUS_ACTIONS`。bridge 仅在宿主 opt-in 且节点
  focusable（排除 window）时在 actions 前追加 `focus`。
- Notepad / UI preview 打开该 flag，action handler 的 `focus` 路由
  `Ui::focus_id`；Qimen 未 opt-in（其 focus 是自定义状态机）。
- 测试：真实 UI preview Agent 对 slider 执行 focus，World state.focused 变为
  true；既有 set_value/set_text/set_text_selection 流程保持；ABI 头文件快照更新。
- 文档、决策 B-388；dev 59/59，Qimen 三项 3/3，Notepad/UI preview 手工通过。
- 未做：Qimen 自定义 focus 映射；World 作为 UI 唯一真源；时步进/回放。

## 2026-12-17 旧 UI 文本写回（新目标 Round 7）

- Ui 内部新增 `request_text(Id, string_view)` 队列；`begin` 把请求锁进本帧，
  `text_box`/`text_area` 通过 `TextEdit` 整段替换文本并把 caret 移到末尾
  （单行控制把 tab/newline 转空格）；禁用控件忽略请求。
- `libliui_ui_agency` 文本角色 actions 增加 `set_text`；args 约定
  `{"text": string}`；Notepad/UI preview action handler 解析并调用
  `Ui::request_text`。Qimen 的文本动作仍未接入，返回 unsupported。
- 测试：CTest `ui_agency.c_abi` 覆盖新 action/args 路由；真实 Notepad 与
  UI preview 外部 Agent 测试把 text_area 整段替换为 "Agent text" 并通过
  World 节点 value 读回；既有 set_value/set_text_selection 保持。
- 文档、决策 B-387；dev 59/59、Notepad/UI preview 手工验收通过。
- 未做：Qimen 文本编辑；World 作为 UI 私有状态唯一真源；Agency 文本编辑
  IME/撤销语义。

## 2026-12-17 Text 对象进入 World 语义（新目标 Round 6）

- Core Text 新增 `libliui_core_text_get_utf8`（借用文本，生命周期随对象）与
  C++ `Text::utf8()`；`core.text_object` 覆盖内容读取。
- `libliui_canvas_agency_object` 末尾增加 `const libliui_core_text *text`：sync
  测量布局、以 bounds.x/y 为绘制原点写回测量后的 AABB、自动提取 UTF-8 value、
  默认 role=text，并发布 text 状态；Text 对象须在发布期间存活。
- 测试：离屏测试声明普通 button 对象与 Text 对象，断言 Text 节点
  role/value/bounds/text 状态；现有 box bounds/action 测试保持。ABI 快照更新。
- 文档、决策 B-386；dev 全量 59/59，ABI 快照更新。
- 未做：Text 的 set_text_selection/scroll 真实回写；Path/Layer 内建身份；
  旧 UI World 真源；设备丢失重建。

## 2026-12-17 Canvas 验收接入 Canvas Agency（新目标 Round 5）

- `examples/canvas-acceptance --agency` 增加 `libliui_canvas_agency` 桥：World 中
  发布 `acceptance:canvas*` 状态与 `acceptance:object:blur` 对象；帧回调在绘制后
  sync，桥随 runtime 销毁。
- 外部 Agent 测试同时验证 `acceptance.paint_blur` slider、Canvas 根节点和对象
  bounds `[720,70,100,30]`；原有参数控制与 PPM 捕获继续通过。
- 文档、决策 B-385；dev 全量 59/59，验收测试已在 Wayland 手工通过。
- 未做：对象 action 连接到真实绘制回写；Text/Path/Layer 内建身份；旧 UI
  World 真源；设备丢失重建。

## 2026-12-17 Canvas 语义对象进入 World（新目标 Round 4）

- `libliui_canvas_agency` 扩展对象 API：`set_objects` 校验并复制应用语义对象
  （id/role/name/value/description/help/actions/flags/caret/numeric，bounds 为
  Canvas 局部逻辑坐标）；sync 按当前 transform 转 AABB 并发布
  `<prefix>:object:<id>` 节点；`dispatch_action` / `dispatch_action_args` 校验
  action 后回调宿主；clear/object 删除同步移除旧节点。
- 测试：离屏测试声明 button 对象，断言 `[1,0,0,1,10,20]` 下 bounds 为
  `[10,20,100,50]`、actions 节点、args 路由与未声明 action 拒绝、clear 清理；
  ABI 快照更新。
- 文档、决策 B-384；dev 全量 59/59，Canvas Agency ABI 符号/头文件快照更新。
- 未做：Canvas 对象动作到真实 UI/Canvas 绘制回写的应用集成；Text/Path/Layer
  内建对象自动身份；设备丢失重建。

## 2026-12-17 Canvas 状态进入 World（新目标 Round 3）

- 新增可选模块 `libliui_canvas_agency` / `include/libliui/canvas_agency/bridge.h`；
  `sync` 把 Canvas width/height/scale/alpha/transform/layer_depth/clip_depth
  投影为 `<prefix>:canvas*` 节点，destroy 清理节点。Core 新增
  `libliui_core_canvas_get_layer_depth` / `get_clip_depth` 及 C++ 包装。
- 测试：离屏测试创建 World + bridge，断言节点存在、translate 后 transform
  节点变化、destroy 后节点移除；ABI 符号/头文件快照
  `canvas_agency.abi_*`；Core ABI 快照更新。
- 文档、决策 B-383；dev 全量 59/59（新增两组 ABI 测试）。
- 未做：Canvas 对象（Text/Path/Layer）的稳定 World 身份与操作语义、Canvas
  action/command 回写；设备丢失重建。

## 2026-12-17 旧矩形 clip 变换统一（新目标 Round 2）

- 非单位 Canvas transform 下旧 `push_clip(rect)` 转为局部矩形 Path + Path clip
  层；Canvas 新增 `path_clip_legacy` 标记，`pop_clip` 按当前 active layer 与
  Painter `clip_depth` 决定 pop 路径层或 Painter clip；单位变换仍走快路径。
- 离屏测试新增旧 push_clip 旋转裁切：中心与菱形内点红色、外部透明；旧
  fill_rect/draw_texture 变换、Path clip 与状态栈测试保持。
- 文档、决策 B-382；公开 ABI 无变化；dev 57/57，Qimen 三项 3/3。
- 未做：Canvas/对象 World 身份；旧 UI 语义改为 World 真源；设备丢失重建。

## 2026-12-17 旧 Canvas 状态变换统一（新目标 Round 1）

- 旧 Canvas draw* 函数在非单位 `canvas->transform` 下统一走临时全画布 Layer +
  内置仿射 Material：`legacy_transform.frag` 用 inverse UV 矩阵采样；Renderer 新增
  隐藏材质 `legacy_transform_material()` 与 material job 的 per-job uniform 快照；
  Layer 内部增加 transform material 配置入口。
- 接入旧 `fill_rect*`/`stroke_rect*`/gradient/shimmer/wave/hairline/arc/shadow*/
  texture/icon/text；身份变换仍走原快路径；旧 `push_clip` 矩形暂保持屏幕坐标。
- 离屏测试新增旧 fill_rect 旋转+缩放、旧 draw_texture 平移+缩放像素断言；
  既有 Path/Paint/Layer/Material 与公开验收测试继续通过。
- 文档、决策 B-381；公开 ABI 无变化；全量 dev 57/57，Qimen 三项 3/3。
- 未做：旧 push_clip 矩形变换、Canvas 对象 World 身份、设备丢失重建。

## 2026-12-17 Paint blur filter v0（Round 62）

- `libliui_core_paint.flags` bits 2..3 选择 filter，新增 enum
  `LIBLIUI_CORE_PAINT_FILTER_BLUR` 与末尾字段 `filter_radius`；旧 struct_size
  可按需省略。PaintData 读取 filter；fill_impl/stroke_impl 入口统一走
  `paint_filter_impl`：临时 Layer -> set_blur -> 最终 set_blend，内部递归绘制
  清掉 blend/filter，Material Paint 也包在其中。
- 测试：红底蓝色路径 fill blur 中心纯蓝、外侧 (12,64) 蓝通道扩散；stroke
  blur 边缘扩散且内部保持红底；现有 Paint/Layer/Material 测试通过。
- 文档、决策 B-378、Core ABI 头文件快照更新；全量 dev 56/56。
- 未做：Paint shadow/glow/color-matrix filter、GPU stencil、旧绘制状态变换。

## 2026-12-17 奇门 AT-SPI 切到 World 投影（Round 61）

- 移除 Qimen 内部 `AccessibilityBridge`；始终创建 World + UI agency bridge +
  `libliui_agency_atspi`；`publish_a11y` 只同步 UI bridge，帧末
  `libliui_agency_atspi_sync`；`QimenAgencyPump` 回调同时 `server_poll` 和
  `atspi_process`。
- 修复 Qimen 根窗口 a11y 节点 parent 被设为 1（自身）的问题，改为 parent=0；
  否则 World root 不可识别，AT-SPI 应用注册但树为空。
- 验证：Qimen 三项 CTest `qimen.storage` / `qimen.agency` / `qimen.atspi`
  3/3；AT-SPI 客户端把“主分栏”slider 写成 0.5 并读回；Agency 滑块测试仍过。
- 文档、决策 B-377；未改公开 ABI；dev 全量 56/56，Qimen 构建
  `qimen.storage` / `qimen.agency` / `qimen.atspi` 3/3（带 Wayland/AT-SPI 手工运行）。

## 2026-12-17 奇门接入 Agency World（Round 60）

- Qimen 原生切片新增 `--agency SOCKET`：`publish_a11y` 同一批节点同时喂
  AT-SPI 与 UI agency bridge；World action 经
  `libliui_ui_agency_dispatch_action_args` 路由 click/toggle 与 slider 400
  set_value（numeric 0.1..0.9 -> activate_a11y_value 0..1）。
- 线程模型：`QimenAgencyPump` 后台 jthread 每 16ms `Application::post` 到 UI
  线程执行 `server_poll(0)`；run 返回后先停止 pump 再销毁 server。
- 验证：真实外部 Agent 读取 30 个节点，设置“主分栏” slider 0.64 -> 0.5；
  测试 `tests/qimen/test_qimen_agency.py`，CTest `qimen.agency` 仅在 Qimen
  构建启用时注册。
- 文档、决策 B-376；未改公开 ABI；dev 全量 56/56，Qimen 构建 `qimen.storage` /
  `qimen.agency` 2/2 通过（带 Wayland 手工运行）。

## 2026-12-17 Material dynamic UBO offset（Round 59）

- Material UBO 从每材质独立 buffer/descriptor 改为 Renderer 共享 256-slot arena：
  `VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC` + 单 descriptor set；slot 步长
  `max(256, minUniformBufferOffsetAlignment)`；Material 记录 `uniform_slot`，
  material job 以 `slot*stride` 动态绑定。公共 `set_uniform_buffer` API 不变。
- 测试：两个 material_ubo 材质分别上传 (0.25,0.5,0.75) 与 (0,1,0)，各自 Layer
  输出像素验证不同 dynamic offset 互不串台；既有 UBO/材质测试通过。
- 文档、决策 B-375；公开 ABI 无变化；全量 dev 56/56。
- 未做：设备丢失重建、跨进程 pipeline cache。

## 2026-12-17 Paint blend（Round 58）

- `libliui_core_paint.flags` 低 2 位编码 blend（normal/additive/multiply/screen）；
  `PaintData` 读取 flags，draw_mask 的各 painter 分支传递 blend；Material Paint
  创建临时 Layer 时设置对应 layer blend。C++ `Paint` 增加 flags 字段。
- 离屏测试：红底 + additive 蓝色路径填充 -> 品红；既有 Paint gradient/image/
  material 测试保持。文档、决策 B-374、Core ABI 头文件快照更新；全量 dev 56/56。
- 未做：Paint filter、GPU stencil、旧绘制状态变换。

## 2026-12-17 Layer blend（Round 57）

- Layer C ABI/C++ 新增 `set_blend(NORMAL/ADD/MULTIPLY/SCREEN)`；Prim flags 高位
  编码 blend；Painter image/masked_layer/filtered_layer 传递 blend flag；Renderer
  `draw_pass` 按连续同类 blend 图元分段绑定对应混合 pipeline，pipeline cache 按
  (format, blend_mode) 键；Renderer 路径同时支持 mask/blur/material 合成。
- 离屏测试：additive（红底+蓝层=品红）、multiply（白底+50%灰=128灰）、screen
  （(0.5,0.5,0)+(0.5,0,0.5)）像素通过；既有层/材质/路径测试保持。
- 文档、决策 B-373、Core ABI 快照更新；全量 dev 56/56。
- 未做：Paint blend/filter、GPU stencil、旧绘制状态变换。

## 2026-12-17 Material pipeline 缓存（Round 56）

- Renderer 新增 `material_programs_`，按 vertex/fragment SPIR-V 字节查找共享
  VkPipeline；命中时不创建 shader module/pipeline；Material 只保存非 owning
  pipeline 引用。Material 销毁只释放 UBO/descriptor；Renderer 析构统一销毁缓存
  pipeline。新增内部 `material_pipeline_count()` 供测试。
- 离屏测试：创建重复 material_swap，断言 pipeline 计数不增加；既有材质/UBO/
  顶点测试通过。
- 文档、决策 B-372；公开 ABI 无变化；全量 dev 56/56。
- 未做：设备丢失后重建、跨进程 VkPipelineCache 持久化。

## 2026-12-17 AT-SPI 文本选区/滚动验收（Round 55）

- 真实 AT-SPI fixture 增加 text scroll action 与节点 description 状态；Python
  AT-SPI 测试在 Value 之外调用 Text.AddSelection（0..3）与
  Text.ScrollSubstringTo(0,3,ANYWHERE)，验证 adapter 生成
  set_text_selection/scroll args 并更新节点，客户端读回选区数量与 description。
- 未改生产逻辑（Round 51 已实现 action 路由）；补齐了真实客户端覆盖与文档/
  决策 B-371；全量 dev 56/56。
- 未做：复杂文本滚动坐标、AT 文本选区坐标与 UTF-8 边界跨进程用例。

## 2026-12-17 Material pipeline 缓存调研（Round 56）

- 来源：Vulkan 官方 Pipeline Management 样例 <https://docs.vulkan.org/samples/latest/samples/performance/pipeline_cache/README.html>；
  SwiftShader VkPipelineCache 的 SPIR-V key 设计 <https://swiftshader.googlesource.com/SwiftShader.git/+/5aa3ef64770d6065183b9637fc44065ef7e7566b/src/Vulkan/VkPipelineCache.hpp#1>。
- 结论：按 shader 二进制 + pipeline 状态去重可避免重复创建；缓存生命周期需比单个材质更长；设备/驱动级 VkPipelineCache 与进程内对象缓存是两层不同问题。
- 对本项目：Renderer 进程内按 vertex/fragment SPIR-V 字节缓存 VkPipeline；Material 只存非 owning 引用；设备丢失重建未做。

## 2026-12-17 Material UBO（Round 54）

- Material 新增每材质 256B std140 uniform buffer（set 1 binding 0）：
  Renderer 创建 uniform descriptor set layout/pool；Material 创建 buffer/map/set；
  `libliui_core_material_set_uniform_buffer` / C++ `set_uniform_buffer` 上传前缀并
  零填充；material job 绑定 set 0 与 set 1；销毁释放 buffer/map/descriptor。
- 测试：material_ubo.frag 声明 set=1 binding=0 UBO 并着色输出；offline 像素
  (64,128,191) 验证 UBO 值。既有 material shader（无 set 1 声明）继续通过。
- 文档、决策 B-370、Core ABI 快照；全量 dev 56/56。
- 未做：动态 uniform offset/数组、材质缓存/重建。

## 2026-12-17 UI preview `--atspi` 切换到 World 投影（Round 53）

- UI preview 移除内部 `ui::a11y::AtspiBridge`；`--atspi` 创建 World + UI agency
  bridge + `libliui_agency_atspi`；帧内 UI bridge sync 后 adapter sync；16ms
  timer 同时处理 server_poll 与 atspi_process。
- 真实 AT-SPI 客户端验收：`ui_agency.preview_atspi` 找到 `libliui preview`，
  通过 AT Value 写入 slider 20 并读回 20；外部 Agent 的 `ui_agency.preview`
  流程保持通过。
- 文档、决策 B-369；公开 ABI 无变化；带 Wayland + AT-SPI 总线手工运行通过；
  全量 dev 56/56。
- 未做：AT-SPI text selection/scroll 真实客户端端到端用例；旧内部
  AtspiBridge 的完全移除（仅示例路径不再使用）。

## 2026-12-17 Notepad `--atspi` 切换到 World 投影（Round 52）

- Notepad 移除内部 `ui::a11y::AtspiBridge`；`--atspi` 与/或 `--agency` 时创建
  World + UI agency bridge；`--atspi` 创建 `libliui_agency_atspi` 并 start；
  帧内 UI bridge sync 后 adapter sync；16ms timer 处理 `server_poll` 与
  `atspi_process`。
- AT-SPI activation/Value/text 均经 World action 回到 UI；Agency 外部 Agent
  流程保持不变。真实 AT-SPI 客户端验收：`ui_agency.notepad_atspi` 找到
  `libliui notepad`，点击“帮助”→“关于 Notepad”，确认 dialog 出现；带
  session/accessibility 总线的手工运行通过。Agency 验收也通过。
- 文档、决策 B-368；公开 ABI 无变化；带 Wayland + AT-SPI 总线手工运行通过；
  全量 dev 55/55。
- 未做：UI preview `--atspi` 切换、AT text selection/scroll 的真实客户端用例。

## 2026-12-17 Material UBO 调研（Round 54）

- 来源：Vulkan 描述符绑定规范 <https://docs.vulkan.org/spec/latest/chapters/descriptorsets.html#14>；
  Vulkanised 2026 modularity 资料 <https://vulkan.org/user/pages/09.events/vulkanised-2026/1715-Kerem-Tuncer-UniversityOfVienna-1.pdf#1>。
- 结论：shader 访问的所有 set 必须在 draw 前绑定；descriptor set 更新不能与使用并发；每材质独立 descriptor set 可安全承载低频材质 UBO；host-visible/coherent 适合小 UBO。
- 对本项目：set 0 保持 bindless textures，set 1 binding 0 每材质 256B std140 UBO；descriptor pool 支持 free set；创建/销毁与 set_uniform_buffer 都只操作材质自己的资源。

## 2026-12-17 AT-SPI 投影写回 World action（Round 51）

- `libliui_agency_atspi_process` 不再 noop：Value 请求按节点 numeric min/max 从
  AT 归一化值映射为 World `set_value` args；文本 selection/scroll 构造
  `set_text_selection`/`scroll` args 并调用 `libliui_agency_world_invoke_action`；
  目标节点 actions 未声明对应动作时忽略。
- Fixture：slider 加 set_value action；新增 text_field editor；action handler 解析
  args 并更新 World 节点；真实 AT-SPI Python 测试用 `slider.set_current_value(50)`
  验证 AT Value -> World 更新 -> AT 读回。
- 文档、决策 B-367；公开 ABI 无变化；带真实会话/无障碍总线手工测试通过；
  全量 dev 54/54。
- 未做：把 Notepad/UI preview 的 `--atspi` 路径切到该 World 投影；文本选区
  AT 客户端端到端用例。

## 2026-12-17 Material 自定义顶点 shader（Round 50）

- 新 C ABI `libliui_core_material_create_with_vertex` 与 C++
  `Material::create_with_vertex`；默认 `create` 仍用固定全屏顶点；自定义
  顶点沿用 4 顶点 triangle strip、无 vertex buffer，gl_VertexIndex 生成本地
  quad；filter push constant stage 扩为 VERTEX|FRAGMENT，vkCmdPushConstants
  同时指定两阶段。
- 测试：material_mirror.vert（v_uv 水平镜像）+ material_sample.frag；source
  layer 左红右蓝，材质输出像素左右翻转（32,64 蓝、96,64 红），证明自定义顶点
  经管线执行；既有 material layers/paint/nested 测试保持。
- 文档、决策 B-366、Core ABI 快照更新；全量 dev 54/54。
- 未做：vertex buffer/顶点属性输入、UBO/动态 uniform、材质缓存/重建。

## 2026-12-17 Notepad 数值动作接入（Round 49）

- Notepad action handler 增加 set_value：解析 args.value，按 shadow 面板 slider
  的 UI numeric 0..100 归一化为 request_value 0..1。Agent 可点击“格式”→
  “阴影...”打开面板后设置字号 slider。
- Notepad 真实外部 Agent 验收扩展：text_area 选区后打开 shadow 面板，
  观察 slider 18.18 -> 50，并点击关闭按钮关闭面板；随后继续帮助菜单/对话框
  流程；进程 --quit-after-ms 延长到 6s。
- 全量 dev 54/54；带 Wayland 手工运行 Notepad 验收通过。文档、决策 B-365；
  公开 ABI 无变化。

## 2026-12-17 UI preview 接入 Agency（Round 48）

- UI preview 新增 `--agency SOCKET`：与 Notepad 相同的 World / bridge / action
  handler / `server_poll` 16ms 定时器；action 回调支持 click/toggle、set_value
  （UI slider numeric 0..100 -> request_value 0..1）、set_text_selection、scroll。
- 真实外部 Agent 验收：UI preview 两面板的 slider/text_area 进入 World；
  `set_value 20` 使 slider numeric 从 ~35 变为 20；中文 text_area
  `set_text_selection caret=3 anchor=0` 生效（caret=2 落在 UTF-8 字符内会被 Ui
  正确吸附到 0）。
- 测试：新增 `tests/ui/test_preview_agency.py` + CTest `ui_agency.preview`（无
  Wayland 时 SKIP）；带 Wayland 手工运行并通过；全量 dev 54/54。文档、决策 B-364。
- 未做：Qimen 接入、UI preview scroll 端到端验收、Notepad set_value 控件。

## 2026-12-17 UI 文本/数值动作写回（Round 47）

- `libliui_ui_agency` 动作表从单动作改为 vector：slider -> set_value；
  text_field/text_area/password_text -> set_text_selection、scroll；button 等
  仍 click/toggle；匿名 id 0 节点无动作。
- 新 C ABI `libliui_ui_agency_dispatch_action_args`（参数保留回调）：桥只验证
  node/action 镜像并透传 args_json；新增 `libliui_ui_agency_action_args_fn`。
  args 约定写入 bridge.h 与 AGENCY-PROTOCOL。
- Notepad action handler 改为 args 版本：click/toggle -> request_activate；
  set_text_selection -> request_text_selection；scroll -> request_text_scroll。
- 测试：C ABI 断言 set_value/text actions 与 args 透传；Notepad 外部 Agent
  验收增加 text_area 选区（caret 0 -> 2）；全量 dev 53/53。
- 文档、决策 B-363、ui_agency ABI 快照更新。

## 2026-12-17 Notepad 接入 Agency World（Round 46）

- Notepad 新增 `--agency SOCKET`：创建 live World（应用名 `libliui Notepad`）、
  Agent Grant（observe/act）server；每帧 `export_public_accessibility(ui.accessibility())`
  -> `libliui_ui_agency_sync`；World action handler 经
  `libliui_ui_agency_dispatch_action` -> `Ui::request_activate`，每 16ms
  `libliui_agency_server_poll(server, 0)`，保证 UI 线程亲和性。
- `--agency` 同时打开 UI accessibility；AT-SPI 失败时若启用 agency 不关闭它。
- 真实外部 Agent 验证：connect socket -> hello -> snapshot；点击“帮助”按钮 ->
  菜单项“关于 Notepad” -> 观察到 dialog；CTest `ui_agency.notepad` 固化
  （无 Wayland 时 SKIP）；带 Wayland 手工运行通过；全量 dev 53/53。
- 文档、决策 B-362；未改公开 ABI。

## 2026-12-17 Agency Server poll 驱动入口（Round 45）

- 新增公共 `libliui_agency_server_poll(server, timeout_ms)`；客户端连接状态从
  `serve()` 局部提升为 `libliui_agency_server::clients`，`serve()` 变为循环调用
  `server_poll_once(server, -1)`；poll 单次步进，handler 在调用线程，timeout>=0。
- poll 路径与 serve 互斥；destroy 清理 poll 驱动的客户端 session/fd；输入/
  输出上限、非阻塞 send、eventfd stop 保持。
- 测试：fixture 增加 `[poll]` 模式，同一 Python 多客户端测试分别跑 serve 和
  poll 两条 CTest；覆盖 stale socket、双客户端、共享 World、分片 NDJSON、断连、
  stop 清理；全量 dev 52/52。
- 文档、决策 B-361、Agency ABI 快照更新；仍未接入 Notepad/UI preview。

## 2026-12-17 Agency Server 宿主循环集成调研（Round 45）

- 来源：ENet `enet_host_service` 讨论（timeout=0 在每帧开头调用，send 也可能阻塞）<https://github.com/lsalzman/enet/issues/248#1>；
  Qt poller 线程与 UI timer 分离的实践 <https://github.com/ucsb-amo/wax/commit/652704e3a9396cf827088ddc13502ab24fede979>。
- 结论：宿主 UI 线程应调用 timeout=0/短超时的非阻塞 step，不能无限期阻塞；send 必须非阻塞并保留输出缓冲；网络 handler 与 UI 同线程时要注意重入/耗时。
- 对本项目：把连接状态从 `serve()` 局部提升为 server 对象持有，新增 `libliui_agency_server_poll(server, timeout_ms)`（单次步进，handler 在调用线程）作为 UI 事件循环入口；`serve()` 成为循环调用 poll_once 的阻塞包装；一帧内仍限制输入/输出缓冲，宿主可用 timeout=0 每帧步进。

## 2026-12-17 多客户端 Agency UDS Server（Round 44）

- 新增公共 C ABI：`libliui_agency_server_desc`、`server_create`、`server_destroy`、
  `server_serve`、`server_stop`。每客户端独立 Session（`server-N`），共享 World；
  `grant == NULL` 为开发全权，否则复制并使用 Grant；默认 8/上限 128 客户端。
- 实现：非阻塞 listen/accept4、poll、每连接 NDJSON 输入/输出缓冲、SO_PEERCRED
  同 UID、1 MiB 输入/4 MiB 输出上限、eventfd stop、启动探测 stale socket 并
  unlink、serve 结束删除 socket；单线程串行处理，handler 在 serve 线程。
- 测试：新增 `agency_server_fixture` + `test_agency_server.py`（CTest
  `agency.server`）：stale socket、双客户端独立 session、共享 time/World、
  分片 NDJSON、客户端断连后继续、stop 后 socket 清理；全量 dev 51/51。
- 文档、决策 B-360、Agency ABI 符号/头文件快照更新；仍未做 UI 事件循环集成、
  PNG/BGRA 编码。

## 2026-12-17 Agency 多客户端 UDS 调研（Round 44）

- 来源：AIWG IPC ADR <https://raw.githubusercontent.com/jmagly/aiwg/1057059692c0adebfb7bb5f3aa427d0ea0f01e95/.aiwg/architecture/adrs/ADR-ipc-protocol.md>；
  Linux `unix(7)` SO_PEERCRED <https://lore.kernel.org/linux-man/ZYQsYametqHWshUZ@debian/t.atom#1>。
- 结论：JSON-RPC over UDS 采用 NDJSON，每连接独立输入缓冲，按 `\n` 切帧，保留不完整尾行；多客户端事件驱动、状态变更单线程串行；socket 权限 0600；启动清理 stale socket；EPIPE/ECONNRESET 不崩溃；连接退出需清理 session。
- 对本项目：现有 `session_serve_unix` 是阻塞单客户端；新增多客户端 server 使用 poll + 非阻塞读写 + 每客户端输入/输出缓冲，`stop()` 用 wake fd；采用 SO_PEERCRED 仅允许同 UID；不引入独立线程模型，handler 仍在 serve 线程，UI 线程亲和性限制需文档说明。
- 注意：该 ADR 未实现背压与请求大小上限；本项目需显式限制行缓冲与每客户端输出，避免慢客户端占满内存。

## 2026-12-17 嵌套路径裁剪（Round 43）

- Canvas `path_clip_layer` 单指针改为 `path_clip_layers` 栈；push_clip_path 可在
  已有路径裁剪内再 push（临时 Layer 嵌套），pop_clip_path 只允许当前 active_layer
  是栈顶裁剪层，否则 invalid state。
- 离屏测试更新：outer triangle clip + inner rect clip，验证交集内蓝、仅外层内红、
  外层外红；两层按内到外成功 pop；原 Layer 内裁剪、Material Paint 组合测试保持。
- 文档、决策 B-359；公开 ABI 无变化；全量 dev 50/50 通过。

## 2026-12-17 组合限制放宽（Round 42）

- 移除 Material Paint 临时层不能进入已有 Layer 的检查；移除路径裁剪不能进入
  已有 Layer 的检查；移除 Layer begin 对 path_clip_layer 的拒绝。
- 保留路径裁剪单层限制：path_clip_layer != nullptr 时重复 push 拒绝；
  pop_clip_path 要求 active_layer == path_clip_layer，防止误结束其他嵌套层。
- 离屏测试新增：Material Paint 在 outer Layer 内合成；路径裁剪在 outer Layer
  内保持三角形内外像素；已有嵌套材质、Material Paint、路径裁剪测试通过。
- 文档、决策 B-358；公开 ABI 无变化；全量 dev 50/50 通过。

## 2026-12-17 Renderer 有序 job 队列与嵌套材质（Round 41）

- Renderer 合并 `renders_` / `material_renders_` 为 `jobs_`（RenderJob）：
  render-texture job 与 material job 按 Layer end 调用顺序执行；每帧 draw 后清空，
  避免跨帧顺序污染；`write_prims`、destroy_texture、render_texture、
  apply_material 全部改用 unified jobs。
- 移除嵌套子层 Material filter 限制；离屏测试 outer/inner 嵌套，inner 用
  swap_material（params 重置为 1），验证 (191,128,64) 像素，确认 inner filter
  在 outer composite 前执行。
- 文档、决策 B-357；公开 ABI 无变化；全量 dev 50/50 通过。
- 后续：Material Paint/路径裁剪进入已有 Layer 的限制可基于嵌套材质继续放宽。

## 2026-12-17 嵌套 Layer（Round 40）

- Canvas 增加 `LayerFrame` 栈，保存/恢复父 painter、parent_painter、
  active_layer、transform、transform_stack、clip_depth；`begin_layer` 允许在
  已有 Layer 内再开 Layer，`end_layer` 按栈恢复；同层对象重复/递归 begin 拒绝。
- 嵌套子层设置 Material filter 时 begin 返回 UNSUPPORTED（renderer material
  job 排序尚未支持嵌套）；顶层 Layer Material 仍工作。
- 离屏测试：outer alpha=0.5 + inner solid 嵌套合成，验证 (32,64,96,128)；
  Wayland 测试改为真实创建第二个内层 Layer 并成功 begin/end。
- 文档、决策 B-356；公开 ABI 无变化；全量 dev 50/50 通过。
- 未做：嵌套子层 Material filter 的 renderer 依赖排序、Layer blend、已有 Layer
  内 Material Paint/路径裁剪。

## 2026-12-17 Material Paint 描边（Round 39）

- 在 Round 38 的延迟纹理释放修复后，重新启用 Material 描边：`stroke_impl`
  用 `geom::build_stroke_outline` 生成内部 stroke outline Path，再调用
  `fill_material_impl`，由临时 Layer + outline mask + Material filter 合成；
  fill/stroke 共用 Material Paint。
- 离屏测试使用 material_extra（extra=0.25/0.5/0.75）与 width=8 描边，读回
  (18,64) 像素 (64,128,191,255)，确认描边 band 被正确着色；旧测试保持通过。
- 文档、决策 B-355；公开 ABI 无变化；全量 dev 50/50 通过。
- 未做：已有 Layer 内 Material Paint、Material stroke 的独立 layer 限制、
  顶点 shader/UBO、GPU stencil。

## 2026-12-17 路径裁剪与 Layer 纹理延迟释放（Round 38）

- 发现并修复临时 Layer 生命周期问题：`Renderer::destroy_texture` 在帧回调内
  会立刻移除 `renders_`，导致 Material Paint/路径裁剪/临时 Layer 在真正 draw
  前内容丢失。新增 `Renderer::defer_destroy_texture`；Layer 析构把纹理推迟到
  当前 draw 提交完成后释放，`draw`/`render_offscreen` 末尾 flush；仍走原有
  retired 流程。
- 新增 Canvas 路径裁剪 v0：`libliui_core_canvas_push_clip_path` /
  `pop_clip_path`、C++ `push_clip_path`/`pop_clip_path`；临时全画布 Layer +
  Path mask；只允许单层、不能嵌套在已有 Layer/路径裁剪内、必须成对。
- 离屏测试覆盖三角形路径裁剪、旧 `fill_rect` 被裁剪、重复 push 拒绝；延迟
  释放修复后 Material Paint 等临时 Layer 路径仍在全量测试中通过。
- 回退了不稳定的 Material 描边尝试；v0 描边 Material Paint 仍为
  UNSUPPORTED。文档、决策 B-353/B-354、Core ABI 快照更新；全量 dev 50/50 通过。

## 2026-12-17 Material Paint（Round 37）

- 新增 `LIBLIUI_CORE_PAINT_MATERIAL` 与 `libliui_core_paint.material_object`，
  C++ `PaintKind::material` 与 `paint_from_material(Material)`（定义在
  material.hpp，避免 path.hpp/material.hpp/layer.hpp 循环依赖）。
- 填充路径时内部创建临时 Layer，设置路径 mask 与 Layer material，向 layer 填
  白色路径覆盖，再由 Material filter 输出；source texture 是该白色路径覆盖；
  `fill_path_paint` 支持，`stroke_path_paint` 返回 UNSUPPORTED，已有 active
  Layer 内返回 invalid state。
- 离屏测试用 material_extra（extra=0.25/0.5/0.75）作为 Material Paint，验证
  填充像素；C ABI/头文件快照更新；文档与决策 B-352。
- 全量 dev 50/50 通过。
- 未做：Material stroke、已有 Layer 内 Material Paint、顶点 shader/UBO。

## 2026-12-17 Material uniform 槽（Round 36）

- FilterPush 再扩展 4 个 vec4 uniform 槽（偏移 48..111，总 112 字节）；新增
  `Renderer::set_material_uniform`、`libliui_core_material_set_uniform`、
  C++ `Material::set_uniform`；slot 0..3，默认 (0,0,0,0)，必须有限。
- 新 shader `tests/shaders/material_uniform.frag` 与离屏像素测试：设置
  uniform0=(0.25,0.5,0.75,1)，输出 (64,128,191)；旧 swap/extra/texture shader
  在 112 字节 push range 下仍通过。
- 文档、决策 B-351、Core ABI 符号/头文件快照更新；全量 dev 50/50 通过。
- 后续：UBO/动态 uniform 数组、顶点 shader、Material Paint、GPU stencil。

## 2026-12-17 Material 纹理槽（Round 35）

- Renderer FilterPush 扩为 48 字节：前 32 字节保持 params/source_index/
  extra0..2，新增 4 个 uint 纹理索引 extra_texture0..3；Pipeline layout push
  range 由 sizeof(FilterPush) 自动为 48。新增
  `Renderer::set_material_texture`、`libliui_core_material_set_texture`、
  C++ `Material::set_texture/clear_texture`；Image 必须同 Renderer 且生命周期
  长于引用它的 material pass，slot 0..3，null 清除。
- 新增 `tests/shaders/material_texture.frag`，离屏测试创建 2x2 红色 Image，绑定
  slot 0，验证采样结果；旧 material_swap/material_extra shader 仍通过。
- 文档、决策 B-350、Core ABI 符号/头文件快照更新；全量 dev 50/50 通过。
- 后续：完整 uniform/顶点 shader/Material Paint、GPU stencil、Layer 嵌套。

## 2026-12-17 Material 额外 push constant 参数（Round 34）

- `FilterPush` 原有 reserved[3]（12 字节）改为 `extra0/1/2` 三个 float；新增
  `Renderer::set_material_extra_params`、`libliui_core_material_set_extra_params`、
  C++ `Material::set_extra_params`；默认 (1,1,1)，参数必须有限。
- push constant 范围仍 32 字节，前导布局 `{vec4 params; uint source_index;}`
  不变，旧 shader 可忽略 extra；新 shader 可在 source_index 后声明
  `float extra0;float extra1;float extra2;`。
- 新增 `tests/shaders/material_extra.frag` 与离屏像素测试：extra=(0.25,0.5,0.75)
  产出 (64,128,191)；原 Material swap/params 测试保持通过。
- 文档、决策 B-349、Core ABI 符号/头文件快照更新；全量 dev 50/50 通过。
- 后续：纹理参数、完整 uniform、Material Paint/顶点 shader。

## 2026-12-17 Agent 操作真实 Ui 闭环（Round 33）

- 扩展 `tests/ui/test_ui_agency_bridge.cpp`：在真实 Ui 节点同步后用公开 Agency
  C ABI 创建 Session，hello + `observe.snapshot` 看到 button；发送 JSON-RPC
  `act`(testui/actual button)，World action handler 调
  `libliui_ui_agency_dispatch_action`，UI 回调调 `Ui::request_activate`；下一帧
  重绘按钮并验证 clicked=true。
- 验证 Agent 通过同一 World 观察和操作真实 Ui，而非只读镜像；仍走
  `session_handle_json` 内存入口，未接 UDS/应用事件循环。
- 文档与决策 B-348；公开 ABI 无变化；全量 dev 50/50 通过。
- 下一步：把同样闭环接到 Notepad/预览等真实应用，或补 Value/文本选区/滚动
  写回与真 UDS/事件循环。

## 2026-12-17 真实 Ui 无障碍树接入 World（Round 32）

- `src/ui/detail/ui/accessibility.hpp` 新增 `PublicAccessibility` 与
  `export_public_accessibility()`：把内部 AccessibleNode 转成公共
  `libliui_ui_a11y_node`，复制字段与文本几何；字符串借用 source，几何借用
  返回快照；实现位于 `src/ui/detail/ui/accessibility_export.cpp`，加入
  `libliui_ui_internal`（同时公开 include/ 头路径给内部消费者）。
- 新真实 Ui 集成测试 `tests/ui/test_ui_agency_bridge.cpp`：绘制 window/
  button/label/slider/toggle，转换 Snapshot，经 `libliui_ui_agency_sync` 写入
  Agency World，验证按钮 click、switch toggle、slider numeric、匿名 label；
  `dispatch_action` 回写 ui id 通过。CTest `ui_agency.ui_bridge`。
- 文档/决策 B-347；公开 C ABI/头文件快照无变化。全量 dev 50/50 通过。
- 未做：现有内部 AT-SPI 路径切到 World 源、Notepad/Qimen 实际接入。

## 2026-12-17 UI→World 动作回写（Round 31）

- `libliui_ui_agency` 现在按现有 UI AT-SPI 桥的同一规则在镜像节点上暴露动作：
  button/link/radio_button/page_tab/menu_item -> "click"，
  toggle_button/check_box/switch -> "toggle"；id 0 节点无动作。action map 随
  sync 更新、随 stale key 清理。
- 新 C ABI `libliui_ui_agency_action_fn` 与
  `libliui_ui_agency_dispatch_action`：宿主在 World action handler 中调用，
  把 `<prefix>:p:<id>` 和动作解析回 UI id 并调用宿主回调；非镜像节点/错误
  动作返回 UNSUPPORTED；不安装、不覆盖 World action handler。
- C ABI 测试新增 session.hello + JSON-RPC `act` 全链路：World 校验 node action，
  宿主 handler 调 dispatch，UI 回调收到 ui_id/action；并覆盖 click/toggle、
  错误动作、零节点清理后失效。
- ABI 符号/头文件快照、协议文档、实现状态、决策 B-346 更新；全量 dev 49/49 通过。
- 未做：内部 Ui::accessibility() 到公共节点的转换辅助、现有 AT-SPI 路径切源；
  下一步优先提供转换辅助/集成示例。

## 2026-12-17 UI 无障碍节点汇入 Agency World（Round 30）

- 新增可选共享库 `libliui_ui_agency`（头 `include/libliui/ui_agency/bridge.h`）：
  `/create` 绑定 World 和 prefix，`/sync` 把 `libliui_ui_a11y_node` 数组镜像为
  World 节点并清理上次存在本次消失的 key，`/destroy` 释放。
- key：非零 UI id -> `<prefix>:p:<id>`；id 0 匿名节点 -> parent/role/name 的
  FNV-1a 基础 key + 出现序号；parent 0 -> World 根。复制全部字段
  (focus_visible/active/numeric/help_text/text 等)，不设置 actions。
- C ABI 测试覆盖首次同步、稳定 seq 的重复同步、零节点清空、非法参数/数值拒绝；
  ABI 符号与头文件快照新增 `ui_agency` surface；全量 dev 49/49 通过。
- 未做：动作回写/action handler 安装、内部 `Ui::accessibility()` 到公共节点的
  转换辅助、把现有 AT-SPI 路径切到 World 源；下一步优先动作回写与集成示例。

## 2026-12-17 World 无障碍语义扩展（Round 29）

- Agency World `Node` 新增 `focus_visible`、`active`、`has_numeric`、
  `numeric_value/min/max/increment`、`help_text`；快照 JSON 增加
  `state.focus_visible/state.active`、条件性 `numeric` 和 `help_text`。
- 公共 C ABI 追加 `LIBLIUI_AGENCY_NODE_FOCUS_VISIBLE/ACTIVE/HAS_NUMERIC` 与
  `libliui_agency_node_desc` 的 help_text/numeric 字段；`set_node` 允许旧
  struct_size（以 help_text 偏移为下限），只有 HAS_NUMERIC 要求完整数值字段；
  非有限/倒置的数值范围被拒绝。
- Agency→AT-SPI 兼容投影映射 focus_visible（兼容旧快照缺字段时的
  focused 回退）、active、numeric、help_text；扩展 fixture/Python 测试，真实
  AT-SPI 总线验证 slider 的 Description/HelpText/Value/active。
- C++ 内部测试与 C ABI 测试覆盖字段、旧尺寸兼容与非法数值拒绝；Agency
  头文件快照更新；全量 dev 46/46 通过；真实 AT-SPI 集成 `agency.atspi` 覆盖
  slider Description/HelpText/Value/active。
- 下一步：UI a11y 节点→World 适配（稳定 key、parent、actions/回写），然后
  可把现有 AT-SPI 桥逐步切到同一 World 源。

## 2026-12-17 扩展 UI 快速元素（Round 28）

- C++ 一行式重载新增 `draw_badge`、`draw_avatar`、`draw_chip`、`draw_link`、
  `draw_progress`；仅头文件 inline 重载，C ABI 不变。复杂图标/lead/高度/
  role/color/state 仍由 BadgeDesc/AvatarDesc/ChipDesc/LinkDesc/ProgressDesc
  表达。
- 真实窗口 UI 测试加入五类快速元素；公开契约验收场景也加入它们并重新人工
  查看截图；`acceptance.canvas_public` 通过，颜色统计更新。
- 文档：UI-ELEMENT-REFERENCE 扩展清单、实现状态、决策 B-343、项目记忆。
- 结论：快速入口继续沿用“一行常见形态 + descriptor 逃逸口”，未引入新状态
  或第二套样式系统；下一步优先考虑 UI a11y → Agency World 适配与 World
  a11y 字段补全。

## 2026-12-17 render 端到端样例（Round 27）

- 新增 `examples/agency-window-render/main.cpp`：只用公开 Core/UI/Agency 头文件，
  创建真实窗口并请求下一帧；捕获回调把整帧编码为 base64 BGRA8；注册
  `libliui_agency_world_set_render_handler` 后，用 `session.hello` +
  `render.snapshot` 取回结果，并核对宽高、encoding 与完整 base64 字符串。
- CTest `acceptance.agency_render`；真实 KWin/Wayland 运行通过，窗口 320x220
  逻辑捕获为 480x330，base64=844800 字符；无 Wayland 时 SKIP。
- 文档更新 Agency 协议、实现状态、验收文档与决策 B-342。
- 结论：真实帧→宿主 provider→Agency 协议→C ABI 返回的端到端链路已打通；
  尚未实现内置 PNG 编码/离屏挂接、多客户端 UDS 与 Agent 实际驱动绘制的闭环。

## 2026-12-17 Agency render.snapshot 接入（Round 26）

- World 新增 `RenderHandler` 与 `World::render_snapshot`；Protocol 的
  `render.snapshot` 已从固定错误改为调用 provider，仍受 Render capability 与
  Grant 约束；成功后返回 provider 的 JSON 对象，未注册/失败/非对象返回
  `-32000`。
- 公共 C ABI 新增 `libliui_agency_render_fn` 与
  `libliui_agency_world_set_render_handler`；Provider 写
  malloc 分配的 JSON 对象（Agency 用 free 释放）；当前 v0 约定
  `width/height/encoding/image_base64`。无内置编码器或离屏挂接，宿主负责把
  窗口捕获帧编码后提供。
- 测试：内部 `agency.world` 覆盖成功返回与非法结果；C ABI 测试注册 provider
  并验证 `render.snapshot` 返回 `image_base64`；Agency 符号/头文件快照更新。
- 全量 dev 45/45 通过；Agency 符号/头文件快照更新。
- 后续：内置 PNG/BGRA 编码与离屏 renderer 挂接、render 与 Agency 传输的
  端到端样例。

## 2026-12-17 公开契约验收与 mask 预乘修复（Round 25）

- 新增 `examples/canvas-acceptance/main.cpp`：只包含公开头文件，组合
  Canvas/Path/Paint/Image/Layer/Material/Text、快速 UI 和 `Window::capture_next`，
  绘制复杂场景并验证真实捕获帧的像素（非黑/暖/冷）。CTest
  `acceptance.canvas_public`；`--output` 可导 PPM。示例 shader 在
  `examples/shaders/acceptance_swap.frag`，构建期编译并通过 #embed 嵌入。
- 验收过程中发现并修复 Path 覆盖率 mask 在 image 分支未预乘：`Painter::image`
  新增 `alpha_mask` 参数，Path 实心填充/描边走该分支；shader 在
  `FLAG_ALPHA_MASK` 时把 mask RGB 乘 alpha，修复整个 mask AABB 被着色的大矩形
  缺陷。offscreen 测试新增三角形带外透明回归。
- 文档：`docs/AGENT-ACCEPTANCE.md`、docs 索引、Canvas 契约、实现状态、决策
  B-339/B-340。全量 dev 45/45；真实 KWin/Wayland 手动验收通过
  (`--require-wayland --output`)，CTest 无 Wayland 时 SKIP；`--output` PPM 已人工
  查看渐变曲线、图像、材质滤镜、文字与快速 UI 元素。
- 结论：公开契约已能产出复杂绘图程序并可验证像素；仍需外部 Agent 实测、
  Agency render.snapshot、旧 UI/Canvas 深度迁移。

## 2026-12-17 公开窗口帧捕获（Round 24）

- 公共窗口：`libliui_core_window_capture_next(window, callback, userdata)` /
  C++ `Window::capture_next`，一次性捕获下一帧 premultiplied BGRA8 像素。
  C++ 用 `Window::State` 持有 `std::function`，C callback 在 owner thread 的
  present 之后调用；`libliui_core_window` 保存 capture 指针，frame 回调结束后
  下发给 Renderer::capture_next；已 pending 或未 ready 返回 invalid state。
- 测试：`test_canvas_wayland` 请求捕获并验证回调尺寸、字节数、存在非黑像素；
  真实 KWin/Wayland 通过；全量 dev 44/44 通过；Core ABI 头文件 14 个。
- 文档/ABI：实现现状与 Agency 协议记录捕获基础；Core ABI 符号/头文件快照更新。
- 后续：把公开捕获接入 Agency `render.snapshot`/Agent 端到端验收；窗口捕获的
  编码/多帧/节流策略后续再定。

## 2026-12-17 现有 UI 语义变体（Round 23）

- 公开 `libliui_ui_button_kind` 追加 `TONAL`、`DANGER`（位于 GHOST 之后）；
  C++ `ButtonKind` 同步；`src/ui/public/button.cpp` 增加 tonal 的 accent 13%
  着色背景、danger 的危险色背景与对应前景/描边；split_button/menu_button 的
  kind 校验与配色同步。
- 快速入口 `draw_button(..., kind)` 自动支持 tonal/danger；真实 Wayland
  UI 测试增加危险/tonal 按钮绘制检查。C ABI 无新符号，UI 头文件快照更新。
- 文档：UI-ELEMENT-REFERENCE 记录语义变体；UI-FOUNDATION、B-337、本记忆。
- 结论沿用 HeroUI v3 的“语义意图优先”，但复用内部已存在语义，不引入新组件
  模型或样式语言。
- 下一步：更多旧控件语义/无障碍汇合、旧 Canvas 变换改造、快速元素度量入口。

## 2026-12-17 现有 UI 快速元素第一切片（Round 22）

- 按 A-29/用户“旧核心原地改造、HeroUI v3 仅作快速 UI 元素参考”的方向，
  在现有 C++ 头文件增加一行式重载：
  `draw_button(label, kind, state)`、`draw_label(text, role, color, align)`、
  `draw_card(title, message, footer)`、`draw_toggle(on, state)`、`draw_checkbox(label,
  checked, state)`；完整 `*Desc` API 保留为渐进式披露的逃逸口。无 C ABI 变化。
- 快速入口底层仍调用原 `libliui_ui_*` 绘制/主题实现；不引入组件状态树、React
  context、CSS/Tailwind 或新语义树。
- 测试：`tests/ui/test_button_wayland.cpp` 增加五个快速入口绘制检查；KWin/
  Wayland 手动运行通过；全量 dev 44/44 通过。
- 文档：`docs/UI-ELEMENT-REFERENCE.md` 增加“第一版快速入口”章节；决策记录
  B-336。
- 后续：更多元素/度量入口、语义变体（danger 等）、把现有 UI 控件逐步接到
  Canvas Core 状态；Notepad/奇门作为验收应用。

## 2026-12-17 外部调研：HeroUI v3（用户称 hero3）

- 目的：参考如何快速创建 UI 元素，不复制代码。HeroUI 是 Web/React 组件库，
  libliui 是原生 Vulkan 即时模式框架，两者架构不同。
- 记录文档：`docs/UI-ELEMENT-REFERENCE.md`；索引见 `docs/README.md`。
- 结论（以官方 v3 发布说明/设计原则为准）：
  - compound components：黑盒拆成可替换/移动/样式的真实子部件；
  - 渐进式披露：同一组件支持一行式简单用法和完整子部件用法；
  - 样式与实现分离、headless、语义变体（primary/secondary/tertiary/danger）；
  - 可访问性/键盘/焦点由行为层内置；主题走语义 token；
  - Agent 工具：llms.txt、MCP、Agent Skills、DESIGN.md；动画倾向原生 CSS。
- 对本项目：只借鉴“快速元素层的渐进式组合、语义意图优先、样式与行为分离、
  真实应用验收、Agent 可读文档”；不做 React/context/CSS/Tailwind 或组件
  状态机移植。后续快速元素层仍以 World/Agency/Canvas 为语义和绘制基础。
- 来源：[Introducing HeroUI v3](https://heroui.com/en/docs/react/releases/v3-0-0)、
  [GitHub 原文](https://github.com/heroui-inc/heroui/blob/c3373a1557c469dc823d78e56d53f0abaad89135/apps/docs/content/docs/en/react/releases/v3-0-0.mdx#L1)、
  [Design Principles](https://heroui.com/en/docs/react/getting-started/design-principles)、
  [Composition](https://heroui.com/en/docs/react/getting-started/composition)。

## 当前实现基线

- 2026-12-16：`libliui_core` 已有可构建的 CMake 工程和第一版 C ABI：
  版本/错误、headless `Application`、sd-event + eventfd 事件循环、C++26
  RAII 封装、C ABI 符号白名单、C11/C++26 测试、安装导出（`libliui::core`）。
  外部 CMake 消费项目已验证；库目前只导出 `libliui_core_*`。
- 2026-12-16：已从本地 Lyren 提交 `f1760fbb8da774f95e0cb39ff081160d7a2abad6`
  提取 wl/gfx/text/painter 到 `src/core/detail`，用本项目自己的 sd-event
  `Loop` 驱动；`libliui_core_internal` 已链接进公开 `libliui_core`。
  提取清单与版权说明见 `src/core/detail/LYREN-EXTRACT.md`；Lyren 代码不能脱离
  `NOTICE.md`、源文件头和 MIT 许可证单独搬运。
- 2026-12-16：公开 `libliui_core` 已接入 Wayland 后端和 Window/Canvas C ABI；
  C++26 封装已有 `Application`、`Window`、`Canvas`。`libliui_core` 共享库只
  导出 `libliui_core_*`，内部静态库不安装。公开 C 演示
  `libliui_wayland_text_public_demo` 与 C++ 演示
  `libliui_wayland_text_cpp_demo` 均在 KWin 虚拟 Wayland 会话中显示 960×600
  窗口并渲染中文文本，退出码 0；安装后的 C 项目可消费 `libliui::core`。
- 尚未实现：公开 `libliui_ui` API/ABI、通用本地化、可选模块和 Windows；
  内部 UI 焦点导航统一、无障碍等基础项继续推进。
- 2026-12-16：已把 Lyren 的即时模式 `Ui`、控件、文本编辑、cubic-bezier/
  spring 动画、`Frames` 帧调度、通用主题与通用图标迁入内部
  `libliui_ui_internal`（`src/ui/detail`）；Paper/Obsidian 两套内置主题，
  85 个通用 SVG 图标，nanosvg 以固定版本 vendored。`libliui_ui_internal`、
  `ctest`（当时 3/3）通过。音乐/歌词/服务 logo 图标、六套主题、TOML 主题加载、
  应用 i18n 词库、应用 shortcut 动作表未导入。公开 `libliui_ui` ABI 和公开
  UI Wayland demo 仍待完成。
  内部预览 `libliui_ui_preview_demo` 已在 KWin 虚拟会话中渲染 Paper/Obsidian
  两套主题与控件（退出码 0），截图见 `docs/images/stage2-ui-preview.png`。
  通用快捷键解析/录制/匹配 API 已迁移并测试；播放器动作表仍留在 Lyren。
- 2026-12-16：公开 `libliui_core` 追加了指针/键盘/焦点/text-input-v3 IME 回调、
  `libliui_core_window_set_text_input`，以及 C++26 的 `PointerEvent`/
  `KeyEvent`/`TextInputEvent`/`TextInputState`。回调表按调用方 `struct_size`
  只读取已有字段，旧的前缀大小仍被接受。`core.input_wayland` 白盒测试在 KWin
  虚拟会话中注入指针/键盘/焦点/IME 事件并验证内容坐标转换、旧 struct_size
  兼容和 `set_text_input`，`--require-wayland` 模式通过；普通 CTest 无 Wayland
  时自动跳过。
- 2026-12-16：又补齐公共 `libliui_core_window_set_cursor`、`copy_text`、
  `request_paste_text` 和异步 paste 回调；`Clipboard::set_text` 返回 bool。
  输入测试在 KWin 虚拟会话中通过 cursor 合法/非法调用与 paste 回调（空剪贴板）
  验证；复制路径因无真实输入 serial 未做自动化。
- 2026-12-16：公开 `libliui_core_register_icon`/`unregister_icon` 与
  `libliui_core_canvas_draw_icon`，C++ wrapper 对应 `register_icon`、
  `unregister_icon`、`Canvas::draw_icon`；内部图标表增加线程安全运行时注册，
  注册名覆盖编译内置图标。`core.c_abi` 覆盖无效/有效注册和注销；`ui.core_state`
  覆盖注册图标的 SVG 栅格化；公开 C++ demo 在 KWin 实际绘制了自定义图标。
- 用户（2026-12-16）要求：在公开 UI API 复杂化之前先把原生 GUI 基础做稳，
  支持 HiDPI、碰撞检测、控件不拥挤、自适应等；Agent 补充尺寸约束/溢出、
  最小命中目标、焦点/输入一致性、CJK 文本与调试能力。见 A-22 与
  `docs/UI-FOUNDATION.md`。
- 2026-12-16：新增内部布局基础 `src/ui/detail/ui/layout.*`（`layout::flow`、
  `overlaps`/`find_overlap`、`snap_to_pixel`）。`ui.layout` 测试覆盖换行、
  grow/shrink、约束、溢出、列方向、碰撞和 1x–2x 像素吸附；全部 `ctest`
  当时 5/5 通过。KWin 虚拟输出 `Virtual-0 scale=1.5` 实测收到
  `preferred_scale(180)`，窗口逻辑 1120×680 → 物理 1680×1020，截图 1800×1200，
  无重叠；截图 `docs/images/stage2-ui-hidpi-1.5x.png`。KWin 的 `--scale`
  只对窗口模式生效，虚拟输出需改 `kwinoutputconfig.json`。
- 2026-12-16：布局基础继续补 `layout::grid`（固定或按最小单元宽度自动列数、
  等宽单元、行高自适应/固定下限）和 `CrossAlign` start/center/end；测试覆盖
  网格自适应列数、行高、溢出和吸附不重叠。公开 UI ABI 仍按 B-17/A-22 后置。
- 2026-12-16：内部预览的两面板改用 `layout::grid`，新增 `--width` 参数；
  默认 1120 宽为并排，`--width 900` 时自动变为上下两行，窗口高度自动变为
  1262。KWin 虚拟会话验证默认窗口 1120×680、窄窗口 900×1262，均退出码 0；
  截图 `docs/images/stage2-ui-adaptive-narrow.png`。
- 2026-12-16：布局增加 `with_min_hit_target`（默认 28 逻辑像素）；测试覆盖
  12×12 条目提升为 28×28。2x HiDPI 复测通过：Virtual-0 scale=2，截图
  2400×1600、窗口 2240×1360；1.5x 下白盒输入测试 `--require-wayland` 退出码
  0。控件层尚未全部接入最小命中约束，公开 UI 仍后置。
- 2026-12-16：布局增加 `focus_move`（next/previous 循环，方向键按几何距离并
  优先交叉轴重叠）；`ui.layout` 覆盖焦点导航，`ui.core_state` 补 CJK 插入/
  选择/删除与词边界测试。焦点环与控件层键盘接入、文本溢出/省略号仍待做；
  公开 UI 仍按 A-22/B-17 后置。
- 2026-12-16：用户确认当前系统只是基础实现，后续只关注最基础能力并让项目
  “出生就原生支持”。目标改为基础优先；公开 UI API 后置。
- 2026-12-16：新增第一批内容测量基础：`ui::Size`、`measure::text/wrapped_text/
  button/line_box`、`Ui::measure_text/measure_wrapped_text/measure_button`；
  `Ui::button_width` 复用测量公式，预览按钮宽度由测量驱动；Painter 换行新增
  TextStyle face 透传。新增无 GPU 的 `ui.measure` 测试，全部 ctest 6/6 通过；
  1x 预览实机验证退出码 0、窗口 1120×680。仍缺约束感知的完整
  Measure/Arrange 与控件默认尺寸。
- 2026-12-16：`layout` 接入 `MeasuredItem` + `flow_measured`/`grid_measured`；
  flow 回调拿 padding 后内容盒，grid 回调拿 cell 宽；`ui.layout` 测试覆盖
  上下文/结果/回退；预览按钮行改走 `flow_measured`。`ui.measure` 仍 6/6
  测试通过。grow/shrink 后的 remeasure、完整约束传递和控件默认尺寸仍待补。
- 2026-12-16：Theme 增加 field/area 行高比例与 padding token，文本框/文本域
  绘制改用 token；新增 `measure::chip`、`measure::icon_button`、
  `Ui::measure_chip/measure_icon_button/measure_text_area`，`chip_width` 复用
  统一测量；`ui.measure` 补芯片/图标按钮/文本域/主题 token 测试。
- 2026-12-16：新增基础焦点系统：`Ui::interact` 支持 focusable/activatable/
  ring 标志，base layer 登记焦点项；Tab/Shift-Tab 循环、方向键按
  `layout::focus_move`、Enter/Space 合成 clicked、指针聚焦、通用焦点环；
  button/icon_button/chip/link/toggle/tabs/segmented/text_box/text_area 接入。
  模态/浮层焦点陷阱、slider 键盘和离屏焦点清理仍待补；`ui.focus` 测试通过，
  ctest 7/7。
- 2026-12-16：Ui 增加左键双击检测（0.4s/6px，保留平台 double_click 标记），
  文本控件双击选词路径变为可达；`ui.input` 测试覆盖点击时间/位置与右键。
  仍缺 click count/triple click、指针捕获/拖拽越界、触控、公开输入 click
  count；ctest 8/8。
- 2026-12-16：输入状态增加 click_count（1–3，超时/远距离重置）与三击语义：
  单行文本框全选，多行文本域选择当前显示行；平台 click count/double_click
  保留。ui.input 补计数用例；仍缺指针捕获/拖拽越界、触控/拖放和段落选择。
- 2026-12-16：接入 libunibreak 7（zlib/libpng）的 UAX #29 grapheme 分段；
  新增 `text::grapheme::next/prev`，TextEdit 左右/Backspace/Delete 按 grapheme
  边界；测试覆盖组合音标、ZWJ 家庭、区域指示符、CRLF。依赖已登记 CMake/
  NOTICE/PLATFORMS/licenses；README 与 UI-FOUNDATION 同步。ctest 8/8。
- 2026-12-16：grapheme 语义扩展到命中与选择：新增 floor/ceil，文本框点击
  位置按 shaping 后 x 选择最近 grapheme 边界，select_word 扩展完整 grapheme；
  ui.core_state 补 floor/ceil 与选词用例。ctest 8/8。
- 2026-12-16：公共 Window 增加状态/生命周期 API：`get_state`、state 回调、
  set_min_size/set_size/minimize/toggle_maximize/set_fullscreen；移除内部硬编码
  720×480 最小尺寸。`core.window_state` 在 KWin 1x/1.5x 手动验证通过；
  CTest 9/9（该测试无 Wayland 时 SKIP）。C++ 封装新增 WindowState 与
  Callbacks::state。
- 2026-12-16：焦点系统收尾：模态打开保存 base 焦点、关闭恢复（dismiss_
  overlays 不恢复）；完全被 clip 裁剪的停靠点不登记；ui.focus 补用例。
  仍缺自动滚动到焦点项、浮层焦点陷阱与 slider 键盘。
- 2026-12-16：slider 接入通用焦点链；方向键 5%、Shift 细调 1%、Home/End
  端点，按键消费并触发 redraw；ui.focus 补 keyboard slider 用例。
- 2026-12-16：滚动焦点联动：滚动容器内的焦点项即使被 clip 也登记；
  focus_scroll_into_view 在获得焦点时按视口/内容高度滚动到可见区（最内层
  滚动容器）；ui.focus 补滚动用例。仍缺嵌套滚动逐层滚动。
- 2026-12-16：核心可选静态链接落地。`LIBLIUI_BUILD_STATIC`（默认 OFF）打开后
  额外生成自包含 `liblibliui_core.a`，安装 `libliui::core_static` /
  `libliui_core_static.pc`。内部核心改为 `libliui_core_internal_objects` 对象库，
  共享 core 与静态 core 复用；系统依赖保持动态。CMake 包配置在加载 target 前
  重建 PkgConfig 依赖；pkg-config 提供共享/静态独立文件。默认构建 9/9，static
  preset 11/11（多出 C/C++ 静态消费测试）；安装后独立 CMake 与 pkg-config
  C/C++ 消费均通过，静态公开 C 演示在 KWin 虚拟 Wayland 会话退出码 0，
  静态可执行文件不依赖 `liblibliui_core.so`。C 调用的静态
  消费方必须启用 CXX 或使用 C++ 链接器；同进程禁止混用静态/共享核心。
  平台/许可证边界见 `docs/STATIC-LINKING.md`。
- 2026-12-16：嵌套滚动焦点自动滚动：焦点项记录完整滚动栈，聚焦时从最内层
  到最外层逐层调整偏移，并同步更新焦点项在祖先滚动容器中的位置；ui.focus
  补内层和外层同时滚动的用例。`LONG-TERM-GOALS` 中该条目已勾选；嵌套滚轮的
  逐层传播仍单独保留为待办。ctest 9/9。
- 2026-12-16：`flow_measured` 支持完整二次测量：先以内容盒测 preferred，完成
  grow/shrink/换行分配后，以最终主轴尺寸（行宽/列高）再次调用纯测量回调，
  重算交叉轴尺寸并重新排列；行/列方向都覆盖，grid 仍只按 cell 宽度测量一次。
  `ui.layout` 补二次上下文、压缩文本高度重算和列方向用例。ctest 9/9。
- 2026-12-16：焦点可见性可查询：Ui 增加 `focus_visible()` /
  `focus_visible(Id)` 公开方法；Theme 新增 `focus_ring`、
  `focus_ring_width`、`focus_ring_offset`，通用焦点环不再硬编码颜色/宽度/
  偏移。ui.focus 补键盘显示、指针隐藏、模态恢复断言；ui.core_state 补 token
  检查。ctest 9/9。
- 2026-12-16：聚焦项失效清理：Ui::end 检查 focus 是否仍在本帧焦点停靠点中；
  若已在页面切换/隐藏中消失则清除 focus 与 focus-visible。ui.focus 补清除
  用例；ctest 9/9。
- 2026-12-16：tabs/segmented 接入 roving focus：组内仅选中项作为 Tab 停靠点，
  方向键/Home/End 更新选中与焦点，鼠标点击后替换焦点停靠点并聚焦点击项。
  `roving_keys` 作为内部通用 helper；ui.focus 补 tabs 键盘、segmented 键盘与
  鼠标聚焦用例。ctest 9/9。
- 2026-12-16：补齐交互控件测量：`measure::toggle/slider/tabs/segmented/
  text_box` 与对应 `Ui::measure_*`；默认高度按 control::small/medium/large，
  text_box 覆盖图标、清空按钮、快捷键徽标和 secret 遮蔽；标签/链接复用
  measure_text。ui.measure 补全部用例。ctest 9/9。
- 2026-12-16：输入拖拽阈值：Ui 记录按下坐标和按住期间的最大位移，超过 6
  逻辑像素时 `Interaction::dragged` 为 true 且释放不合成 clicked；拖拽后清
  双击计数。ui.input 覆盖越界回返、按住态 dragged 与小位移点击。ctest 9/9。
- 2026-12-16：base 默认/取消按钮：Ui 暴露 `default_button`/`cancel_button`
  字段；Enter 在无焦点激活动作和文本编辑消费时合成默认按钮 clicked，Escape
  在无菜单/模态接管时命中取消按钮；焦点激活优先。ui.focus 覆盖无焦点默认/
  取消、焦点按钮优先和文本框 Enter 优先。ctest 9/9。
- 2026-12-16：grapheme 边界缓存：线程局部单条内容缓存（≤64 KiB），内容比较
  命中则复用边界，同长度内容变化会失效；超长文本不保留副本。ui.core_state
  补组合文本、同长度不同文本切换的缓存用例。ctest 9/9。
- 2026-12-16：Painter 断行接入 libunibreak UAX #14 行断机会，替换旧的
  空白/CJK/开闭标点近似规则；断点仍限制在 grapheme cluster 边界，保留
  bidi 排序路径、宽度计算和平衡换行。ui.measure 补连字符断行用例。ctest 9/9。
- 2026-12-16：嵌套滚动滚轮/触控板传播：Ui 在帧开始根据上一帧滚动容器记录
  的层、深度、父链和可滚空间选择目标；内层到边界时冒泡父容器，避免底层
  被弹层下的指针误滚。ui.input 补内层滚动、边界冒泡和仅外层指针用例。
  ctest 9/9。
- 2026-12-16：多击上限扩展至 4；TextEdit 新增 select_paragraph，文本域三击
  继续选当前显示行、四击及以上选逻辑段落（以 '\n' 划分，不含行尾换行）。
  ui.input 补第四击计数，ui.core_state 补段落选择。ctest 9/9。
- 2026-12-16：布局最小命中目标：Item 增加 hit_target/with_hit_target，flow/
  grid 及测量版本把 28×28 目标并入最小约束（网格测量使用提升后的 cell
  宽度）；预览按钮行改用新标记，手动开关/滑块尺寸调整到 28。核实行高 token
  已覆盖 field/area 并关闭对应清单项。ui.layout 补 flow/grid/measured 自动
  命中目标测试。ctest 9/9。
- 2026-12-16：公开窗口 app id/激活接口：新增 `set_app_id` 与
  `request_activation`（C ABI + C++26）；app id 经 xdg_toplevel 更新，激活可用
  已有 token 或用最近输入 serial 申请。调研结论：xdg-shell 允许映射后更新
  app_id（反向 DNS 约定），xdg-activation 的 token 可用最近输入 serial/seat
  或由调用方传入；无 xdg_activation 时返回 UNSUPPORTED。来源：
  https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/protocols/xdg-shell.xml
  与
  https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/xdg-activation/xdg-activation-v1.xml
  。KWin 虚拟会话用 WAYLAND_DEBUG 确认新 app id 的 xdg_toplevel.set_app_id
  与 xdg_activation_v1.activate 请求；C ABI 补非法参数检查。ctest 9/9。
- 2026-12-16：浮层定位：`layout::place_floating` 优先下方/上方、失败翻转、
  跨轴平移、视口 clamp、超大收缩；tooltip 与锚点式 `Ui::set_popover` 使用。
  调研结论：tooltip/popover 常用策略是先放首选侧，放不下翻转，再沿交叉轴
  滑入视口并保留边距；Wayland xdg_positioner 也采用 flip/slide/resize。
  来源：
  https://developer.chrome.com/docs/modern-web-guidance/guides/ui-atoms/position-aware-tooltips
  与 xdg_positioner 文档
  https://wayland.app/protocols/xdg-shell#xdg_positioner。ui.layout 补下方/
  翻转/平移/收缩测试，ui.focus 补锚点 popover 定位测试。ctest 9/9。
- 2026-12-16：窗口图标名称：绑定 xdg_toplevel_icon_manager_v1，公开
  `set_icon_name`（C API + C++26）；空名称清除图标，缺少协议返回
  UNSUPPORTED。调研结论：xdg-toplevel-icon 目前主要在 KWin 可用；调用
  set_icon 后 icon 对象不可再修改但可销毁，仅设置 name 而不提供 buffer 时
  compositor 按 XDG 图标主题解析，解析失败则回退像素 buffer/默认图标。来源：
  https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/xdg-toplevel-icon/xdg-toplevel-icon-v1.xml
  与 GTK 的 Wayland 使用记录
  https://gitlab.gnome.org/GNOME/gtk/-/merge_requests/8410 。KWin 虚拟会话
  WAYLAND_DEBUG 确认 create_icon/set_name/set_icon/destroy；C ABI 补非法参数
  检查。ctest 9/9。
- 2026-12-16：焦点环裁剪：Focusable 记录登记时的裁剪矩形，draw_focus_ring
  用该 clip 绘制通用焦点环，部分裁剪控件不会在裁剪区外显示环；完全裁剪的
  滚动内容仍保留停靠点。ui.focus 通过图元 clip 字段验证部分裁剪环。
  ctest 9/9。
- 2026-12-16：公共指针 click count：libliui_core_pointer_event 与 C++
  PointerEvent 追加 click_count/double_click；左键 press 按 0.4s/6 逻辑像素
  连续判定并封顶 4，其余事件为 0/false。core.input_wayland 注入连续左键
  序列验证 1/2/3/4/1/1 与 double_click 一致（KWin 虚拟会话
  --require-wayland 通过）。ctest 9/9。
- 2026-12-16：系统辅助功能：新增 core/system_appearance，读取 XDG portal
  Settings 的 reduced-motion/contrast（ReadOne，Read 回退，1s 超时）；Theme
  新增 high_contrast/contrast_boost 与 high_contrast_theme；预览启动时应用
  motion=0/高对比度。调研结论：appearance portal 是 GNOME/KDE 通用入口，
  ReadOne 为 v2 方法，reduced-motion/contrast 值 1 表示开启；缺失时保持默认。
  来源：
  https://raw.githubusercontent.com/flatpak/xdg-desktop-portal/refs/heads/main/data/org.freedesktop.portal.Settings.xml
  与
  https://github.com/PetarKirov/sparkles/blob/main/docs/research/platform-ui-guidelines/gnome/examples/portal-appearance.d
  。用模拟 portal 服务验证 ReadOne 与仅 Read 回退两种路径，输出
  reduced-motion=1 contrast=1；新增 core.system_appearance 测试（无 portal 时
  SKIP）。ctest 10/10，static 12/12。
- 2026-12-16：自动 ABI 符号基线：tests/core/expected_core_abi.txt 记录共享
  libliui_core 的 30 个导出符号，check_abi_symbols.cmake 用
  `nm -D --defined-only` 生成排序列表并精确比较，新增/缺失/意外导出均失败；
  负例（删一项）已验证会失败。ctest 11/11，static 13/13。
- 2026-12-16：多行标签省略：新增 Ui::label_block（TextBlockOptions/
  TextBlockResult），按 rect 高宽与 max_lines 计算可见行，超出时末行追加
  省略号并返回可见行数/截断；confirm 详情改用它并根据可见行数调整模态高度。
  ui.measure 通过 Painter record 验证两行、末行省略与高度限制。ctest 11/11。
- 2026-12-16：popover 焦点陷阱：set_popover 新增 focus_trap（默认 false）；
  开启后 popup body 内的 focusable 控件登记为 popup layer 停靠点，打开移到
  首个停靠点，Tab/Shift-Tab/方向键在浮层内循环，Enter/Space 激活，关闭恢复
  原焦点与 focus-visible；浮层焦点环在 popover body 之后绘制。调研结论：
  dialog 模式要求焦点存在于对话框内并阻止 Tab 逃逸，关闭后焦点回到触发器；
  指针触发不显示焦点环、键盘触发保留。来源：
  https://www.w3.org/WAI/ARIA/apg/patterns/dialog-modal/ 与
  https://developer.chrome.com/docs/modern-web-guidance/guides/ui-components/dialog 。
  ui.focus 补首焦点、Tab 循环、Enter 激活与关闭恢复用例。ctest 11/11。
- 2026-12-16：像素窗口图标：Display 绑定 wl_shm，公开 set_icon_pixels
  （premultiplied ARGB8888，native byte order，方形）；经 memfd + wl_shm
  创建缓冲，xdg_toplevel_icon_v1.add_buffer 后 set_icon；icon/buffer 保留到
  替换或窗口销毁。调研结论：wl_shm pool 可在创建 buffer 后销毁；
  xdg-toplevel-icon 的 add_buffer 缓冲必须是方形 wl_shm，KWin 按预乘
  ARGB8888 解释；icon 在 set_icon 后可销毁，但缓冲须在 icon 存活期间保持。
  来源：
  https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/xdg-toplevel-icon/xdg-toplevel-icon-v1.xml
  与
  https://docs.rs/keywork-platform/latest/src/keywork_platform/display/icon.rs.html
  。KWin 虚拟会话 WAYLAND_DEBUG 确认 wl_shm create_pool/create_buffer/
  add_buffer/set_icon；window_state 测试通过。ctest 11/11。
- 2026-12-16：菜单焦点恢复：open_menu 保存当前焦点与焦点可见性，
  close_menu 在 ESC/外部点击/动作选择路径恢复；模态与 focus_trap popover
  的关闭恢复语义与之统一，内部导航/选择仍各自实现。ui.focus 补菜单打开后
  焦点被清零、ESC 关闭恢复焦点与焦点的可见性用例。ctest 11/11。
- 2026-12-16：断点/容器宽度分类：layout 新增 Breakpoints/WidthClass/
  width_class（compact < compact_max、medium < expanded_min、否则
  expanded；非有限宽度按 compact），阈值可配置；grid 的 min_cell_width
  自动列数与预览堆叠判断使用容器宽度语义。ui.layout 补默认/自定义阈值与
  非有限宽度用例。ctest 11/11。
- 2026-12-16：布局调试覆盖层与黄金测试：Ui::debug_layout 绘制项矩形、
  重叠交集、裁剪/越界项、当前 clip 与溢出 bounds；ui.layout 对 wrapped flow
  和 grid 做完整矩形的黄金快照比较，并对 x/y/x+w/y+h/cw/ch/overflow 全量
  断言。快照发现 flow 的 content_cross 未计 cross_gap（content_height 与
  溢出判断少算），已修复。ui.focus 补覆盖层遵守当前裁剪的图元测试。
  ctest 11/11。
- 2026-12-16：物理像素 hairline：Painter::hairline 按 r.w>=r.h 选横/竖线，
  短轴取 1/max(1,scale) 逻辑像素并经现有像素吸附，在 1x/1.25x/1.5x/2x 均
  生成 1 物理像素；菜单分隔线改用它。ui.measure 补横/竖线四档缩放用例。
  ctest 11/11。
- 2026-12-16：portal SettingChanged 运行时订阅：新增
  system::AppearanceWatcher，用 sd_bus_open_user + sd_bus_attach_event +
  sd_bus_match_signal 挂到现有 Loop；解析 ssv 的 appearance namespace，
  只对 reduced-motion/contrast 的变化回调；无用户总线时 create 返回空。
  调研结论：sd_bus_open_user 已建立连接，再调用 sd_bus_start 返回 -1（实测），
  Loop 运行后 sd-bus 源与 Wayland 源一起被 dispatch。来源：
  https://man7.org/linux/man-pages/man3/sd_bus_start.3.html 与
  https://www.freedesktop.org/software/systemd/man/latest/sd_bus_attach_event.html
  。模拟 portal 烟测：发 contrast/reduced-motion 变化 + 重复值 + 无关 namespace，
  core.system_appearance --watch 最终 changes=2 且退出 0；KWin 预览收到信号
  重建主题并退出 0。ctest 11/11。
- 2026-12-16：滚动调试覆盖层：Ui::debug_scroll 遍历当前帧滚动容器，绘制
  view 填充/轮廓、当前与目标偏移 hairline，并用目标色标出滚轮目标；不消费
  输入、遵守当前裁剪。ui.focus 补 begin_scroll/end_scroll/scroll_to 后
  debug_scroll 产生图元的用例。ctest 11/11。
- 2026-12-16：公开 core Canvas 绘制接口扩展：新增 stroke_rect、
  fill_rect_gradient、draw_hairline、draw_arc、measure_text、push_clip/
  pop_clip（clip_depth 跟踪，额外 pop 返回 INVALID_STATE）及 C++26 封装。
  新增 core.canvas_wayland：KWin 会话中在公开窗口帧回调内调用全部新接口并
  断言错误码。ABI 基线/ABI 文档同步。ctest 12 项、static 14 项全通过；
  KWin --require-wayland 下 core.canvas_wayland 退出码 0。
- 2026-12-16：指针焦点丢失取消：wl::Input 跟踪按下按钮，pointer_leave 先为
  每个按下按钮合成 release（cancelled=true）再发 leave；detach 清理按下列表；
  公开 libliui_core_pointer_event 与 C++ PointerEvent 末尾追加 cancelled。
  调研结论：Wayland 可能在按钮仍按下时发送 leave（隐式 grab 可能失效），
  GTK3 在 pointer_handle_leave 中为按下按钮合成 release 以清理活动状态；
  来源 https://gitlab.gnome.org/GNOME/gtk/-/merge_requests/9956.patch 。
  core.input_wayland 通过真实 Input 入口验证一次取消 release 且空按钮 leave
  不新增取消；KWin --require-wayland 退出码 0。ctest 12/12。
- 2026-12-16：超长文本 grapheme 缓存：≤64 KiB 保持精确内容缓存；>64 KiB
  改用 128 位双 FNV 指纹 + 长度验证，最多缓存 256K 个边界（单线程内存
  有界）；超出边界上限时不缓存并重新分段。ui.core_state 补 70 KiB 文本
  同长度 CRLF 失效、300 KiB 退化为重算仍正确的用例。ctest 12/12。
- 2026-12-16：主选区：绑定 zwp_primary_selection_device_manager_v1；
  Clipboard 独立跟踪 primary device/source/offers/mimes，支持异步
  get_primary_text；公开 copy_text_primary / request_paste_text_primary，
  paste 事件末尾追加 source 区分 regular/primary。协议调研：selection 只发给
  键盘焦点客户端，set_selection 需要输入 serial；来源
  https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/unstable/primary-selection/primary-selection-unstable-v1.xml 。
  新增 core.primary_selection：KWin 中读取外部 wl-copy -p 的文本，再用公开 API
  写入并自读验证，--require-wayland 退出码 0；ctest 13 项、static 15 项。
- 2026-12-16：CSD 外观控制：公开 set_decoration_mode（xdg-decoration 请求
  client/server）与 set_shadow(margin,resize_border)；state flags 新增
  CLIENT_SIDE_DECORATIONS，有效装饰模式变化触发 configure/state 回调；公开
  Canvas draw_shadow。window_state 在 KWin 断言服务端模式状态反馈与
  set_shadow 后 native margin=24；WAYLAND_DEBUG 确认 set_mode(2)、
  decoration configure(2) 与 set_window_geometry(24,24,...)。KWin
  --expect-server-decorations 退出码 0；ctest 13/13、static 15/15。
- 2026-12-16：bidi 分析基础：引入系统 FriBidi 1.0（LGPL-2.1-or-later，
  动态链接；许可证副本 licenses/fribidi-LGPL-2.1-or-later.txt），新增
  text::bidi::analyze_line，计算段落基方向、按 embedding level 的 UTF-8
  字节 run 与视觉 run 顺序；无强字符默认 LTR。调研结论：FriBidi 的
  fribidi_get_par_embedding_levels_ex 返回级别（纯中性文本 par=ON），
  fribidi_reorder_line 的 map[visual] 为 logical 索引；来源
  https://github.com/fribidi/fribidi 与系统头文件。ui.core_state 覆盖
  ASCII/希伯来/拉丁-希伯来-数字混合/强制基方向/空行。ctest 13 项。
- 2026-12-16：bidi 显示 shaping：Shaper 先做 FriBidi level 分析，再按
  level/face 分段、显式设置 HB direction shaping，最后按 visual_order
  组装 glyph（同一 odd-level run 内多 face 段反向排列）；原有缓存/特性
  仍生效。ui.measure 验证混合 ltr/rtl 文本的 glyph run 顺序与 bidi 视觉
  run 顺序一致；编辑侧双向光标/命中仍待后续。ctest 13/13。
- 2026-12-16：窗口状态恢复测试：window_state 调整为先设置尺寸、阴影与
  图标，再做 maximize→restore、fullscreen→restore，并在每步 get_state 断言
  恢复为 420×260；装饰模式切换到 server_side 延后，避免 KWin 的 SSD 重新
  configure 改写正常尺寸。--wait-tiled 等待外部 KWin 快捷键（kglobalaccel
  Window Quick Tile Left）后断言 tiled。KWin --expect-server-decorations
  --wait-tiled 退出码 0；ctest 13/13。
- 2026-12-16：bidi 编辑映射：新增 UI 内部 text_caret（x_at/offset_at/
  selection_ranges）。按键边界映射到包含下一字符的 bidi run，文本末尾映射
  到最后一个逻辑 run；命中测试遍历 grapheme 边界选最近 x；选区按每个 run
  的视觉区间返回多个矩形并合并相邻区段；文本框的光标、上下行 preferred x、
  点击、选区与 preedit 下划线接入。调研记录：Qt 的 cursorToX 同样需要在
  writing-direction 边界按段落方向选择 script item
  （https://code.qt.io/cgit/qt/qtbase.git/diff/src/gui/text?id2=646d698ffe9cdb0e3dc80c39978661e05edac7dd#51），
  Chromium selection_model 对 bidi 边界区分 caret affinity
  （https://chromium.googlesource.com/ios-chromium-mirror/+/4b0bb5e28b5de586b8f8a5e765c52db2684a5f72/ui/gfx/selection_model.h），
  Apple TextSelectionAffinity 也说明边界两侧的方向亲和会影响光标行为
  （https://developer.apple.com/documentation/swiftui/view/textselectionaffinity）。
  因此当前“下一字符所在 run”规则在 run 边界可能让两个逻辑边界共享同一
  视觉 x；offset_at 平局选较小字节，视觉亲和和方向键移动留作后续。
  ui.measure 覆盖纯 LTR/RTL 与混合文本的视觉往返、跨 run 光标顺序、整行
  选区合并与跨 run 选区拆分；ctest 13/13。
- 2026-12-16：复杂 shaping cluster 光标基础插值：text_caret 在 bidi run
  内按 HarfBuzz glyph cluster 分组，若逻辑边界落在组内，则在字形组视觉跨度
  内按 UTF-8 字节比例插值（LTR 左→右，RTL 右→左）。调研结论：HarfBuzz
  cluster 是 shaping 的不可分单元，直接用它做光标定位会漏掉连字内部位置
  （https://harfbuzz.github.io/clusters.html）；Pango 在多字符 cluster
  只含一个 spacing glyph 时尝试字体 ligature caret
  （https://gitlab.gnome.org/GNOME/pango/-/blob/1.57.0/pango/glyphstring.c），
  但字体不一定提供数据，且 RTL 需要单独处理
  （https://gitlab.gnome.org/GNOME/pango/-/merge_requests/445）；UAX #29
  也指出 grapheme 只提供光标近似位置
  （https://www.unicode.org/L2/L2023/23172-uax29-42-draft-pri469.pdf）。
  因此当前实现是 fallback 近似，字体 ligature caret 精确放置留作后续。
  ui.measure 覆盖合成 LTR/RTL 单字形 ligature、组合音标与 ZWJ 家庭
  grapheme；ctest 13/13。
- 2026-12-16：运行时 scale 集成测试：新增 tests/ui/test_runtime_scale.cpp
  与 tests/integration/runtime_scale.sh。测试程序直接用内部栈创建 Wayland
  窗口（全屏）、Vulkan renderer、Fonts/Shaper/Atlas/Painter，按真实
  configure/frame 循环重新布局并绘制；外部 kscreen-doctor 将 KWin 虚拟输出
  从 1x 切到 1.5x。实测：窗口逻辑宽度 1200→800、宽度分类 expanded→medium、
  网格列 2→1、字形图集高度 14→21 像素。脚本退出 0；该测试因需要外部
  scale 变更而不加入 CTest，普通 CTest 保持 13/15 项。
- 2026-12-16：触控核心输入：Input 绑定 wl_touch 与 seat touch capability，
  按触点 id 跟踪 SurfaceSink/最后坐标/时间；down/move/up 逐个路由，cancel
  为每个活动点发出 CANCEL，capability 移除时也取消；public C ABI 追加
  libliui_core_touch_event/touch 回调，并追加到 window_callbacks 末尾以保持
  前缀兼容；C++ 封装补 TouchEvent/Callbacks::touch；窗口桥接扣除 CSD
  margin。core.input_wayland 通过内部 Input 注入序列验证公开回调、内容
  坐标与 cancel；KWin 虚拟 seat 不提供真实 touch 设备，wl_touch 协议监听
  路径与 UI 手势映射留待后续。
- 2026-12-16：公共 C 头 ABI 快照：新增 tests/core/abi_header_snapshot.py
  （Python libclang）读取 include/libliui/core/*.h，输出函数签名、typedef、
  枚举值、版本宏和结构体 size/align/字段类型与偏移的规范清单；基线为
  tests/core/expected_core_abi_headers.txt，CTest 项 core.abi_headers。
  C++ 封装头不进入二进制 ABI 快照；需要 Python3 与 Arch clang-libs 自带
  的 Python 绑定。负例（基线追加一行）验证返回 1 并输出 unified diff。
  CTest 现在 dev 14 项、static 16 项。
- 2026-12-16：自动图形回归：新增 tests/ui/test_graphic_regression.cpp，
  在真实 Wayland/Vulkan 后端用 Fonts/Shaper/Atlas/Painter 与 Ui 控件离屏
  渲染固定 640×360 场景，读取 RGBA 后计算 32×18 个 20×20 像素块的平均
  RGB；基线 tests/ui/expected_graphic_signature.txt，逐通道容差 3。
  测试目标 ui.graphics 无 Wayland 时 SKIP，KWin 虚拟会话中实测最大 delta 0；
  参考图 docs/images/stage2-ui-graphic-regression.png；新增
  tests/integration/graphic_regression.sh（支持 --update）。CTest 现在
  dev 15 项、static 17 项。
- 2026-12-16：指针/焦点/模态状态表：新增 docs/INPUT-STATE.md，记录 active
  按压→拖拽→点击/取消、焦点导航与 focus-visible、modal/menu/popover
  覆盖层路由；模态/菜单的 open/close 现在取消活动按压（cancel_pointer_press），
  避免覆盖层关闭后残留按压命中底层。ui.focus 新增 modal/menu 打开取消按压、
  覆盖层下 base 控件不 held 的用例；CTest 仍 dev 15 项、static 17 项。
- 2026-12-16：多输出 DPI 集成测试：KWin 虚拟会话支持
  `--output-count 2`（实测输出 Virtual-0/Virtual-1），用 kscreen-doctor
  设置不同 scale。调研并实测 KWin 6 scripting API
  （https://develop.kde.org/docs/plasma/kwin/api/）：`workspace.screens`
  列出 Output，`workspace.sendClientToScreen(window, output)` 可移动窗口；
  通过 qdbus6 `org.kde.KWin /Scripting` 的 `loadScript` + `start` 加载
  JS 脚本。新增 tests/integration/multi_output_dpi.sh：KWin 第二个输出
  1.5x，脚本把现有全屏 runtime-scale 测试窗口从 Virtual-0 移到 Virtual-1，
  实测 scale 1.0→1.5、逻辑宽度 1200→800、网格列 2→1、字形图集高度
  14→21；脚本退出 0。测试依赖默认输出放置/命名，不注册进 CTest。
- 2026-12-16：UI 文案翻译钩子：Ui 新增 set_translator/clear_translator/
  translate；翻译器返回非空字符串时替换，空串或异常回退原键；内置
  More（tabs 溢出按钮）、Close（模态关闭）与 Cancel（confirm 取消）接入；
  应用传入的 action/title 不自动翻译。新增 ui.localization 测试覆盖回退、
  异常、clear、tabs/confirm 请求键；locale、消息目录、复数/格式化与公开
  UI 暴露留待完整本地化基础。CTest 现在 dev 16 项、static 18 项。
- 2026-12-16：bidi 光标亲和：新增 CaretAffinity（previous/next）；
  text_caret::x_at 默认按下一字符 run、previous 按前一字符 run 取视觉 x，
  端点回退可用侧；offset_at 同时评估两种亲和并输出命中的亲和。TextEdit
  保存 cursor/anchor 亲和，insert（previous）、全选/选词/段落（首 next、
  尾 previous）、上下行命中与文本框点击/拖拽同步；caret/IME 位置使用光标
  亲和（preedit/secret 用 next）。方向键仍按逻辑移动。ui.measure 覆盖混合
  RTL run 边界的 prev>next、两边界同 x、命中亲和与端点回退；ui.core_state
  覆盖 TextEdit 亲和保存/扩展/插入/全选。CTest 仍 dev 16 项、static 18 项。
- 2026-12-16：bidi 视觉方向键：text_caret 新增 step_visual，用 bidi run 的
  visual_order 与视觉 grapheme 顺序构造边界槽位，Right/Left 跨一个视觉
  grapheme 并取该字符右/左缘的亲和；端点返回 nullopt。文本框无 Ctrl 的
  Left/Right 使用该步进（Shift 扩展选区，无 Shift 且存在选区时仍折叠；
  secret/preedit/Ctrl/Alt/Super 回退逻辑）；纯 LTR 多行在视觉行边沿回退
  逻辑换行，混合 bidi 行在视觉边沿停止。ui.measure 覆盖 LTR/RTL/混合
  step_visual 序列与端点，以及聚焦 text_box 的 Left 序列 IME cursor 变化。
  调研记录：Qt QTextLayout 的 visualCursorMovement 与 Chromium
  AdjacentCharSelectionModel 都保留 caret affinity 并按视觉相邻字符移动
  （https://github.com/qt/qtbase/blob/dev/src/gui/text/qtextlayout.cpp ，
  https://chromium.googlesource.com/chromium/src.git/+/a6cfcd6a44d567ee5b5675b0334c6ce49f98cb1a/ui/gfx/render_text_harfbuzz.cc ）；
  本实现与之一致，混合 bidi 跨行视觉移动仍未实现。CTest 仍 dev 16 项、
  static 18 项。
- 2026-12-16：菜单焦点接入 Ui popup 停靠点：Focusable 增加 menu 标记；
  interact 在 menu_focus_drawing_ 期间登记菜单项；draw_menu 打开时聚焦首个
  带 action 项并记录 menu 焦点作用域，菜单项 focusable/activatable 由是否有
  action 决定（ring=false）。focus_keys 支持菜单作用域（Up/Down 线性循环、
  Home/End、Enter/Space 走统一激活、Tab 不移动菜单内焦点），begin 在 Tab
  时关闭菜单并把 Tab 交回 base focus_keys；基础焦点过滤为 Layer::base。
  关闭恢复打开前焦点/可见性。旧 menu_sel_/menu_has_ptr_/menu_scroll_to_sel_/
  menu_activate_ 移除，菜单滚动改由 focus_scroll_into_view 驱动。ui.focus
  新增打开首焦点、跳过无 action 项与回绕、Home/End、Enter 激活、菜单焦点
  滚入可见区、Tab 关闭并移出。调研 WAI-ARIA APG menu pattern
  （https://www.w3.org/WAI/ARIA/apg/patterns/menubar/ ）：打开聚焦首项、
  Up/Down 线性、Home/End、Tab 移出并关闭；本实现对齐这些行为，尚未对齐
  disabled 项仍可聚焦（当前无 action 项不进入焦点链）、子菜单 Left/Right
  与 printable typeahead。模态仍使用自有导航模型。CTest 仍 dev 16 项、
  static 18 项。
- 2026-12-16：模态焦点作用域：interact 在 modal_focus_drawing_ 期间登记
  modal 层焦点停靠点，focus_keys 作用域过滤优先级为 menu > popover >
  modal > base；begin 在无菜单且 modal 打开时对 modal/popover 作用域调用
  focus_keys 与 focus_scroll_into_view。draw_modal 打开时聚焦首个 body
  停靠点（无 body 控制则回退首个停靠点/关闭按钮），confirm 通过初始标记
  聚焦 OK 并保持初始 focus-visible=false；关闭恢复打开前焦点/可见性。
  confirm 的自定义 Tab/Left/Right/Enter 选择与手绘 danger 焦点环移除，
  改用通用焦点键、modal 停靠点与 draw_focus_ring(Layer::modal)；模态焦点环
  在 modal_open 且无菜单时绘制；menu/popover 焦点作用域激活时 draw_modal
  不抢焦点。ui.focus 新增 generic modal 首 body 焦点、modal Tab 循环到关闭
  按钮、confirm 初始 OK/Enter 激活、Shift-Tab 到 Cancel、Cancel 上 Enter
  不确认。
  调研 WAI-ARIA APG Dialog (Modal) Pattern
  （https://www.w3.org/WAI/ARIA/apg/patterns/dialog-modal/ ）：打开时焦点进入
  模态内、Tab/Shift+Tab 在模态内循环、Escape 关闭；确认对话框可初始聚焦 OK。
  本实现对齐这些行为；尚无 AT-SPI 桥接。CTest 仍 dev 16 项、static 18 项。
- 2026-12-16：菜单 ARIA 细节：MenuItem 增加 disabled；label-only 且未标
  disabled 的菜单项不进入焦点链，disabled 项登记为可聚焦但不可激活的停靠点，
  初始焦点与 Up/Down/Home/End/typeahead 可到达，Enter/Space 与鼠标点击都
  不执行 action；菜单文本键按 label 前缀从当前焦点之后循环匹配（ASCII
  大小写不敏感，UTF-8 字节前缀精确）；菜单项绘制对 disabled 降权且不显示
  hover 高亮。旧的有 action 才入焦点链/只跳过无 action 项逻辑被替换。
  ui.focus 覆盖 disabled 聚焦不可激活、label-only 跳过、typeahead 大小写
  与循环。剩余菜单子菜单 Left/Right 与嵌套菜单；CTest 仍 dev 16 项、
  static 18 项。
- 2026-12-16：bidi 视觉跨行：text_caret 抽取 build_visual_layout 供
  step_visual 与 visual_edge 共用，visual_edge 按视觉顺序返回行左/右
  边沿的字节与亲和（空文本返回 0/next）。文本框多行在视觉边沿不再区分
  纯 LTR 回退/混合行停止，而是按方向跨到相邻行的视觉对边：Left 取上一行
  视觉右边沿、Right 取下一行视觉左边沿，line_end 由目标边沿字节是否等于
  行尾决定，写入光标后 IME cursor/anchor 可观察，Shift 仍扩展选区。
  ui.measure 覆盖 visual_edge LTR/RTL/混合/空文本，以及
  聚焦文本域中 base RTL 混合行与 RTL 行之间的 Right/Left 跨行 IME cursor
  字节；纯 LTR 多行测试继续通过。CTest 仍 dev 16 项、static 18 项。
- 2026-12-16：无障碍语义节点基础：新增 accessibility.hpp
  （AccessibleRole/AccessibleNode/accessible_role_name）；Ui 提供
  set_accessibility_enabled/accessibility 与 accessibility_node。启用后
  begin 清空节点，widget 调用注册 id、角色、名称、值、矩形与
  focused/focus-visible/disabled/focusable/checked/selected 状态。接入
  button/icon_button/chip/link/toggle/slider/text_box（secret 用
  password_text 且不暴露 value）/text_area/label/label_block/tabs
  （page tab list + 显示的 page tab）/menu 容器与菜单项（label-only 作为
  label）。角色名按 AT-SPI 风格（push button、toggle button、entry、
  text、password text、page tab list、menu item 等）。新增
  tests/ui/test_accessibility.cpp 与 ui.accessibility target，覆盖 opt-in、
  各控件名称/值/状态、secret 值隐藏与角色名映射；CTest 改为 dev 17 项、
  static 19 项。当前为平坦节点表，无父子层级、segmented 与对话框容器语义，
  尚未接 AT-SPI D-Bus。调研记录：Core AAM 与 at-spi2-core 的角色映射
  （switch→toggle button、单行文本 entry、多行文本 text、password text）
  （https://www.w3.org/TR/core-aam-1.2/ ，
  https://www.w3.org/TR/2022/WD-core-aam-1.2-20220517/#6 ）。
- 2026-12-16：无障碍语义层级：AccessibleNode 增加 parent；Ui 增加
  accessible_parent_（begin 重置，accessibility_node 写入 parent）；
  open_modal 增加 accessible_name 参数并保存 modal_accessible_name_，
  confirm 把标题作为 dialog 名称；draw_modal 注册 dialog 节点并把关闭按钮/
  body 内节点归入 dialog；draw_menu 容器节点包裹菜单项；tabs 容器节点包裹
  page tab 与 More 按钮。ui.accessibility 增加 base parent=0、tab parent、
  menu 容器/菜单项 parent、dialog 名称与 body 控件 parent 断言。CTest 仍
  dev 17 项、static 19 项；仍无 AT-SPI D-Bus 桥接、segmented/滚动容器语义。
- 2026-12-16：无障碍语义补全：AccessibleRole 增加 grouping/scroll_pane；
  segmented 注册 grouping 容器，子项为 radio_button（selected），内部文本
  改用 p_->text_in 以避免重复 label 节点；begin_scroll 注册 scroll_pane
  节点并用 accessible_scroll_parents_ 保存旧 parent，滚动内容归入
  scroll_pane，end_scroll 在早退前恢复 parent。ui.accessibility 新增
  segmented 父子/selected、scroll_pane 与滚动按钮 parent 断言。CTest 仍
  dev 17 项、static 19 项；剩余 AT-SPI D-Bus 桥接。
- 2026-12-16：AT-SPI 桥接基础：新增
  `src/ui/detail/a11y/atspi_bridge.{hpp,cpp}` 与内部静态目标
  `libliui_ui_atspi`（sd-bus、私有 sd-event 线程、eventfd 停止）。通过
  session bus 的 `org.a11y.Bus.GetAddress` 取得 accessibility bus，向
  `org.a11y.atspi.Registry` 发送 `org.a11y.atspi.Socket.Embed`；导出根
  `/org/a11y/atspi/accessible/root` 与节点
  `/org/a11y/atspi/accessible/nN`。实现 Accessible 的名称、父子、角色、
  状态与查询方法，根 Application（`Id` 可写）及 Socket 的
  `Embedded`/`Unembed`；节点用 fallback vtable 动态解析。预览新增
  `--atspi`：启用 Ui 语义节点并每帧把 `ui.accessibility()` 交给桥接。
  新增 `tests/ui/test_atspi_bridge.cpp` 与
  `tests/integration/atspi_bridge.sh`（`dbus-run-session` 下运行，不注册
  CTest），验证注册、根/节点树、角色/名称、parent、focused/focusable/
  checked 状态与 Application `Id` 读写，输出
  `AT-SPI bridge test passed`。KWin 虚拟会话中预览
  `--atspi --quit-after-ms 800` 退出码 0。CTest 仍 dev 17 项、static 19 项。
  当前未实现 Component/Action、结构/焦点事件、稳定对象路径与屏幕阅读器
  端到端验证；D-Bus 线程只服务内部桥接对象。
- 2026-12-16：AT-SPI 稳定路径与事件：节点路径从快照索引改为稳定身份：
  非零 id 为 `i<hex>`，id 0 节点按 role/parent/name/value 哈希为 `l<hex>`
  （重复键加序号）；AccessibleId 返回稳定路径。`update` 对比旧新快照，
  生成 `ChildrenChanged`（add/remove、索引、`(so)` 子引用）、
  `StateChanged`（状态名/布尔）与 `Focus`，通过 eventfd 唤醒私有 D-Bus
  线程发送；增加事件队列与停止标志，stop 丢弃未发送事件。集成测试安装
  app sender match/filter，验证两次更新各产生恰好四个事件、事件参数、
  ChildrenChanged 索引与子引用、StateChanged 布尔、Focus 及标签路径在增删
  后的稳定性。dev/static 均输出 `AT-SPI bridge test passed`；CTest 仍
  dev 17 项、static 19 项。仍未实现 Component/Action、属性变更事件、纯
  重排结构事件与屏幕阅读器端到端验证。
- 2026-12-16：AT-SPI Component 接口：节点 fallback 注册 Component vtable，
  节点 GetInterfaces 声明 Accessible+Component；实现 GetExtents/
  GetPosition/GetSize/Contains/GetLayer/GetAccessibleAtPoint 与 version 属性；
  GetMDIZOrder=0、GetAlpha=1；GrabFocus/Set*/ScrollTo* 返回 false。坐标换算
  使用窗口坐标、父坐标扣除父节点原点、屏幕坐标按窗口原点（Wayland 无全局
  窗口位置）；GetAccessibleAtPoint 在后代中选择深度最大且面积最小的命中
  节点；图层映射 dialog=window(7)、menu=popup(5)、scroll_pane=canvas(2)、
  其余 widget(3)。集成测试增加 Component 接口声明、窗口/父坐标 extents、
  position/size、layer、Contains 与 dialog 命中按钮断言；根对象不导出
  Component。dev/static 构建的 AT-SPI 测试均通过，CTest 仍 dev 17 项、
  static 19 项。仍未实现 Action、属性变更事件、纯重排结构事件与屏幕阅读器
  端到端验证。
- 2026-12-16：AT-SPI Action 与 Ui 激活链路：button/link/radio_button/
  page_tab/menu_item 映射 click，toggle_button/check_box/switch_control
  映射 toggle；NActions/GetActions/GetName/GetLocalizedName/DoAction 等
  接口实现，GetActions triple 使用本地化名（Click/Toggle）、空描述和空
  键绑定。DoAction 校验索引、disabled 与 id 后把控件 id 入 activation_fd
  队列；预览通过 Loop watch 该 fd，取出 id 交给新增的
  `Ui::request_activate`；该请求收集到下一帧 begin 的 frame_activations_
  列表，interact 激活匹配控件，多个不同控件可同时激活，同 id 在一帧内
  只激活一次。
  ui.focus 增加 next-frame 激活与一次性消费断言；AT-SPI 测试增加 Action
  接口声明、NActions、GetActions、click/toggle 名称、DoAction 成功/拒绝
  与队列 drain 断言。dev/static AT-SPI 测试通过，CTest 仍 dev 17 项、
  static 19 项。仍未实现属性变更事件、纯重排结构事件与屏幕阅读器端到端
  验证；Action 的本地化名尚未接入翻译器。另在 KWin 虚拟会话中通过 registry
  枚举预览应用，对左侧 toggle 的稳定路径调用 `Action.DoAction(0)`，
  `GetState` 的 checked(4) 在约 0.6s 后消失，确认预览 activation_fd
  watcher → `Ui::request_activate` → toggle 激活链路贯通。
- 2026-12-16：AT-SPI PropertyChange：仅对稳定路径节点比较 name/role/parent，
  发出 `org.a11y.atspi.Event.Object` / `PropertyChange`；accessible-name 用
  string variant，accessible-role 用新角色编号 uint32 variant，
  accessible-parent 用新父路径 `(so)` variant。id 0 内容派生路径节点、节点
  移除/新增不产生属性事件。集成测试增加 update4（改名+改 link 角色，恰好
  两个属性事件）与 update5（移动到 dialog 下，根 remove、dialog add 与
  accessible-parent 三个事件）。dev/static AT-SPI 测试通过，CTest 仍
  dev 17 项、static 19 项。仍未实现 Value/Text 接口、
  accessible-value/description、纯重排结构事件与屏幕阅读器端到端验证。
- 2026-12-16：UI 触控映射：新增
  `src/ui/detail/ui/touch_pointer.{hpp,cpp}`（加入 `libliui_ui_internal`），
  `ui::TouchPointer` 消费窗口内容坐标的 `wl::TouchEvent`：首指驱动左键
  press/move/release，cancel 丢弃未生效按压且不发送 release；第二指取消
  尚未生效的 pointer press 并进入双指质心滚动（scroll_x/y 取反质心位移），
  全部手指抬起后发 scroll_stop 并恢复指针。预览 `.touch` 回调减去 CSD 边距
  后交给适配器，每帧清空 actions 并 apply。`ui.input` 增加 tap/drag/cancel、
  同帧 tap、第二指取消活动按压与双指滚动断言。CTest 仍 dev 17 项、
  static 19 项；真实触控设备/compositor 端到端、显式指针捕获、数位板与
  拖放仍待后续。
- 2026-12-16：字体 ligature caret：`text_caret::x_at/offset_at` 增加可选
  `text::Fonts*`；Layout 对单字形 shaping cluster 的内部 grapheme 边界查询
  GDEF ligature carets 并缓存，caret 数量、顺序和字形跨度校验通过时 LTR
  按边界升序、RTL 按视觉 caret 列表反向映射，否则回退比例插值。
  `Painter::fonts()` 暴露 shaping 所用 Fonts，text_box 的 x_at/offset_at
  调用全部传入。`ui.measure` 增加 Noto Sans `ffi` 与指定 Noto Sans Arabic UI
  的 RTL 连字断言，覆盖字体 caret 与命中的对应边界；CTest 仍 dev 17 项、
  static 19 项。
- 2026-12-16：AT-SPI Value：`AccessibleNode` 增加 `has_numeric`、
  `numeric_value/min/max/increment`；滑块节点设置 0–100、步长 1，文本仍是
  百分比。桥接注册 Value 属性 vtable，节点 GetInterfaces 仅对 numeric 节点
  声明 Value；CurrentValue 写入按 min/max 归一化到 [0,1]，经 value_fd
  队列交给 `Ui::request_value`；numeric 变化发出 accessible-value（double）
  PropertyChange。预览监听 value_fd 并调用 `request_value`。
  `test_atspi_bridge` 增加 Value 属性读取/写入、ValueRequest 与
  accessible-value 事件断言；`test_accessibility` 增加滑块 numeric 与
  请求下一帧应用断言。另在 KWin 虚拟会话用原始 D-Bus 客户端经 registry
  写预览滑块 CurrentValue=75，约 0.8s 后读回 75.0、Text="75%"，
  验证 value_fd → request_value → 下一帧快照全链路。CTest 仍 dev 17 项、
  static 19 项。
- 2026-12-16：AT-SPI Description/HelpText：AccessibleNode 增加
  description/help_text；桥接 Description/HelpText 属性返回节点文本，
  变化分别发 accessible-description / accessible-help-text（string）
  PropertyChange；Ui 增加 accessibility_description/help_text helper，
  同时有 label 与 tooltip 的按钮把 tooltip 写入 description，文本框把
  shortcut 写入 help_text。
  `test_atspi_bridge` 增加两属性读取、事件与精确事件数断言；
  `test_accessibility` 增加按钮 tooltip description 断言。CTest 仍
  dev 17 项、static 19 项；Text 接口与屏幕阅读器端到端仍待后续。
- 2026-12-16：AT-SPI Text 只读查询：AccessibleNode 增加
  has_text/text_caret/text_anchor；标签自动 has_text，text_box/text_area
  非 secret 节点从 EditBox 写入 caret/anchor 字节偏移；桥接注册 Text
  vtable，GetInterfaces 声明 Text；实现 CharacterCount/CaretOffset、
  GetText、GetCharacterAtOffset、GetStringAtOffset、GetTextBefore/At/
  AfterOffset、空属性、GetNSelections/GetSelection、按节点矩形近似的
  CharacterExtents/RangeExtents/OffsetAtPoint 和空 GetBoundedRanges；
  SetCaretOffset/SetSelection/AddSelection/RemoveSelection/ScrollSubstring*
  返回 false（Round 68 起编辑 setter 改为队列；Scroll 仍返回 false）。
  `test_atspi_bridge` 增加 label 与含 emoji 的 text_field 的
  Text 接口、字符偏移/选区断言；`test_accessibility` 增加 has_text 检查。
  CTest 仍 dev 17 项、static 19 项。
- 2026-12-16：AT-SPI Text 编辑请求：AccessibleNode 增加 text_editable；
  文本框/文本域为 true，标签为 false。桥接按 GTK entry 单选区语义校验
  SetCaretOffset/SetSelection/AddSelection/RemoveSelection，把 UTF-8
  caret/anchor 经 text_selection_fd 队列放入 pending_text_selections_；
  Ui 增加 `Ui::request_text_selection`，begin 收集到 frame_text_selections_，
  文本框/文本域在 clamp 后消费并更新 EditBox caret/anchor；预览监听
  text_selection_fd 并转交。`test_atspi_bridge` 验证 label 拒绝修改、
  text_field 的队列内容与单选区规则（Add 已有选区拒绝/无选区创建、
  Set 需要已有选区、Remove 折叠到选区末端）；`test_accessibility` 验证
  request_text_selection 下一帧更新节点的 caret/anchor。另在 KWin 虚拟
  会话运行预览 `--atspi`，用 Gio D-Bus 探针找到文本为“奇门”的 entry，
  依次 SetCaretOffset(1)/AddSelection(0,1)/SetSelection(0,0,2)/
  RemoveSelection(0)，确认返回 true、下一帧快照光标 0→1、选区
  (0,1)→(0,2)、移除后 caret=2，链路贯通。
- 2026-12-17：AT-SPI Cache 与状态编码：桥接导出
  `/org/a11y/atspi/cache`，version=2，GetItems 批量返回节点缓存项；
  快照增删产生 Cache AddAccessible/RemoveAccessible 信号，首次快照产生
  Ready；GetState 与 Cache 状态数组改为两个 uint32 位掩码字。修复
  libatspi 的 `expected 2 values in states array` 警告。`test_atspi_bridge`
  增加 Cache.version=2、GetItems 的 5 个初始节点与 label 路径/名称/角色断言、
  首帧 Ready/5 个 AddAccessible、后续 AddAccessible/RemoveAccessible 路径
  断言及 GetState 两字形状断言。另在
  KWin 虚拟会话用 GObject `Atspi` 客户端验证 desktop 1 个应用、首帧后
  app 38 个子节点、无 GetItems 未知对象与状态数组警告。真实屏幕阅读器
  （Orca 等）仍未验证。
- 2026-12-17：AT-SPI Text 精确字符几何：新增
  `text_caret::x_positions`（每行一个 Layout 批量求码点边界 x）；Ui 在
  label、label_block、text_box、text_area 绘制时按 node 文本写入
  `AccessibleNode::text_rects`（每个 Unicode 码点一个窗口坐标盒，含实际
  shaping/bidi/换行/滚动位置）。桥接 GetCharacterExtents/GetRangeExtents/
  GetOffsetAtPoint 优先使用 text_rects，没有几何或空盒时回退到节点矩形
  近似；GetBoundedRanges 仍空，截断/隐藏文本/预编辑字符无精确几何。
  `ui.accessibility` 验证 label/text_box/text_area/label_block 的 text_rects
  码点数、首个字符盒尺寸与 LTR x 递增；`test_atspi_bridge` 用 5 个合成盒
  验证 GetCharacterExtents、GetRangeExtents 与 GetOffsetAtPoint。CTest 仍
  dev 17 项、static 19 项。另在 KWin 预览中用 Gio D-Bus 对文本“奇门”的
  entry 验证：字符盒 (632,365,13,18)/(645,365,13,18)、范围盒
  (632,365,26,18)、首字符中心命中 offset 0，entry Component 矩形
  (594,352,478,44)；真实排版几何链路通过。
- 2026-12-17：AT-SPI Text GetBoundedRanges：桥接使用每码点 text_rects
  与裁剪后的窗口矩形求交，按 xClipType/yClipType 的 NONE/MIN/MAX/BOTH
  处理裁剪，连续字符合并为 (start,end,content,variant) 范围，variant
  发送 dummy int 0；没有 text_rects 时返回空数组。`test_atspi_bridge`
  用 label 的 5 个合成盒验证 NONE 返回字符 1..3（"ell"）、BOTH 只保留
  完全在框内的字符 2（"l"）及 variant=0。隐藏/截断文本与预编辑几何仍待补。
- 2026-12-17：AT-SPI Text 隐藏/截断几何：`TextGeometryLine` 增加
  truncate/appended_ellipsis；geometry builder 按 `Painter::text_shaped`
  的省略号宽度预留与 glyph cluster 回溯逻辑求出 cutoff，清空被省略的码点
  盒；label/label_block 开启 truncate，label_block 只写可见行并把截断末行
  的追加省略号计入有效宽度。`ui.accessibility` 验证超宽 label
  "Hello world" 只有可见前缀非空，单行 label_block "First line\nSecond
  line" 只写第一行 10 个盒；桥接另验证空盒字符的 GetCharacterExtents/
  GetRangeExtents 返回空而不是回退到整块近似。预编辑几何仍待补。CTest 仍
  dev 17 项、static 19 项。
- 2026-12-17：真实 Orca 端到端：把 Orca 51.2 包与缺失依赖解包到临时前缀
  实际运行。初次 Orca 能枚举 `libliui preview` 与子控件，但日志报
  “Unable to find active window/lacks active state/is from app unknown to
  AT-SPI2”。修复：`AccessibleRole::window` + `AccessibleNode.active` +
  `Ui::accessibility_window`（窗口节点为本帧控件 parent），`ATSPI_STATE_ACTIVE`/
  `ATSPI_ROLE_WINDOW` 映射，root `GetParent` 返回
  `org.a11y.atspi.Registry` desktop 根；预览声明窗口节点。验证：Orca
  `Active window is [window: 'libliui_ui · 通用控件预览']`，`PresentTitle`
  与 flat-review `SayAll` 日志生成标题、按钮/输入框/正文的 `SPEECH OUTPUT`；
  新增 `tests/integration/orca_screen_reader.sh`（依赖 PATH 中的 `orca`）。
  headless 会话无 speech-dispatcher 音频输出。CTest 仍 dev 23、static 29。
- 2026-12-17：公开 UI 纯几何布局 API：新增
  `include/libliui/ui/layout.h`/`layout.hpp`，C ABI 提供 flow/grid、
  width_class、place_floating、snap_to_pixel、overlaps、
  minimum_hit_target 及 item/options/breakpoints init；item/options/result
  以 `struct_size` 版本化，flow/grid 的输出矩形由调用方数组承载；C++26
  `LayoutItem`/`LayoutFlowOptions`/`LayoutGridOptions`/`LayoutResult` 等
  以 `std::expected` 适配。公开 `libliui_ui` 编入内部纯布局
  `layout.cpp`，并把 `Rect` 从 `painter.hpp` 移到 `ui/types.hpp`，
  避免公开 UI 目标引入 FreeType/Painter 链接依赖。新增
  `ui.layout_c`/`ui.layout_cpp`、`ui.static_layout_c`/
  `ui.static_layout_cpp`，ABI 符号/头快照更新。CTest dev 25、static 33。
- 2026-12-17：可选 image 模块（PNG 子集）：新增 `LIBLIUI_BUILD_IMAGE`
  （默认关闭）与独立 `libliui_image`/`libliui_image_static` target，
  公开 `include/libliui/image/image.h`/`image.hpp`；PNG 解码/编码使用系统
  libpng 简化内存 API，像素为预乘 RGBA8，单边 8192、总像素 32Mi 限制；
  C ABI 提供 decode/encode/create/destroy/pixels/result_message，C++26
  `Image` 为 move-only。新增 `image`/`image-static` 预设、`image.c`/
  `image.cpp`、静态测试、`image.abi_symbols`/`image.abi_headers`；PNG 编解码
  alpha 语义沿用 Lyren `gfx/image.cpp` 并更新 PROVENANCE/NOTICE/
  LYREN-EXTRACT 与 libpng 许可证登记。CTest：dev 25、static 33、image 29、
  image-static 39。
- 2026-12-17：公开 UI Canvas API：新增
  `include/libliui/ui/canvas.h`/`canvas.hpp` 与 `src/ui/public/canvas.cpp`；
  `libliui_ui_canvas` 为 `libliui_core_canvas*` + `const libliui_ui_theme*`
  的非拥有视图，`struct_size` 版本化；文本角色 numeral/display/title/heading/
  lead/body/label/caption/micro 按主题 `font_size/14` 缩放，颜色使用主题 token；
  提供 draw/measure text、fill/stroke、focus ring、separator、icon。C++26
  `libliui::ui::Canvas` 增加 `core::Canvas::native_handle()` 访问并暴露
  `base()`；公开 demo 改用 UI Canvas 绘制。新增 `ui.canvas_c`/`ui.canvas_cpp`、
  `ui.static_canvas_c`/`ui.static_canvas_cpp` 与 UI ABI 符号/头快照；CTest
  dev 27、static 37、image 31、image-static 43。
- 2026-12-17：公开 core 文本度量与 UI Button 子集：core 新增
  `libliui_core_canvas_text_metrics`（ascent/descent/line_height）与
  `Canvas::text_metrics`；公开 UI 新增 `include/libliui/ui/button.h`/
  `button.hpp`，`libliui_ui_button_measure`/`draw` 与 C++26
  `measure_button`/`draw_button`，支持 primary/secondary/ghost、hover/
  pressed/focus/disabled、图标与 label，按主题角色和 core text metrics 做
  垂直居中；公开 demo 使用 Button 绘制切换按钮。新增 `ui.button_wayland`/
  `ui.static_button_wayland`（无 Wayland 时 SKIP），更新 core/UI ABI 基线；
  CTest dev 28、static 39、image 32、image-static 45。
- 2026-12-17：公开 UI Toggle 子集：新增 `include/libliui/ui/toggle.h`/
  `toggle.hpp`，C ABI `libliui_ui_toggle_measure`/`draw`，C++26
  `ToggleDesc`/`measure_toggle`/`draw_toggle`；支持 on/off、hover/pressed/
  focus/disabled，默认 28px 高、宽 1.75 倍，使用主题 accent/fill 轨道、
  white/on_accent 旋钮与 focus ring；新增 `ui.toggle_c`/cpp 与静态测试，
  扩展 `ui.button_wayland` 绘制 Toggle，更新 UI ABI 符号/头快照。
  CTest dev 30、static 43、image 34、image-static 49。
- 2026-12-17：公开 UI Slider 子集：新增 `include/libliui/ui/slider.h`/
  `slider.hpp`，C ABI `libliui_ui_slider_measure`/`draw`，C++26
  `SliderDesc`/`measure_slider`/`draw_slider`；value 归一化、可配置
  width/height（默认 160×28）、hover/pressed/focus/disabled、accent/普通
  填充；轨道使用 press/fill、填充 accent/text、白色或 faint 旋钮与主题
  焦点环。新增 `ui.slider_c`/cpp 与静态测试，扩展 `ui.button_wayland` 绘制
  Slider，更新 UI ABI 符号/头快照。CTest dev 32、static 47、image 36、
  image-static 53。
- 2026-12-17：公开 UI Chip 子集：新增 `include/libliui/ui/chip.h`/
  `chip.hpp`，C ABI `libliui_ui_chip_measure`/`draw`，C++26
  `ChipDesc`/`measure_chip`/`draw_chip`；支持 label/lead/trail 图标、
  selected、hover/pressed/focus/disabled、34px 默认高度，selected 使用
  accent tint，前景主题 text/text_dim/faint；扩展 `ui.button_wayland` 的
  measure/draw 与非法高度覆盖，更新 UI ABI 符号/头快照。CTest 计数不变：
  dev 32、static 47、image 36、image-static 53。
- 2026-12-17：公开 UI Checkbox 子集：新增 `include/libliui/ui/checkbox.h`/
  `checkbox.hpp`，C ABI `libliui_ui_checkbox_measure`/`draw`，C++26
  `CheckboxDesc`/`measure_checkbox`/`draw_checkbox`；18px 方框、check SVG
  图标、可选 label、checked、hover/pressed/focus/disabled、28px 默认高度；
  扩展 `ui.button_wayland` 的 measure/draw 与非法高度覆盖，更新 UI ABI
  符号/头快照。CTest 计数不变：dev 32、static 47、image 36、image-static 53。
- 2026-12-17：可选 net 模块（同步 HTTP(S)）：新增 `LIBLIUI_BUILD_NET`
  （默认关闭）与独立 `libliui_net`/`libliui_net_static` target，公开
  `include/libliui/net/http.h`/`http.hpp`；基于系统 libcurl easy API，
  C ABI 提供 perform/response_destroy/result_message，C++26
  Request/Response/perform/get/post；仅允许 http,https，method 默认 GET，
  headers 换行分隔，timeout 默认 30s，返回状态码/头/体；每个请求独立 handle、
  `curl_global_init` 通过 once 保护并设 `CURLOPT_NOSIGNAL`；新增
  `net`/`net-static` 预设、loopback HTTP 测试与 `net.abi_*`；记录 libcurl
  许可。CTest：net 35、net-static 51；base dev/static 不变。
- 2026-12-17：公开 UI TextField 子集：新增
  `include/libliui/ui/text_field.h`/`text_field.hpp`，C ABI
  `libliui_ui_text_field_measure`/`draw`，C++26 `TextFieldDesc`/
  `measure_text_field`/`draw_text_field`；支持 value/placeholder/icon/
  shortcut/secret、focus/hover/disabled、40px 默认高度、label 文本度量、
  faint 占位符与快捷键、焦点 accent 描边/焦点环、value clip 与 secret
  遮蔽；扩展 `ui.button_wayland` 的 measure/draw 与非法高度覆盖并增大测试
  窗口，更新 UI ABI 符号/头快照。CTest 计数不变：dev 32、static 47、
  image 36、image-static 53、net 35、net-static 51。
- 2026-12-17：公开 UI Link 子集：新增 `include/libliui/ui/link.h`/
  `link.hpp`，C ABI `libliui_ui_link_measure`/`draw`，C++26
  `LinkDesc`/`measure_link`/`draw_link`；label 非空，支持 text role/主题颜色
  token、hover 时改用 text 颜色并绘制下划线、focus 焦点环、disabled faint；
  高度取文本行高；扩展 `ui.button_wayland` 的 measure/draw 覆盖，更新 UI
  ABI 符号/头快照。CTest 计数不变。
- 2026-12-17：公开 UI Tabs 子集：新增 `include/libliui/ui/tabs.h`/
  `tabs.hpp`，C ABI `libliui_ui_tabs_measure`/`draw`，C++26
  `TabsDesc`/`measure_tabs`/`draw_tabs`；label/label_lengths 并行数组、
  selected/hovered（-1 可空）、focus/disabled、固定 16px gap、选中 2px
  accent 下划线、out-of-rect clip 与 selected tab 焦点环；扩展
  `ui.button_wayland` 的 measure/draw 覆盖并增大测试窗口，更新 UI ABI
  符号/头快照。CTest 计数不变。
- 2026-12-17：KWin 触控端到端：新增 test-only
  `protocols/fake-input.xml`（KDE Plasma Wayland Protocols，
  LGPL-2.1-or-later）、`libliui_fake_input_injector` 与
  `libliui_touch_e2e_test`，以及 `tests/integration/touch_wayland.sh`；
  在 KWin 6.8.4 虚拟会话中通过 `org_kde_kwin_fake_input` 注入 touch
  down/motion/up，公开 core 全屏窗口收到事件并退出 0。协议/许可证登记见
  NOTICE；测试目标仅 BUILD_TESTING 构建，不加入 CTest 计数。
- 2026-12-17：KWin pointer lock/confine 端到端：扩展
  `libliui_fake_input_injector` 支持 `pointer-lock`/`pointer-confine`，
  新增 `libliui_pointer_e2e_test` 与 `tests/integration/pointer_wayland.sh`；
  在 KWin 6.8.4 虚拟会话中于 pointer enter 设置公开 constraint，验证
  locked + relative_motion 与 confined + bounded pointer motion；同一 fake
  input 协议/许可登记，测试目标不计入 CTest。CTest 计数不变。
- 2026-12-17：KWin 跨窗口拖拽端到端：扩展
  `libliui_fake_input_injector` 支持 `drag`（press + absolute drag +
  release），新增 `libliui_drag_e2e_test` 与
  `tests/integration/drag_wayland.sh`；在 KWin 6.8.4 虚拟会话中于 800×800
  窗口 A press 后拖到全屏窗口 B 上方，验证 A 收到越界 motion/release/leave
  后 B 才 enter，拖拽期间 B 无 pointer 事件。测试目标不计入 CTest。
- 2026-12-17：公开 UI Segmented 子集：新增
  `include/libliui/ui/segmented.h`/`segmented.hpp`，C ABI
  `libliui_ui_segmented_measure`/`draw`，C++26 `SegmentedDesc`/
  `measure_segmented`/`draw_segmented`；label 数组、equal/proportional
  布局、selected/hovered（-1 可空）、focus/disabled、34px 默认高度、FILL
  背景、ELEVATED selected 滑块、选中/悬停文本色、clip 与 selected cell
  焦点环；扩展 `ui.button_wayland` 并更新 UI ABI 基线。CTest 计数不变。
- 2026-12-17：HDR/宽色域窗口图像描述子集：新增 `wp_color_manager_v1` v3
  绑定与 feature 位掩码、公开 `libliui_core_window_set_color_mode`
  （DEFAULT/Windows-scRGB 线性/Windows-BT.2100 PQ）、`ColorEvent` 回调；
  `create_windows_scrgb`/`create_windows_bt2100` 的 ready2/failed 异步状态，
  ready 后设置 surface image description；新增 `color_e2e` 与
  `tests/integration/color_wayland.sh`，KWin 6.8.4 虚拟会话两种模式均
  applied。新增 `docs/COLOR-MANAGEMENT.md`；核心 ABI 头部快照更新，CTest
  计数不变。
- 2026-12-17：公开 UI Spinner/Skeleton 与 UI Canvas arc：新增
  `libliui_ui_canvas_draw_arc`、`libliui_ui_spinner_draw`/
  `libliui_ui_skeleton_draw` 与 C++26 `SpinnerDesc`/`SkeletonDesc`；Spinner
  用 theme token 圆弧与 phase，Skeleton 用静态主题色填充；扩展 KWin
  控件测试与 UI ABI 基线。CTest 计数不变。
- 2026-12-17：可选 icons 模块：新增 `LIBLIUI_BUILD_ICONS` 与
  `libliui_icons`/`libliui_icons_static` 独立 target，公开
  `include/libliui/icons/svg.h`/`svg.hpp`；复用已 vendored nanosvg 做
  SVG 按比例居中栅格化，输出预乘 RGBA8；新增 `icons`/`icons-static`
  预设、ABI 基线、安装 pc/CMake target 与测试；普通 dev/static 计数不变。
- 2026-12-17：可选媒体基础模块：新增 `LIBLIUI_BUILD_MEDIA` 与
  `libliui_media_core`/`libliui_media_core_static` 独立 target，公开
  `include/libliui/media/core.h`/`core.hpp`；单曲目元数据拷贝、
  STOPPED/PLAYING/PAUSED/ENDED 状态机、play/pause/stop/finish/seek、
  position/duration/has_track 与 C++26 `Session`/`Track`；新增
  `media`/`media-static` 预设、ABI 基线、安装 pc/CMake target 与测试。
  不包含解码器、音频输出或队列；普通 dev/static 计数不变。
- 2026-12-17：公开 UI Menu 绘制子集：新增
  `include/libliui/ui/menu.h`/`menu.hpp`，C ABI
  `libliui_ui_menu_measure`/`draw`，C++26 `MenuDesc`/`MenuItem`/
  `measure_menu`/`draw_menu`；label/icon 并行数组、disabled/checked/
  danger/separator、hover/focused 行高亮、check 图标、焦点环与菜单/标签
  clip；扩展 KWin 控件测试与 UI ABI 基线。CTest 计数不变。
- 2026-12-17：公开 UI Tooltip/Toast 绘制子集：新增
  `include/libliui/ui/tooltip.h`/`tooltip.hpp` 与
  `toast.h`/`toast.hpp`，C ABI `libliui_ui_tooltip_measure`/`draw`、
  `libliui_ui_toast_measure`/`draw` 与 C++26 `TooltipDesc`/`ToastDesc`；
  Tooltip 为 caption 文本气泡，Toast 为图标+文本通知卡片并支持 error 色；
  扩展 KWin 控件测试与 UI ABI 基线。CTest 计数不变。
- 2026-12-17：公开 UI Canvas shadow/gradient：新增
  `libliui_ui_canvas_draw_shadow` 与
  `libliui_ui_canvas_fill_gradient`（C++26 `Canvas::draw_shadow`/
  `fill_gradient`）；Menu/Tooltip/Toast 使用公开 shadow 绘制与内部一致的两层
  投影；扩展 KWin 控件测试与 UI ABI 基线。CTest 计数不变。
- 2026-12-17：可选音频解码模块：新增 `LIBLIUI_BUILD_MEDIA_AUDIO_DECODE`
  与 `libliui_media_audio_decode`/`_static` 独立 target，使用系统
  libsndfile 同步解码音频文件为交错归一化 float32 PCM；公开
  `include/libliui/media/audio_decode.h`/`audio_decode.hpp`、C ABI/C++26
  封装与 ABI 基线；`media`/`media-static` 预设加入解码模块，计数变为
  38/38 与 55/55；新增 libsndfile 许可证登记。
- 2026-12-17：HDR 输出颜色查询：新增 public `include/libliui/core/color.h`/
  `color.hpp` 与 C++26 `Application::output_count`/`output_name`/
  `query_output_color`；C ABI 枚举输出、查询
  `wp_color_management_output_v1` image description 并收集
  primaries/transfer/luminances/target/ICC 字段；新增 KWin
  `color_output_wayland.sh` 集成测试，Virtual-0 返回 fields=0x1f7。
  core ABI 符号/头快照更新，CTest 计数不变。
- 2026-12-17：HDR/宽色域 Display P3 模式：记录 KWin color manager 的
  named primaries/transfer 位掩码，新增 `Display P3 + gamma22` 的
  parametric image description（`LIBLIUI_CORE_COLOR_MODE_DISPLAY_P3`），
  扩展 `color_wayland` 模式 e2e；mode=3 applied，CTest 计数不变。
- 2026-12-17：公开 UI Dialog 绘制子集：新增
  `include/libliui/ui/dialog.h`/`dialog.hpp`，C ABI
  `libliui_ui_dialog_measure`/`draw` 与 C++26 `DialogDesc`；固定 400px 宽、
  标题、显式换行 detail、primary action/ghost cancel 按钮、两层阴影与 clip；
  扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI TextArea 绘制子集：新增
  `include/libliui/ui/text_area.h`/`text_area.hpp`，C ABI
  `libliui_ui_text_area_measure`/`draw` 与 C++26 `TextAreaDesc`；显式换行
  多行文本、placeholder、hover/focus/disabled、固定测量宽度、行数高度、
  文本 clip 与焦点环；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：可选媒体播放器模块：新增 `LIBLIUI_BUILD_MEDIA_PLAYER`
  （要求 media_core）与 `libliui_media_player`/`_static` target，在
  media_core 之上维护队列拷贝/当前索引/repeat(off/all/one) 与
  play_index/play/pause/stop/finish/seek/next/previous；C ABI/C++26 封装、
  ABI 基线与测试；`media`/`media-static` 预设加入 player，计数变为
  41/41 与 59/59。
- 2026-12-17：HDR preferred color feedback：新增
  `libliui_core_window_query_preferred_color` 与 C++26
  `Window::query_preferred_color`/`PreferredColorEvent`；将 output/preferred
  共用的 image description info 解析抽到 `ColorInfoQuery`；KWin 窗口返回
  fields=0x1f7；CTest 计数不变。
- 2026-12-17：自定义参数化 image description：新增
  `LIBLIUI_CORE_COLOR_MODE_CUSTOM` 与
  `libliui_core_window_set_color_description`/C++26
  `Window::set_color_description(ColorDescription)`；named primaries/transfer
  与可选 primary luminances，KWin custom mode=4 applied；ABI 头快照更新。
- 2026-12-17：可选本地媒体扫描模块：新增 `LIBLIUI_BUILD_MEDIA_LOCAL`
  （需 media_core）与 `libliui_media_local`/`_static` target，使用系统
  TagLib 扫描目录并回调 path/URI/title/artist/时长；C ABI/C++26 封装、ABI
  基线与测试；`media`/`media-static` 预设加入 local，计数变为 44/44 与
  63/63；新增 TagLib 许可证登记。
- 2026-12-17：可选 PipeWire 音频输出模块：新增
  `LIBLIUI_BUILD_MEDIA_AUDIO_OUTPUT` 与
  `libliui_media_audio_output`/`_static` target；拉取回调式交错 float32
  输出、start/stop/state、C ABI/C++26 封装与测试；`media`/`media-static`
  预设加入 audio_output，计数变为 47/47 与 67/67；新增 PipeWire MIT 登记。
- 2026-12-17：公开 UI Select 绘制子集：新增
  `include/libliui/ui/select.h`/`select.hpp`，C ABI
  `libliui_ui_select_measure`/`draw` 与 C++26 `SelectDesc`；value/
  placeholder、hover/focus/disabled、chevron-down、160px 最小宽度、固定
  40px 高、文本 clip 与焦点环；扩展 KWin 控件测试与 UI ABI 基线，CTest
  计数不变。
- 2026-12-17：公开 UI Label 绘制子集：新增
  `include/libliui/ui/label.h`/`label.hpp`，C ABI
  `libliui_ui_label_measure`/`draw` 与 C++26 `LabelDesc`；text role/theme
  color、左/中/右对齐、显式换行、测量与 clip；扩展 KWin 控件测试与 UI
  ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Scrollbar 绘制子集：新增
  `include/libliui/ui/scrollbar.h`/`scrollbar.hpp`，C ABI
  `libliui_ui_scrollbar_measure`/`draw` 与 C++26 `ScrollbarDesc`；垂直/
  水平、value/extent、hover/dragging/disabled、轨道/滑块几何；扩展 KWin
  控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Progress 绘制子集：新增
  `include/libliui/ui/progress.h`/`progress.hpp`，C ABI
  `libliui_ui_progress_measure`/`draw` 与 C++26 `ProgressDesc`；value
  钳制、默认 240×8、轨道/填充、disabled；扩展 KWin 控件测试与 UI ABI
  基线，CTest 计数不变。
- 2026-12-17：可选媒体 UI 模块：新增 `LIBLIUI_BUILD_MEDIA_UI` 与
  `libliui_media_ui`/`_static` target，NowPlaying 卡片使用公开 UI
  Label/Progress/Canvas；C ABI/C++26 封装、ABI 基线与 Wayland 测试；
  `media`/`media-static` 预设加入 media_ui，计数变为 50/50 与 71/71。
- 2026-12-17：可选本地 provider 模块：新增
  `LIBLIUI_BUILD_MEDIA_PROVIDERS`（需 media_local）与
  `libliui_media_providers`/`_static` target，在 media_local 回调上按
  title/artist/path 做 ASCII 大小写不敏感 query 过滤；C ABI/C++26 封装、
  ABI 基线与测试；`media`/`media-static` 预设加入 providers，计数变为
  53/53 与 75/75。
- 2026-12-17：公开 UI Badge 绘制子集：新增
  `include/libliui/ui/badge.h`/`badge.hpp`，C ABI
  `libliui_ui_badge_measure`/`draw` 与 C++26 `BadgeDesc`；neutral/
  accent/danger tone、固定 20px 高、label width+16px、micro 居中与 clip；
  扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Radio 绘制子集：新增
  `include/libliui/ui/radio.h`/`radio.hpp`，C ABI
  `libliui_ui_radio_measure`/`draw` 与 C++26 `RadioDesc`；18px 圆形、
  checked 内点、hover/pressed/focus/disabled、标签与焦点环；扩展 KWin
  控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Avatar 绘制子集：新增
  `include/libliui/ui/avatar.h`/`avatar.hpp`，C ABI
  `libliui_ui_avatar_measure`/`draw` 与 C++26 `AvatarDesc`；圆形头像、
  短 label、neutral/accent/danger tone、默认 32px、居中裁剪；扩展 KWin
  控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Banner 绘制子集：新增
  `include/libliui/ui/banner.h`/`banner.hpp`，C ABI
  `libliui_ui_banner_measure`/`draw` 与 C++26 `BannerDesc`；可选 title/
  message/icon、neutral/accent/danger tone、显式换行、360px 宽卡片；
  扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：ICC image description API：新增
  `LIBLIUI_CORE_COLOR_MODE_ICC`、`libliui_core_window_set_color_icc` 与
  C++26 `Window::set_color_icc`；检查 `icc_v2_v4` feature，memfd 写 ICC
  profile 后通过 ICC creator 提交；KWin 6.8.4 未广告该 feature，测试跳过并
  输出成功路径未验证。
- 2026-12-17：公开 UI Icon 绘制子集：新增
  `include/libliui/ui/icon.h`/`icon.hpp`，C ABI
  `libliui_ui_icon_measure`/`draw` 与 C++26 `IconDesc`；name/size/theme
  color、默认 20px；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI NumberInput 绘制子集：新增
  `include/libliui/ui/number_input.h`/`.hpp`，C ABI
  `libliui_ui_number_input_measure`/`draw` 与 C++26 `NumberInputDesc`；
  减/加按钮、value/min/max/step/decimals/suffix、hover/focused/disabled
  与边界禁用；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：可选远端 media provider 模块 `libliui_media_net`：新增
  `include/libliui/media/net.h`/`.hpp`，C ABI `libliui_media_net_search`/
  `result_message` 与 C++26 `RemoteProviderQuery`；基于 libliui_net 的
  同步 HTTP(S) JSON `tracks` 搜索、percent-encoded `q`、headers、回调
  轨道、malformed/非 2xx 错误；共享/静态 target、pkg-config、ABI 头/符号
  基线与媒体预设；无账号存储或重试。
- 2026-12-17：公开 core Canvas 四角独立圆角填充：新增
  `libliui_core_canvas_fill_rect_radii` 与 C++26 `Canvas::fill_rect_radii`；
  radii 顺序 TL/TR/BR/BL、有限且 >=0；扩展 Canvas 测试与 core ABI 基线。
- 2026-12-17：公开 core Canvas wave 原语：新增
  `libliui_core_canvas_draw_wave`，C++26 `Canvas::draw_wave`；filled 为
  左侧逻辑像素并钳制，amplitude/wavelength/phase 与双色 foreground/rest；
  扩展 Canvas 测试与 core ABI 基线。
- 2026-12-17：公开 core Canvas 角度渐变与 shimmer：新增
  `libliui_core_canvas_fill_rect_gradient_angled`/`draw_shimmer` 与
  `libliui_core_shimmer`，C++26 `Canvas` 同步封装；角度渐变为绕矩形中心
  顺时针弧度；扩展 Canvas 测试与 core ABI 基线。
- 2026-12-17：公开 core Canvas 旋转矩形与横向渐变：新增
  `libliui_core_canvas_fill_rect_rotated`/`stroke_rect_rotated`/
  `fill_rect_gradient_horizontal`，C++26 `Canvas` 同步封装；旋转角为
  绕矩形中心顺时针弧度；扩展 core Canvas 测试、ABI 符号/头快照。
- 2026-12-17：公开 core Canvas 阴影变体：新增
  `libliui_core_canvas_draw_shadow_rotated`/`draw_shadow_cutout` 与
  C++26 封装；旋转阴影角为绕中心顺时针弧度，cutout 遮罩圆角矩形内部；
  扩展 Canvas 测试与 core ABI 基线。
- 2026-12-17：可选 media accounts 模块 `libliui_media_accounts`：新增
  `include/libliui/media/accounts.h`/`.hpp`，C ABI
  `libliui_media_accounts_*` 与 C++26 `Account`/`Accounts`；内存账号表、
  id 唯一替换、set/remove/count/get/find、token 尽力擦除；共享/静态
  target、pkg-config、ABI 基线与媒体预设；不做持久化/OS keyring/OAuth。
- 2026-12-17：黄历日期范围搜索：新增
  `libliui_ui_calendar_search`/C++26 `search_almanac`；闭区间逐日计算黄历，
  对字段/神煞/宜忌做 ASCII 不区分大小写子串匹配并回调，out_matches 可空；
  扩展 ui_calendar ABI 与测试、文档；不包含设置/打印排版。
- 2026-12-17：App 层富文本基础：core 新增 `libliui_text_style` bold/underline
  flag、`libliui_core_text_run` 段落 measure/draw/hit-test（复用
  UAX #9/#14、HarfBuzz，颜色/下划线/tag 不拆 shaping，字体大小/字重变化才拆）；
  UI 新增只读 `Document` block/run 模型、主题 role/color、自动折行、link
  命中与 C++26 封装；draw-only，无光标/选择/焦点/AT-SPI。测试并入
  `core.cpp_application` 与 `ui.canvas_cpp`，ABI 快照已更新。
- 2026-12-17：公开 UI DocumentTable：row-major Document cells、显式列宽、
  按内容测量行高、selected HOVER 底、行分隔、整格/run link 命中与 C++26
  封装；不含 span/排序/编辑/滚动/选择事件；ABI/头快照、安装 smoke、测试与
  文档更新。
- 2026-12-17：公开交互辅助：core run 段落字节位置/bidi 选择矩形，
  Document block/byte 位置与选择高亮（25% accent），DocumentTable cell
  row/column 命中，Splitter 拖动 ratio；应用仍持有输入/焦点/选择状态；
  ABI/头快照、安装 smoke、测试与文档更新。
- 2026-12-17：奇门历史列表滚动：最近 8 条一页，滚轮/PageUp/PageDown
  翻页，键盘选中时自动保证可见；history_first 偏移不改变存储格式；
  12 条历史 + 历史面板点击在 KWin 中渲染。
- 2026-12-17：公开无障碍 Text 请求：`take_text_selection_requests` /
  `take_text_scroll_requests` 回调；奇门备注编辑发布 604 TEXT_FIELD；
  纯追加 ABI，未改已有节点结构。
- 2026-12-17：阶段集中验证（代码 ee40993）：本地/路由器 121/121、
  GitHub CI success、install smoke 7/7；通用表格编辑状态机与原生 backdrop
  记为后续边界；App/公开无障碍/历史存档主链路已完成。
- 2026-12-17：修复 Notepad 输入法切回英文残留 preedit：text-input-v3 每次 done
  复位置空 preedit 是权威状态，回调不能把空串 reset 成“无更新”；改为始终
  emplace 事件值，并加 `ui.accessibility` 空 preedit 回归。
- 2026-12-17：修复多设备输入仲裁：空闲 TouchPointer/TabletPointer 不再写入
  鼠标 FrameInput，避免 `left_down` 被清掉导致 Notepad 菜单按钮按下后无点击；
  `ui.input` 增加回归。
- 2026-12-17：Notepad 改经典菜单式：去掉工具栏/大标题，文件/编辑/格式/查看/
  帮助菜单、模态路径打开/另存为、撤销重做、查找/F3、自动换行、字体大小、
  超采样、状态栏；内部 Ui 补 `text_area(wrap)` 与 `focus_id`；无公开 ABI。
- 2026-12-17：新增原生 Notepad Demo（`examples/notepad`）：内部即时 UI 做
  文本编辑/IME/剪贴板，core Canvas 自绘标题与超采样/字影；顶部路径栏
  作为轻量文件打开/保存，无公共 ABI 变化；`libliui_notepad_demo`。
- 2026-12-17：默认外观过渡规范：内部 Ui 新增 `appearance`/`appearance_color`
  （默认 pace::steady 175ms + ease::standard，theme.motion 缩放，首次直取目标，
  重定向从当前值续接，motion=0 立即）；阴影开关的 alpha/blur/offset 已接入，
  今后自绘元素改变颜色/透明度/缩放/显隐必须走同一路径，不能硬切。
- 2026-12-17：修复阴影下拖动字号卡顿：阴影 mask 从正文超采样分辨率解耦，
  固定目标分辨率栅格+模糊、去掉阴影亚像素相位；4× 正文仍保留。面板字号
  整数吸附。Debug/4× 粗略测量逐字号阴影开关 CPU 成本一致（约 11ms/次），
  避免每帧 16× 高分辨率 blur 与 shadow atlas 抖动；无公开 ABI。
- 2026-12-17：Notepad 格式菜单增加“阴影...”可拖动浮层：标题栏拖动（clamp
  窗口内）、字号、超采样、文本阴影开关和预览；内部 Ui 新增
  `set_text_area_shadow` 让编辑器正文可切换预模糊阴影；无公开 ABI。
- 2026-12-17：修复 4x 文本超采样锯齿：高分辨率 glyph 缩回时单次双线性采样只覆盖
  2x2 texel，4x 漏掉 12 个 texel；shader 对 3x/4x 做盒式降采样（3x=3x3 tap，
  4x=2x2 个各覆盖 2x2 的双线性组），2x 保持一次双线性；atlas 边框 1→2 texel；
  Notepad 加 `--text-oversample`。参考 FreeType 文本渲染文章与 stb_truetype
  的 oversampling 说明。
  - FreeType: https://freetype.org/freetype2/docs/hinting/text-rendering-general.html
  - stb_truetype: https://github.com/nothings/stb/blob/master/stb_truetype.h
- 2026-12-17：文本字形超采样：Canvas 级 1..4 factor，默认 1；字形按
  高分辨率栅格后缩回，不改变 shaping/测量；阴影 atlas 同步；仅文字；
  新增 `libliui_core_canvas_set_text_oversample` 追加 ABI。
- 2026-12-17：图片/纹理阴影也统一为预模糊 alpha 副本：纹理创建保留
  alpha；draw_texture_shadow 按 blur 缓存 R8 shadow texture；与文字共享
  blur_alpha_mask；彩色 glyph 仍 mask fallback。
- 2026-12-17：单色文字阴影响应“边缘投影”：新增独立 shadow atlas，
  CPU 预模糊 glyph mask（按 glyph/size/blur 缓存），Painter 仅一次 glyph 采样；
  不再使用 mask_shadow 网格叠影。纹理/彩色 glyph 仍保留 mask 路径。
- 2026-12-17：阴影质量：5×5 高斯采样产生矩阵点阵；改为 17×17
  稠密高斯（step=blur/8）并取消阴影 dither；默认截图平滑通过。
- 2026-12-17：修复文字/纹理阴影不可见：mask_shadow_buffer 把宽高误传为
  emit 的 x1/y1，导致 rect 负宽高被裁掉；现改为正确角点。
- 2026-12-17：字影面板可拖动：新增面板位置、标题栏拖动状态与
  窗口内 clamp；滑块拖动独立，避免冲突；App 层 Canvas 自绘命中演示。
- 2026-12-17：Demo 字影拖动控件：顶部“字影”按钮开关阴影，浮动面板复用
  公开 Slider 绘制；拖动浓度/阴影 X/Y/扩散并实时改变九宫字形阴影；
  仅 App 层，无 ABI 变化；实际窗口截图。
- 2026-12-17：共享原生阴影能力：新增 `libliui_shadow`、
  `libliui_core_canvas_draw_text_shadow`、`libliui_core_canvas_draw_texture_shadow`；
  renderer 新增 mask_shadow primitive，文字 glyph 与纹理共用；保持
  `libliui_text_style`/`libliui_core_text_run` 布局不变（不能把 shadow 直接塞进
  text_style，否则 text_run 的 tag 偏移破坏 ABI）；默认关闭。
- 2026-12-17：默认 Select 立体外观：与 Button 同样增加软阴影、上下
  渐变和内描边；时间选择器字段与盘型下拉触发器同步采用；无 ABI 变化。
- 2026-12-17：按钮默认外观与状态提示：Button 绘制增加轻阴影、上下
  渐变和内描边（不改 ABI/状态枚举）；状态文本移到 y=82 独立行，避免
  与工具栏按钮重叠；实际截图核对。
- 2026-12-17：九宫布局按 Qt 版重排：八宫按三行符号布局，中宫留空；
  暗干移出到九宫外带，驿马角标；去掉宫号/宫名/“天地暗”行内标签；
  实际 KWin 截图核对；仅 App 层变化。
- 2026-12-17：下拉 hover 高亮 bug：高亮 y 使用绝对选项索引导致长列表
  高亮跑到弹层外；改为 highlight - time_menu_first 的可见行坐标。
- 2026-12-17：交互 hov动画：AnimatedFloat 驱动时间/盘型下拉高亮滑动，
  工具栏和宫位增加 hover 状态；App 层动画，无 ABI 变化。
- 2026-12-17：时间选择器自适应与下拉：DateTimePicker 按字体/主题计算字段
  宽度（保留 year:field=1.3125:1），新增 `date_time_picker_field_rect`；
  App 使用测量宽度并实现点击字段后的值列表弹层（年/月/日/时/分）。
- 2026-12-17：Demo 范围收敛：`pan_types` 改为时盘/刻盘两种；工具栏盘型
  使用公开 `Select` 触发器 + App 下拉弹层（时盘/刻盘），不再循环六盘型；
  帮助面板移除未暴露盘型说明；命理/穿壬/山向/心盘代码保留作后续扩展。
- 2026-12-17：窗口装饰补齐：qimen App 创建窗口后调用公开
  `set_decoration_mode(server_side)`，并设置 `app_id=libliui-qimen`；KWin
  实际截图确认标题栏/最小化/最大化/关闭出现。core 默认 CSD 约定未改。
- 2026-12-17：右侧详情乱码修复：`draw_details` 的本地动态字符串在
  Document 绘制前提前离开作用域，导致 `DocumentRun` 的 string_view 悬空；
  提升到函数作用域后实际 KWin 窗口截图确认乱码消失。
- 2026-12-17：默认主题改为 light（AppState/Settings/设置 JSON 缺省都
  为 false）；当前用户 settings.json 已切换为 false 并重启验证。
- 2026-12-17：穿壬参数编辑器无障碍：字段 1130..1134、按钮 1100..1121；
  DoAction 路由到字段切换/应用/取消；--chuanren-params KWin 渲染通过。
- 2026-12-17：穿壬起课参数编辑器：F3 打开；用神/贵人/年命/起课法/
  自选局五项，方向键/Tab 切字段，左右改值，Enter 应用，Esc 取消；
  --chuanren-params KWin 渲染通过。
- 2026-12-17：心盘存档持久化：ArchiveData 增 xinpanFill/xinpanCells；
  存盘写字段，读盘恢复并重放；旧存档缺省兼容；storage test 通过。
- 2026-12-17：奇门选项持久化补齐：设置/历史/存档 JSON 增 degree、
  shanxiangVariant、shanxiangYear、guiRen、shiKe、ziJu、jinkouJiangMode、
  yongShen、nianMing 并进行范围校验；storage test 通过。
- 2026-12-17：心盘编辑器无障碍：发布字段 1030..1034 与按钮 1000..1022；
  DoAction 路由到字段切换/应用/取消/推算全盘；--xinpan-editor KWin 渲染通过。
- 2026-12-17：奇门心盘编辑历史持久化：HistoryEntry 增 xinpanFill/
  xinpanCells；App 在 rebuild 后重放；时间/局/盘型切换清空；历史保存/
  导入/导出往返；storage test 通过。
- 2026-12-17：奇门命理姓名：F2 打开 TextField 编辑器，Enter 保存/
  Esc 取消；写入 options.name 并 rebuild；无障碍节点 605；--name-editor
  KWin 渲染通过。
- 2026-12-17：奇门命理出生时间：命理盘的时间选择器/工具栏/无障碍字段
  编辑 options.mingli_time；历史/设置/存盘 JSON 增 gender/name/mingliTime；
  storage test 与 KWin panType=6 渲染通过。
- 2026-12-17：奇门命理表键盘焦点：新增 FocusTarget::mingli；Tab 在板内
  循环，方向键移动单元格、Enter 激活大运行；绘制 accent 焦点环；
  KWin panType=6 --mingli-dayun 渲染通过。
- 2026-12-17：奇门心盘单宫编辑：E 打开编辑器，五个字段（八神/九星/八门/
  天盘干/地盘干）方向键/Tab 切换、左右改值；Enter 应用、F5 以锚点宫
  推算全盘、Esc 取消；新增 `--xinpan-editor` 调试参数；KWin 渲染通过。
- 2026-12-17：奇门历史面板无障碍：历史动作 600..603 与可见行 700+历史
  index 节点；App 动作路由导出/导入/删除/排序与载入；KWin 渲染通过。
- 2026-12-17：公开无障碍 Value 请求：`take_value_requests` 回调提供
  node id + normalized value；C++ 封装；App 路由 slider 400 分栏、时间字段
  130..134；Text 请求后续。
- 2026-12-17：公开无障碍 DoAction 请求：`take_activation_requests` 回调
  取出队列；C++ `AccessibilityBridge` 封装；奇门 App 将按钮/宫位/焦点 id
  路由到现有动作；Value/Text 请求公开消费后续。
- 2026-12-17：奇门 App 无障碍节点树：创建公开 AccessibilityBridge，帧内
  发布窗口/存盘读盘/盘型按钮/时间字段/九宫/分栏/盘面摘要节点；start
  失败不影响 UI；KWin 渲染通过。
- 2026-12-17：公开无障碍节点快照桥接：`libliui_ui_a11y_*`（create/
  start/stop/update/destroy）与 C++ `AccessibilityBridge`；复用内部 AT-SPI
  bridge；App 尚未发布节点树；新增 ABI 符号/头快照与测试。
- 2026-12-17：奇门帮助面板：F1 切换右侧快捷键说明，Esc 在帮助可见
  时先关闭帮助；KWin 渲染通过。
- 2026-12-17：奇门盘面摘要复制：C 调用公开 Window::copy_text，复制
  ChartData::to_accessible_summary()；状态显示成功/失败；KWin 渲染通过。
- 2026-12-17：奇门命理性别：明细显示乾造/坤造；`[`/`]` 切换
  options.gender 并重排；状态显示；KWin panType=6 渲染通过。
- 2026-12-17：奇门穿壬快捷键：`[`/`]` 贵人（自动/阳贵/阴贵）、`,`/`.`
  时家/刻家、`-`/`=` 自选局；重排并显示状态；详情增加提示；KWin 渲染通过。
- 2026-12-17：奇门山向快捷键：`[`/`]` 调向度、`,`/`.` 调副盘、
  `-`/`=` 调年份，重排并状态显示；details 增加快捷键提示；KWin 渲染通过。
- 2026-12-17：奇门命理流时：选中流日后追加 2 列流时表（时/干支）；
  与运程视图其他表共用 ScrollArea；KWin 渲染通过。
- 2026-12-17：奇门命理流日：选中流月后显示 3 列流日表（日/公历/干支），
  缓存行矩形并点击设置 mingli_day；选中年/月变化重置 day；编译和 KWin 渲染通过。
- 2026-12-17：奇门命理流月选择：缓存流月表行矩形，pointer 按滚动偏移
  命中；点击流月行设置 mingli_month/mingli_year 并高亮选中月；KWin 渲染通过。
- 2026-12-17：奇门命理流月表：运程视图追加 4 列流月表（公历月/节气/干支），
  与流年表共同置于 ScrollArea；KWin panType=6 --mingli-dayun 渲染通过。
- 2026-12-17：公开 DocumentTable cell_neighbor：`cell_neighbor` 按
  up/down/left/right 在可见单元格间移动，隐藏单元格解析 origin；C++
  `document_table_cell_neighbor`；补 ABI 符号/头快照与测试。
- 2026-12-17：奇门命理大运/流年选择：draw 缓存表格行矩形（cell_rect），
  pointer 按滚动偏移命中；点击大运行切换 dayun 并重建流年，点击流年行选年份；
  选中行通过 DocumentTable cell selected 高亮；KWin 渲染通过。
- 2026-12-17：奇门穿壬外环：ChuanRen 盘头部“外环/主表”切换；5 列
  DocumentTable 显示 12 位天盘支/干/天将/建除，ScrollArea 滚动；新增
  --chuanren-ring 启动参数；KWin 渲染通过。
- 2026-12-17：奇门命理大运/流年：MingLi 盘头部“运程/主表”按钮切换；
  5 列 DocumentTable（类别/年/年龄/干支/十神神煞）显示大运与流年，
  ScrollArea 滚动；新增 --mingli-dayun 启动参数用于验证；KWin 渲染通过。
- 2026-12-17：奇门历史排序：历史面板增加收藏优先/最近优先切换；
  history_order 统一影响列表、命中、分页和键盘选中可见性；KWin 渲染通过。
- 2026-12-17：奇门盘型摘要：山向盘显示向度/山名/黄泉/年，穿壬显示
  贵人/用神/年命/三传；用 Document block 绘制；KWin 预置 panType=4/5
  渲染通过。
- 2026-12-17：奇门命理主表：MingLi 盘用公开 DocumentTable 绘制 5 列
  9 行主表（十神/四柱/藏干/纳音/地势/自坐/空亡/神煞）；预置 panType=6
  的设置文件在 KWin 渲染通过；验证 libqimen MingLiData 有数据。
- 2026-12-17：奇门盘面存盘/读盘：storage 增加 save_archive/load_archive
  （chart.json，选项 JSON）；头部“存盘”/“读盘”按钮读取/恢复时间/盘型/局数；
  storage 测试覆盖 archive round-trip，KWin 渲染通过。
- 2026-12-17：奇门 Splitter 键盘焦点：Tab 焦点链加入 Splitter，左右键
  调整 ratio（0.1..0.9）并 persist_settings；指针命中手柄同步焦点；
  使用 SplitterState::focused。KWin 渲染通过。
- 2026-12-17：奇门 App 光标与标题：工具按钮/时间选择器/宫位/历史面板
  pointer，Splitter e-resize，备注编辑 text；窗口标题随盘面时间/盘型更新；
  使用公开 Window::set_cursor/set_title；KWin 渲染通过。
- 2026-12-17：公开 DocumentTable cell_rect：`libliui_ui_document_table_cell_rect`
  返回合并矩形与 origin row/column（隐藏单元格解析到 origin）；C++
  `document_table_cell_rect`；补 ABI 符号/头快照与 ui.canvas_cpp 测试。
- 2026-12-17：奇门历史删除：历史面板底部“删除”按钮与 Delete 键删除
  选中条目，选中项/分页钳制，写回 history.json；KWin 渲染通过，但 fake
  input 点击按钮坐标未验证删除（历史文件未变化）。
- 2026-12-17：公开 DateTimePicker 字段命中 + App 直接时间选择器：
  `libliui_ui_date_time_picker_field_at` 返回 year/month/day/hour/minute
  字段（5=miss）；App 头部绘制公开 DateTimePicker，Tab 进入时间焦点，左右
  换字段、上下调整并重排；更新 ABI 符号/头快照、PUBLIC-UI-CONTRACT。
- 2026-12-17：奇门切片视觉：窗口边缘暗角 backdrop；选中宫 300ms
  accent 闪光，Application::post 帧泵（16ms/300ms deadline）驱动；KWin
  fake input 点击宫位后 rendered 11 frames；不新增 libliui ABI。
- 2026-12-17：奇门历史导出/导入：历史面板底部按钮导出到
  `$XDG_DATA_HOME/libliui-qimen/qimen-history.json`，导入按
  createdAt+title 去重合并；复用存储 JSON；KWin 渲染通过（fake input 点击导出
  未验证到导出文件，按钮几何/点击路径待后续交互测试）。
- 2026-12-17：奇门设置恢复上一盘：settings.json 增加 chart 对象（时间/
  盘型/自定义局数/阴阳），启动时恢复上次选择；rebuild 时写回；storage
  测试覆盖 chart round-trip。
- 2026-12-17：公开 DocumentTable 跨行/跨列：desc 末尾追加
  `cell_row_spans`/`cell_column_spans`（0=1，缺省 1，旧 struct_size 兼容），
  合并布局/绘制/命中；C++ DocumentTableCell 增加 row_span/column_span；
  `ui.canvas_cpp` 覆盖 measure/draw/cell_at；排序/编辑/滚动后续。
- 2026-12-17：奇门切片 App 层键盘焦点：Tab/Shift+Tab 在工具栏按钮/
  九宫/历史列表切换，Left/Right 选按钮，Enter/Space 激活，九宫方向键
  移动选中宫，历史列表上下选择/Enter 载入；焦点视觉用 ButtonState::focused
  和 List focused；应用层持有，不新增 libliui ABI。
- 2026-12-17：奇门历史跨版本迁移：新历史为空时读取旧
  `$XDG_DATA_HOME/DiTianTai/YinPanQiMen/history.json` 并写入新路径；
  仅迁移当前字段子集（extra 字段丢弃）；旧 settings.ini 不迁移；storage
  测试与 KWin 启动迁移验证。
- 2026-12-17：奇门历史备注编辑：公开 TextField + 应用层 text_input/KeyEvent，
  Enter 保存、Esc 取消，写回 history.json；H/N/S 快捷键打开历史、编辑备注、
  保存当前历史；KWin 帧数与指针测试通过，uinput/wtype 键盘注入在虚拟
  KWin 会话未送达（虚拟键盘协议不支持），备注键盘路径未做真机交互验证。
- 2026-12-17：奇门历史收藏：历史面板右键命中条目切换 favorite 并保存，
  List check 图标显示；storage 测试覆盖 favorite round-trip。
- 2026-12-17：奇门原生只读垂直切片：新增可选
  `LIBLIUI_BUILD_QIMEN_EXAMPLE` 示例，使用独立 libqimen/tyme、公开
  core/UI、Document/DocumentTable/Splitter；固定真实 ChartData，KWin
  虚拟会话渲染 2 帧、Escape 退出、应用层指针拖动 handle；记录真实缺口，
  不引入 Qt。
- 2026-12-17：用户确认奇门原生 App 长期综合目标：时间/盘型/局数选择、
  宫位联动、表格 span/排序/编辑/滚动、历史/设置、公开交互/焦点/无障碍、
  主题/动画/backdrop；奇门业务留 App/libqimen。验证节奏改为每轮本地
  构建/测试，路由器 x86-64-v3 与 GitHub CI 集中到阶段末/最终测试；
  文档见 docs/QIMEN-NATIVE-APP.md。
- 2026-12-17：奇门切片 App 状态第一批：时间 ±1 时/±1 日、盘型循环、局数
  自动/阳/阴循环与重排；保留上一盘并显示排盘错误；工具栏使用公开 Button
  绘制、应用层 pointer 命中。所有盘型/局数组合已验证可排盘，KWin 渲染通过。
- 2026-12-17：奇门切片宫位联动：九宫格 pointer 命中选择、选中宫位高亮、
  右侧 Document 宫位详情与盘型标题联动；布局 geometry 与点击判定共用
  palace_grid；KWin 渲染通过。
- 2026-12-17：奇门切片持久化第一批：App 层
  `examples/qimen/storage.{hpp,cpp}` 使用 nlohmann_json；历史
  `$XDG_DATA_HOME/libliui-qimen/history.json` 保存当前时间/盘型/局数并载入
  最近一条；`$XDG_CONFIG_HOME/libliui-qimen/settings.json` 保存主题与
  Splitter 比例；临时文件+rename 写入，JSON 损坏/无效值安全回退；新增
  `qimen.storage` 测试（可选 qimen 构建）。
- 2026-12-17：公开 List 命中辅助与 App 历史面板：`libliui_ui_list_item_at`
  按 48px 行高/8px padding 命中；C++26 `hit_list`；历史面板最近 8 条用
  List 绘制、点击载入；`ui.canvas_cpp` 与 KWin 验证。
- 2026-12-17：公开 UI Splitter：`libliui_ui_splitter_layout/draw/hit`、
  horizontal/vertical、ratio、三矩形几何与 8px 最小命中带；只绘制 handle，
  拖动/焦点/持久化由应用负责；ABI/头快照、安装 smoke、测试与文档更新。
- 2026-12-17：第二验证源完成：OpenWrt 路由器 i5-6402P（x86-64-v3）上的
  Arch 容器通过 `scripts/ci.sh` 全部 10 个预设（32/47/36/53/35/51/35/51/
  88/121）与文档链接检查（29/197）；GitHub Actions 同一代码回归也成功
  （含安装 smoke、asan、media-asan）。记录 docs/CI.md；Docker 29 legacy
  builder 的签名校验挂起通过 run+commit 规避，CPU 已锁最高性能。
- 2026-12-17：公开 UI 边界复核：新增 `docs/PUBLIC-UI-CONTRACT.md`，
  明确 v0.1 只冻结 draw-only 测量/绘制子集；交互/焦点/命中测试/无障碍由
  应用层负责，未来公开交互层作为独立设计阶段；ABI-POLICY 增补 v0.1 冻结
  证据清单；内部 `libliui_ui_internal`/`libliui_ui_atspi` 不属于公开 ABI。
- 2026-12-17：可靠性目标继续：新增 `media.stress`（1000 次 headless
  Application/Player/Library 生命周期）与 `libliui_media_bench`
  （M3U/LRC/JSON/布局/Player/Library/Application CPU 计时）；新增 Release
  `bench` 预设与 `scripts/bench.sh`，默认 `taskset -c 0`；记录
  `docs/PERFORMANCE.md`。media 88/88、media-static 121/121、
  media-asan 88/88。修复 `wp_image_description_v1_listener` 初始化顺序
  告警。
- 2026-12-17：新增 `asan`/`media-asan` 预设与 CI sanitizer 步骤；
  UBSan 发现公开 C ABI 枚举越界读取，`libliui_core_result_message`、
  theme/canvas token/role 参数改为 32 位无符号 ABI 值并在进入 C++ 枚举前
  校验；修复 `ui.theme_c` 复用输出指针导致的测试泄漏。新增
  `media.bad_input`（固定语料 + 512 随机输入）覆盖 M3U/LRC/OAuth JSON；
  `media.audio_output` 因 libpipewire 进程级分配单独关闭 LSan。asan 32/32、
  media-asan 87/87、media-static 120/120、全预设通过。
- 2026-12-17：可靠性目标启动。新增 `scripts/ci.sh`、文档链接脚本与
  GitHub Actions Arch 容器门禁（10 个预设，需 `lld`）；新增
  `scripts/install_smoke.sh` 与 `tests/install` 外部消费者，安装
  `static`/`media-static` 后用 `find_package(libliui)` 验证共享/静态
  core、UI、media metadata。修复 `media_library`/`media_metadata`
  安装目标 append 早于 `LIBLIUI_INSTALL_TARGETS` 初始化导致未安装的问题；
  补齐 config 中 TagLib cover/metadata、libsecret 依赖与媒体 found 标志。
- 2026-12-17：用户要求把物理触控等硬件手动验证只列为 TODO、无限期延后，
  不作为主要任务；已从 `docs/LONG-TERM-GOALS.md` 主清单移出并在末尾
  “延后事项（TODO，非当前主线）”列出物理触控/真实数位板/DnD/Windows/
  公开 UI 交互无障碍；长期目标主清单清零，goal 标记完成，触控不再排期。
- 2026-12-17：ICC 成功路径与 compositor 兼容：Weston 15.0.1（Wayland
  嵌套 + GL/lcms + color-management=true）以有效 sRGB ICC profile 通过
  `set_color_icc`，回调 `color mode=5 applied`。为通过严格 compositor：
  fractional-scale 缺失时回退 1x；处理 `wp_image_description_v1.ready`（v1）；
  Vulkan 交换链启用 `VK_EXT_swapchain_colorspace` 时选
  `VK_COLOR_SPACE_PASS_THROUGH_EXT`，避免 Mesa WSI 与 libliui 重复创建
  color surface（Weston 会报 surface_exists）。测试增加 `--icc PATH` 成功
  路径等待 applied。
- 2026-12-17：真实 HDR/宽色域显示器端到端：本机 AOC DP-3（10bpc/
  BT.2020/HDR static metadata）在真实 Plasma/KWin 6.8.4 会话临时启用
  HDR/WCG 后，scrgb/bt2100/display-p3/custom 四种颜色描述均 applied；输出/
  preferred 查询 fields=0x1f7、primaries=6、transfer=2；测试后恢复 SDR。
  真实 ICC 仍 SKIP（KWin 未广告 icc_v2_v4），长期目标拆出独立 ICC 开放项；
  真实会话可经 xdg runtime wayland-1 访问，虚拟 HDR 不再是唯一证据。
- 2026-12-17：媒体模块 target/静态审计：17 个可选 `libliui_media_*`
  （core/audio_decode/player/local/audio_output/media_ui/providers/net/
  accounts/accounts_keyring/oauth/oauth_accounts/lyrics/playlist/cover/
  library/metadata）均有共享与 `_static` 目标；media-static 119/119；
  长目标“其余媒体模块按 target 拆分”关闭；剩余仅物理触控/HDR 手动验证。
- 2026-12-17：播放列表文件 IO：`libliui_media_playlist_load_file`/
  `save_file` 读取/写入 M3U 文本并复用 parse/format；C++26
  `load_playlist_file`/`save_playlist_file`；错误返回 PLATFORM；更新
  ABI/头快照与测试。
- 2026-12-17：playlist/library → media_core_track 转换：
  `libliui_media_playlist_to_tracks`/`libliui_media_library_to_tracks` 生成
  模块分配字符串的 track 数组，可直接交给 player set_queue；未知/负时长转
  0，空路径拒绝；C++26 `to_tracks`；更新 ABI/头快照与测试。
- 2026-12-17：可选媒体元数据模块：`libliui_media_metadata`（read/destroy），
  TagLib 读取 title/artist/album/genre/year/track 与 duration/bitrate/
  sample_rate/channels；缺失标签为空、缺失属性为 0；C ABI/C++26、
  共享/静态 target；不做封面提取/标签写入。
- 2026-12-17：公开 UI Image 控件：新增
  `libliui_ui_image_measure`/`draw` 与 C++26 `ImageDesc`；使用 core 纹理，
  width/height<=0 取纹理尺寸，零 tint 作为白色，支持圆角；无解码/源矩形/
  命中测试；core 追加 `libliui_core_texture_get_size`/`Texture::size`；
  KWin 控件测试创建 2×2 纹理并绘制 64×64 Image。
- 2026-12-17：公开 Canvas 纹理：新增
  `libliui_core_canvas_create_texture`/`draw_texture`/
  `libliui_core_texture_destroy` 与 C++26 `Texture`；从预乘 RGBA8 像素
  创建持久纹理，绘制支持 rect/tint/圆角/旋转；纹理须在所属应用销毁前释放；
  canvas 内部新增 Renderer 指针，测试在 KWin 中创建并绘制 2×2 纹理。
- 2026-12-17：可选内存媒体库模块：`libliui_media_library`
  （create/destroy/set/remove/count/get/find/search），uri 唯一原位替换，
  title/artist/album 可空，搜索 uri/title/artist/album ASCII 不区分大小写；
  get/find/search 借出字符串；C ABI/C++26、共享/静态 target；不做持久化/
  文件系统扫描。
- 2026-12-17：可选内嵌封面模块：`libliui_media_cover` 经 TagLib
  `complexProperties("PICTURE")` 提取首张封面数据/MIME/描述/图片类型；
  C ABI/C++26、共享/静态 target；不做目录封面查找/解码/缩放；测试用 TagLib
  写入 ID3v2 APIC 的 MP3 验证。
- 2026-12-17：可选 M3U/M3U8 播放列表模块：`libliui_media_playlist`
  （parse/destroy/format/text_destroy），解析 `#EXTM3U`、`#EXTINF` 时长/标题
  与路径行，跳过其他注释；时长小数秒换算毫秒，缺失 -1；格式化/往返；
  共享/静态 target；不做相对路径解析/HLS 分段。
- 2026-12-17：可选 LRC 歌词模块：`libliui_media_lyrics`
  （parse/destroy/line_at），支持 `[mm:ss]`/`.xx`/`.xxx`、多时间标签展开、
  ti/ar/al/offset 元数据与二分当前句；offset 按社区语义正值提前
  （time -= offset，下限 0），依据：
  https://pypi.org/project/lemony-lrc-parser/0.4.1/
  https://github.com/ningmenglemon/lemony-lrc-parser/blob/d94d00cc4355c0deb020ec59a9c538872ebbfdab/docs/research/offset.md
  不做逐字增强时间戳/翻译/下载。
- 2026-12-17：OAuth discovery：新增
  `libliui_media_oauth_discover`/`metadata_destroy` 与 C++26 `discover`；
  按 RFC 8414 构造 `/.well-known/oauth-authorization-server`（issuer 带路径时
  插入 before path），GET metadata，要求 issuer 完全匹配且 authorization/
  token endpoint 非空；解析 registration/jwks/revocation 可选端点；本地
  HTTP metadata 测试。
- 2026-12-17：OAuth 到期自动刷新：`libliui_media_oauth_accounts_refresh_if_due`
  按 expires_at+skew 判断；未到期不触网并返回缓存 token；到期后用存储的
  refresh_token 调 token endpoint，合并旧 token_type/refresh_token/scope/
  id_token 并把新 JSON 写回同一账号；缺 refresh_token 返回 INVALID_STATE；
  C++26 `refresh_account_if_due` 与本地 HTTP endpoint 测试。
- 2026-12-17：OAuth token 过期判断：`libliui_media_oauth_token` 末尾追加
  `expires_at`/`has_expires_at`（Unix 秒）；换码/刷新成功时按
  `expires_in` 计算；token JSON 保留；`libliui_media_oauth_token_refresh_due`
  与 C++26 `refresh_due` 按 now+skew 判断；不做自动刷新执行/账号更新。
- 2026-12-17：OAuth 账号绑定：新增可选
  `libliui_media_oauth_accounts`（bind/token），把 OAuth token JSON 写入
  accounts 的 token 字段并可按 id 取回；与 accounts_keyring 组合持久化；
  C ABI/C++26、共享/静态 target；不做自动刷新/discovery。
- 2026-12-17：OAuth token JSON：`libliui_media_oauth_token_to_json`/
  `token_from_json`/`json_destroy` 与 C++26 同名封装；序列化
  access/token_type/refresh/scope/id_token/expires_in；供调用方写入
  `libliui_media_accounts` 的 token 字段或 keyring；不做账号绑定/自动刷新。
- 2026-12-17：OAuth 完整流程编排：新增
  `libliui_media_oauth_run_flow`/C++26 `run_oauth_flow`；串起 PKCE/state、
  loopback、授权 URL、浏览器回调（可注入或 xdg-open）、state 校验与换码；
  回调错误/state 不匹配返回 INVALID_STATE，等待超时返回 PLATFORM；测试
  用注入 open 回调模拟浏览器回跳；令牌存储/刷新策略仍由调用方负责。
- 2026-12-17：OAuth 浏览器/state：扩展 `libliui_media_oauth` 增加
  `open_browser`（`posix_spawnp("xdg-open")`，缺失命令返回 UNSUPPORTED）与
  `state_equal`（等长常量时间比较）；C++26 `open_browser`/`state_equal`；
  测试用临时 PATH 伪 `xdg-open` 校验 URL 传递；仍不做完整流程编排/令牌绑定。
- 2026-12-17：OAuth loopback/state：扩展 `libliui_media_oauth` 增加
  127.0.0.1:0 回调监听（`/callback`，code/state 或 error/error_description）、
  loopback result 生命周期与 state 生成；一次 wait 消费一个回调，超时返回
  PLATFORM；仍不启动浏览器、不校验 state；C++26 `OAuthLoopback` 封装与
  本地 socket 测试。
- 2026-12-17：可选 OAuth 2.0 PKCE 辅助模块：新增
  `libliui_media_oauth`（S256 verifier/challenge、authorization URL、
  授权码交换、refresh token；经 libliui_net；共享/静态 target）；
  不启动浏览器、不监听 loopback、不校验 state、不保存令牌。
  设计依据：RFC 7636（PKCE S256 强制）与 RFC 8252（native apps 优先
  外部浏览器 + loopback 回调，避免嵌入式 webview 和固定回调端口）：
  https://www.rfc-editor.org/rfc/rfc7636.html
  https://www.rfc-editor.org/rfc/rfc8252.html
- 2026-12-17：公开控件里程碑：当前内部 `Ui` 控件均已提供 draw-only 公开
  C ABI/C++26 子集（含 ScrollArea/SearchField/AppBar/StatusBar/MenuBar/
  SplitButton 等），长期目标“其余控件公开封装”标记完成，并在
  文档明确交互/无障碍语义仍是后续边界；画廊示例加入 ScrollArea 内容回调。
- 2026-12-17：可选账号 keyring 持久化模块：新增
  `libliui_media_accounts_keyring`（libsecret 默认集合、
  `org.libliui.MediaAccount` schema），`save` 清理本 schema 后写入全部账号，
  `load` 按 id 合并；C ABI/C++26、共享/静态归档、`media` 预设开启；
  测试默认跳过，`LIBLIUI_TEST_KEYRING=1` 才触碰真实 keyring；
  不做 OAuth、刷新、日志或 token 输出。
- 2026-12-17：黄历中文文本导出：新增
  `libliui_ui_calendar_almanac_text`/`_destroy` 与 C++26 `almanac_text`；
  输出公历/农历/四柱/生肖/节气/九星/神煞/宜忌等中文标签多行文本；扩展
  ui_calendar ABI 与测试、文档；不包含打印排版/设置。
- 2026-12-17：黄历 JSON 导出：新增
  `libliui_ui_calendar_almanac_json`/`_destroy` 与 C++26 `almanac_json`；
  输出 datetime、黄历字符串/布尔字段、神煞/宜忌数组与 lists_truncated；
  扩展 UI 日历 ABI 符号与头快照、日历模块测试及文档。
- 2026-12-17：公开 UI 控件画廊示例：新增 `examples/ui-gallery/main.cpp`
  与 `libliui_ui_gallery` target；组合 AppBar/MenuBar/Breadcrumb/Pagination/
  SearchField/NumberInput/RangeSlider/ColorPalette/ProgressRing/Rating/
  Card/Accordion/List/Table/TreeView/Timeline/按钮/StatusBar；KWin 虚拟
  会话 `--quit-after-ms` 验证退出码 0。
- 2026-12-17：公开 UI ScrollArea 绘制子集：新增
  `include/libliui/ui/scroll_area.h`/`.hpp`，C ABI
  `libliui_ui_scroll_area_measure`/`draw` 与 C++26 `ScrollAreaDesc`；
  内容回调、viewport 裁切、纵横 scrollbar、偏移钳制与嵌套使用；扩展
  KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI SearchField 绘制子集：新增
  `include/libliui/ui/search_field.h`/`.hpp`，C ABI
  `libliui_ui_search_field_measure`/`draw` 与 C++26 `SearchFieldDesc`；
  搜索图标、value/placeholder、清除图标、hover/focused/disabled 与焦点
  描边；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI AppBar 绘制子集：新增
  `include/libliui/ui/app_bar.h`/`.hpp`，C ABI
  `libliui_ui_app_bar_measure`/`draw` 与 C++26 `AppBarDesc`；
  title/subtitle、leading/trailing icon、默认 56px、底部边框与内容测量；
  扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI StatusBar 绘制子集：新增
  `include/libliui/ui/status_bar.h`/`.hpp`，C ABI
  `libliui_ui_status_bar_measure`/`draw` 与 C++26 `StatusBarDesc`；
  左右可选文本、SURFACE 条、底部分隔线与内容测量；扩展 KWin 控件测试
  与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI SplitButton 绘制子集：新增
  `include/libliui/ui/split_button.h`/`.hpp`，C ABI
  `libliui_ui_split_button_measure`/`draw` 与 C++26 `SplitButtonDesc`；
  主操作区/箭头区独立 state、Button 风格背景/分隔线/chevron、primary/
  secondary/ghost 与 focus/disabled；扩展 KWin 控件测试与 UI ABI 基线。
- 2026-12-17：公开 UI MenuBar 绘制子集：新增
  `include/libliui/ui/menu_bar.h`/`.hpp`，C ABI
  `libliui_ui_menu_bar_measure`/`draw` 与 C++26 `MenuBarDesc`；
  条目、selected/open、hovered/focused、disabled、SURFACE 顶栏与焦点环；
  扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI ColorPalette 绘制子集：新增
  `include/libliui/ui/color_palette.h`/`.hpp`，C ABI
  `libliui_ui_color_palette_measure`/`draw` 与 C++26 `ColorPaletteDesc`；
  sRGB 色块网格、columns、selected/hovered/focused 与焦点环；扩展 KWin
  控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI MenuButton 绘制子集：新增
  `include/libliui/ui/menu_button.h`/`.hpp`，C ABI
  `libliui_ui_menu_button_measure`/`draw` 与 C++26 `MenuButtonDesc`；
  Button + 尾部 chevron、label/icon、kind/state、hover/pressed/focus/
  disabled；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI RangeSlider 绘制子集：新增
  `include/libliui/ui/range_slider.h`/`.hpp`，C ABI
  `libliui_ui_range_slider_measure`/`draw` 与 C++26 `RangeSliderDesc`；
  low/high、min/max、LINE/ACCENT 轨道、双滑块、hover/focused/disabled 与
  焦点环；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI TreeView 绘制子集：新增
  `include/libliui/ui/tree_view.h`/`.hpp`，C ABI
  `libliui_ui_tree_view_measure`/`draw` 与 C++26 `TreeViewDesc`；
  depth 缩进、has-children/expanded chevron、label/detail/icon、selected/
  disabled、hover/focused 与 40px 行高；扩展 KWin 控件测试与 UI ABI
  基线，CTest 计数不变。
- 2026-12-17：公开 UI Timeline 绘制子集：新增
  `include/libliui/ui/timeline.h`/`.hpp`，C ABI
  `libliui_ui_timeline_measure`/`draw` 与 C++26 `TimelineDesc`；
  time/title/body、active/disabled、连接线/圆点与标签测量；扩展 KWin
  控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Card 绘制子集：新增
  `include/libliui/ui/card.h`/`.hpp`，C ABI `libliui_ui_card_measure`/
  `draw` 与 C++26 `CardDesc`；title/message/footer/icon、显式换行、
  width 可设、ELEVATED 内联卡片；扩展 KWin 控件测试与 UI ABI 基线，
  CTest 计数不变。
- 2026-12-17：公开 UI ColorSwatch 绘制子集：新增
  `include/libliui/ui/color_swatch.h`/`.hpp`，C ABI
  `libliui_ui_color_swatch_measure`/`draw` 与 C++26 `ColorSwatchDesc`；
  sRGB 填充、selected/hovered/focused/disabled、圆角色块与焦点环；扩展
  KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Rating 绘制子集：新增
  `include/libliui/ui/rating.h`/`.hpp`，C ABI
  `libliui_ui_rating_measure`/`draw` 与 C++26 `RatingDesc`；
  star-fill/star、value/maximum、ACCENT/TEXT_DIM/FAINT、hover/focused/
  disabled 与焦点环；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI ProgressRing 绘制子集：新增
  `include/libliui/ui/progress_ring.h`/`.hpp`，C ABI
  `libliui_ui_progress_ring_measure`/`draw` 与 C++26 `ProgressRingDesc`；
  value 钳制、默认 64/4px、LINE 轨道、ACCENT/FAINT 前景与 disabled；
  扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Stepper 绘制子集：新增
  `include/libliui/ui/stepper.h`/`.hpp`，C ABI
  `libliui_ui_stepper_measure`/`draw` 与 C++26 `StepperDesc`；已完成/
  当前/未来节点、check/数字、连接线与居中标签；扩展 KWin 控件测试与 UI
  ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI IconButton 绘制子集：新增
  `include/libliui/ui/icon_button.h`/`.hpp`，C ABI
  `libliui_ui_icon_button_measure`/`draw` 与 C++26 `IconButtonDesc`；
  active/hover/pressed/focus/disabled、可设 size/icon_size、默认 36/18px、
  圆角背景与焦点环；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Popover 绘制子集：新增
  `include/libliui/ui/popover.h`/`.hpp`，C ABI
  `libliui_ui_popover_measure`/`draw` 与 C++26 `PopoverDesc`；
  title/message/icon、显式换行、宽度可设、ELEVATED 浮层卡片；不含定位/
  箭头/关闭；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Accordion 绘制子集：新增
  `include/libliui/ui/accordion.h`/`.hpp`，C ABI
  `libliui_ui_accordion_measure`/`draw` 与 C++26 `AccordionDesc`；折叠
  分组、expanded/disabled、chevron、hover/focused、显式换行正文与
  ELEVATED 卡片；扩展 KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI Breadcrumb/Pagination 绘制子集：新增
  `include/libliui/ui/breadcrumb.h`/`.hpp` 与 `pagination.h`/`.hpp`，C ABI
  `libliui_ui_breadcrumb_measure`/`draw`、`libliui_ui_pagination_measure`/`draw`
  与 C++26 `BreadcrumbDesc`/`PaginationDesc`；路径分隔/hovered/当前项，
  前后翻页按钮/页文本/边界禁用/焦点按钮；扩展 KWin 控件测试与 UI ABI
  基线，CTest 计数不变。
- 2026-12-17：公开 UI Table 绘制子集：新增 `include/libliui/ui/table.h`/
  `table.hpp`，C ABI `libliui_ui_table_measure`/`draw` 与 C++26
  `TableColumn`/`TableRow`/`TableDesc`；表头/列宽/行主文本、
  hovered/focused/selected 行、32px 表头 + 36px 行高、列内 clip；扩展
  KWin 控件测试与 UI ABI 基线，CTest 计数不变。
- 2026-12-17：公开 UI List 绘制子集：新增 `include/libliui/ui/list.h`/
  `list.hpp`，C ABI `libliui_ui_list_measure`/`draw` 与 C++26
  `ListItem`/`ListDesc`；label/detail/icon、selected/disabled、hovered/
  focused、48px 行高、ELEVATED 卡片与 clip；扩展 KWin 控件测试与 UI ABI
  基线，CTest 计数不变。
- 2026-12-17：公开黄历/四柱 Wayland demo：新增
  `examples/ui-calendar/main.cpp` 与 `libliui_ui_calendar_demo`（仅
  `LIBLIUI_BUILD_UI_CALENDAR` 构建）；月网格点击选日、上月/下月、四/五柱
  切换、日期时间选择器、五行色柱条、420px 黄历卡片；KWin 虚拟会话
  `--quit-after-ms 1500` 退出码 0；不新增 CTest 计数。
- 2026-12-17：公开主题五行文字色与柱条逐字颜色：`ThemeColor`/
  `LIBLIUI_UI_THEME_COLOR_*` 在 FILL 后追加 WOOD/FIRE/EARTH/METAL/WATER；
  公开 UI 颜色校验改为 WATER 上界；PillarStrip 的 `libliui_ui_pillar`
  追加可选 `colors[2]`（0 使用 text，旧 struct_size 仍兼容）；Light/Dark
  用传统可读文字色，high_contrast 向 text 混合；主题/控件测试与 ABI 头
  快照更新。
- 2026-12-17：独立农历月网格：`libliui_ui_calendar_lunar_month_cells`
  按农历年/月/闰月与周起始日返回 42 格，主标签为农历日名、副标签为
  公历日期、跨月清 IN_MONTH；非法闰月返回 INVALID_ARGUMENT；C++26
  `lunar_month_cells` 与模板块测试补齐；日历/静态计数保持 36/53。
- 2026-12-17：公开 UI 日历/时间/柱条与可选传统历法模块：新增
  `calendar_grid`/`pillar_strip`/`date_time_picker` 公开控件，以及
  `LIBLIUI_BUILD_UI_CALENDAR` 的 `libliui_ui_calendar`/`_static`；基于
  tyme4cpp 实现公历/农历互转、42 格月历数据、四柱/五柱（刻柱）、年上取月/
  日上取时/时上取刻候选、日级黄历数据与 420px 黄历卡片、九宫八卦 provider
  扩展钩子；新增 `calendar`/`calendar-static` 预设（需 tyme），共享/静态
  计数 36/36、53/53；新增 tyme MIT/ERFA BSD 许可登记与
  `docs/TRADITIONAL-CALENDAR.md`。本轮应用户 2026-12-17 的黄历/先天规则
  要求，未迁入奇门应用盘面/神煞文本/界面。
- 2026-12-17：公开 UI 主题与公开 demo：新增 `include/libliui/ui/theme.h`/
  `theme.hpp`，`libliui_ui_theme` 不透明值对象（light/dark、
  high_contrast、颜色/度量 token）与 move-only C++26 `Theme`；`libliui_ui`
  源增加内部 `theme.cpp`/`types.cpp`；新增 `libliui_ui_public_demo`，只用
  `libliui_core` Canvas 和公开 UI Theme/Locale 绘制面板，点击按钮切换亮暗
  （不触碰内部 `libliui_ui_internal` 控件）。新增 `ui.theme_c`/`ui.theme_cpp`
  与静态 `ui.static_theme_c`/`ui.static_theme_cpp`；KWin 虚拟会话中
  `libliui_ui_public_demo --quit-after-ms 800` 退出码 0；KWin 虚拟输出无
  screencopy，未截图。CTest dev 23、static 29。
- 2026-12-17：显式指针约束：绑定 `zwp_pointer_constraints_v1`/
  `zwp_relative_pointer_manager_v1`；Input 为 pointer 创建 relative pointer，
  公开 `RELATIVE_MOVE` 指针事件与 `relative_x/y`；窗口保存持久化
  CONFINED/LOCKED 对象，公开 `set_pointer_constraint` 和
  locked/unlocked/confined/unconfined 回调，销毁窗口清理约束。KWin 虚拟
  seat 只有 keyboard capability，`set_pointer_constraint` 在该会话验证
  INVALID_STATE；`wayland-info` 确认两个全局存在，真实 lock/confine 与
  跨窗口/越界普通拖拽端到端仍待有 pointer 的会话。CTest dev 21、static 25。
- 2026-12-17：公开 UI 静态 target：`LIBLIUI_BUILD_STATIC=ON` 增加
  `libliui_ui_static`（源同公开本地化库），PUBLIC 链接
  `libliui_core_static`、PRIVATE 链接 ICU，安装 `libliui::ui_static` 与
  `libliui_ui_static.pc`；`libliuiConfig.cmake` 静态分支增加
  `find_dependency(ICU)`；新增 `ui.static_i18n_c`/`ui.static_i18n_cpp`。
  安装到临时前缀后外部 CMake 消费 `libliui::ui_static` 成功，`ldd` 无
  libliui 共享库；`pkg-config --libs libliui_ui_static` 正确列 ICU 与核心
  静态归档。CTest dev 21 项、static 25 项。
- 2026-12-17：公开 `libliui_ui` 初始边界：新增 `libliui_ui` 共享目标、
  `libliui::ui` 别名、安装/pc 文件与版本脚本（只导出 `libliui_ui_*`）；
  公开 C ABI `include/libliui/ui/i18n.h` 提供不透明 locale/catalog、
  locale parse/from_environment/tag/fallback、catalog create/load/load_file/
  add/translate/format/format_number/format_date 与 `libliui_ui_free`；
  C++26 `i18n.hpp` 用 move-only RAII 封装与 `std::expected`；新增
  `ui.abi_symbols`/`ui.abi_headers` 基线及 `ui.i18n_c`/`ui.i18n_cpp`
  测试。未冻结控件/布局 API，也没有公开 UI demo；CTest dev 21 项、static
  23 项。
- 2026-12-17：拖放源（start_drag）：Input 单独记录指针按压 serial（不取
  可能被键盘覆盖的通用 serial）；窗口 `start_drag` 校验指针焦点、当前按压、
  MIME 与已有源，创建单 MIME wl_data_source 并启动；数据源 send 复用异步
  写管道，cancelled/drop_performed/finished 经 SurfaceSink 转公开 C/C++
  `drag_source` 回调；origin surface 销毁销毁数据源并取消会话。公开
  `start_drag` 函数、回调字段、ABI 符号/头快照更新；`core.input_wayland`
  注入源回调并验证无按压时 start_drag 返回 INVALID_STATE，KWin 虚拟会话
  通过。真实 DnD 源/目标端到端仍未验证。CTest 仍 dev 17 项、static 19 项。
- 2026-12-17：拖放接收：Clipboard 的 data_device 拖放目标按 surface 路由到
  `SurfaceSink`；窗口接受 MIME 优先级为 text/uri-list 再文本，enter/motion
  带坐标/serial/MIME，drop 异步读 payload 并 finish；surface 销毁调用
  Clipboard::detach 清目标与未完成交付；新增公开 C/C++ `drag` 回调、
  窗口回调字段与 ABI 快照；`core.input_wayland` 注入
  enter/motion/drop/leave 验证转换。拖放源（start_drag）与真实 DnD 端到端
  仍待后续。CTest 仍 dev 17 项、static 19 项。
- 2026-12-17：数位板 pad（tablet-v2）：Input 绑定 pad/group/ring/strip/dial
  生命周期；pad enter/leave 选择 route surface；button 按 group 的 buttons
  表归组；group mode_switch 更新当前 mode；ring/strip/dial 在各自 frame
  统一时间戳后分发；公开 C/C++ `tablet_pad` 回调与 ABI 快照追加
  pad/group/control、button、mode、source、ring 角度、strip 归一位置、
  dial value120 与 stop；pad removed 先销毁 ring/strip/dial/group 再销毁
  pad。`core.input_wayland` 注入 button/ring/mode_switch 验证公开转换；
  `--require-wayland` 在 KWin 虚拟会话通过。真实 pad 硬件与协议端到端尚
  未验证。CTest 仍 dev 17 项、static 19 项。
- 2026-12-17：AT-SPI Text ScrollSubstringTo/ToPoint：桥接新增
  `text_scroll_fd`/`TextScrollRequest`，校验 text_field/text_area、转换 UTF-8
  字节范围，ToPoint 用 window/parent 坐标（screen 返回 false），队列交给
  `Ui::request_text_scroll`；text_box 用 `selection_ranges` 调整
  scroll_x、text_area 用 `edit_row` 调整 scroll_y，预览接入新 eventfd。
  `test_atspi_bridge` 验证请求队列与坐标换算，`ui.accessibility` 验证
  文本框/文本域滚动后几何移动。CTest 仍 dev 17 项、static 19 项。
- 2026-12-17：UI 内部本地化基础：新增 `src/ui/detail/i18n/catalog.{hpp,cpp}`
  （`i18n::Locale` 环境优先级、BCP 47 归一与子标签回退；`i18n::Catalog`
  `[locale]` 消息目录载入/转义/错误行号；ICU MessageFormat 文本/复数/
  数字/日期参数；`format_number`/`format_date`）。CMake 引入系统 ICU
  （Unicode-3.0，动态链接），许可证登记到 NOTICE/licenses 与依赖文档。
  `ui.localization` 增加 locale、目录、格式与 `Ui::translate` 接入测试；
  公开 UI API 暴露 locale/catalog 仍待后续。CTest 仍 dev 17 项、static 19
  项。
- 2026-12-17：UI 指针/数位板输入适配器：新增 `ui::PointerInput`
  （enter/leave→inside、左右键按放→PointerAction、滚轮累计、cancel
  release 丢弃同帧 press 且不点击）与 `ui::TabletPointer`
  （proximity→hover、tip→左键、motion、pressure→FrameInput::pressure，
  proximity-out 丢待处理 tip press）；FrameInput 增加 pressure 字段；
  预览的 pointer/tablet 回调减去 CSD 边距并接入适配器，键盘 mods 从
  display.input 同步。`ui.input` 增加两组适配器测试。CTest 仍 dev 17 项、
  static 19 项。
- 2026-12-17：数位板 tool 输入（tablet-v2）：Display 绑定
  `zwp_tablet_manager_v2`，Input 创建 tablet seat 并跟踪 tablet/tool；
  tool 事件按 tool 缓冲到 `zwp_tablet_tool_v2.frame`，统一填入 frame
  时间戳后按到达顺序分发；坐标/压力/距离/倾斜/旋转/slider/wheel/button
  经公开 `libliui_core_window_callbacks.tablet` 与 C++ `TabletEvent` 暴露，
  tool id/type 稳定；若持久 focus 已存在又收到新的 proximity_in，先向旧
  focus 合成 proximity_out。ABI 头快照更新，`core.input_wayland` 新增
  proximity_in/pressure 注入验证；pad 与真实硬件/协议路径仍待补。CTest
  仍 dev 17 项、static 19 项；KWin 虚拟会话的 WAYLAND_DEBUG 另确认
  manager 绑定、seat 创建与销毁，`libliui_core_input_wayland_test
  --require-wayland` 通过。
- 2026-12-17：AT-SPI Text 预编辑几何：geometry builder 增加 rendered_text
  与 rendered_to_node 映射；text_box/text_area 在有聚焦 IME preedit 时以
  compose_preedit 后的 rendered 文本排版，把 rendered 码点映射回应用文本
  码点（preedit-only 码点为 npos，不产生节点盒）。映射按插入区间
  [pre_begin, pre_end) 前移节点字节偏移，节点文本与字符数保持不变。
  `ui.accessibility` 对聚焦文本框和文本域分别输入 preedit "x"，验证节点
  value 仍为 "AB"、2 个 text_rects 且首字符盒右移。CTest 仍 dev 17 项、
  static 19 项；AT-SPI 几何剩余项只剩真实屏幕阅读器端到端。
- 2026-12-16：嵌套菜单：`MenuItem` 增加递归 `children`，Ui 用
  `MenuLevel` 栈保存每层 items 指针、父菜单项与名称；`Focusable` 记录
  `menu_level`，焦点键/typeahead/滚动只作用于最深菜单；Right/Enter 打开
  子菜单，Left 关闭最深并回到父项，指针点击父项打开/点击叶子执行；
  每层有独立滚动 id 和 menu 无障碍节点，子菜单节点 parent 为父菜单项、
  name 为父项 label。`ui.focus` 增加多层键盘、typeahead、指针点击与
  accessible rect 断言；`ui.accessibility` 验证菜单层级。CTest 仍
  dev 17 项、static 19 项；指针 hover 自动展开仍未实现。
- 2026-12-16：布局主轴对齐增加 `Justify` start/center/end/space_between；
  每行/列独立分配剩余主轴空间，space_between 仅扩 gap，单项按 start 处理，
  溢出无剩余空间；ui.layout 补行/列 justify 用例。ctest 9/9。
- 阶段 1 退出条件（公开 ABI 窗口 + 中文文本、headless/ABI 检查、无 X11/旧框架）
  已满足；公开输入/IME/cursor/剪贴板已补，后续补 `libliui_ui` 公共边界。
- 公开 `libliui_ui` ABI/C++ 公共头的具体形状暂不冻结；按 B-17 与
  `docs/DEVELOPMENT.md`，先把 HiDPI、非重叠/碰撞、自适应布局等基础补齐；
  等奇门 App/issue/PR 的真实需求出现后再按追加规则公开。
  当前 UI 功能完整存在于内部通用实现中，已由预览和测试验证。
- 本机检查到：Clang 23.1.7、CMake 4.5.1、systemd 262、Wayland 1.26.0、
  wayland-protocols 1.50、Vulkan 1.4 loader、libunibreak 7.0、LLD 23.1.7；
  KWin/glslc/wayland-scanner 可用。
- 当前 agent shell 没有 `WAYLAND_DISPLAY`；后续 Wayland 集成测试可使用
  `kwin_wayland --virtual`，但必须确认它不是 X11 回退。
- KWin 嵌套会话需要显式创建 `XDG_RUNTIME_DIR`；本次验证用
  `dbus-run-session` + `kwin_wayland --virtual --width 1200 --height 900`。
  KWin 虚拟输出不支持 `grim` 的 screencopy，改用会话内 `spectacle -b -n -o`
  截图。
- Clang 23 + `-std=c++26` + libstdc++ + `-march=x86-64-v3` 的本机探针可编译
  并运行 `std::expected`。

## 调研经验（2026-12-16）

### Wayland 事件循环

- 来源：[Weston commit 2ac57773 — clients: make main event loop more robust](https://gitlab.freedesktop.org/pq/weston/-/commit/2ac57773164061128b2addfd2ae8e208c06d60a1)、
  [winit issue #4183 搜索摘要](https://github.com/rust-windowing/winit/issues/4183)。
- 结论：Wayland 主循环必须认真处理 `wl_display_prepare_read()` /
  `wl_display_read_events()` / `wl_display_cancel_read()` 的配对；默认队列非空
  时 prepare_read 会失败，必须先分发 Wayland 事件和其产生的 deferred 任务，否则
  可能死锁或漏事件。准备进入阻塞前再 prepare_read、收到 fd 事件后 read。
- 对本项目：不能只在 `sd-event` 的 io 回调里简单 `wl_display_dispatch()`；
  需要按 canonical 顺序安排
  dispatch_pending → prepare_read → 阻塞 → read/cancel，并在 `sd-event` 回调
  中处理 deferred 任务。当前公开 `Application` 的 Wayland 后端已使用这条路径，
  并在 KWin 虚拟会话中完成窗口显示与中文文本验证。

### 结构体版本化

- 来源：[Designing Datastructures for Longevity — Microsoft Learn](https://learn.microsoft.com/en-us/archive/blogs/jonwis/desiging-datastructures-for-longevity)
  （2026-12-16 读取；原文标题拼写为 "Desiging"）。
- 结论：跨独立编译单元共享的结构体，如果会在发布后增长，必须从第一版就带
  size/version 或字段有效位；只知道旧结构大小的调用方不能读取新字段。
- 对本项目：`struct_size` 必须放在每个公共选项/描述结构体开头；只读取调用方
  声明大小覆盖的字段；字段只追加、不重排。用 C 和 C++ 分别编译测试公共头，
  并保留 ABI 基线，与 `docs/ABI-POLICY.md` 一致。

### 即时模式 UI 的动画/状态与 Id

- 来源：[egui immediate-mode deep dive](https://github.com/intendednull/buiy/blob/main/docs/prior-art/egui/immediate-mode-deep-dive.md)、
  [Dear ImGui ID stack](https://mintlify.wiki/ocornut/imgui/core-concepts/id-stack)、
  [Dear ImGui FAQ](https://github.com/ocornut/imgui/blob/master/docs/FAQ.md)。
- 结论：即时模式没有跨帧的控件对象，悬停/展开/动画/焦点等状态必须由稳定 Id
  映射保存；Id 冲突会让两个控件共享状态，动态标签若参与 Id 计算会丢失状态。
  隐藏控件是否保留状态需要显式设计，不能意外把状态清掉。
- 对本项目：`Ui` 已采用调用方显式传入 `Id` 的设计，`sub_id` 只由稳定的控件 Id
  和 part 派生；动画状态存在 `Ui` 的 Id 表中。移植与新增控件时必须保持同一控件
  跨帧 Id 稳定，标签不作为 Id 来源；公开 API 的 Id 由应用负责稳定生成。

### 静态库、CMake 导出与 LGPL

- 来源：[CMakeFindDependencyMacro](https://cmake.org/cmake/help/latest/module/CMakeFindDependencyMacro.html)、
  [IMPORTED_LINK_INTERFACE_LANGUAGES](https://cmake.org/cmake/help/latest/prop_tgt/IMPORTED_LINK_INTERFACE_LANGUAGES.html)、
  [CMake 邮件列表：静态库私有依赖导出](https://cmake.org/pipermail/cmake/2016-August/064055.html)、
  [GNU LGPL 2.1](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html)。
- 结论：静态库的私有依赖会进入导出 target 的
  `INTERFACE_LINK_LIBRARIES`（通常是 `$<LINK_ONLY:...>`），因此导入 target
  （如 `PkgConfig::SYSTEMD`）必须由包配置先通过 `find_dependency` 重新寻找；
  否则消费方 target 无法解析依赖。CMake 的导入 C++ 静态库需要
  `IMPORTED_LINK_INTERFACE_LANGUAGES` 才能让 C 可执行文件选择 C++ 链接器；
  纯 C 工程还需要启用 CXX 语言。LGPL 2.1 第 6 条在静态链接时要求提供可再链接
  的对应对象/源码材料，因此 systemd/glibc 保持动态，不承诺完全静态。
- 对本项目：静态核心由对象库提供自包含对象；系统依赖仍动态，包配置按
  `CMakeFindDependencyMacro` 重建 PkgConfig target；C 静态测试显式使用
  C++ 链接器；非滚动发行版/完全静态不纳入基线。实现细节和验证见
  `docs/STATIC-LINKING.md`。

### AT-SPI D-Bus 桥接

- 来源：[at-spi2-core XML 接口定义](https://github.com/GNOME/at-spi2-core/tree/master/xml)、
  [registryd/registry.c](https://github.com/GNOME/at-spi2-core/blob/master/registryd/registry.c)、
  [atk-adaptor/event.c](https://github.com/GNOME/at-spi2-core/blob/master/atk-adaptor/event.c)、
  [systemd sd_bus_add_object_vtable](https://www.freedesktop.org/software/systemd/man/latest/sd_bus_add_object_vtable.html)。
- 结论：应用从 session bus 调 `org.a11y.Bus.GetAddress` 取得 accessibility
  bus，再向 registry 根对象发 `org.a11y.atspi.Socket.Embed((so))`；registry
  用异步 `Properties.Set` 写 Application `Id`，本机 registry 的起始 Id 为 0，
  不能假设 Id 大于 0。焦点事件在焦点对象的路径上发
  `org.a11y.atspi.Event.Focus` / `Focus`，签名 `siiva{sv}`；状态变化事件是
  `org.a11y.atspi.Event.Object` / `StateChanged`，minor 为状态名、detail1
  为新布尔值（来源：atk-adaptor/event.c；本项目在 Round 58 已实现，见下方
  补充）。
- sd-bus 具体约束：方法回调签名是
  `(sd_bus_message *, void *, sd_bus_error *)`，没有 `sd_bus *`；
  read-only 属性不能带 `SD_BUS_VTABLE_UNPRIVILEGED`（否则注册返回
  `-EINVAL`）；`sd_bus_add_fallback_vtable` 的 prefix 不能带尾部 `/`。
- 对本项目：已按上述约束完成 Accessible/Application 基础查询桥接；下一步可
  继续 Component/Action、焦点/状态事件与稳定对象路径，尚未实现前不要声称
  屏幕阅读器可完整使用。
- 补充（Round 58）：`org.a11y.atspi.Event.Object` / `ChildrenChanged` 的
  minor 为 `add` 或 `remove`，detail1 为子索引，variant 为 `(so)` 子引用；
  事件签名统一为 `siiva{sv}`（末尾属性字典）。本项目已实现 Focus、
  StateChanged 与 ChildrenChanged(add/remove)，并为非零 id 节点与 id 0
  节点建立稳定对象路径；重排事件仍未实现。
- 补充（Round 59）：Component 接口的坐标类型为 0 screen / 1 window /
  2 parent，图层枚举 0 invalid、2 canvas、3 widget、5 popup、7 window
  （来源：[Component.xml](https://github.com/GNOME/at-spi2-core/blob/master/xml/Component.xml)、
  [component-adaptor.c](https://github.com/GNOME/at-spi2-core/blob/master/atk-adaptor/adaptors/component-adaptor.c)）。
  本项目只对节点导出 Component，根对象不导出；窗口/父坐标与命中查询已实现，
  屏幕坐标暂按窗口原点处理；GrabFocus/Set*/ScrollTo 返回 false。
- 补充（Round 60）：Action 接口（来源：
  [Action.xml](https://github.com/GNOME/at-spi2-core/blob/master/xml/Action.xml)）
  的 `GetActions` 返回 `a(sss)`，triple 顺序为
  `(localized_name, localized_description, keybinding)`；`GetName` 是
  机器名，`NActions` 为 int32，`DoAction` 返回 bool。本项目用 click/toggle
  作为机器名，用 Click/Toggle 作为本地化名；DoAction 通过 activation_fd
  队列交给 Ui 线程，预览用 `Loop::watch` 消费，Ui 在下一帧 begin 的
  frame_activations_ 中激活匹配控件。
- 补充（Round 61）：PropertyChange 的 minor 名为 accessible-name /
  accessible-description / accessible-help-text / accessible-parent /
  accessible-role 等；at-spi2-core 的客户端缓存实际处理 name、parent、
  role、description（来源：[event.c](https://github.com/GNOME/at-spi2-core/blob/master/atk-adaptor/event.c)、
  [atspi-event-listener.c](https://github.com/GNOME/at-spi2-core/blob/master/atspi/atspi-event-listener.c)）。
  accessible-name 是字符串 variant，accessible-role 是 uint32 variant，
  accessible-parent 是 `(so)` variant；accessible-value 在 ATK 中已弃用且
  是 double 语义，本项目暂不发送。id 0 节点使用内容派生路径，改名/改角色会
  改变路径，表现为移除/新增而非属性事件。
- 补充（Round 66）：atk-adaptor/event.c 对 accessible-description 取
  `atk_object_get_description`、对 accessible-help-text 取
  `atk_object_get_help_text`，两者都用 `DBUS_TYPE_STRING` 发送；空指针不
  发送。本项目节点始终有字符串字段，变化时发 string variant。按钮的
  tooltip 在同时存在 label 时作为 description 暴露。
- 补充（Round 67）：Text 接口签名以 at-spi2-core 2.62.2 的
  [Text.xml](https://github.com/GNOME/at-spi2-core/blob/2.62.2/xml/Text.xml)
  和本机 Atspi GIR 为准：CharacterCount/CaretOffset 是字符数（UTF-8 码点，
  非字节）；GetStringAtOffset 的 word/sentence/line/paragraph 返回“前一个
  单元起点到下一个单元起点”，GetBoundedRanges 输入 `iiiiuuu`、输出
  `a(iisv)`。本项目只读查询按码点切片；word/sentence/line/paragraph 用
  简单码点规则分段，end 边界类型复用同一单元；字符几何按节点矩形与字符数
  近似（未反映多行/滚动），修改/滚动方法返回 false。标签文本取 name；
  文本控件文本取 value，secret 控件不声明 Text。
- 补充（Round 68）：编辑方法语义参考 GTK3
  [gtkentryaccessible.c](https://github.com/GNOME/gtk/blob/gtk-3-24/gtk/a11y/gtkentryaccessible.c)：
  `add_selection` 仅在当前无选区时 `gtk_editable_select_region` 并返回
  true，否则 false；`remove_selection` 要求 index 0 且已有选区，折叠到
  selection end（`select_region(end,end)`）；`set_selection` 要求 index 0
  且已有选区；`set_caret_offset` 调用 `gtk_editable_set_position`。
  本项目按此实现单选区请求队列，`SetCaretOffset` 折叠选区到新光标，
  `RemoveSelection` 折叠到选区末端；ScrollSubstring* 仍未实现。
- 补充（Round 69）：Cache 接口与状态协议来源为 at-spi2-core 2.62.2 的
  [Cache.xml](https://github.com/GNOME/at-spi2-core/blob/2.62.2/xml/Cache.xml)、
  [cache-adaptor.c](https://github.com/GNOME/at-spi2-core/blob/2.62.2/atk-adaptor/adaptors/cache-adaptor.c)
  和 [atspi-misc.c](https://github.com/GNOME/at-spi2-core/blob/2.62.2/atspi/atspi-misc.c)。
  Cache 项签名 `a((so)(so)(so)iiassusau)`，GetItems 在应用
  `/org/a11y/atspi/cache` 路径调用；libatspi 对 UnknownMethod 的 GetItems 会
  静默降级。状态数组必须是恰好两个 uint32 位掩码字（AT-SPI 状态 id 按位
  打包），不是状态 id 列表；本项目此前 GetState 与 Cache 项发的是 id 列表，
  已修正。Ready(version 2)、AddAccessible、RemoveAccessible 由 libatspi
  统一订阅；本项目仅在快照路径增删时发增量项。
- 补充（Round 70）：Text 几何方法以 at-spi2-core 2.62.2 的
  [Text.xml](https://github.com/GNOME/at-spi2-core/blob/2.62.2/xml/Text.xml)
  和 [atspi-text.c](https://github.com/GNOME/at-spi2-core/blob/2.62.2/atspi/atspi-text.c)
  为准：GetCharacterExtents/GetRangeExtents 的 D-Bus 返回是 `iiii` 四个
  int（不是 `(iiii)` 结构），GetOffsetAtPoint 返回 i；GetBoundedRanges
  输出 `a(iisv)`，其中 variant 当前未使用。本项目把每码点盒放在
  `AccessibleNode::text_rects`；`x_positions` 复用 `x_at` 的 bidi
  分 run 与 GDEF ligature caret 规则，但一次建 Layout 后遍历码点，避免
  O(n²) 重建。隐藏/截断文本和预编辑拼接没有单独盒，回退节点矩形。
- 补充（Round 71）：GetBoundedRanges 参考 atk-adaptor 2.62.2
  [text-adaptor.c](https://github.com/GNOME/at-spi2-core/blob/2.62.2/atk-adaptor/adaptors/text-adaptor.c)
  的 `impl_GetBoundedRanges`：返回 `a(iisv)`，start/end 为字符偏移、content
  为 UTF-8、variant 是未使用的 dummy int 0（atk 自身也用 int 0）；输入按
  XML 为 x/y/width/height/coordType/xClipType/yClipType。裁剪语义来自
  AtspiTextClipType 文档：NONE 保留相交字符，MIN 丢弃越过最小边界的字符，
  MAX 丢弃越出最大边界的字符，BOTH 仅保留完全位于框内的字符。本项目
  按轴独立应用；text_rects 缺失时返回空范围。
- 补充（Round 72）：截断几何以内部
  [painter.cpp](src/core/detail/ui/painter.cpp) 的 `text_shaped` 为基准：
  先以 `max_width - ellipsis.width * size` 求 limit，逐 glyph 找首个越过
  limit 的 end，再回溯到同 cluster 的首个 glyph，最后把该 glyph 的 cluster
  作为隐藏起点。label_block 的截断末行会先在文本末尾追加一个省略号，
  因此在几何判定中把该省略号宽度计入 measured；label_block 只给
  result.lines 内的行生成几何，隐藏行保持空盒。
- 补充（Round 74，tablet-v2 客户端经验）：
  - GTK 的 Wayland tablet 实现记录：轴/按钮事件应先累积，在
    `wp_tablet_tool.frame` 时统一填入
    [frame 时间戳后再分发](https://browse.dgit.debian.org/gtk+3.0.git/commit/gdk/wayland/gdkdevice-wayland.c?id=1ce81c0d1c2b9b87e501ce1d161687821a5a4887&pow_referer=#1)；
    本项目因此在 `Input::TabletTool` 内保存 pending 队列，frame 时 flush，
    避免所有事件 time=0。
  - wlroots 的 tablet-v2 修复记录：当已有 tablet focus 时直接发新的
    proximity_in，客户端应能处理旧 focus 的
    [proximity_out 缺失](https://code.hyprland.org/hyprwm/wlroots-hyprland/commit/09b2833dcddaae70e48902562c7e393db06ea521?style=split&whitespace=show-all&show-outdated=#1)；
    本项目在 Input 中向旧 focus 合成 proximity_out。
  - KDE bug 499576：tablet 的 proximity_in 可能按
    [父 surface 而非事件所在 subsurface](https://bugs.kde.org/show_bug.cgi?id=499576#c1#1)
    发送；libliui 当前只使用顶层窗口 surface，不涉及 subsurface 路由，记录
    为后续若引入 subsurface 时的注意点。
  - tablet-v2 协议规定 tool/tablet 的 `removed` 事件后客户端必须销毁对象；
    本项目在 removed 回调中完成销毁，并在析构时清理仍然存活的代理。
- 补充（Round 75，隐式 grab 与 leave 的客户端经验）：
  - GTK 的修复/评审记录说明：隐式 grab 期间 pointer focus 仍可能离开
    surface（例如 compositor 抢走输入或同客户端 surface 切换），客户端应
    把先前的 active 状态视为失效：
    [gtk!9956](https://gitlab.gnome.org/GNOME/gtk/-/merge_requests/9956)、
    [Debian #1151600](https://bugs.debian.org/cgi-bin/bugreport.cgi?bug=1151600&pow_referer=#1)；
    本项目的 core Input 会先发带 cancelled 的合成 release 再发 leave，
    `PointerInput` 据此不产生点击并清除 left_down/待处理 press。
  - KWin 的拖拽结束记录指出 drag 结束时可能没有 pointer up：
    [KWin!3592](https://invent.kde.org/plasma/kwin/-/merge_requests/3592/diffs#1)；
    因此 UI 适配器依赖 leave/cancel 清理活动按压，而不是等待 release。
  - 结论：这些是合法 compositor 行为，跨窗口显式捕获仍不能仅靠客户端 API
    实现；真正跨窗口拖放需要后续基于 `wl_data_device`/DnD 的源与目标链路。
- 补充（Round 76，ICU 本地化经验）：
  - ICU 官方 MessageFormat 指南建议把数字/日期交给
    [skeleton 或格式化参数](https://unicode-org.github.io/icu/userguide/format_parse/messages/)
    而不是让译者手写格式模式；复数应使用 `plural` 参数及 CLDR 规则。
    本项目因此保留 ICU MessageFormat 模式，传类型化参数，不自行翻译格式
    指令。
  - gettext + ICU MessageFormat 混用的讨论指出两者的复数模型不同
    （[StackOverflow](https://stackoverflow.com/questions/13734622/is-it-a-good-idea-to-use-gettext-and-icu-messageformat-combined)）；
    本项目统一选 ICU 复数规则，消息目录只保存模式。
  - ICU 78 中 `Locale::toLanguageTag<icu::UnicodeString>` 在本机探测时把
    字节直接塞进 UTF-16 产生乱码；改用 `toLanguageTag<std::string>` 再按
    UTF-8 输入构造 `Locale`。这个坑已记录，避免后续本地化代码重犯。
- 补充（Round 77，AT-SPI Text 滚动语义）：
  - GTK 的
    [ScrollSubstringTo/ToPoint 讨论](https://gitlab.gnome.org/GNOME/gtk/-/work_items/1625#1)
    指出 `ScrollSubstringToPoint` 常只按 start_offset 定位字符，并且 GTK3 的
    [实现只接受 window 坐标](https://salsa.debian.org/hypra-team/gtk3/-/commit/1e23b0385c833dda90ee4e1c43276a9d9356d8e7)；
    本项目的 Text 桥接只解析 window/parent 坐标，screen 坐标返回 false，
    与 Wayland 没有全局窗口位置的事实一致。
  - AT-SPI 文档确认 ToPoint 的坐标类型可以是 screen/window/parent：
    [Atspi.Text.scroll_substring_to_point](https://valadoc.org/atspi-2/Atspi.Text.scroll_substring_to_point.html#1)；
    本项目保留 parent 换算，不承诺 screen。
- 补充（Round 78，tablet pad 客户端经验）：
  - KWin 的
    [pad groups/modes 修正记录](https://invent.kde.org/plasma/kwin/-/commit/7abbddd5e3fa70a31e9736c24cba1a784e35e55e)
    指出一个 pad 可有多个 group，每个 group 是按钮/ring/strip 的子集并有
    多个 mode；本项目不能只跟踪首组，因此按 pad/group/control 索引保存
    button 表与当前 mode，并在事件中携带它们。
  - tablet-v2 协议规定 pad 的 removed 事件后客户端必须销毁所有 ring、
    strip、group，再销毁 pad 自身：
    [tablet-v2.xml](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blame/9ac1a0977eea1b2f525e375089131f7d696a74ee/stable/tablet/tablet-v2.xml?page=2#1)；
    本项目按该顺序清理代理。
- 补充（Round 79，DnD 目标经验）：
  - Wayland DnD 目标必须在 enter 事件给出的 serial 上调用
    `wl_data_offer.accept`，drop 时对选中的 MIME 调用 receive，读完再
    finish 并销毁 offer；协议参考
    [wayland.xml](https://browse.dgit.debian.org/libsdl2.git/tree/wayland-protocols/wayland.xml)；
    Blender 的 Wayland 客户端实现也按“accept serial → drop 读 pipe →
    finish”的顺序处理
    [GHOST Wayland](https://projects.blender.org/angavrilov/blender/blame/commit/f1d191120f4f1d762369b19bdbf8d9be29000d77/intern/ghost/intern/GHOST_SystemWayland.cpp#3)。
    本项目沿用现有 Clipboard 的 accept/finish 实现，并在 surface 销毁时
    detach 取消未完成的 drop 交付。
- 补充（Round 80，DnD 源经验）：
  - Wayland `wl_data_device.start_drag` 要求 origin surface 上匹配的隐式
    grab serial；source 被销毁会取消拖放会话：
    [Wayland protocol appendix](https://wayland.freedesktop.org/docs/html/apa.html#4)。
    KWin 在 start_drag 被拒绝时会补发 `wl_data_source.cancelled`：
    [KWin patch](https://sources.debian.org/patches/kwin/4:6.3.6-1/upstream_48ddfb59_wayland-Send-wl-data-source-cancelled-if-wl-data-device-start-drag-is-rejected.patch/)。因此
    本项目单独保存指针按压 serial，校验指针焦点，并处理
    cancelled/drop_performed/finished 与源销毁清理。
- 补充（Round 81，公开 C API 本地化边界经验）：
  - ICU 的 MessageFormat C API 本身以不透明句柄 `UMessageFormat` 暴露
    格式化对象（[ICU umsg.h](https://unicode-org.github.io/icu-docs/apidoc/dev/icu4c/umsg_8h.html#1)）；
    因此本项目公开 C ABI 也使用不透明 `libliui_ui_locale`/`catalog`，避免
    暴露 C++ 容器布局。
  - C API 返回动态字符串需要明确的释放函数；常见做法是由提供分配的库给出
    配对 release/free（例如 `foo_destroy`/**`free` 包装），而不是让调用方
    猜测分配器（[malloc 字符串 ownership 讨论](https://stackoverflow.com/feeds/question/22971847#1)）。
    本项目统一使用 `libliui_ui_free`，句柄用对应 `_destroy`，文本输出参数
    在错误时清零并返回 `libliui_result`。
- 补充（Round 82，CMake 静态 UI 依赖经验）：
  - CMake 静态库的 PRIVATE 依赖仍会以 `$<LINK_ONLY:...>` 进入
    `INTERFACE_LINK_LIBRARIES`，因此导出的 `libliui::ui_static` 会引用
    ICU 导入目标；包配置必须在加载 target 前 `find_dependency(ICU)`：
    [CMP0099](https://cmake.org/cmake/help/latest/policy/CMP0099.html)。
    本项目在 `libliuiConfig.cmake` 的静态分支增加 ICU 查找。
  - pkg-config 对应写 `Requires: libliui_core_static, icu-uc, icu-i18n`，
    静态归档用 `${libdir}/liblibliui_ui.a` 加 `-lstdc++` 路径，保证纯 C
    链接器需要时能带入运行时。
- 补充（Round 83，指针约束协议经验）：
  - `zwp_pointer_constraints_v1` 同一 surface 只能有一个 lock/confine；持久化
    lifetime 在激活/去激活后仍可复用，锁定时 `wl_pointer.motion` 停止但
    `wp_relative_pointer_v1.relative_motion` 继续发送：
    [pointer-constraints-unstable-v1.xml](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml)
    与
    [relative-pointer-unstable-v1.xml](https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/unstable/relative-pointer/relative-pointer-unstable-v1.xml)。
    因此本项目按窗口保存单一约束对象、使用 persistent lifetime，并为锁定
    模式增加独立相对运动事件；KWin 虚拟 seat 没有 pointer capability，
    不能在该会话验证真实激活。
- 补充（Round 84，公开主题 token API 经验）：
  - 主题 token 访问采用闭合枚举 + getter，返回不透明句柄，避免把内部
    `Theme` 结构布局变成公共 ABI；Blender 的界面主题也是按 `colorid` 查表/
    取色（`UI_GetThemeColor...`），而不是公开主题内部结构
    [Blender resources.cc](https://projects.blender.org/blender/blender/src/commit/7331c5f080d367ecc4529a27a7c62daa0c7ebe8f/source/blender/editors/interface/resources.cc#3)。
    本项目据此以 `libliui_ui_theme_color`/`metric` token 访问器暴露主题；
    公开 demo 只用已公开的 core Canvas 与 UI Theme/Locale，不引入内部控件。
- 补充（Round 85，Orca 真实屏幕阅读器经验）：
  - Orca 的活跃窗口查找要求 application 中存在 `role=window` 的子节点，且该
    节点带 ACTIVE + SHOWING 状态；同时 application root 的 `GetParent` 必须
    等于 desktop 的 accessible（可用 `org.a11y.atspi.Registry` + root path
    引用），否则会报“application unknown to AT-SPI2”。依据本地 Orca 51.2 的
    `ax_utilities.py` 的 `find_active_window`/`can_be_active_window` 与
    `ax_utilities_role.py` 的 `is_window`
    （[Orca upstream](https://gitlab.gnome.org/GNOME/orca/-/blob/main/src/orca/ax_utilities.py)）。
    本项目增加 window role/active 状态并修正 root parent 后，Orca 能设置
    active script 并 SayAll 读取内部 UI 的完整语义树。
- 补充（Round 86，公开布局 ABI 经验）：
  - 纯几何布局输出使用调用方提供的 `libliui_rect[]` + `libliui_ui_layout_result`，
    避免在 C ABI 暴露可变长数组或额外分配句柄；`item`/`options`/`result`
    都带 `struct_size`，C++ 封装再把结果转成 `std::vector<Rect>`。
    以 `struct_size` 开头的版本化结构在 PJRT C API 等项目是常见做法，
    但其可读性和隐藏行为成本也见 Android NDK 指南
    （[NDK API guidelines](https://android.googlesource.com/platform/developers/docs/+/refs/heads/main/api-guidelines/ndk.md)）；
    本项目沿用既有约定并在每次调用校验最小 `struct_size`，由 C++26 封装遮蔽
    字段初始化细节。
  - 公开 UI 目标不能为了布局算法拉入 `Painter`/FreeType：内部
    `layout.cpp` 实际只用 `Rect`/`Size` 和回调类型，故将其与 `Rect`
    定义拆到不依赖 Painter 的头，再编入 `libliui_ui`；这保持了
    `libliui_core` 的渲染依赖与公开 UI 的几何 API 边界清晰。
- 补充（Round 87，可选 image 模块经验）：
  - libpng 的简化内存 API（`png_image_begin_read_from_memory`/
    `png_image_finish_read`、`png_image_write_to_memory`）能覆盖 PNG 的全部
    color type/bit depth/interlace 解码与 RGBA 编码，避免引入手工 `setjmp`
    和逐行回调；但输出 alpha 是直通值，模块仍按 Lyren 语义自行预乘，编码前
    反预乘。libpng 许可为 libpng-2.0，系统动态链接，许可证副本单独保存。
  - `libliui_image` 不链接 `libliui_core`/`libliui_ui`，并自带结果消息函数和
    `Error` 类型，避免可选模块把 GUI 核心拖入最小消费工程；这验证了
    `LIBLIUI_BUILD_IMAGE` 关闭时 core/ui/ABI 不受影响、开启时独立静态归档的
    模块边界。
- 补充（Round 88，公开 UI Canvas 经验）：
  - 公共 UI Canvas 不复制、也不暴露内部 `Painter`：它只是在公开 core Canvas
    上叠加主题角色/颜色的非拥有视图；其余绘制原语通过 `base()` 使用 core
    Canvas。这样公开控件 API 之前就能让应用自定义绘制，并保持 UI 库不依赖
    字体/内部 Painter。
  - 文本角色使用与内部 `ui::type` 相同的默认基准（numeral 44、display 28、
    title 20、heading 16、lead 15、body 14、label 13、caption 12、micro 11），
    按公开 Theme 的 `font_size/14` 缩放；焦点环复用 Theme 的
    focus_ring_width/offset/radius 规则，避免公开与内部样式漂移。
- 补充（Round 89，公开 Button 与文本度量经验）：
  - 公开按钮的垂直居中不能只用 `font_size` 猜基线；给出 core
    `text_metrics`（直接复用内部 Painter 的 ascent/descent）后，公开 Button
    与内部控件的文字基线一致，且不需要公开字体内部结构。
  - Button 子集只做测量/绘制（kind/state/icon/disabled/focus），明确不处理
    事件路由和无障碍节点；这些仍属于内部 Ui/后续完整控件层，避免把不完整
    的交互语义冻结到公开 ABI。默认高度 40，宽度沿用内部 label + icon 的
    留白公式，图标 16、label 与图标间 22。
- 补充（Round 90，公开 Toggle 经验）：
  - Toggle 的尺寸不需要 Canvas/字体：默认高 28、宽 `round(h * 1.75)`，与
    内部 `measure::toggle` 一致；因此可以在无 GPU 的 C/C++ 测试里直接验证
    测量与状态校验，绘制成功路径放在 Wayland 按钮测试和公开 demo 共用真实
    帧回调。
  - 旋钮 on 颜色取公开主题 `on_accent`，off 使用内部同款白色；轨道 on 用
    `accent`、off 用 `fill`，禁用用 `faint` 旋钮；这样公开 Theme 不需要新增
    专门 toggle token，也不破坏已有主题 token 枚举。
- 补充（Round 91，公开 Slider 经验）：
  - 公开 Slider 将 value 限定为 [0,1]，width/height 为 0 取默认 160/28；
    测量可在无 GPU 测试中验证，绘制通过公开 UI Canvas 的填充/焦点环和 core
    Canvas 的旋钮填充完成，不需要暴露内部滑块动画/输入状态。
  - 轨道、填充、旋钮颜色全部来自公开主题 token 加内部同款白色，不新增
    token；accent=false 时使用 text，disabled 时填充/旋钮使用 faint，保持
    公开主题枚举稳定。
- 补充（Round 92，公开 Chip 经验）：
  - Chip 的宽度必须用真实 Canvas 测量 label 宽度（`ceil(label_width)+28`、
    尾部图标 +18、lead +22），所以没有像 Button/Toggle/Slider 那样增加
    无 GPU 单元测试；测量/绘制成功路径并入 `ui.button_wayland`，在 KWin
    虚拟会话中用 `--require-wayland` 验证。
  - selected 使用公开 accent 颜色手动降低 alpha 做 tint（而不是新增主题
    token），并沿用内部 chip 的图标位置/标签基线公式；这样公开 Theme 枚举
    保持稳定。
- 补充（Round 93，公开 Checkbox 经验）：
  - Checkbox 采用 18px 方框 + 10px gap + label 布局，measure 依赖真实
    Canvas 的 label 宽度；Checked 用公开 accent 填充与内置 check SVG 图标，
    未选中用 fill，禁用用 faint；不新增主题 token。
  - 与 Chip 一样，Checkbox 的成功测量/绘制并入 `ui.button_wayland`，在 KWin
    虚拟会话 `--require-wayland` 验证，避免为依赖 Canvas 的控件制造无意义
    的纯参数测试。
- 补充（Round 94，可选 net 模块经验）：
  - libcurl 的 easy handle 不能跨线程共享，单个 handle 只在一个线程使用；
    因此本模块每次请求独立 `curl_easy_init`，全局只通过 `std::once_flag`
    调一次 `curl_global_init`，并设置 `CURLOPT_NOSIGNAL`。来源：
    [libcurl thread safety](https://curl.se/libcurl/c/libcurl-thread.html)。
  - 网络模块不属于 core/ui，使用自己的 `libliui_net_result_message` 与
    `Error` 类型，不链接 `libliui_core`/`libliui_ui`；响应 buffer 由模块
    malloc，必须经 `libliui_net_response_destroy` 释放。libcurl 使用 curl
    许可证（[curl copyright](https://curl.se/docs/copyright.html)），保持
    系统动态链接并登记副本。
- 补充（Round 95，公开 TextField 经验）：
  - TextField 的 secret 遮蔽必须按 UTF-8 码点生成 bullet，且不能把
    `string_view` 指向临时 `ShownText` 的内部字符串（SSO 移动后会悬空）；
    实现改为 `ShownText` 自持 `std::string`，调用处再从它的稳定地址取视图。
  - 绘制将 value 放入 core Canvas clip 中；placeholder 用 faint、value 用
    text、icon 用 text_dim/text、focus 用 accent 描边，shortcut 仅在空值且
    未聚焦时显示；只冻结测量/绘制，不暴露编辑/光标/IME 状态。
- 补充（Round 96，公开 Link 经验）：
  - Link 的高度由文本 `text_metrics` 的行高决定，而不是固定控件高度；
    measure 返回 `ceil(text_width)+1`，绘制用行高中线计算基线，与内部 link
    的 `r.w = ceil(width)+1` / 文本行盒语义一致。
  - hover 时使用公开 text token 并画一条 `style.color` alpha 0.55 的 1px
    下划线（core Canvas fill），focus 用公开焦点环，disabled 用 faint；不
    包含点击/激活状态机与无障碍语义。
- 补充（Round 97，公开 Tabs 经验）：
  - Tabs 使用 `const char *const *labels` + `const uint32_t *label_lengths`
    并行数组避免公开可变长结构体；C++ 包装在调用期间维持指针/长度向量。
    measure 为各 label lead 角色宽度之和 + 固定 16px gap，draw 对整条 tab
    bar push clip，并在选中 tab 底部绘制 2px accent 下划线。
  - 公开 Tabs 不做内部 tabs 的溢出省略菜单/弹性动画/键盘 roving；focus
    只画 selected tab 的焦点环，交互仍由应用/后续控件层负责。
- 补充（Round 98，KWin 触控端到端调研）：
  - KWin 上游从 `f9bf0ee6b1e65cf9bad5a3d38ea417d264a33b55`（“Skip announcing
    restricted interfaces only to sandboxed clients”）起不再按
    `X-KDE-Wayland-Interfaces` 隐藏伪输入接口；KWin 6.8.4 中
    `org_kde_kwin_fake_input` 对非 sandbox 客户端可见，`authenticate` 直接
    接受，fake input 设备同时声明 pointer 与 touch。来源：
    <https://invent.kde.org/plasma/kwin/-/commit/f9bf0ee6b1e65cf9bad5a3d38ea417d264a33b55>、
    <https://invent.kde.org/libraries/plasma-wayland-protocols/-/blob/master/src/protocols/fake-input.xml>。
  - 实测 `tests/integration/touch_wayland.sh build` 通过：注入器先 bind +
    authenticate + registry roundtrip，再给 KWin 500ms 发布新输入设备，
    随后发送 down/motion/up + frame；公开 `libliui::core::Window` 收到
    `wl_touch` down/up 后正常退出。该路径是 compositor 路由验证，不是物理
    触控设备的硬件验证；fake-input 协议仅用于 tests/integration，不进产品库。
- 补充（Round 99，KWin pointer lock/confine 调研）：
  - KWin 6.8.4 的 `org_kde_kwin_fake_input` 同时声明 pointer 与 touch；
    注入器在 `authenticate` 后等待 500ms 让新设备发布，再以
    `pointer_motion_absolute` 建立 pointer focus。公开窗口在 pointer enter
    回调中调用 `set_pointer_constraint`，`locked`/`confined` 回调随后到达。
  - KWin `PointerInputRedirection::applyPointerConfinement` 的实现先尝试
    `(current.x, new.y)`、再尝试 `(new.x, current.y)`；若新的绝对位置同时
    越出两个轴，它可能直接返回当前点而不产生 move 事件。实测
    `pointer-confine 500 400 950 750` 只收到 confined + relative event，没有
    pointer move；改为“先注入边界外点，再注入窗口内点”后收到 confined 与
    bounded move，且无越界坐标。该行为是 compositor 的 confine 语义细节，
    不是 libliui 的约束提交失败。来源：
    <https://invent.kde.org/plasma/kwin/-/raw/master/src/pointer_input.cpp>。
  - 实测 `tests/integration/pointer_wayland.sh build` 通过：lock 收到
    `locked` + `relative_motion`，confine 收到 `confined` + 窗口内 pointer
    motion。测试验证的是 KWin 虚拟 compositor 的 pointer constraint 路径，
    不是物理鼠标/触控板硬件；fake-input 协议仍为 test-only。
- 补充（Round 100，KWin 跨窗口拖拽调研）：
  - 实测 `tests/integration/drag_wayland.sh build` 通过；保留日志的事件
    顺序为：A enter(400,400) → A press → A move(850,750)（越出 A 的 800
    宽）→ A release → A leave → B enter(950,750)。拖拽按住期间窗口 B 没有
    pointer 事件，说明 KWin 在虚会话中按 Wayland 隐式 grab 保留了 A 的
    pointer focus，release 后才把 focus 交给下面的全屏 B。
  - 该测试使用同一 test-only KWin fake-input 协议；fake input 的 button
    请求使用 Linux `BTN_LEFT`（272）与 `wl_pointer` pressed/released 状态。
    测试覆盖普通跨窗口/越界拖拽的 compositor 路径，不新增 libliui 的显式
    pointer capture API。
- 补充（Round 101，公开 Segmented 经验）：
  - 公开 Segmented 的测量沿用内部公式：equal 模式按
    `(ceil(widest)+24)*n`，proportional 模式按 `sum(ceil(label)+24)`；
    默认高度取内部 medium 的 34px。绘制时 equal 按 rect 宽度均分，
    proportional 将 label 宽度按比例缩放到 rect，并在最后一个 cell 补齐
    余量；selected 滑块 inset 3、背景用公开 FILL、滑块用 ELEVATED。
  - 文本颜色使用 selected/hovered → text、其他 → text_dim、disabled →
    faint，整块 push clip，焦点环只围绕 selected cell；不包含内部
    roving/点击/滑块弹簧动画，与公开 Tabs 的绘制子集边界一致。
- 补充（Round 102，HDR/color-management 调研）：
  - KWin 6.8.4 虚拟输出广告 `wp_color_manager_v1` v3；实测 manager
    supported_feature 为 1、2、4、5、6、7、8（parametric、set_primaries、
    set_luminances、set_mastering_display_primaries、extended_target_volume、
    windows_scrgb、windows_bt2100）；`wp_color_management_output_v1`
    获取的 output image description 可以 ready，`create_windows_bt2100`
    也 ready。协议文档：
    <https://gitlab.freedesktop.org/wayland/wayland-protocols/-/blob/main/staging/color-management/color-management-v1.xml>。
  - 实现只使用预定义的 Windows-scRGB 与 Windows-BT.2100 图像描述：manager
    feature 不可用时 `set_color_mode` 返回 UNSUPPORTED；创建对象后监听
    `ready2`，ready 时调用
    `wp_color_management_surface_v1.set_image_description(perceptual)`，
    再交回公开 APPLIED 事件；`failed` 转 FAILED 并带上 protocol cause。
    image description 设置是双缓冲状态，下一次 window present 生效，core
    在 APPLIED 时安排 render。
  - 实测 `tests/integration/color_wayland.sh build` 通过，日志为
    `color mode=1 type=0 cause=0`（scRGB）与 `color mode=2 type=0 cause=0`
    （BT.2100）。这验证的是 compositor 接受内容图像描述；没有查询输出
    颜色描述、没有 ICC/参数化创建、没有 physical HDR 显示器/tone-mapping
    端到端验证。协议 XML 由系统 wayland-protocols staging 提供。
- 补充（Round 103，Spinner/Skeleton 与 UI Canvas arc）：
  - 公开 UI Canvas 之前没有主题色 arc 包装；新增
    `libliui_ui_canvas_draw_arc`，先通过 `libliui_ui_theme_color` 解析颜色
    token，再调用公开 core `libliui_core_canvas_draw_arc`。Spinner 的 phase
    取小数部分映射到 0..2π，固定 sweep 为 2π×0.25，不引入内部时间驱动/
    shader 动画。
  - 内部 Skeleton 使用 shader sheen 动效；公开子集只提供静态主题色填充
    (`libliui_ui_skeleton_draw`)，避免为了绘制占位符暴露内部时间/动画状态。
    两者都没有测量函数，调用方用 rect 指定尺寸，和公开 Canvas 绘制原语
    一致。
- 补充（Round 104，可选 icons 模块经验）：
  - nanosvg 的 `nsvgRasterize` 输出非预乘 RGBA；模块在拷出前统一做
    premultiply，与 `libliui_image` 的预乘 RGBA8 约定一致。SVG 按
    `min(width/img_w, height/img_h)` 缩放并居中，letterbox 像素保持透明；
    模块不解析外部 image/字体资源。
  - 静态归档导出时，如果把以 interface target 提供的 `libliui_nanosvg`
    作为 PRIVATE 依赖，CMake 会要求它出现在导出集合中；由于 nanosvg 是
    头文件实现且编译进模块对象，改为给 icons 目标私有 include 目录即可，
    这样 `libliui_icons_static` 没有未导出的传递 target，0 外部依赖。
- 补充（Round 105，可选 media_core 调研）：
  - 常见媒体播放器（mpv/HTMLMediaElement 类）通常区分 idle/loading/
    playing/paused/completed；本项目当前 `libliui_media_core` 只实现无 I/O 的
    单曲目状态机，故意不引入 loading/idle 网络状态（留给后续 player/
    decoder 层），也不提供队列（计划由 `libliui_media_player` 提供）。来源
    参考：<https://mpv.io/manual/master/> 的 playback state/`core-idle` 语义。
  - `finish` 显式把位置设为 duration 并进入 ENDED；ENDED 上 seek 到中间位置
    进入 PAUSED（seek 后通常继续播放），ENDED 上 play 从 0 重新开始；这些
    转换由 `media.core`/`media.static_core` 覆盖，保证后续 player 层有明确
    的基础状态机可复用。
- 补充（Round 106，公开 Menu 经验）：
  - 菜单公开 API 使用 labels/icons/label_lengths/icon_lengths/flags 五组
    并行数组，避免 C ABI 中嵌套可变长 item 结构；hovered/focused 为 item
    索引（-1 可空），separator 由 flag 标识并忽略 label/icon。measure 高度
    为 padding*2 + 34*item + 9*separator，宽度按内部菜单公式
    `max_content + (has_icons ? 64 : 40)` 并 clamp 到 136..320。
  - draw 使用 ELEVATED 背景与 SURFACE_EDGE 边框、hover/focused 行 HOVER
    高亮、danger 文本/图标色、disabled faint、checked 使用 accent check
    图标；label 区域 push core clip 防止覆盖 check/chevron 区域。只做绘制，
    不包含弹出定位、键盘/子菜单/溢出与无障碍语义。
- 补充（Round 107，公开 Tooltip/Toast 经验）：
  - 公开 Tooltip 采用内部 caption 角色与 28px 高度，测量宽度为
    `ceil(caption_width)+20`；绘制 ELEVATED 背景、SURFACE_EDGE 边框并居中
    caption。内部 tooltip 的 anchor/安全区放置、延迟/淡入淡出/动画不公开，
    调用方可配合公开 layout::place_floating 使用。
  - 公开 Toast 采用内部 label 角色与 40px 高度，测量宽度为
    `max(96, ceil(label_width)+56)`；icon 为空时回退 `info`，error 时图标
    使用 danger 色，否则 accent；文本在 x+40 起的裁剪区绘制。动作按钮、
    定时/堆叠/淡出/焦点语义不公开。
- 补充（Round 108，公开 UI Canvas shadow/gradient）：
  - UI Canvas 之前只能做 solid fill/stroke；新增 shadow 与 vertical gradient
    包装，仍通过 theme color token 解析颜色再调用公开 core Canvas。shadow
    使用 SHADOW token 与 radius/blur，gradient 使用两个 theme token；两者
    只影响绘制，不改变控件 measure。
  - Menu/Tooltip/Toast 采用与内部一致的两层阴影参数（Menu/Toast y+6 blur24
    与 y+1.5 blur4；Tooltip y+3 blur12 与 y+1 blur4），使公开 overlay 的
    视觉层次接近内部控件。测试通过 Wayland 控件帧同时验证 gradient/shadow
    调用与所有控件绘制路径。
- 补充（Round 109，libsndfile 音频解码调研）：
  - libsndfile 1.2.2（Arch `libsndfile`）声明 LGPL-2.1-or-later；上游
    `COPYING` 已登记为 `licenses/libsndfile-COPYING.txt`。API 使用
    `sf_open(..., SFM_READ, &info)` 与 `sf_readf_float`，文件路径按 Linux
    字节/UTF-8 语义传给 libsndfile；文档：
    <https://github.com/libsndfile/libsndfile/blob/master/docs/api.md>。
  - 解码输出为非预乘（普通 PCM）交错 float32，按 16 位 WAV 归一化到
    [-1,1]；模块限制 64Mi 样本（约 256MiB float32），避免大文件无界分配。
    测试写 8kHz/单声道/4 帧 PCM16 WAV（0、0.5、-0.5、32767），验证
    channels/sample_rate/frames/sample_count 与 C ABI buffer/释放。
  - `media` 预设现包含 media_core 与 audio_decode，新增 `media.audio_decode`
    /`media.static_audio_decode` 与 `media.audio_decode.abi_*`；没有
    `media-decode` 独立预设，单独只构建解码模块可用
    `-DLIBLIUI_BUILD_MEDIA_AUDIO_DECODE=ON`。
- 补充（Round 110，HDR 输出颜色查询调研）：
  - `wp_color_management_output_v1.get_image_description` 创建的
    image description 在 ready2 后可通过 `get_information` 取到
    primaries/primaries_named/tf_power/tf_named/luminances/target_*；
    ICC 事件携带 fd，必须关闭；模块把 fd 关闭并只记录 icc_size。
  - KWin 6.8.4 虚拟输出 `Virtual-0` 的实际结果：
    `output color ready=1 cause=0 fields=0x1f7 primaries=1 transfer=2`
    （named/xy primaries、named transfer、luminances、target primaries/
    luminance/CLL/FALL；named primaries=srgb、transfer=gamma22）。测试通过
    `Application::query_output_color` 等待 READY；每个 application 同时只
    允许一个 pending 查询，输出名只在回调期间有效。
- 补充（Round 111，Display P3 parametric 调研）：
  - KWin 6.8.4 支持 parametric creator 与 named primaries 1..10；named
    transfer 列表为 2/11/5/1/13/14（gamma22、st2084_pq、ext_linear、
    bt1886、hlg、compound_power_2_4），**不**广告 srgb/ext_srgb named
    transfer。因此 Display P3 使用 primaries=9 (display_p3) +
    tf=2 (gamma22)，不伪造 sRGB transfer；未显式设置 luminances，由
    compositor 使用默认值。
  - 新增 `LIBLIUI_CORE_COLOR_MODE_DISPLAY_P3`/`ColorMode::display_p3`；
    创建前检查 manager `parametric` feature、named primaries/transfer
    位掩码，避免触发协议错误。`color_wayland` 三次运行分别得到
    `color mode=1/2/3 type=0 cause=0`（mode 3 = Display P3）。
- 补充（Round 112，公开 Dialog 经验）：
  - Dialog 采用固定 400px 测量宽度，标题使用 title 角色，detail 使用 label
    + text_dim 角色；detail 只按 `\n` 分行绘制，不自动做 UAX#14/grapheme
    折行，调用方需要提供已换行的内容。高度 = padding*2 + title 行高 +
    (detail行数 * 行高 + 8) + (按钮区 16+40)；
  - action 使用公开 Button primary、cancel 使用 ghost，按钮尺寸通过公开
    `libliui_ui_button_measure` 获取；右下角对齐，action 在 cancel 右侧。
    背景与两层 shadow 复用公开 UI Canvas 效果入口，整个 dialog push clip；
    不包含事件、焦点和按钮 hover 状态。
- 补充（Round 113，公开 TextArea 经验）：
  - TextArea 复用了 field_pad_x 作为内外边距，文本用 body 角色与
    `\n` 分行；测量宽度由 desc.width 指定（<=0 用 240px），高度为
    `padding*2 + 行数*行高`，空值也按一行高度；placeholder 使用 faint 色，
    disabled 同样 faint；文本在 inner rect 内 clip，focus 时绘制 outer
    focus ring。与内部 TextArea 不同，本子集不做 UAX#14/grapheme 折行、
    光标/选择/编辑/IME。
- 补充（Round 114，media player 语义）：
  - player 仅在内部拷贝 track 字符串并委托 media_core session；没有解码/
    音频输出，也没有自动计时推进。`play_index` = set_track + play；
    `play` 在无当前项且有队列时从索引 0 开始；空队列 play/next/previous
    返回 INVALID_STATE。
  - `finish` 在 media_core 进入 ENDED 后按 repeat 处理：ONE 重播当前项、
    ALL 前进并环绕、OFF 保持 ENDED。`next`/`previous` 在边界只有 ALL
    才环绕，否则 no-op；repeat mode 非法值返回 INVALID_ARGUMENT。
  - `set_queue` 先完整拷贝校验，再 `session_clear` 并替换队列、清除当前项；
    `clear` 同时清 session/队列/当前项。`media`/`media-static` 预设现在
    包含 media_core、audio_decode、media_player。
- 补充（Round 115，preferred color feedback 调研）：
  - `wp_color_management_surface_feedback_v1.get_preferred` 返回的 image
    description 与 output image description 一样支持 `get_information`；KWin
    6.8.4 窗口实测 `preferred color ready=1 cause=0 fields=0x1f7
    primaries=1 transfer=2`，与输出查询相同。
  - 内部把 image description/info listener 和字段解析抽成 `ColorInfoQuery`，
    output query 与 preferred query 各自持有并映射到公开事件；每个窗口
    同时只允许一个 pending preferred query，窗口销毁时直接销毁 query/feedback，
    不调用回调。C++ Window 用独立 callback state 保留 std::function，移动
    Window 后地址不变。
- 补充（Round 116，自定义参数化 image description 调研）：
  - KWin 6.8.4 广告 parametric、set_primaries、set_luminances、
    set_mastering_display_primaries、extended_target_volume 以及
    windows_scrgb/windows_bt2100；不广告 set_tf_power 或 ICC。故自定义描述
    当前只支持 named primaries/transfer + 可选 primary luminances，不发送
    target primaries/luminance、max_cll/fall 或 tf_power。
  - C ABI `LIBLIUI_CORE_COLOR_MODE_CUSTOM` 只作为异步 ColorEvent 的 mode
    使用，`set_color_mode(CUSTOM)` 被拒绝；`set_color_description` 校验
    primaries/transfer 支持位、FLAG_LUMINANCES 与 set_luminances feature 后
    创建 parametric creator。KWin 自定义 sRGB + gamma22 + 0.2/80/80 cd/m²
    实测 `color mode=4 type=0 cause=0`。
- 补充（Round 117，TagLib 本地扫描调研）：
  - TagLib 2.3.2（Arch `taglib`）声明 LGPL-2.1-only 与 MPL-1.1；上游
    COPYING.LGPL/COPYING.MPL 已登记到 licenses/。使用
    `TagLib::FileRef(path)`、`file.tag()`、`file.audioProperties()->
    lengthInMilliseconds()`，字符串通过 `TagLib::String::toCString(true)`
    取 UTF-8。
  - local 扫描按扩展名过滤（mp3/flac/ogg/oga/opus/wav/wave/aif/aiff/m4a/
    aac/ape/wv/mpc/wma），递归/非递归可选，结果按路径排序；title 为空时
    回退文件 stem，artist 可为空。URI 使用 `file://` + 逐字节 percent
    encoding；回调是借用的 path/track，调用方可复制进 player 队列。
  - 测试写 8kHz/单声道/1s WAV（8000 帧、16000 字节数据）与 txt、嵌套文件，验证递归/非
    递归、元数据、URI 编码、C ABI；`media`/`media-static` 现在包含
    media_core、audio_decode、player、local。
- 补充（Round 118，PipeWire 音频输出调研）：
  - PipeWire 1.6.12 使用 `pw_thread_loop` + `pw_stream_new_simple`；
    创建 thread loop/context/core 后在 lock 内 `pw_stream_connect`
    （`AUTOCONNECT | MAP_BUFFERS | INACTIVE`）并启动 thread loop；
    `start/stop` 通过 `pw_stream_set_active`；state_changed 映射为
    STOPPED/STREAMING/ERROR。process 回调按 F32 交错布局填缓冲，fill 返回
    帧数，剩余帧补零。参考示例：
    <https://docs.pipewire.org/devel/audio-src-ring2_8c-example.html>。
  - 输出模块不做重采样/混音/队列；fill 回调运行在 PipeWire 线程，必须快且
    线程安全。测试在无 PipeWire 会话/sink 时 SKIP；当前环境设置
    `XDG_RUNTIME_DIR=/run/user/$(id -u)` 手动验证共享/静态测试均输出
    `audio output: streaming and stopped`。PipeWire 许可证为 MIT，已登记
    `licenses/pipewire-MIT.txt`。
- 补充（Round 119，公开 Select 经验）：
  - Select 作为纯触发按钮绘制，value 为空时才显示 placeholder；文本使用
    label 角色，disabled 时 text 与 icon 都转 faint；icon 使用内置
    `chevron-down` 16px，位于右侧，文本 clip 到 icon 左侧。width<=0 用
    content 宽度并保底 160px，高度固定 40px。
  - 焦点态在 1px accent 描边后额外绘制公开 focus ring；不含 popup、选择
    事件、键盘 roving 或打开状态。测试覆盖 measure/draw 与 KWin 控件帧。
- 补充（Round 120，公开 Label 经验）：
  - Label 复用公开文本角色/主题颜色枚举，measure 宽度为最宽显式行、高度
    为行数×行高；空文本返回 0×0，绘制直接成功；role/color/align 越界返回
    INVALID_ARGUMENT。文本在 rect 内 clip，按行计算 baseline 与水平对齐。
  - 与 TextArea 一样只按 `\n` 分行，不做 UAX#14/grapheme 自动换行、截断
    或无障碍语义。测试覆盖 heading 角色、居中两行文本 measure/draw。
- 补充（Round 121，公开 Scrollbar 经验）：
  - Scrollbar 测量长度/厚度默认 200/12，垂直返回 (thickness,length)、
    水平返回 (length,thickness)；value/extent 在绘制时 clamp，extent
    最小 0.05，滑块最小 24px。轨道用 LINE，滑块按 disabled 为 FAINT、
    dragging 为 ACCENT、hovered 为 TEXT、否则 TEXT_DIM，滑块内缩 2px。
  - 本子集只做绘制/测量，不包含 wheel/drag 输入、滚动容器、键盘或
    无障碍语义；测试覆盖垂直 200×12 measure、hover 绘制与 KWin 控件帧。
- 补充（Round 122，公开 Progress 经验）：
  - Progress 固定为确定值绘制，measure 仅在 width/height<=0 时用 240/8；
    draw 使用 rect 尺寸，value clamp [0,1]，轨道 LINE，填充 ACCENT，
    disabled 填充 FAINT。没有 indeterminate 动画、aria/role、键盘或输入。
  - 测试覆盖 200×6 测量与半值绘制；公开 UI 控件测试继续在无 Wayland
    会话时 SKIP。
- 补充（Round 123，media UI 经验）：
  - NowPlaying 卡片复用公开 UI C ABI：标题 label/text、artist caption/
    text_dim、progress（value 由 Progress 自行 clamp），卡片 320px 宽、
  高度由 title/artist 行高与间距计算。卡片用公开 shadow/ELEVATED/
  SURFACE_EDGE 与 theme radius+4。
  - C++ 封装用 `libliui::media::Error`（media_core 头里的同类型）但模块只
  公开链接 libliui_ui；测试在无 Wayland 时 SKIP，手动 KWin 运行输出
  `media ui now playing: drawn`。没有播放控制按钮、队列或交互。
- 补充（Round 124，local provider 经验）：
  - `libliui_media_providers_local_search` 复用 media_local 的扫描回调，
  用 ASCII lower 后的 substring 过滤 title/artist/path；空 query 匹配
  全部；回调 path/track 借用；目录/空路径/非法 query 返回错误。实现
  不持有文件、不缓存、不依赖网络/账号。
  - 测试写入同目录/嵌套 WAV，验证空 query 全部、大小写不敏感 title/path、
    NESTED 匹配、缺失目录、C ABI 计数；`media`/`media-static` 预设现在
    包含 providers，计数 53/75。
- 补充（Round 125，公开 Badge 经验）：
  - Badge 使用 micro 文本/主题颜色；neutral 为 LINE 背景+text_dim，
    accent 为 ACCENT+on_accent，danger 为 DANGER+on_accent；高度固定
    20px，宽度为 ceil(text)+16px；文本在 rect 内 clip 后居中。
  - 没有图标、tone 之外的变体、交互或无障碍语义。测试覆盖 "New" 的
    measure/draw 与 KWin 控件帧。
- 补充（Round 126，公开 Radio 经验）：
  - Radio 复制 Checkbox 的 18px 控件尺寸/10px label gap/默认 28px 高度
    与状态位，但用全圆角容器；checked 时填充 accent 并绘制 8px 内点
    on_accent，hover/pressed 用 HOVER/PRESS 覆盖，disabled 用 FILL/FAINT。
    不带组的互斥/键盘选择；focus 时绘制整行 focus ring。
  - 测试覆盖 checked+focused 的 measure/draw 与 KWin 控件帧。
- 补充（Round 127，公开 Avatar 经验）：
  - Avatar 测量为 size×size（size<=0 用 32），绘制用 rect 全圆角背景；
    neutral 用 LINE/text_dim，accent/danger 用 ACCENT/DANGER + on_accent；
    initials 使用 micro 角色、测宽后水平居中、裁剪到 rect。
  - 不包含图片、在线状态、tone 之外变体或无障碍语义；测试覆盖 "AB"
    40px accent measure/draw 与 KWin 控件帧。
- 补充（Round 128，公开 Banner 经验）：
  - Banner 用 label/caption 角色测量 title/message 高度，卡片宽度固定
    360px；icon 默认 info（danger 用 circle-alert），tone 只影响 icon
    颜色；卡片 ELEVATED/SURFACE_EDGE/theme radius+2，无 shadow。
  - 至少 title/message 之一非空；文本只按 `\n` 分行、不自动 wrap；无动作
    按钮/关闭/事件。测试覆盖 danger 的 title+message 测量/绘制。
- 补充（Round 129，ICC image description 调研）：
  - 协议要求通过 `create_icc_creator`、`set_icc_file(fd, offset, length)`
  提交 seekable/readable 的 ICC 数据（最大 32MiB），随后 `create` 得到
  image description 并监听 ready/failed；缺少 `icc_v2_v4` feature 时不应
  创建 creator。内部用 `memfd_create(MFD_CLOEXEC)` 写入并在 create 后关闭
  fd，pending mode 记为 ICC。
  - KWin 6.8.4 的 color_manager features 没有 ICC（0），因此
  `color_icc_wayland.sh` 只能验证返回 UNSUPPORTED 与空 profile 拒绝，
  `SKIP: compositor does not advertise icc_v2_v4 (ICC success path
  unverified)`；成功路径标记未验证，待支持 ICC 的 compositor（按用户
  2026-12-17 指示，物理/硬件验证项可先提供 API 并标记未验证）。
- 补充（2026-12-17，传统历法/黄历调研）：
  - 来源：独立 `tyme4cpp`（MIT，上游 6tail，ERFA BSD-3-Clause）提供公历/
    农历/节气/节日与四柱（`SolarTime::get_lunar_hour().get_eight_char()`），
    以及 `SixtyCycleDay`/`LunarDay` 的建除、黄黑道、九星、胎神、六曜、
    二十八宿、月相、小六壬、吉神/凶神、宜/忌、彭祖百忌等日级黄历数据；
    它没有刻柱公共 API。`yinpanqimen-qt` 的 `chart_engine.cpp`/`chuanren.cpp`
    给出刻柱公式：`ke_g = hour_index % 10; if (ke_g > 4) ke_g -= 5;
    ke_index = ke_g*12 + ((hour%2==0 ? 60+minute : minute)/10)`；刻柱为
    `SixtyCycle::from_index(ke_index)`，与 QT 的 `app/panels/pillar_strip.*`
    的年/月/日/时/刻柱显示和 `time_selector.*` 的五段选择器对应。
  - 设计：基础 `libliui_ui` 只放不依赖 tyme 的 CalendarGrid/PillarStrip/
    DateTimePicker；可选 `libliui_ui_calendar` 负责 tyme 桥接与黄历数据/卡片。
    年上取月用五虎遁首月 `(year_stem%5)*2+2`，日上取时用五鼠遁首时
    `(day_stem%5)*2`，时上取刻输出 12 桶。九宫八卦不内置算法，仅
    `libliui_ui_calendar_compute_extra` provider 钩子；无 provider 返回
    UNSUPPORTED。测试比对固定期望，并覆盖公历/农历、四柱、候选与黄历
    字段；`ui_calendar` 共享/静态预设需 tyme CMake 包，共享目标要求 tyme
    带 PIC。
  - 农历月网格：用 `LunarDay::from_ymd(year, leap ? -month : month, 1)`
    取农历月初一，转 `SolarDay` 求 weekday 与周起始偏移，再以
    `LunarDay::next` 生成 42 格；主标签 `day.get_name()`（初一..三十），
    副标签格式化 `SolarDay` 为 `YYYY-MM-DD`，`LunarMonth::get_month_with_leap`
    与输入 signed month 比较判定 IN_MONTH。2024 正月首日 2024-02-10
    （周日索引 6），29 天到 2024-03-09；非法闰月由 `LunarDay::from_ymd`
    抛出后转 INVALID_ARGUMENT。
  - 五行色：公开 token 为 wood/fire/earth/metal/water，Light 采用 Qt 程序
    可读文本色 `#2e7d4f/#b32a20/#7a4420/#8a6a00/#245a9c`，Dark 采用
    `#6ee7a0/#fca5a5/#e8b58e/#fde047/#93c5fd`；high_contrast 向 text 混合
    18%。这些是文字色，不替代语义 accent/danger。PillarStrip 的 colors
    追加在 characters 之后，旧 struct_size 用默认 text；校验上界必须从
    FILL 改到 WATER，否则新 token 会被所有 Label/Canvas 等控件拒绝。
  - 坑：C 结构体名与 C 函数名不能同名（`libliui_ui_calendar_bazi` 类型
    改为 `libliui_ui_calendar_bazi_chart`）；tyme `Week::get_name()` 只返回
    “六”，本模块公开 `weekday` 统一加“星期”；冲煞用日支的
    `get_opposite().get_zodiac()` 与 `get_ominous()`（如 2024-02-10 为
    “冲狗煞南”），不是当日生肖本身。
  - 未验证：独立农历月网格、九宫八卦内置算法、真实设备时间选择器交互、
    黄历卡片之外的应用布局/打印/导出；基础控件只做绘制/测量。
- 补充（Round 130，公开 Icon 经验）：
  - Icon 只是公开 Canvas draw_icon 的测量/颜色 token 包装：measure 返回
    size×size（size<=0 用 20），draw 直接按 rect 调 draw_icon；name 非空、
    color 为公开主题色枚举。没有状态/交互/无障碍语义；测试覆盖 20px
    search icon 与 KWin 控件帧。
- 补充（Round 130，公开 Icon 经验）：
  - Icon 只是公开 Canvas draw_icon 的测量/颜色 token 包装：measure 返回
    size×size（size<=0 用 20），draw 直接按 rect 调 draw_icon；name 非空、
    color 为公开主题色枚举。没有状态/交互/无障碍语义；测试覆盖 20px
    search icon 与 KWin 控件帧。
- 补充（Round 64）：Value 接口（来源：
  [Value.xml](https://github.com/GNOME/at-spi2-core/blob/master/xml/Value.xml)）
  只有属性、没有方法：version(u)、MinimumValue(d)、MaximumValue(d)、
  MinimumIncrement(d)、CurrentValue(d, readwrite)、Text(s)。CurrentValue
  写入是 double；accessible-value PropertyChange 也是 double variant。本项目
  把滑块 numeric 语义设为 0–100（步长 1），Text 保留百分比字符串；
  CurrentValue 写入在桥接层归一化到 [0,1] 后经独立 value_fd 交给 Ui 线程，
  由下一帧滑块消费；归一化是内部约定，不改变 AT-SPI 属性上的数值。

### 触控到指针/滚动映射

- 来源：[libinput gestures](https://wayland.freedesktop.org/libinput/doc/1.20.0/gestures.html#1)、
  [gjsify TouchPointerTranslator](https://github.com/gjsify/gjsify/pull/1591#1)、
  [zed/gpui Wayland touch 支持](https://github.com/zed-industries/zed/pull/40139#1)、
  [Qt/Wayland 触控与合成指针事件讨论](https://bugs.launchpad.net/calibre/+bug/2059785/comments/12#1)。
- 结论：触控到指针的合成必须先明确所有权，避免 compositor/工具包同时发送
  的合成 pointer 事件造成双重处理；单指按压、移动与点击阈值通常由上层
  Ui 决定，libinput 的 hold/gesture 阈值不能作为通用点击判据；第二指落在
  已开始的单指交互上通常转入 pan/scroll。
- 对本项目：`TouchPointer` 只消费原始 `wl::TouchEvent`（不混入 pointer
  事件），首指按 Ui 的 6 像素拖拽阈值驱动 press/move/release，第二指取消
  尚未生效的按压并进入双指滚动，所有手指抬起后才恢复指针；真实触控设备/
  compositor 端到端验证仍需硬件或可注入 touch 的会话。

### 字体 ligature caret

- 来源：[HarfBuzz `hb_ot_layout_get_ligature_carets`](https://harfbuzz.github.io/harfbuzz-hb-ot-layout.html#hb-ot-layout-get-ligature-carets)、
  [Pango glyphstring.c](https://gitlab.gnome.org/GNOME/pango/-/blob/1.57.0/pango/glyphstring.c)、
  早期调研记录中的 Pango MR #445。
- 结论：HarfBuzz 的 `caret_count` 是容量输入/实际输出，返回值才是该字形的
  caret 总数；容量为 0 且数组为 NULL 时返回总数，必须按总数分配数组后再取。
  n 字符 ligature 有 n-1 个 caret，不包含首字符位置；位置是字形坐标且需加
  glyph 原点。caret 列表按视觉从左到右排列，RTL 逻辑边界应按列表反向映射。
  Pango 只对单 spacing glyph cluster 使用 caret（忽略 mark），LTR 从
  `start_xpos` 加、RTL 从 `end_xpos` 加。
- 对本项目：当前只在单字形 cluster、内部 grapheme 边界数与 caret 数相等、
  caret 有序且落在字形跨度内时采用；LTR 升序、RTL 反向，其余情况保留比例
  插值。Noto Sans `ffi` 的 [315, 631] 与 Noto Sans Arabic UI `بلحى` 的
  [706, 1343]（upem 1000）用于测试；后者需显式指定该字体族才会成形。

### 嵌套菜单

- 来源：[Chrome 菜单键盘/焦点模型](https://developer.chrome.com/docs/modern-web-guidance/guides/ui-components/app-menus.md.txt#1)、
  [GTK MenuShell take-focus](https://docs.gtk.org/gtk3/property.MenuShell.take-focus.html#1)、
  [GTK 菜单键盘导航 bug 53544](https://bugzilla.gnome.org/show_bug.cgi?id=53544#1)、
  [Immediate Mode GUI 键盘焦点与事件传递](https://www.gamedeveloper.com/programming/keyboard-focus-and-event-trickling-in-immediate-mode-guis#1)。
- 结论：菜单每一层应有自己的焦点作用域；子菜单未打开时不能抢占父菜单的
  键盘导航，Left 应关闭当前子菜单并把焦点交回父菜单项，Right 打开子菜单、
  Enter/Space 激活，typeahead 只在当前菜单层内搜索；关闭整层时焦点回到
  打开菜单前的控件。
- 对本项目：`MenuLevel` 栈引用父项 `children` 向量，不复制 move-only
  action；`Focusable.menu_level` 让焦点键按最深菜单过滤；打开子菜单不额外
  复制菜单数据，滚动 id/无障碍节点按父菜单项派生。当前子菜单由 Right/Enter
  或指针点击打开，鼠标悬停自动展开尚未实现。

### 富文本文档布局

- 来源：[Pango Text Attributes and Markup](https://docs.gtk.org/Pango/pango_markup.html)、
  [What HarfBuzz doesn't do](https://harfbuzz.github.io/what-harfbuzz-doesnt-do.html)、
  [Celesta `<Span>` rich text handoff](https://raw.githubusercontent.com/celesta-studio/Celesta/582222d9606570d6b8f92d2b4f7a41e7b52acd34/docs/handoff/2026-10-09-rich-text.md)、
  [Flutter TextSpan](https://main-api.flutter.dev/flutter/painting/TextSpan-class.html)。
- 结论：把“影响 shaping/布局的属性”（字族、字重、字号、语言、fallback）与
  “只影响绘制的属性”（颜色、下划线、链接）分开；颜色变化不应触发重新
  shaping。应按段落/视觉行做 itemization，而不是把每个样式 run 各自独立
  shaping/换行：HarfBuzz 不做 bidi，独立 shape 会破坏跨 run 的字形顺序、
  kerning/连字和 fallback 选择。run 范围必须有序、不重叠且落在 UTF-8 边界；
  bidi 重排后要在 cluster 断点切段再绘制；缓存键包含 shaping 属性、排除颜色。
  本项目已有 UAX #9 bidi、UAX #14 换行和 HarfBuzz；新增富文本时应复用它们，
  不自行重写 bidi/换行算法。
- 对本项目：公开文档 API 以 UTF-8 字节范围表达 run，先做只读测量/绘制和
  链接命中查询；字体变化单独作为 shaping 属性，颜色/下划线/链接不拆 shaping
  run。基线优先复用内部 Painter/Shaper，避免在公开层再造文本栈。

## 构建方式（初步）

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev

cmake --preset static
cmake --build --preset static
ctest --preset static

# 可选传统历法模块需要 tyme CMake 包；共享目标要求 tyme 带 PIC
CMAKE_PREFIX_PATH=/path/to/tyme-install cmake --preset calendar
cmake --build --preset calendar
ctest --preset calendar
```

CMake 会拒绝非 Linux、非 x86-64-v3、非 Clang 23+、非 C++26 或非 libstdc++ 的
配置。

## 2026-12-17 Canvas Core Round 21

- Image v0：`include/libliui/core/image.h/.hpp`、`src/core/image.cpp`；
  `libliui_core_image` / C++ `Image`，从活动 Canvas 与预乘 RGBA8 像素创建不可变
  GPU 图像，nearest/linear 采样；`get_size`；C++ wrapper 校验 pitch/缓冲范围。
- Paint：`libliui_core_paint` 末尾追加 `image_object`；`path.hpp` 追加
  `image_object` 与 `Paint::from_image(Image)`；旧 `image` texture 字段保留。
  `path_draw.cpp` 按新 struct_size 优先 Image，旧 struct_size 继续走 Texture；
  `PaintData` 拆分旧/新 image 引用。
- 测试：离屏测试新增 Image 创建/尺寸/新 Paint 像素；旧 Texture Paint 测试
  改用旧的 `offsetof(..., image_object)` struct_size，验证兼容；全量 dev 44/44
  （待最终确认）；Core ABI 头文件预计 14 个。
- 调研记录（2026-12-17）：
  - [SkImage.h](https://skia.googlesource.com/skia/+/main/include/core/SkImage.h#1)：SkImage 是绘制像素的抽象，内容不可变、尺寸非零，可作为 GPU 或 CPU 存储。
  - [SkImage sampling](https://docs.skia.org/docs/user/sksl/#1)：采样/着色策略与图像资源分离，自定义 shader 可绑定 sampling。
  - 结论：Image v0 保持不可变资源语义与显式采样；未来可把采样移到 Paint/Sampler 并把编码/更新/色彩管理纳入 Image。
- 下一步：Image 编码/更新/采样策略，Text 缓存、Material Paint、GPU stencil、Agent 验收。

## 2026-12-17 Canvas Core Round 20

- Material params：`libliui_core_material_set_params(material, float[4])` /
  C++ `Material::set_params(std::array<float,4>)`；校验 finite；默认
  (1,1,1,1)。Renderer Material 保存 params，material pass 写入 `FilterPush.params`。
- 测试 shader 改为 `vec4(swap) * pc.params`；离屏测试先验证交换 R/B，再设
  params=(0.5,1,1,1) 重渲染，验证 R 约 191→96；全量 dev 44/44，KWin/Wayland
  通过。
- 调研延续 Round 19（SkSL RuntimeEffect/全屏后期/Bevy fullscreen material）：
  参数化 material 由 uniform/push constant 提供，本次暂用 4 个 push constant，
  未增加 uniform buffer 或纹理绑定。
- 仍未做：Material Paint/顶点 shader/额外纹理参数/格式重建；Image 对象；Text
  布局缓存；GPU stencil；Agent 验收。

## 2026-12-17 Canvas Core Round 19

- Material v0：`libliui_core_material` / C++ `Material`、`layer_set_material`；
  自定义 SPIR-V fragment shader 作为 Layer filter。固定 `shaders/material.vert`
  全屏顶点阶段；fragment shader 使用 set 0 binding 0 `textures[]`、push constant
  `{vec4 params; uint source_index;}`，以 `textures[nonuniformEXT(pc.source_index)]`
  采样源 Layer；输出 premultiplied RGBA。
- Renderer：`MaterialId`/materials 列表、filter pipeline layout（与全局 texture
  descriptor set 兼容）、RGBA16F filter pipeline；Layer end 创建/复用 filter
  texture，排队 material pass；`record_renders` 在普通 render texture 之后执行
  material pass；主 pass 再合成 filter texture。Layer 仍支持 mask、blur、alpha
  组合。当前 Material 参数固定 0，没有 Paint/顶点/uniform API。
- 测试：离屏测试加入 test shader `tests/shaders/material_swap.frag`（交换 R/B），
  期望 Layer 内容 (0.25,0.5,0.75) 输出 (0.75,0.5,0.25)，通过；全量 dev 44/44，
  KWin/Wayland 离屏与 Canvas 测试均通过；Core ABI 头文件 13 个。
- 调研记录（2026-12-17）：
  - [Skia SkSL & Runtime Effects](https://docs.skia.org/docs/user/sksl/#1)：自定义着色器作为可绑定对象，支持 uniform/sampler，而不是只为每个效果加固定图元。
  - [Godot 高级后期处理](https://docs.godotengine.org/zh-cn/4.x/tutorials/shaders/advanced_postprocessing.html#1)：全屏四边形 + 自定义 shader 是通用后处理路径。
  - [Bevy fullscreen_material](https://github.com/bevyengine/bevy/blob/91fe6bd1/crates/bevy_core_pipeline/src/fullscreen_material.rs#1)：独立 fullscreen material pipeline。
  - 结论：Material 先走独立 filter pipeline/全屏 pass 是低风险垂直切片；本实现复用 descriptor table，避免新增描述符池；后续扩 Paint/vertex/uniform 时保留同一 Material 对象。
- 下一步：Material 参数/Paint 集成、Image 对象、Text 字形缓存、Agent 验收。

## 2026-12-17 Agency Core Round 18

- AT-SPI 兼容投影：新增可选库 `libliui_agency_atspi`（`include/libliui/agency/
  atspi.h`、`src/agency/atspi.cpp`），依赖现有 `libliui_agency` 与 `libliui_ui`
  a11y bridge；`libliui_agency_world_invoke_action` 作为 host 侧 action 入口。
- 实现：读取 World 快照 JSON（nlohmann）；World 节点使用稳定投影数字 id（根
  窗口也非零，挂在合成应用根下）；角色/状态/文本/动作映射到 `libliui_ui_a11y_node`；
  AT activation 请求由 adapter 选出 click/invoke/activate/toggle 或首个 World
  action，调用 `world_invoke_action`；start 成功后自动 sync；Value/文本选区/滚动
  请求目前清空不转发。`atspi_export.h`、version script、pc 文件和安装目标已加。
- 测试：`agency.atspi_api`（World 快照同步、重复 sync、动作 API、无总线 start
  失败清理）；`agency.atspi`（真实 AT-SPI 总线 + Python Atspi 客户端）验证
  application→window→button 树、节点名/角色、DoAction 后 World handler 执行并
  把按钮重命名为 Clicked；全量待跑。
- 调研记录（2026-12-17）：
  - [GTK AT-SPI context](https://chromium.googlesource.com/external/github.com/GNOME/gtk/+/refs/tags/upstream/4.2.0/gtk/a11y/gtkatspicontext.c#2)：AT-SPI 树几乎镜像控件树，D-Bus 对象通过 Parent/GetChildAtIndex 连接。
  - [GTK AT-SPI root](https://chromium.googlesource.com/external/github.com/GNOME/gtk/+/refs/tags/upstream/4.2.0/gtk/a11y/gtkatspiroot.c#2)：应用先注册 Application/Accessible，再 Socket.Embed。
  - [AT-SPI walkthrough](https://www.freedesktop.org/wiki/Accessibility/Walkthrough/?__goaway_challenge=meta-refresh&__goaway_id=245a08c195c0d5c79b42b9d15df7f70d#1)：屏幕阅读器通过 D-Bus 按 object path 请求 Text/Property/Action。
  - 结论：适配层应镜像 World 且保留稳定投影 id；根路径是合成应用根，World 根窗口须作为其子节点；AT-SPI 无批量请求，复用现有 bridge 的 snapshot/cache 路径而不是逐节点桥。
- 仍未做：Value/文本选区转发、AT 角色扩展、render 帧、多客户端 UDS、UI 事件循环；
  Material、新 Image 对象、Text 字形缓存、Agent 端到端验收。

## 2026-12-17 Canvas Core Round 17

- Layer blur filter：`libliui_core_layer_set_blur(layer, radius)` / C++
  `Layer::set_blur`；半径单位逻辑像素，合成时生效、不改层内容。新增
  `KIND_FILTERED_LAYER=11`：p.rect=layer rect，info.w=layer texture，info.y 可
  选 mask texture，p.color2.x=buffer 像素半径；9×9 2D 高斯近似，采样步距
  radius/4，权重 exp(-0.125*(x²+y²))，可选 path mask、tint、dither。Layer end
  在 blur>0 时走 filtered_layer，否则保留 masked_layer/image 路径。
- 像素测试：新增 blur layer（实心红色小块，半径 3）：中心保持不透明、路径外
  2px alpha>0；全量 dev 41/41；KWin/Wayland 通过；ABI 符号/头文件快照更新。
- 调研记录（2026-12-17）：
  - [Skia GrBlurUtils](https://github.com/google/skia/blob/0f9e50daa87997d376bf5fb60b06ab5b15c63ed9/src/gpu/ganesh/GrBlurUtils.cpp#4)：GPU blur 走 texture effect/premul 路径，处理 view/edge。
  - [AMD ShaderX2 Real-Time DepthOfField](http://developer.amd.com/media/gpu_assets/ShaderX2_Real-TimeDepthOfFieldSimulation.pdf#3)：外采样坐标与核参数在 shader 中计算。
  - [three.js UnrealBloomPass separable material](https://pub.dev/documentation/three_js_postprocessing/0.3.0/post_unreal_bloom_pass/UnrealBloomPass/getSeperableBlurMaterial.html#1)：Gaussian coefficients 分离式实现。
  - 结论：GPU 高质量 blur 通常 separable；当前单 pass 9×9 近似是 v0 取舍，后续改成两 pass 时不影响 Layer API。
- 仍未做：Layer blend/nested、Paint filter/blend、Material、Agency AT-SPI、Agent
  端到端验收；Text 仍无 BuiltLayout/字形缓存。

## 2026-12-17 Canvas Core Round 16

- Text v0：`include/libliui/core/text.h/.hpp`、`src/core/text.cpp`；
  `libliui_core_text_create/destroy/get_max_width/measure/draw/hit_test/position/
  selection`，C++ `Text::create/measure/draw/hit_test/position_at/selection_rects`。
  对象拥有复制后的 runs/styles/tags/max_width，可在无 Canvas 时创建；所有布局/
  绘制/命中操作复用 `libliui_core_canvas_*_text_runs`，布局仍随调用 Canvas 的
  字体/shaper 环境变化，暂不缓存 BuiltLayout/字形。
- 测试：新增 `tests/core/test_text_object.cpp`（无 GPU；创建、拷贝、
  max_width、非法参数、C++ wrapper），离屏测试加入 Text measure/draw/hit/
  position/selection；全量 dev 41/41；KWin/Wayland 通过；ABI 快照更新。
- 调研记录（2026-12-17）：
  - [PangoCairo create_layout](https://docs.gtk.org/PangoCairo/func.create_layout.html#1)：layout 可被复用做测量和绘制；变换或目标 surface 变化时需要 update layout。
  - [SkTextBlob](https://skia.googlesource.com/skia/+/db80cbe34ad7ea44aea86e47d76034cfa716afd7/include/core/SkTextBlob.h#1)：多个文本 run 组合成不可变容器，包含 glyph、paint、position，可求保守 bounds。
  - 结论：本项目 Text v0 先做不可变 run descriptor，布局在 Canvas 上实时求值，后续可演进为缓存字形/BuiltLayout 的 SkTextBlob 式对象；不把字体环境偷偷绑定到无 Canvas 对象。
- 仍未做：Text 布局/字形缓存、Text 的 Paint/filter、Material、新 Image 对象、Layer
  filter/blend/nested、Agency AT-SPI 与 Agent 端到端验收。

## 2026-12-17 Canvas Core Round 15（含离屏像素回归）

- 新增 `tests/core/test_canvas_core_offscreen.cpp`，链接 core/internal，使用
  Renderer + Painter + PathMaskCache + 真实 C API Canvas：solid、linear、radial、
  image Paint 与 Layer alpha+mask 都做 RGBA 像素断言；无 Wayland 时 SKIP。
- 真实运行（KWin/Wayland）：passed。Layer 内部像素 (32,64,96,127) =
  (0.25,0.5,0.75)*0.5，mask 内保留 / mask 外透明；这验证 shader 分支与
  masked_layer 的路径，而非仅 API 返回。
- 测试数为 40（新 test target）；其余 ABI/行为未变。CTest 无 Wayland 时该测试
  会 SKIP，需手动：
  `WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/1000 build/tests/core/libliui_canvas_core_offscreen_test`。
- Round 13 Layer mask 已在 f7cbd9b 提交；本轮继续补验证与文档。
- 调查/取舍：SkCanvas saveLayerAlpha、WHATWG group、Android saveLayer 的离屏
  组语义沿用；像素测试先覆盖现有 Paint/Layer shader，不新增 API。
- 下一步：Text/Material/新 Image 对象或 Agency AT-SPI；目前无 Agent 仅凭公开契约
  生成复杂绘图程序的端到端验收。

## 2026-12-17 Canvas Core Round 13

- Layer path mask：`libliui_core_layer_set_mask(layer, path)` / C++ `Layer::
  set_mask/clear_mask`；set_mask 复制 Path，mask 坐标系为 begin 时的 Canvas
  局部坐标（使用 begin 保存的 transform）。end 用 PathMaskCache 生成 mask，
  通过 `KIND_MASKED_LAYER=10` 合成：p.rect=layer rect，p.params=mask rect
  (buffer)，info.y=mask texture，info.w=layer texture；mask alpha × layer×tint。
  空/无 coverage mask 不合成（整层透明）；set_mask 之后的原 path 可销毁。
- 测试：Wayland bounds 层测试加入 mask path；全量 dev 39/39；KWin/Wayland 通过。
- 仍未做：Layer filter/blend/nested；mask 目前仅 Path alpha；Paint filter。
- 下一步：Layer filter/blend 或 Paint filter；然后 Text/Material/新 Image 对象。

## 2026-12-17 Canvas Core Round 12

- Layer bounds：`libliui_core_canvas_begin_layer_bounds` 与 C++ `begin_layer(
  canvas, layer, Rect)`；bounds 为当前 Canvas 局部坐标，经 canvas->transform
  四角变 AABB；子 Painter `make_capture(scale, -x, -y)`；纹理只覆盖区域，end
  在 AABB 位置合成。Layer 结构增加 x/y，begin 时必要时重建 texture。bounds
  测试带 Canvas save/translate/begin/end/restore。
- 文档：Layer v0 支持 full-content 或局部 bounds；仍无 mask/filter/blend/
  nested。全量 dev 39/39；KWin/Wayland 通过；ABI 快照新增 11 头文件/符号。
- 调研延续：SkCanvas saveLayerAlpha 带 bounds 参数并在 restore 应用 alpha；
  本项目将 bounds 看作离屏区域（不是逐绘制 clip），AABB 外的绘制被纹理自然
  裁掉；父 clip/alpha 在合成时应用。
- 下一步：Layer mask/filter，或 Paint filter/blend；之后新 Image 对象/Text/
  Material。

## 2026-12-17 Canvas Core Round 11

- Layer v0：`include/libliui/core/layer.h/.hpp`、`src/core/layer.cpp`。
  `libliui_core_layer_create/destroy/set_alpha`，`canvas_begin_layer`/
  `canvas_end_layer`；C++ Layer / begin_layer / end_layer。
- 实现：全内容离屏 `create_render_texture`；begin 用 `Painter::make_capture`
  生成独立子 Painter 并交换 canvas->painter；end 把 prims 拷入
  `renderer->render_texture` 并添加透明 clear prim（空层也清屏），再用 image
  合成；layer alpha 在合成时应用。Canvas 保存 parent painter / transform /
  transform stack / clip_depth；end 恢复 transform，丢弃层内 transform 变更；
  父 clip/alpha 在合成时由父 Painter 应用；禁止嵌套（begin 时 active_layer）。
- 测试：Wayland 测试加入 Layer::create、set_alpha、begin、Path fill、end、
  嵌套 begin 拒绝；全量 dev 39/39；KWin/Wayland 通过；无像素级 layer 断言。
- 调研记录（2026-12-17）：
  - [SkCanvas saveLayerAlpha](https://chromium.journaldev.googlesource.com/skia/+/aff329b8e9b239bca1d93b13a914fbef45ccf7fe/docs/SkCanvas_Reference.bmh#4)：saveLayerAlpha 分配离屏，alpha 在 restore 应用；save 保存 Matrix/Clip。
  - [WHATWG Canvas group discussion](https://lists.w3.org/Archives/Public/public-canvas-api/2014AprJun/0004.html#1)：组应先把子项以 100% 绘制到离屏，再整体应用透明度。
  - [Android Canvas saveLayer](https://raw.githubusercontent.com/aosp-mirror/platform_frameworks_base/refs/heads/oreo-release/graphics/java/android/graphics/Canvas.java#2)：所有绘制重定向到离屏，restore 时才绘制回。
  - 结论：Layer 必须先离屏后按 alpha 合成；当前 v0 只有 full-content、无 bounds/
    mask/filter/blend、无嵌套；父 transform 恢复、父 clip/alpha 在合成。
- 下一步：Layer bounds/mask/filter；新 Image 对象；Text/Material。

## 2026-12-17 Canvas Core Round 10

- Paint image：`libliui_core_paint_kind` 增加 IMAGE；C++ `Paint::from_image(
  Texture, Rect, tint)`；`libliui_core_paint` 追加 `image` 指针，struct_size
  分级：solid/linear 基线、radial 至 image 前、image 完整尺寸。
- 渲染：`KIND_MASK_IMAGE=9`；`info[1]` mask、`info[3]` image；Painter::mask_image；
  shader 用 path-local 逆线性映射把 buffer delta 还原到 local，再以 image rect
  求 UV；mask alpha × image × tint；矩形外透明。vertex 对 radial/image 跳过
  rotation 分支（params.w 用作逆矩阵）。
- 测试：Wayland 测试加入 image paint fill（现有 2x2 texture）；全量 dev 39/39；
  KWin/Wayland 通过；尚无像素级 image paint 断言。
- 备注：当前 image 源是旧 `libliui_core_texture` 桥接，不是新的 Image 对象；
  Paint filter/blend 未做。
- 下一步：Paint filter 或 Layer；新 Image 对象与 texture 所有权模型。
- 调研延续前两轮：mask alpha 与 paint 在 shader 组合、image texture 作为第二个
  sampler 是常见 GPU 2D 路径；当前实现遵循，但尚未做多 texture batching 优化。

## 2026-12-17 Canvas Core Round 9

- Paint radial-gradient：公共 `libliui_core_paint` 追加 `radius`（旧 struct_size
  的 solid/linear 仍接受，radial 要求完整尺寸）；C++ `Paint::radial_gradient`；
  PaintData 增加 radial；`fill_path_paint` / `stroke_path_paint` 支持。
- 渲染：`Kind::mask_radial_gradient=8`；Painter::mask_radial_gradient 传
  center（buffer）、local radius、buffer→local 逆线性矩阵（A^-1 / scale）；
  shader 在 path-local 空间求半径并乘以 mask alpha。vertex 对 radial 明确跳过
  rotation 逻辑（params.w 被复用为逆矩阵分量）。
- 测试：Wayland 加入 radial fill（在 state transform 下）；全量 dev 39/39；
  KWin/Wayland 通过；尚无像素级 radial 渐变色断言。
- 备注：radial image/filter 仍未做；Paint image 需要第二个 texture binding 与
  image UV 语义，是下一步设计点。
- 下一步：Paint image/filter 或 Layer；同时补像素级 Paint/渐变回归。

## 2026-12-17 Canvas Core Round 8

- Paint v0：公共 `libliui_core_paint`（struct_size/kind/color/color2/
  x0,y0,x1,y1/flags），支持 solid 与 linear-gradient；C++ `Paint`、
  `fill_path_paint`、`stroke_path_paint`。渐变端点为 path-local，随 Canvas
  变换；`stroke_path_paint` 同时带 StrokeStyle。
- 渲染：新增 `gfx::Kind::mask_gradient=7`，Prim 使用 radii.xy=渐变 start、
  radii.zw=axis（buffer px）；shader 同一 pass 从 mask texture 取 alpha 并
  interpolate 颜色；mask cache 不因 paint 变化重建。Painter::mask_gradient。
- 测试：Wayland 测试加入 linear-gradient fill/stroke；Core ABI 更新；全量 dev
  39/39；KWin/Wayland 通过。尚无像素级渐变断言。
- 调研记录（2026-12-17）：
  - [OpenVG Paint](https://www.khronos.org/assets/uploads/developers/library/2005/2005_amsterdam/Nokia_OpenVG-Introduction.pdf#1)：paint generation 可把 gradient 变换到 screen space；alpha 是 coverage、mask、paint/image alpha 的组合。
  - [GTK clip masks MR](https://gitlab.gnome.org/GNOME/gtk/-/merge_requests/9505/diffs#nf33ae87b46973d72d0168d3ea2e919c1aa79cbbd_105_113)：GPU 渲染器用 texture 作为 clip mask，常见于 path + gradient child。
  - [Java2D MTLMaskFill](https://cr.openjdk.org/~jdv/8225165/webrev.03/raw_files/new/src/java.desktop/macosx/native/libawt_lwawt/java2d/metal/MTLMaskFill.m#1)：alpha mask texture 与 gradient/texture paint 在 shader 中组合。
  - 本项目结论：mask alpha 与 paint 分离，shader 组合；下一步 radial/image Paint 需要处理渐变坐标变换/第二个 texture 绑定，暂不做 CPU 重烘焙。
- 下一步：radial/image Paint 与 Layer；同时补像素级掩码渐变回归。

## 2026-12-17 Canvas Core Round 7

- 描边样式：内部 `geom::StrokeStyle`，cap butt/round/square，join miter/
  round/bevel，miter_limit。实现从“距离场 round”换成“局部坐标线段四边形 +
  caps/joins 多边形并集”（`src/core/detail/geom/stroke.cpp`），再用 non-zero
  fill 栅格化；闭合描边内部保持镂空，仿射变换作用于全部描边几何。
- 公共 `libliui_core_stroke_style` / `libliui_core_canvas_stroke_path_style`，
  C++ `StrokeStyle` / `stroke_path_style`；旧 `stroke_path` 保持 round/round
  默认。PathMaskCache key 增加 caps/joins/miter_limit。
- 测试 `core.path` 增加 butt/round/square caps、bevel/miter 外角差异、闭合
  描边镂空；Wayland 测试增加 styled stroke。全量 dev 39/39，KWin/Wayland 通过。
- 取舍：几何并集让非均匀变换/线宽正确，并复用填充分支；miter 只做 limit
  fallback，后续可针对 miter/bevel 做专门拓扑优化；仍无 GPU 描边。
- 下一步：Paint 对象与 Paint 化 fill/stroke；之后 Layer/Material。

## 2026-12-17 Canvas Core Round 6

- Canvas 状态：内部 `Affine`；Canvas 保存 transform，Painter 增加 clip/alpha
  状态栈；公共 `canvas_save/restore/translate/scale/rotate/set_alpha/get_alpha/
  get_transform` 与 C++ 方法；`save/restore` 覆盖变换、clip、alpha。
  `clip_depth` 在 restore 后与 Painter sync；真实 Wayland 测试覆盖 save→clip→
  restore→pop 失败。
- Path 填充/描边使用当前 Canvas transform；描边 `geom::rasterize_stroke`
  是距离场覆盖率，round join/cap、开放/闭合轮廓；非均匀变换按 max stretch
  近似。PathMaskCache key 增加 transform、kind、stroke width。
- 旧 fill_rect/text/image 目前只跟随 alpha/clip；尚未跟随变换（改造期缺口，
  现有 UI 路径仍在使用，需要优先迁移，
  文档明确）。测试 `core.path` 已补填充/变换/描边掩码；Wayland 测试已补
  state stack、Path fill/stroke、clip 恢复。全量 dev 39/39。
- 调研记录（2026-12-17）：
  - [SkCanvas save/restore](https://chromium.journaldev.googlesource.com/skia/+/ffb3d688b0e76ad7d1517657b00e4525cc603f40/site/user/api/SkCanvas_Reference.md#2)：save/restore 同时恢复 Matrix、Clip、Draw Filter；状态栈应配对。
  - [JavaFX BasicStroke](https://cr.openjdk.org/%7Elbourges/marlinFX/marlinFX-8188062.0/raw_files/new/modules/javafx.graphics/src/main/java/com/sun/prism/BasicStroke.java#2)：cap/join（butt/round/square、miter/round/bevel）与 miter 累积需要独立处理。
  - [距离场 AA](https://patentimages.storage.googleapis.com/64/e4/69/8ec0cfef40853a/US20220051381A1.pdf#2)：单次距离采样即可得到平滑边缘。
  - 对本项目：状态栈先覆盖 transform/clip/alpha；描边先用距离场 round cap/join，
    后续再补 cap/join 选项与 GPU 方案；不要把“状态只影响 Path”误当成最终状态。
- 下一步：Path 描边样式/裁剪命中与旧图元状态迁移；之后 Paint/Layer/Material。

## 2026-12-17 Canvas Core Round 5

- 新增 `geom::rasterize_fill`：4x 垂直超采样 + 水平解析覆盖的 CPU AA 掩码，
  支持 non-zero/even-odd、孔、自交；`Path` 增加 instance id / generation。
- 新增内部 `ui::PathMaskCache`（Renderer 持有纹理、按 path/generation/fill/
  scale 缓存，最多 64 项），WaylandState 持有并在窗口 Canvas 中传递。
- 公共 `libliui_core_canvas_fill_path` / C++ `fill_path` 已接入 GPU 图像管线；
  实际窗口测试增加了 Path 填充；`test_canvas_wayland` 在 KWin/Wayland 通过。
- 全量 dev 测试 39/39；Core ABI 符号/头文件快照更新。
- 取舍：CPU 掩码是 v0 正确/可复用的路径，不是最终性能上限；GPU 方向仍优先
  stencil-then-cover，不直接对任意路径耳切。下一步：Path 描边、Canvas 状态栈/
  变换、Paint/Layer；AT-SPI/多客户端 Agency 后续。
- 测试注意：本机实际 Wayland 可用时需用
  `WAYLAND_DISPLAY=wayland-1 XDG_RUNTIME_DIR=/run/user/1000` 运行带
  `--require-wayland` 的 canvas 测试；常规 ctest 可能跳过。

## 2026-12-17 Canvas Core Round 4

- 新增内部 `libliui::geom::Path`（`src/core/detail/geom/path.{hpp,cpp}`）与公共
  `include/libliui/core/path.h` / `path.hpp`；C ABI `libliui_core_path_*`，
  C++26 `libliui::core::Path`。
- 语义：保留 move/line/quad/cubic/close 命令；`clear`；non-zero/even-odd；
  精确曲线极值边界；按 tolerance 自适应展平后填充命中。支持多轮廓、孔、
  自交；open subpath 按 SVG fill 隐式闭合。Public API 不收/传 path 写指针
  以外绕过。
- 测试 `core.path` 覆盖矩形、贝塞尔边界、孔洞和两种填充规则；Core ABI
  符号/头文件快照已更新。
- 尚未做：路径 GPU fill/stroke、Canvas 状态栈、Paint/Layer/Image/Text/
  Material、World 关联。
- 调研记录（2026-12-17）：
  - [Path preprocessing](https://raw.githubusercontent.com/PetarKirov/sparkles/refs/heads/main/docs/research/manim/rendering-backends/path-ops.md#1)：ear clipping 只适用于简单多边形；孔/自交需要布尔预处理或别的 fill 方法。
  - [Skia stencil-and-cover](https://skia.googlesource.com/skia/+/4e3cab7919258df8d6fd884298e28b20e4288060/src/gpu/ops/GrStencilAndCoverPathRenderer.cpp#1)：GPU 路径可用 stencil-then-cover + MSAA，避免任意路径耳切。
  - [Skia Flatten](https://chromium.googlesource.com/experimental/external/gob/skia/skia/+/0b6488a8123559cb72c03b987c2d717047bcac21/src/gpu/graphite/sparse_strips/Flatten.h#1)：均匀采样展平不是最优；应按曲线平坦度自适应细分。
  - 本项目结论：先用 winding/even-odd 的 CPU 命中与自适应展平固定 Path；后续 GPU 方案优先 stencil-then-cover，不对任意路径直接做耳切。

## 2026-12-17 Agency Core Round 3

- 实现 Grant 模型：内部 `Protocol` 接收 Grant（profiles/capabilities），
  `session.hello` 只能选择允许的 Profile，且必须是一个已初始化的 Session；
  所有方法按 capability 门禁；AT 固有范围仍是 observe/act。
- 公共 C ABI：`libliui_agency_grant`、`session_create_with_grant`；旧
  `session_create` 明确为开发者全权限入口。
- 实现单客户端 UDS：`libliui_agency_session_serve_unix`，socket 0600、
  `SO_PEERCRED` 同 UID、accept 后 unlink；测试 `agency.unix` 真实子进程 +
  `agency.c_abi` 覆盖 grant 拒绝。
- 调研记录（2026-12-17）：
  - [AT-SPI D-Bus way forward](https://lists.linuxfoundation.org/pipermail/accessibility-atspi/2007-December/000439.html#1)：AT-SPI/D-Bus 的跨用户/远程访问沿用了现有认证；系统无障碍总线不是“无授权”的。
  - [ZeroClaw RPC/UDS PR](https://github.com/zeroclaw-labs/zeroclaw/pull/6839#1)：本地 UDS 使用 0700 目录、0600 socket、NDJSON、SO_PEERCRED。
  - [Workstation Capability Protocol](https://pypi.org/project/wcp/0.1.0/#1)：按钮/输入/调度等能力按 scope 显式授予，敏感 scope 不做 wildcard。
  - 对本项目：UDS 的 0600/同 UID 只做 IPC 卫生，运行期权限仍由 Grant 与宿主
    用户授权决定；AT 与 Agent 不共享信任，但共享 World。待补：目录 0700 由宿主
    负责、多客户端 server、实现级 capability 校验测试。
- 下一步：AT-SPI 兼容投影与多客户端/宿主循环接入；随后 Canvas Core。

## 2026-12-17 Agency Core Round 2

- 公共库 `libliui_agency` 已建立，公共头 `include/libliui/agency/agency.h`，
  实现 `src/agency/agency.cpp`；安装导出 `libliui::agency` 与
  `libliui_agency.pc`。
- 公共 C ABI 覆盖 World/Node/Command/Event/Time/Session、JSON-RPC
  `session_handle_json`、`serve_stdio`；回调结果目前只有 `libliui_result`，
  富结果 JSON 留待后续。
- 测试：`agency.c_abi`、`agency.stdio`（真实子进程 stdin/stdout）、
  `agency.abi_symbols`、`agency.abi_headers`；ABI 快照在 tests/core。
- 尚未做：Unix socket transport、Session/Grant 强制执行、AT-SPI 投影、
  render、UI 事件循环集成；Canvas Core 尚未开始。
- 下一步：Unix socket/async transport + Grant，随后 Canvas Core。

## 2026-12-17 Agency Core Round 1

- 新增内部 `libliui_agency_internal` 目标与 `src/core/detail/agency/`：
  `World`（节点/命令/事件/时间/稳定 seq/只读节点视图 + `set_node` 唯一写入口）
  与 `Protocol`（JSON-RPC 2.0 handler，session.hello/describe/observe/act/input/
  command/time/render/session）。Agent Profile 才有 raw input/command/time/render；
  AT Profile 只有 observe/act。
- 新测试 `core.agency_world`（`tests/core/test_agency.cpp）覆盖节点稳定 ID/快照、
  命令、动作、输入、事件通知、虚拟时间、Profile 限制与错误码。
- 当前只是内部引擎：公共 C ABI、Unix socket/stdio transport、真正 Session/Grant、
  AT-SPI 投影、render 均未做；Canvas Core 尚未开始。Agency 内部模型使用系统
  nlohmann_json（许可证已登记）。
- 下一步：Agency Core 公共 C ABI + stdio transport，随后 UDS/headless host，
  再不先碰 Notepad。

## 2026-12-17 新总纲与 README 迁移

- 用户确认新方向：不预设控件；Canvas 可扩展绘图最大化；Agent 友好与无障碍
  共用 World；系统 AT 只是投影；开发期全开，运行期只以用户授权为门。
- README 重写为入口：`README.md` 只保留身份、哲学、架构、状态与阅读地图；
  原 500+ 行技术指标/实现盘点迁入 `docs/IMPLEMENTATION-STATUS.md`，构建、可选
  模块和测试命令随之归档。
- 新增 `docs/PRINCIPLES.md`（总纲）、`docs/AGENCY-PROTOCOL.md`（Agency
  Protocol v0，JSON-RPC over UDS/stdio，World/Node/Command/Profile/Time/
  Grant）、`docs/CANVAS-CONTRACT.md`（Canvas Core v0，Path/Paint/Layer/
  Image/Text/Material，完备用三个闭包定义）。
- `docs/README.md` 重排阅读顺序；`docs/ARCHITECTURE.md` 明确标为迁移期旧结构。
  下一步按规范实现 Agency Core 与 Canvas Core，不先做 Notepad 特例。
