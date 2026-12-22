# 实现现状

本文记录当前代码基线的实现范围、构建与测试入口。设计依据见
[PRINCIPLES.md](PRINCIPLES.md)，模块拓扑见
[ARCHITECTURE.md](ARCHITECTURE.md)，Agent/Canvas 契约见
[AGENCY-PROTOCOL.md](AGENCY-PROTOCOL.md) 与
[CANVAS-CONTRACT.md](CANVAS-CONTRACT.md)。

## LLM 语言层与 LAP 本地入口

- `scripts/lap` 是 LAP 的本地客户端（Python stdlib，无第三方依赖）：
  `probe` 启动/连接应用、`session.hello`、取 `describe`/`observe.snapshot`，
  可把窗口帧转存为直通 alpha PNG；`call` 可调用任意 LAP 方法并输出 JSON。
  它不是新协议；LAP 的协议、Grant、World 语义仍归 `libliui_agency`。
- 首批入口文档：`llms.txt`、`docs/LLM-NATIVE.md`（原则与验收清单）、
  `docs/LLM-LEXICON.md`（规范词表）、`docs/LLM-RECIPES.md`（可执行 recipe
  索引）；LLM-NATIVE §1.1 明确“LAP/World/原则统一，美术风格/控件库/recipe
  表现自由”，控件与快速入口是 demo/reference。
- 公开 API 索引（B-634）：`docs/LLM-API-INDEX.md` 由 ABI 符号基线与公开头
  文件自动生成（32 个共享库、755 个 C 符号、238 个头文件），
  `core.llm_api_index` 检查漂移；它只提供 C ABI/头文件可发现性，不替代自然
  语言词表。
- 巽为风 Style 引擎 Phase 1 prototype（B-647 起）：header-only
  `include/libliui/xun.hpp` 提供 row/column/text/custom/overlay/grid、Hug/
  Fixed/weighted Fill（grid 子高度 Fill 暂不支持）、headless 文本测量与
  行盒、Role/Theme + 显式 State/StateStyle、Catalog/inspect/validate、
  不可变 patch、Plan diff、draw_plan、custom leaf 回调/registry、image
  资源节点；可选 JSON 投影
  及 `run_tool` 分发在 `xun_json.hpp`（无外部依赖）；B-662 补 measure/hit，
  B-663 补 radius/clip，B-664 补 overlay 对齐，B-665 补 token 词表。
  B-666 补 patch 的 layout/state_style/leaf，B-667 补 Scene role recipes，
  B-668 升级真实窗口示例（role recipe/grid/custom leaf/radius），B-669
  完成当前范围验收，B-670 补文本 max_lines/ellipsis，B-671 补 scroll，
  B-672 补 grid 行高 Fill，B-673 补 row/column 对齐，B-674 补 leaf
  registry，B-675 补 patch set_roles，B-676 补 LayoutCache，B-677 放宽
  grid 行高 Fill 到宽度 Hug，B-678 补精确文本字节命中，B-679 补文本
  caret/selection，B-680 补 catalog token 数值，B-681 完成收尾回归；
  B-682 补工具自描述与严格参数，B-683 补诊断 repair suggestions 和
  patch_ops 目录，B-684 补工具 required/optional/types，B-685 补
  patch_op_schema，B-686 补工具错误 code/suggestions，B-687 补 patch
  operation 定位，B-688 补工具 returns 与常见错误上下文，B-689 补
  scene_schema，B-690 补 catalog 诊断建议，B-691 补修复闭环测试；
  B-692 补 result schemas，B-693 补 tool envelopes，B-694 补 schema
  一致性测试，B-695 扩展到输入/包装 schema，B-696 补 ToolError 错误码表；
  B-697 补 catalog 自检，B-698 补 role recipe 唯一性校验，B-699 补 image
  节点，B-700 补 image schema 一致性，B-701 让 card demo 使用
  ImageRegistry 绘制 image，B-702 统一 ABI 方法论与公共契约相容性口径；
  B-703 补 hit_transparent 命中透明；
  B-704 补 leaf 绘制错误隔离与 DrawReport；
  B-705 补 HitResult 命中链；
  B-706 补 Style::text_align 文本对齐；
  B-708 补 Node::layout_exempt 浮层/背景布局；
  B-709 补文本 span 分段着色；
  B-710 补 Layout::aspect 宽高比约束；
  B-711 补 Style::text_scale 字号缩放；
  B-712 优化 LAP 透明窗口截图 PNG 编码；
  B-713 补 Layout::shrink_text 文本自动缩小；
  B-714 给参考 render provider 增加 frame_generation 与宿主契约说明；
  B-715 公开 Bezier/Spring/ease 动画原语（header-only）；
  B-716 支持从内置主题派生并覆盖单个基础颜色 token；
  B-717 支持按 span 指定 TextRole 的 rich runs；
  B-718 让 rich runs 覆盖省略号显示与 shrink_text；
  B-719 增加 Style ColorMix 颜色插值；
  B-720 让全部 Theme 颜色 token 与度量 token 可写；
  B-721 让 custom leaf 可通过 `Canvas::from_native` 调用 `ui::*` 绘制；
  B-722 增加字体族公开入口（application/window 与 headless text context）；
  B-723 修正 custom leaf 无界尺寸诊断并复核 xun 头注释；
  B-724 让 grid 的 style.fill 只覆盖内容盒（不含 padding）；
  B-725 增加 alternate 字体族与按节点 `Style::font_family`；
  B-726 增加公开 `ui::AnimatedValue` 目标/值通道；
  B-727 增加 Theme 自定义颜色、clone 与逐行主题文件；
  B-728 增加 `Kind::ui` 与 `UiRegistry` UI 控件节点；
  B-729 让 UI button 通过文本上下文画布自动测量；
  B-730 增加 Scene 动画值通道（opacity / ColorMix amount 引用）；
  B-731 让 AnimatedValue 自带 response/bounce 并提供 Scene::advance(dt)；
  B-732 让 UI chip 通过文本上下文画布自动测量；
  B-733 增加 ThemeSet 多套命名主题；
  B-734 增加模型请求前缀缓存修复（目标/动态状态消息在历史之后，避免动态尾部破坏前缀）；
  B-735 增加上下文预算按 usage 校准、低水位稳态裁剪、分段摘要与旧 tool 结果瘦身；
  B-736 增加 Scroll 偏移的 Scene 动画通道；
  B-737 增加节点级缩放（Style::scale/scale_channel）；
  B-738 增加运行时字体切换（Application::set_fonts 下一帧生效，Fonts/Atlas/Shaper 原位重建）；
  B-739 增加系统字体族枚举公共 API（`libliui_core_list_system_fonts` / `core::list_system_fonts`）；
  B-740 修复 LayoutCache 键不含动画通道值导致 ResolvedStyle 陈旧；
  B-741 增加 Scene 自动动画时钟（advance_to / solve_animated）；
  B-742 将轻量 Markdown 提升为公共 `libliui/ui/markdown.hpp`（景保留兼容包装）；
  B-743 景直接迁移到公共 Markdown，删除 `examples/jing/markdown.hpp` 兼容包装；
  真实窗口示例
  `libliui_xun_card_demo` 已验证；尚未
  实现 global role registry，以及高度 Hug 的 grid 行高 Fill。不改变
  现有 ABI/World/LAP。
- 已用 `core.lap_client` 对真实 `libliui_ui_preview_demo` 验证 LAP 握手、
  capability 检查、World snapshot、渲染帧和 PNG 捕获；`core.lap_recipe`
  验证 `libliui_llm_recipes_demo`，`core.lap_debug` 验证可选 debug sidecar。
- 持久入口：`scripts/lap run` 启动并保留应用/World（JSON PID 状态文件，
  含 starttime/socket/log/temp_dir；`lap stop` 校验进程身份后停止，
  `--cleanup-temp` 删除自动创建的临时目录；运行失败打印日志尾部后也清理
  自动临时目录）；
  `lap session` 在同一条 LAP 连接中执行 JSONL 步骤（可含 `capture`），
  `lap call`/`capture` 每次新建 Session 但操作同一 World，`lap stop` 收尾；
  `core.lap_persistent` 覆盖 run/session/capture/stop。
- LAP 地基加固：只重试明确的 `render provider is not ready`；`run` 清理
  stale socket；`stop` 校验进程命令行含 `--agency`；不透明帧 BGRA→PNG 快路径；
  `core.lap_robustness` 覆盖错误分类和像素转换。
- 真实窗口路径基准（B-612）：新增
  `tests/benchmark/window_canvas_bench.cpp` 与
  `scripts/bench-window-canvas.sh`；reuse/recreate 同几何的路径记录约
  0.03–0.06ms，64 条每帧新几何约 20.8ms（5 帧预热 + 30 帧）；逐帧
  capture/readback 在本机约 323ms/帧，明确不纳入成本口径。
- 路径掩码批量提交（B-641）：`PathMaskCache` 通过 `queue_stencil_mask` 预建
  资源并排队，`Renderer::draw`/`render_offscreen_color` 开头由
  `flush_stencil_masks` 一次提交/等待全部 pending mask；64 条新几何的
  callback 记录约 1.1ms、帧间隔约 9.6–11.2ms（原约 23.2ms，仅调度观察）。
  仍是 draw 前同步完成，不是异步生成；无 ABI 变化。
- 路径掩码 GPU timestamp（B-643）：`Renderer` 可选 timestamp query
  pool，默认关闭；`flush_stencil_masks` 在 batch command buffer 写
  TOP/BOTTOM 时间戳，等待后读取设备时间。`canvas_stencil_bench` 对
  128/256/512/1024 路径测得 GPU 中位约 0.067/0.102/0.222/0.684ms
  （scale=4）；只覆盖掩码 batch，不是完整帧或 present timing。
- 内部缓存/Layer 纹理延迟回收（B-646）：`PathMaskCache` 析构/淘汰与
  `Layer` 尺寸/滤镜纹理替换改为 `defer_destroy_texture`，确保本帧已记录的
  prims/jobs 不因纹理 id 立即复用而失真；相关 Canvas 回归通过。
- 真实窗口 GPU 分项（B-644）：每窗口 slot 可选 query pool，主 draw 命令
  缓冲写 TOP/BOTTOM，槽位复用时读取 `last_draw_gpu_ms()`；
  `window_canvas_bench` 分开输出 mask batch 和主 draw。new 64 条路径：
  mask 约 1.80–1.98ms、主 draw 约 2.02–2.25ms（两次提交，非单次完整帧）；
  reuse 主 draw 约 1.87ms。
- 真实窗口 present timing（B-645）：绑定 Wayland `wp_presentation`，在
  `prepare_present` 提交前请求 feedback，`presented` 时间减去请求时间；
  reuse/new 中位约 8.95–8.99 / 7.71–7.92ms（请求 feedback 到 compositor
  presented；不是 GPU 时间，不含更早 draw/回调）。
- 真实窗口静态资源基准（B-635）：新增
  `tests/benchmark/window_resource_bench.cpp` 与
  `scripts/bench-window-resources.sh`；8 面板、92x64 Image：Gradient
  复用/重建约 0.0049/0.0768ms，Image 复用/重建约 0.0062/0.0168ms；低于
  每帧新路径几何的约 20.8ms，静态缓存不是当前主导成本。
- 真实窗口同步基准（B-607）：新增
  `tests/benchmark/canvas_agency_bench.cpp` 与
  `scripts/bench-canvas-agency.sh`；World 节点查找改为内部哈希索引，节点
  删除后维护移位索引。1024/2048 对象同步约 0.65/1.39 ms，无虚假 seq；
  该基准只测 CPU sync，不把 frame callback 间隔当作 GPU 绘制成本。
- observe 快照基准（B-608）：新增 `libliui_agency_observe_bench`；`World::snapshot`
  的 children 构造从逐节点全表扫描改为每次线性映射，1025/2049 节点从约
  4.77/10.71 ms 降到 4.26/8.45 ms；剩余成本主要在 JSON 构建。
- replay 重建基准（B-609）：新增 `libliui_agency_replay_bench`；`snapshot_at`
  的事件回放改为节点/命令局部索引，删除后维护移位索引。1025 节点、
  2000/8000 次更新的 replay 约从 7.19/10.82 ms 降到 6.08/9.93 ms；
  剩余成本主要是事件 payload 解析和 JSON 构建。
- World 快照 C ABI 缓存复用（B-631）：`libliui_agency_world_snapshot_json`
  改用 `World::snapshot_dump()`（返回字节不变）；未变 1025/2049 节点重复
  快照从约 4.26/8.45 ms 降到 0.0039/0.0071 ms；`mutate` 模式强制失效时
  仍约 4.05/8.06 ms，剩余成本是 `node_json`/dump。
- World 节点 JSON 缓存（B-632）：`snapshot_cached()` 按 node id 复用
  `node_json`（set_node 精确失效、remove_node 删除、snapshot_at 不复用）；
  `mutate` 每次仅改一个节点时 1025/2049 节点重建约 3.03/6.09 ms，剩余成本
  是节点复制、children 拼接与整树 dump。
- World 快照时间推进缓存（B-636）：`seq`/host_only 不变而仅 `time_ms`
  变化时只更新缓存顶层 `time` 并复用节点/children/命令树；
  `agency_observe_bench` 的 `time` 模式 1025/2049 节点从约
  2.91/5.90 ms 降到 1.18/2.38 ms，`snapshot_dump` 仍需重新序列化。
- World 快照时间字段增量序列化（B-637）：完整 dump 时记录顶层 `"time":`
  字节区间，只推进时间时替换该区间而不重 dump 整树；`time` 模式
  1025/2049 节点进一步降到约 0.0037/0.0081 ms，`mutate` 节点变化仍约
  3.02 ms（1025 节点）。
- 可执行 recipe 示例位于 `examples/llm-recipes/main.cpp`；最小公开 starter
  位于 `examples/lap-starter/`（target `libliui_lap_starter`，`core.lap_starter`）；
  可选 debug sidecar 为 `scripts/lap debug --pid ...`；不新增核心 C ABI。

## Agency、Canvas 与投影实现状态

- 组合层：`libliui_agency_host` 提供 World 所有权、可选 server、可选 AT-SPI 与
  单一 UI 线程 tick（World 时间推进、server 轮询、AT-SPI 同步/处理）；Notepad
  与 UI preview、Qimen、Canvas acceptance 均已使用该 Host。

- Agency Core 内部模型、公共 C ABI、Grant 与传输已建立：`libliui_agency`
  共享库、`include/libliui/agency/agency.h`、`src/agency/agency.cpp`；内部实现
  位于 `src/core/detail/agency`。
- 已实现：节点稳定 ID、快照、命令描述、动作/输入/命令 handler（支持新增
  handler 的顺序路由、fallback 与 action/command JSON 结果）、虚拟时间
  暂停/步进、Profile 能力差异、订阅事件通知、JSON-RPC 请求/响应、
  `session_handle_json`、`session_serve_stdio`、单客户端 `session_serve_unix`、
  多客户端 `libliui_agency_server_*`（每客户端独立 Session、共享 World、可选
  Grant、单 serve 线程、输入/输出上限与 eventfd stop）；server 支持每连接
  运行期授权回调（peer uid/pid + 请求 grant，拒绝则不创建 Session）；
  `server_poll` 允许
  宿主在自有线程以 0/短超时步进（handler 在调用线程，保持 UI 线程亲和性）。
- World 节点已带无障碍语义：`focus_visible`、`active`、`numeric`
  (value/min/max/increment)、`help_text`；C ABI 追加字段且较早
  `struct_size` 仍可读；Agency→AT-SPI 投影测试覆盖 slider
  Description/HelpText/Value/active；
- 授权：`libliui_agency_grant` 与 `session_create_with_grant`；
  `session.hello` 只能协商 grant 允许的 Profile，方法按 capability 门禁。
- 运行期 hello 授权队列：`libliui_agency_server_desc.flags` 支持
  `LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO`；pending 连接不创建 Session，
  `libliui_agency_server_next_authorization` / `decide_authorization` 与 Host
  包装提供跨线程异步决定，支持 allow/deny/缩减；`agency.authorize_hello`
  覆盖 poll/serve。Notepad 以 `--agent-protocol SOCKET` 和设置面板三档
  颗粒度选择提供最小运行期入口（B-559/B-565）；选择关闭时通过
  `libliui_agency_host_disconnect_all` 断开已有 Session（B-560）；设置面板
  节点标记为 host-only，Agent 看不到/不可 act，AT-SPI 仍可见（B-561）；宿主
  可列出 pending/active 连接并逐个断开（B-562）；Notepad 还提供逐连接审批
  （可缩减每项能力）与显式“记住设置”持久化（B-563/B-564）；三档入口与这些
  行为是参考 demo，不是 ABI 枚举或授权标准（B-566）；Grant 是礼、依赖 Agent
  自觉，host-only/输入隔离只是 demo/宿主工程手段而非协议本体（B-567）；其余
  参考应用仍为开发期静态 grant；
- 已加入验证：`agency.c_abi`、`agency.stdio`、`agency.unix`、`agency.server`
  （真实子进程多客户端、分片 NDJSON、共享 World、断连与 stop）、
  `agency.server_poll`（同测试以 poll 步进驱动）、`agency.abi_symbols`、
  `agency.abi_headers`；`libliui_agency.pc` 和
  CMake 导出目标一并安装。
- AT-SPI 兼容投影已实现为可选库 `libliui_agency_atspi`；真实总线 + 客户端
  集成测试 `agency.atspi` 覆盖节点树查询、DoAction -> World action -> 节点更新，
  以及 AT Value 写入 -> World set_value action -> 节点数值更新、文本选区 ->
  set_text_selection、文本滚动 -> scroll（均经真实总线客户端验证）；Notepad `--atspi` 已改为 UI tree → World →
  AT-SPI 投影，真实 AT-SPI 客户端测试 `ui_agency.notepad_atspi` 覆盖
  “帮助”→“关于 Notepad”对话框；UI preview 的 `--atspi` 也已切换到同一
  World 投影，`ui_agency.preview_atspi` 覆盖 AT Value 写入；奇门原生切片
  的 AT-SPI 也已切到同一 World 投影，`qimen.atspi` 用真实 AT-SPI 客户端把
  “主分栏”slider 写入 0.5 并读回（需启用可选 Qimen 构建）；
- UI→World 无障碍适配已实现为可选库 `libliui_ui_agency`（`include/libliui/
  ui_agency/projection.h`）：将公开 `libliui_ui_a11y_node` 快照映射为 Agency World
  节点，处理匿名节点稳定 key、parent、a11y 字段、重复同步无事件与消失节点
  清理；镜像 UI 现有 click/toggle 动作与 slider `set_value`、text
  `set_text_selection`/`scroll`/`set_text`（opt-in 时 focusable 节点另有 `focus`），
  `dispatch_action` / `dispatch_action_args` 供
  宿主 action handler 路由回 UI id（不安装 handler）；
- 内部 `Ui::accessibility()` 节点可用 `export_public_accessibility()`
  （UI internal）转换为公共快照；真实 Ui 控件→World→动作回写测试
  `ui_agency.projection` 已覆盖，并进一步验证 Agent Session 通过
  `observe.snapshot`/`act` 操作真实 Ui，动作在下一帧触发控件激活；
- Ui 自动投影：`Ui::end()` 的 accessibility observer 会自动导出公共节点；
  `libliui::ui_agency::AutoProjection<Ui>` 一次接线后，Notepad/UI preview 不再
  手工调用 `libliui_ui_agency_sync`；Canvas 对象与 Qimen/Jing 自定义节点仍是
  显式语义（B-574）；
- 公开窗口帧捕获：`libliui_core_window_capture_next` / C++ `Window::capture_next`
  请求下一帧的一次性 BGRA8 读回；B-764 另加
  `libliui_core_window_capture_next_async`/`Window::capture_next_async`，
  不阻塞产生帧、在后续帧递送同一份一次性 BGRA8；为 Agent 验收与
  `render.snapshot` 提供像素基础；
- Material push constant 增加 `extra0/1/2` 三个标量参数（`libliui_core_material_
  set_extra_params` / C++ `Material::set_extra_params`）；复用既有 12 字节预留
  空间，不改变管线布局或既有 shader 兼容性；离屏测试用独立 shader 验证；
- Material 增加 4 个纹理槽：`libliui_core_material_set_texture` /
  C++ `Material::set_texture/clear_texture` 绑定 Image；push block 扩展为 48 字节
  的 `extra_texture0..3`；离屏测试用独立 shader 采样绑定 Image，20/32 字节
  shader 仍兼容；
- Material 增加 4 个 `vec4` uniform 槽：`libliui_core_material_set_uniform` /
  C++ `Material::set_uniform`；push block 扩展到 112 字节的 `uniforms[4]`；
  离屏测试用独立 shader 验证 uniform0，20/32/48 字节 shader 仍兼容；
- Material Paint（fill + stroke）：`LIBLIUI_CORE_PAINT_MATERIAL` /
  `libliui_core_paint.material_object` / C++ `paint_from_material`；通过临时
  Layer、路径 mask 和 Material filter 填充/描边路径；描边使用内部 stroke
  outline Path 作为 mask；可在已有 Layer 内使用（临时层成为嵌套 Layer）；
- 公开契约验收：`examples/canvas-acceptance` 只读公开头文件绘制复杂 Canvas/UI
  （含 Layer/Paint additive、Paint blur、路径裁剪；按真实捕获缩放断言像素）；
  `--agency SOCKET` 暴露 `acceptance.paint_blur` slider，外部 Agent 设置后触发
  窗口捕获；同一 World 还通过 `libliui_canvas_agency` 发布 Canvas 状态与语义
  对象，并通过对象 action 回写 blur；`--atspi` 模式把同一 World 投影到
  AT-SPI，CTest `acceptance.canvas_atspi` 用真实客户端读取并经 Value 写回对象
  action 后捕获；CTest
  `acceptance.canvas_agency`；
  场景并捕获真实帧；CTest `acceptance.canvas_public`；详见
  [AGENT-ACCEPTANCE.md](AGENT-ACCEPTANCE.md)；
- Agency `render.snapshot`：旧的 `libliui_agency_world_set_render_handler` 与
  参数化的 `libliui_agency_world_set_render_handler_ex` 并存；params 会传给
  参数化 provider，未注册、失败或非法结果返回 `-32000`；`put_blob` /
  `blob.read` 提供 per-World 有界 artifact 分段读取（32 个/64 MiB，最旧淘汰，
  `render` capability）；参考应用可请求 `bgra8`/可选 `png` 与
  `inline`/`artifact`；Agency 仍不内置 PNG 编码或离屏挂接；
- 端到端 render 样例：`examples/agency-window-render` 只用公开 API 验证
  “真实窗口帧捕获 → 宿主 provider → Agency render.snapshot → 同一 base64 帧”；
  CTest `acceptance.agency_render`；
- 真实宿主：奇门注册 `time.shift` / `history.save` World 命令；Notepad 注册
  `document.new` / `document.save` World 命令并经
  `command` 执行，grant 含 `command`/`time`；Notepad 与 UI preview 均支持
  `--agency SOCKET`，每帧同步 `Ui` 无障碍树
  到 World，并在 UI 线程以 `server_poll(0)` 驱动 Agency；外部 Agent 可观察并
  点击菜单/按钮、设置文本选区、整段替换文本与 opt-in 聚焦；World `input.inject`
  已接通 Notepad/UI preview（内部 wl 窗口）和奇门（公共 core Window 注入），
  v0 支持 pointer/key/text/ime（三个真实应用的 text_input 回调均已接入）；
  公共 C++ `libliui::core::Window` 也提供 `inject_pointer/key/text_input`
  封装，坐标沿用窗口内容逻辑像素，并复用窗口真实回调；
  UI 投影提供文本选区/滚动动作 opt-out，奇门只声明 set_text；focus 动作
  支持按节点过滤，奇门只对自己实现的焦点目标声明 focus；Notepad/UI preview
  用 World 时间作为 Ui 帧时钟，16ms poll 按墙钟推进；奇门 AnimatedFloat 与菜单
  高亮也改用 World 时间（Agency pump 推进），Agent `time.control`
  pause/step/resume 可冻结和步进；Notepad 的 shadow slider 与 UI preview 的
  slider 均可通过 `set_value` 更新；CTest `ui_agency.notepad` /
  `ui_agency.preview` 验证真实控件更新；无 Wayland 时 SKIP；奇门原生切片
  支持 `--agency SOCKET`，通过 `Application::post` 在 UI 线程 poll，Agent 可
  观察并把“主分栏” slider 从 0.64 调到 0.5；`set_text` 覆盖时间字段与
  历史备注/命理姓名，CTest `qimen.agency` 仅随
  `LIBLIUI_BUILD_QIMEN_EXAMPLE` 构建注册；同一 World 也投影到 AT-SPI，
  `qimen.atspi` 覆盖真实客户端 Value 写入；根窗口节点 parent 修正为 0，
  使 World root 可被 AT-SPI adapter 识别；
- render provider：Notepad、UI preview、Qimen、Canvas acceptance、景已通过共享
  `examples/common/agency_frame_snapshot.hpp` 注册参数化 provider，按需刷新帧、
  按请求选择 `bgra8`/`png` 与 `inline`/`artifact`；`LIBLIUI_BUILD_IMAGE=ON`
  时 Notepad/UI preview/Qimen/Canvas acceptance/景链接 `libliui_image`，
  否则 PNG 请求返回 unsupported；景只支持 PNG-only snapshot，不扩展
  JPEG/WebP/GIF；`agency-window-render` 仍是最小公开样例（B-771）；
- 运行时覆盖：`tests/integration/test_world_coverage_runtime.py` / CTest
  `world.runtime_coverage` 启动真实参考应用，按 `WORLD-COVERAGE.json` 的
  runtime 字段校验 capabilities、commands、必需节点动作、input、time 和
  render artifact/blob；无 Wayland 时 SKIP；
- Canvas 路径裁剪 v0：`push_clip_path`/`pop_clip_path` 用临时 Layer + Path mask；
  可置于已有 Layer 内，也支持路径裁剪嵌套；Renderer 延迟释放被 Layer 拥有且
  仍被当前 draw 引用的纹理，修复在帧回调内销毁 Layer 后合成丢失的问题；离屏
  测试覆盖嵌套路径裁剪交集、既有 `fill_rect` 与 Layer 内裁剪；
- Canvas 状态/对象桥（可选模块 `libliui_canvas_agency`）已实现：按
  `<prefix>:canvas*` 结构把 width/height/scale/alpha/transform/layer_depth/
  clip_depth 投影为 World 节点；应用可声明语义对象并投影为
  `<prefix>:object:*`，含变换后 bounds、actions 与 action 路由；对象可携带
  内建 Text，自动测量并发布 value/role/text 状态；也可携带 Layer，自动发布
  role=layer、变换后 bounds 与 alpha/blur/blend/flags 的 value JSON；Path 发布
  role=path 与精确 bounds，Image 发布 role=image、放置 bounds/内在尺寸与宽高
  JSON；Core 的
  `get_layer_depth` / `get_clip_depth` 提供状态读取；测试
  `core.canvas_core_offscreen` 覆盖节点、状态更新、对象 bounds/identity、
  action dispatch 与销毁清理；
- Canvas Core 已开始：Path 几何/填充命中/精确边界、`libliui_core_path_*` 与
  C++26 `Path`；Path 填充使用 GPU stencil-then-cover（4x MSAA，CPU 掩码回退），
  填充掩码按 authored 几何内容缓存（不同 Path 对象相同几何共享），
  styled 描边（butt/round/square caps，miter/round/bevel joins，虚线/dash offset）
  保留缓存式 CPU 掩码接入 GPU 图像管线；Canvas
  `save/restore`、变换、clip、alpha 状态栈已实现，Path 绘制跟随状态；既有
  draw* 函数在非单位变换下经临时 Layer + 内置仿射 Material 统一跟随变换；
  `push_clip` 矩形也接入 Path clip 层并由 clip 类型栈匹配，单位变换仍走快路径；
  Path 支持 Canvas-2D 风格 `arcTo` 圆角（`libliui_core_path_arc_to` /
  `Path::arc_to`，≤90° 三次 Bézier 近似，负半径拒绝），以及
  `rect`/`ellipse`/`circle`/`rounded_rect`/`arc` 便捷构造（B-589，生成普通
  Path 命令，复用同一填充/描边/缓存管线）；C++ `Path::create()`
  使构造失败可观察，Paint 的 blend/filter 使用 `PaintBlend`/`PaintFilter`
  类型字段，Layer 的 blend/state 使用 `LayerBlend`/`LayerState`（B-573）；
  Paint v0 支持
  solid、linear-gradient 与
  radial-gradient（Path-local 端点/中心/半径、mask shader 合成、radial 精确
  逆仿射）、Gradient 多 stop 线性/径向/锥形资源（B-587/B-588；不可变 LUT、
  stop 稳定排序、conic 复用同一 LUT、旧两色 Paint 保持兼容）与 image
  （复用 `libliui_core_texture`，第二
  texture slot）；测试
  `core.path` 与真实 KWin/Wayland Canvas 测试；Paint 已支持
  normal/additive/multiply/screen、destination-over/destination-out/
  source-atop/xor 以及 source-in/source-out/destination-in/destination-atop/
  copy（B-596，Paint 自动全画布 Layer）组合模式与 Paint blur filter（v0），
  Paint color-matrix filter 已实现（B-575）；Paint shadow/glow filter 已实现
  （B-577）；完整 Material 仍未完成（v0 缺口盘点与下一批候选见
  [`MATERIAL.md`](MATERIAL.md)）
  （Material v0 已支持 Layer 上的自定义 SPIR-V fragment
  filter、自定义 4 顶点 triangle-strip 顶点 shader、共享 dynamic UBO arena
  （每材质 256B 槽）与按 SPIR-V 字节缓存的 pipeline）；Image v0 已实现不可变
  GPU 图像、采样模式与 Paint image_object；Image wrap（clamp/repeat/mirror）、
  Image Paint tile 标志（B-590，按 Image wrap 在 image 矩形外采样）与按轴
  tile X/Y（B-597，非 tile 轴裁剪/透明）与 CPU
  预乘 mipmap 链已支持（B-576）；
  Layer v0 已实现 full-content/局部 bounds 离屏组、
  full/局部区域捕获、alpha 合成、路径 alpha mask、blur filter、路径裁剪与嵌套、
  normal/additive/multiply/screen、destination-over/destination-out/
  source-atop/xor 以及 source-in/source-out/destination-in/destination-atop/
  copy（B-595，Layer 合成区域语义）混合模式，且 Renderer 统一有序 job 队列支持
  嵌套子层 Material filter；Layer 支持显式离屏颜色空间 SRGB/SCRGB_LINEAR/
  BT2100_PQ/DISPLAY_P3/LINEAR_BT2020（B-578）；新增离屏像素回归
  `core.canvas_core_offscreen`；Text v0（不可变 runs/max_width 对象、现有
  text-runs 操作、bold/underline/strikethrough/overline 视觉装饰，B-592；
  装饰线优先按 glyph 字体的 FreeType/HarfBuzz 度量，B-598；
  Text outline Path，B-593；内部 BuiltLayout 缓存，B-594）已实现；新增无 Canvas 的
  `libliui_core_text_context_*` 离屏文本测量/命中/定位/选区上下文和
  `libliui_core_canvas_text_runs_caret` 等 caret 几何（bidi 亲和、软换行
  边界与行号）；B-649 补齐 `libliui_core_canvas_text_runs_lines` 与
  `libliui_core_text_context_text_runs_lines`，按视觉顺序回调每行 rect、
  baseline 和 UTF-8 字节范围（公开 `libliui_core_text_line` / C++ `TextLine`）；
  `libliui_core_text_grapheme_next/prev/floor/ceil` 提供公共 UAX #29
  字素边界；
  Vulkan 错误模型已改为异常路径：`gfx::check` 抛 `VulkanError`，设备丢失抛
  `DeviceLostError`；`Context` 内存类型与 Renderer 纹理上限不再中止进程；
  设备丢失时保留 instance/physical，重建逻辑设备、Renderer 资源与 Target
  交换链，并自动重试触发的帧（最多 3 次）；atlas/path-mask 缓存随之重置，
  恢复前的公开 texture/image/material/layer 句柄失效（销毁仍安全），
  测试 `core.gfx_error`、`core.gfx_device_lost` 与离屏恢复测试；公共 ABI 不变；
  `libliui_core` / `libliui_ui` 是当前主构建。
- 依赖：Agency Core 使用系统 `nlohmann_json`（构建期头文件依赖，MIT）。

## 定位

`libliui` 是一个原生即时模式 GUI 库，面向需要直接控制窗口、输入、渲染和
界面行为的桌面程序。它把“库层”和“UI 层”分开，并提供可独立开关的模块。

| 项 | 设计基线 |
|---|---|
| 名称 | libliui（离为火） |
| 语言 | C++26，强制，不降级 |
| 编译器 | Clang 23+；Linux 使用 `clang++`；Windows 当前不支持 |
| C++ 标准库 | libstdc++ |
| C++ 接口 | 强制 C++26；公共接口只使用标准 C++26，不依赖 GCC/MSVC 私有扩展 |
| CPU 基线 | x86-64-v3；更低 CPU 不支持，不保留运行时回退 |
| 支持平台 | Linux 是唯一支持目标与硬基线（仅滚动发行版；当前基线 Arch Linux rolling）：Wayland + systemd + Vulkan |
| Linux 回退 | 无 X11、无外部 UI 框架回退、无其他事件循环回退；不支持非滚动发行版 |
| Windows | 仅保留评估，不承诺支持；未来即使探索也可能只有残缺的 UI/Canvas 移植 |
| macOS | 无限期延后；当前 libstdc++/GNU C++26 基线与 macOS libc++ 生态不一致 |
| 公共层 | `libliui_core`（库层）与 `libliui_ui`（UI 层） |
| UI 模型 | 即时模式；保留对象只用于应用、窗口等资源生命周期 |
| ABI | 实验性 C ABI + C++26 封装；采用 ABI 方法论（快照/验证/索引/差异），不设冻结目标 |
| ABI 回归 | 符号基线 + Python3/libclang 公共 C 头快照（`core.abi_*`、`ui.abi_*`、`image.abi_*`、`net.abi_*`、`unix.abi_*`、`icons.abi_*`、`media.abi_*`、`media.audio_decode.abi_*`、`media.player.abi_*`、`media.local.abi_*`、`media.audio_output.abi_*`、`media_ui.abi_*`、`media.providers.abi_*`、`media.net.abi_*`、`media.accounts.abi_*`、`media.accounts_keyring.abi_*`、`media.oauth.abi_*`、`media.oauth_accounts.abi_*`、`media.lyrics.abi_*`、`media.playlist.abi_*`、`media.cover.abi_*`、`media.library.abi_*`、`media.metadata.abi_*`） |
| 链接 | 默认共享库；`LIBLIUI_BUILD_STATIC=ON` 额外安装 `liblibliui_core.a` 与公开 UI 本地化/主题/布局/Canvas/Button/Toggle/Slider/Chip/Checkbox/TextField/Link/Tabs/Segmented/Spinner/Skeleton/Menu/Tooltip/Toast/Dialog/TextArea/Select/Label/Scrollbar/Progress/Badge/Radio/Avatar/Banner/Icon/IconButton/CalendarGrid/PillarStrip/DateTimePicker/List/Table/Breadcrumb/Pagination/Accordion/Popover/NumberInput/Stepper/ProgressRing/Rating/ColorSwatch/Card/Timeline/TreeView/RangeSlider/MenuButton/ColorPalette/MenuBar/SplitButton/StatusBar/AppBar/SearchField/ScrollArea/Image 子集 `liblibliui_ui.a`，系统依赖仍动态 |
| 主题 | 仅内置 Light（Paper）、Dark（Obsidian） |
| 可选模块 | image（PNG）、net（同步/流式 HTTP(S)）、unix（原生 UNIX 环境探测与 shell 执行）、icons（SVG 栅格化）、ui_calendar（tyme 传统历法/四柱五柱）、media core（单曲目元数据/播放状态）、media audio decode（libsndfile）、media player（队列/状态机）、media local（TagLib 扫描）、media audio output（PipeWire）、media ui（NowPlaying 卡片）、media providers（本地 provider 搜索）、media net（远端 provider JSON 搜索）、media accounts（内存账号注册表）、media accounts keyring（libsecret 持久化）、media oauth（OAuth 2.0 PKCE 辅助）、media oauth accounts（token 与账号绑定）、media lyrics（LRC 歌词解析）、media playlist（M3U/M3U8 播放列表）、media cover（内嵌封面提取）、media library（内存媒体库）、media metadata（TagLib 元数据读取）已提供 |
| 许可证 | MIT，见 [`LICENSE`](../LICENSE) |

## 当前实现（0.1.0）

**公开库 `libliui_core`**

- 共享库，C ABI + 头文件式 C++26 封装；
- Application：`create/destroy/run/stop/post`；后端支持 `Headless` 与
  `Wayland`，内部由 systemd `sd-event` 统一驱动，支持跨线程 post 和 stop；
- Window：`create/destroy/request_frame/set_title/set_app_id/set_icon_name/set_icon_pixels/request_activation`；
  `get_state`、状态回调
  （configure/scale）、`set_min_size`、`set_size`、最小化、最大化、全屏；
  `set_decoration_mode`、`set_shadow`、`move`、`resize`（交互式窗口缩放，edge 位掩码）、
  `show_menu`（内容坐标）、
  `set_transparent`（帧清屏透明，默认不透明）；
  maximize/fullscreen 恢复与 tiled 状态有 KWin 行为测试；
  带帧回调和关闭回调；
- Input：指针、触控（down/move/up/cancel）、键盘、焦点、text-input-v3 IME
  回调；`set_text_input` 设置光标/周围文本状态；`set_cursor`；copy text
  与异步 request paste text。
  指针焦点丢失时会合成带 `cancelled` 的 release；事件及其字符串只在回调
  期间有效，指针坐标为窗口内容逻辑坐标；主选区（middle-click）另有
  `copy_text_primary` / `request_paste_text_primary`，paste 事件带 source；
- Canvas：在帧回调内有效的 `get_size`、`fill_rect`/`stroke_rect`/
  `fill_rect_gradient`、旋转填充/描边（`*_rect_rotated`）、四角独立圆角
  填充（`fill_rect_radii`）、横向渐变
  （`fill_rect_gradient_horizontal`）、任意角度渐变
  （`fill_rect_gradient_angled`）、shimmer 高光带（`draw_shimmer`）、
  wave 波形进度（`draw_wave`）、`draw_hairline`/`draw_arc`、`draw_text`/
  `measure_text`/`text_metrics`、`draw_icon`、`draw_shadow`/旋转阴影/
  cutout 阴影、
  `push_clip`/`pop_clip`、预乘 RGBA8 纹理创建/绘制/销毁
  （`create_texture`/`draw_texture`/`Texture`）；
- Icons：85 个内置通用图标，运行时 `register_icon`/`unregister_icon`，
  以及帧回调内的 `draw_icon`；
- HDR/宽色域窗口图像描述：`set_color_mode` 支持 DEFAULT、Windows-scRGB
  线性、Windows-BT.2100 PQ 与 Display P3，异步 color 回调；支持输出枚举与输出图像描述
  查询（primaries/transfer/luminances/target/ICC 字段）与窗口 preferred
  color feedback；支持 named primaries/transfer + 可选 luminances 的自定义
  参数化描述与 ICC profile API（KWin 尚未支持，Weston 15.0.1 成功路径已验证），详见
  [`docs/COLOR-MANAGEMENT.md`](COLOR-MANAGEMENT.md)；内置 HDR/P3 模式现在
  使用线性 BT.2020 工作空间、RGBA16F 中间帧和最终合成，输出到
  scRGB/BT.2100 PQ/Display P3（HDR 参考白 203 cd/m²）；非默认模式捕获会
  转换回 SDR sRGB（B-468）；
- 非 sRGB Texture/Image：`libliui_core_canvas_create_texture_ex`/
  `libliui_core_image_create_ex` 与 C++ `Canvas::create_texture_ex`/
  `Image::create_ex` 接收预乘 RGBA8/RGBA16F 与 SRGB、SCRGB_LINEAR、
  BT2100_PQ、DISPLAY_P3、LINEAR_BT2020 源颜色空间；采样时转换到当前工作
  空间，HDR 路径保留线性 BT.2020 工作空间范围，最终 sRGB 目标裁剪（B-469）；
- HDR 原始输出验证：内部工具通过 `Renderer::capture_next_raw` 读取实际
  RGBA16F 交换链原始像素，校验 scrgb/PQ/P3 白色与 0.5 灰的编码值和名义
  亮度（203/43.45 cd/m²），覆盖 KWin 虚拟会话下的六组组合（B-470）；
- 默认 SDR 统一线性工作空间：所有窗口（含 DEFAULT/CUSTOM/ICC）使用预乘
  线性 BT.2020 工作空间、每交换链槽位 RGBA16F 中间帧和最终合成；默认
  SDR 目标最终编码回 sRGB；图层、材质、mask 与 offscreen 辅助均在线性
  工作空间混合，UI 图形回归基线更新（B-471）；
- 应用级重新栅格化：图标注册表维护内部版本，`Atlas::icon` 在版本变化时
  清除图标缓存并重新栅格化；字形/图标按物理尺寸缓存，scale 变化自然重建；
  景检测 `Theme` 对象变化时清理布局缓存和命中测试器，输入 `TextLayout`
  在下次访问时按主题重建，并文档化应用自有栅格缓存必须包含物理
  scale/主题/资源版本（B-472）；
- 远端 unixd 文件句柄 provider：`libliui-unixd` 增加 `file.open/read/write/
  truncate/stat/sync/close` 与 `directory.open/next/close`，句柄按连接隔离；
  `libliui_unix` 增加对应 `libliui_unix_client_file_*`/
  `libliui_unix_client_directory_*` C ABI 与 `RemoteFile`/`RemoteDirectory`
  C++ 封装，单次读写 8 MiB，系统错误携带 errno（B-473）；
- SSH 密码/PAM 代码路径验收：新增私有 user+mount namespace 中的临时
  `pam_permit` + `sshd` 密码登录/转发脚本，验证 OpenSSH 密码认证、PAM
  会话与 streamlocal forwarding；不改宿主 PAM/账号，不验证真实系统密码
  或宿主 PAM 策略（B-475）；
- 公共窗口触摸注入：新增 `libliui_core_window_inject_touch` 与 C++26
  `Window::inject_touch`；Notepad/UI preview 的 Agency `input.inject` 支持
  touch 并接入现有 `TouchPointer`；UI preview 合并输入时先应用 pointer
  再应用 touch，避免触摸状态被鼠标状态覆盖；景与奇门于 B-480 补齐单触点
  映射（B-476）；
- 景的远端文件 provider 接入：新增 `FileProvider`/`FileHandle` 与本地/
  远端实现、unixd `file.canonical`；`--unix-socket` 时 `fs_open/read/write/
  truncate/stat/sync/close/list` 走远端，远端工作区根为 unixd cwd；本机
  工作区继续用于本地备份/状态；远端模式拒绝 `fs_watch` 和 `process_*`
  （后者 fail-closed，不回传本机 /proc 数据）
  （B-477）；
- Agency `input.inject` 键名映射：景、Notepad、UI preview、Qimen 在
  `keysym` 为 0/缺失时解析 `key` 字符串（xkbcommon、大小写不敏感）；
  `ui_agency.notepad` 的 Ctrl+N、`qimen.agency` 的 h 与 `jing.agency` 的
  Escape 使用键名验收（B-478）；
- Agency 指针扩展字段：内部 `wl::PointerEvent` 增加
  `mods`/`click_count`/`double_click` 并由真实输入填充；
  `PointerInput` 写入 UI 既有 `PointerAction` 字段；景、Notepad、
  UI preview、Qimen 的 `input.inject` 都解析这些字段（B-479）；
- Agency v0 触摸覆盖：景与奇门注册公共 `Window::inject_touch` 回调，把
  单触点触摸映射为指针 press/move/cancel-release；Notepad/UI preview 继续
  使用 `TouchPointer`；`jing.agency` 与 `qimen.agency` 用触摸验收
  （B-480）；
- Agency v0 describe schema：命令 `arguments` 采用 JSON Schema 2020-12
  受支持子集并在 `World::invoke_command` 前校验；支持 `type`/`properties`/
  `required`/`enum`/`minimum`/`maximum`/`additionalProperties:false`；
  `core.agency_world` 覆盖缺参、枚举、类型、数值边界与多余字段（B-481）；
- Agency v0 多 Session：同一 server 的 session 共享 World，单线程按
  poll/连接顺序串行处理完整请求；fixture 的共享 `bump` 命令由
  `agency.server` 与 `agency.server_poll` 验证多个 session 都更新同一节点
  （B-482）；
- Agency v0 时间/AT 映射收尾：`time.control` 响应包含 `seq`；Agency
  `generic` 角色映射为 UI a11y generic（AT-SPI unknown），不再误作
  grouping；`agency.atspi` 真实客户端断言该角色（B-483）；
- Agency v0 Session 能力裁剪：`session.hello` 可带 `capabilities` 数组；
  未知名称返回 `-32602`；实际能力为 Profile 固有范围 ∩ grant ∩ 请求集合，
  `core.agency_world` 覆盖按请求/grant/Profile 裁剪与未知名称拒绝（B-484）；
- Agency v0 时间控制边界：`time.control` 的 `step.ms` 与 `set_rate.rate`
  必须有限非负，非法值返回 `-32602` 且不推进时间（B-485）；`time.control
  replay` 提供公共 World 时间线的只读确定性回放：按 `from_seq`/`limit`/
  `to_seq` 分页返回事件，并按事件日志重建最后一个事件的公开快照（B-571）；
- Agency AT 映射文档：新增
  [`AGENCY-AT-MAPPING.md`](AGENCY-AT-MAPPING.md)，固定 World→AT-SPI2
  字段/角色映射、单动作桥限制和跨平台边界（B-486）；
- 桌面控制首批：可选模块 `libliui_desktop` 只依赖 systemd/sd-bus，首版以
  RemoteDesktop session 组合 ScreenCast source 请求屏幕/指针/键盘权限，
  暴露 `session_open/close/get_state/granted_capabilities/error`；景底部
  “屏幕和键鼠控制”默认关闭，点击后等待 portal 授权，状态写入 World
  `jing.desktop_control`，内部 Agent 可用 `desktop_control_status` 读取
  （B-487）；开关位于工具行最左，使用与相邻控件相同的普通按钮样式，
  默认只显示标签文字，授权成功后按钮内部右端显示绿色状态点。当前不消费
  PipeWire 帧、不发送 EIS 输入；测试为 mock portal
  的成功/取消/部分授权/主动关闭与景入口集成；
- 托盘模式：可选模块 `libliui_tray` 用 sd-bus 实现 SNI + DBusMenu，不依赖
  GLib/Qt；景关闭默认隐藏到托盘，托盘菜单提供“显示窗口/退出”，左键激活
  恢复；Agent 在桌面控制授权后可用 `desktop_hide_window`/
  `desktop_restore_window` 自行隐藏/恢复，回合结束自动兜底恢复；World
  `jing.window` 暴露 `hide_to_tray`/`restore_from_tray`（B-488）。首版窗口
  隐藏是 xdg-shell 最小化 + 激活恢复；当前只声明 **KWin** 为支持路径，
  其他 Wayland 合成器尚未评估，任务栏条目可能仍存在（B-779 接受现状）；
- 桌面免干扰/root 结论：不增加 root/uinput 后端；portal 授予权限而非独占
  桌面，root 不解决焦点/叠放且绕过用户同意；以后续自隐藏、window source、
  mapping/focus 校验和用户主动的独立会话作为替代（B-489）；
- 景 Agent 步数：`AgentSettings.max_steps` 默认改为 0（无固定步数），与
  DSH `agent-loop` 的“无内置 turn budget”一致；`--max-steps` /
  `JING_MAX_STEPS` 可显式设置上限，测试中的有界用例仍使用正数（B-490）；
  步数用尽错误现在带配置值和调整提示；新增可选每轮预算
  `max_tool_calls_per_turn`（`JING_MAX_TOOL_CALLS`）、
  `turn_time_budget_ms`（`JING_TURN_BUDGET_MS`）、`turn_token_budget`
  （`JING_TURN_TOKEN_BUDGET`），默认 0 不限，`jing.agent` 各有用例；
- 会话并行：回合进行中切换/新建会话会把旧回合转后台继续（独立 Agent +
  worker + SessionTag），前台为新会话新建 Agent；后台事件经
  `SessionStore::append_to()`/`save_agent_history_for()` 写入所属会话日志与
  历史，后台回合不弹审批/询问（工厂回调直接拒绝/跳过，不碰 UI；每个审批/
  询问请求自带 `ApprovalRequestState`/`QuestionRequestState`，前台模态框
  与后台请求互不唤醒），切走会话时挂起的审批/询问按拒绝/跳过结束；完成后
  写“后台 · 完成”并在后台运行期间侧栏 `jing.session.<id>` description 标
  “ · 后台运行”；切回仍在后台运行的会话（`open_conversation()`）改为
  `reattach_background_turn()` 把后台 Agent 接回前台而不是再建一个前台
  Agent；`session_state` 单元测试覆盖 append_to/save_agent_history_for，
  `jing.parallel` 在真实窗口里验证并发回合、切回 reattach（停止按钮出现、
  无“后台 · 完成”、历史保留）、`jing.background_modal` 验证挂起审批在切换
  时被拒绝且后台审批不干扰前台模态框；
- 工具可用性/上下文可见性（以模型为使用者的修正）：
  - 内置工具 schema 常驻，不再按关键词裁剪（此前 GUI 的
    `agent_tool_allowed` 会按最后一条用户消息是否含关键词隐藏
    `session_search`/`backup_*`/`process_*`/`shell_tty` 等工具，与 system
    prompt 矛盾）；只保留桌面工具按数据面 READY 裁剪（
    `desktop_control_status` 始终可用）；
  - 大结果预览改为头尾两段（`preview_head` 1200 / `preview_tail` 800 字符
    + artifact_id）；`artifact_read`/`session_read` 豁免折叠，
    `artifact_read` 默认每次 4096 字节（上限 16 MiB）；
  - 等待上限：`observe_ms` 默认 400→2000、`observe_ms`/`shell_poll` 的
    `wait_ms`/`fs_watch_poll` 的 `wait_ms` 上限 5000→300000，`job_poll`
    新增 `wait_ms`（100 ms 轮询直到离开 queued/running 或到期）；
    `shell_poll` 改为等待到作业结束或 wait_ms 到期（不再首个输出字节即
    返回），停止请求可打断等待；shell 输出截断改为头 2/3 + 尾 1/3
    （`[中间 N 字节已省略]`）；
  - 动态上下文：每一步在历史之后追加一条 system 状态消息（当前本地时间+
    时区、上次 prompt_tokens/窗口/百分比用量、当前会话待办清单；目标状态
    同样位于历史之后，不进入请求前缀/历史；B-734）；压缩摘要头注明
    “已压缩较早的 N 条消息；可用 session_search/session_read 检索”；
  - 新工具：`fs_edit`（UTF-8 精确字符串替换，唯一匹配/replace_all，
    FileProvider 读写，工作区内免审批）、`memory_note`（
    `memory_notes` 表，add/list/delete，进 `memory_search.notes`）、
    `todo_write`/`todo_read`（`session_todos` 表，每会话有序清单）；
  - `可查看` 模式现在放行只读命令白名单（与工作区模式免审批同一分类器），
    其余 shell 命令仍拒绝；RPC（含 `--headless`）与远程会话支持
    `ask_user_question`：服务端 `question_request`、客户端 `question`
    （`skipped`/`selected`），远程客户端窗口用现有询问模态框；
  - 测试：`jing.agent` 覆盖新工具/动态状态/头尾截断/只读白名单/job_poll
    等待上限；B-734 后断言目标/动态状态位于历史之后、live state 为最后
    一条；`jing.memory`、`jing.sessions` 覆盖 notes/todos；`jing.rpc`
    验证 question_request 选择与跳过；`jing.remote_session` 验证远程会话
    询问往返；
- 第二轮“以模型为使用者”修正（2026-12-20 晚）：
  - 读取型有界工具豁免 8 KiB 折叠（`memory_service::tool_result_preview`，
    GUI 与 RPC 共用；`fs_read`/`fs_list`/`fs_stat`/`artifact_read`/
    `session_read`/`process_*`/`desktop_windows`/`backup_inspect` 等 32 个
    工具），默认尺寸：fs_read 16384、fs_list 128、process_list 50、
    backup_inspect 8192、artifact_read 8192；memory_note list 4000 字节截断；
  - GUI 与 RPC 统一 `tool_result_preview` 与桌面工具过滤（RPC 隐藏全部
    `desktop_*`）；
  - `shell_poll_wait_ms` 默认 500→5000；`compact_context` 摘要用
    `active_model`；动态时间行带星期；
  - 远程会话 mirror 分页：`session_read_json` 输出 `has_more`/
    `next_after_seq`，`read_entries` 上限 200→10000，mirror 首次拉取与
    `mirror_remote_entries` 按 5000 条循环直到 has_more=false；
  - `SessionStore` 内部递归互斥量（所有方法加锁；`current_id()` 等访问器
    返回加锁拷贝；`sessions()`/`entries()` 返回拷贝，
    `sessions_snapshot()`/`entries_snapshot()` 提供 UI 共享只读快照）；
    `append_to` 就地更新 summary；`user_checkpoints` 每会话保留最新 64 个；
    `append_entry` 失败返回 0；后台事件不再截断 8000 字节；
  - 测试：`jing.sessions`（has_more 翻页、检查点保留 64、notes/todos）、
    `jing.memory`（tool_result_preview 有界豁免/头尾折叠/artifact 回读、
    长笔记截断）、`jing.agent`（shell_poll_wait_ms 默认、fallback 后压缩用
    active model）、`jing.rpc`（工具清单含常驻工具且无 desktop_*、
    Big output 折叠、session.entries 翻页）；
- 第三轮收尾（2026-12-20 晚）：
  - `SessionStore::sessions()`/`entries()` 返回加锁拷贝（不再暴露内存引用）；
    `append()` 返回新 seq（0 失败），GUI `append_entry` 与 RPC event 回调用
    返回值替代 `append()+newest_entry_id()`；RPC 模式删除外部 `store_mutex`
    （40 处 lock_guard + 4 个捕获）；修复删除会话处悬空的 SessionSummary 指针；
  - 热路径快照：`SessionStore` 增加 `sessions_snapshot()`/
    `entries_snapshot()`（写路径失效、懒拷贝 shared_ptr）；景 `draw()`/
    `sync_world()`/侧栏/搜索命中/分支命中改用共享快照，`draw()` 不再每帧
    复制整份 entries/sessions；`EntryViewCache` 文档签名对存储条目用
    id/timestamp/长度、对 live 条目用 `live_generation`+live 槽位，避免每次
    draw 全文 FNV；`sidebar_session_items()` 父索引改 `unordered_map` 并按
    sessions 快照缓存；
  - shell 输出截断时完整输出存 artifact：`AgentSettings.store_artifact` 钩子
    （GUI/RPC 接线），`shell_result_text` 在 stdout/stderr 超过 24000 字符时
    把完整输出存为 `text/plain` artifact，结果头部附 `artifact_id:`、
    `full_stdout_bytes:`、`full_stderr_bytes:` 与 `note:`；system prompt 同步；
  - 测试：`jing.agent` 验证 store_artifact 收到完整输出与 artifact_id 引用、
    无钩子时无引用；`jing.sessions`/`jing.memory`/`jing.rpc` 适配拷贝返回；
- 2026-12-21 Agent 可用性（note 纯服务端 / fs_edit 原子性）：
  - 远端会话设置回传：RPC 新增 `settings.set`（`permission_mode`/`model`/
    `reasoning_effort`，运行中拒绝；写入 `session_settings` 后
    `apply_session_settings()` + `broadcast_state()`）；`broadcast_state`
    带上 model/reasoning_effort/permission_mode；GUI `select_permission_mode`/
    `select_model_settings` 在 remote_session 模式改发 `settings.set`，
    remote `state` 处理把三项同步回本地 agent 与 mirror store。修复 note
    纯服务端模式下 GUI 选“完全权限”只写 mirror DB（服务端仍
    workspace_write）导致不断弹审批的问题；`jing.rpc` 覆盖 settings.set
    生效/拒绝非法值/state 广播/DB 持久化/full_access 不再弹审批；
  - `FileProvider::replace` 原子替换：本地临时文件+fsync+fchmod(mode)+
    rename+父目录 fsync；远端（unixd）走临时句柄写+sync+新 op
    `file.rename`（可选 chmod）/`file.remove`；unixd 另加每连接打开文件
    上限（默认 256，`LIBLIUI_UNIXD_MAX_OPEN_FILES` 覆盖，1–4096）与目录
    上限 64；
  - `fs_edit` 改为 read-modify-write 临界区：按 `canonical_path` 的进程内
    `PathEditLock` 串行化并发编辑，替换前重开核对 size/mtime_ms，文件在
    编辑期间被改则拒绝；结果增加 `atomic:true`；`jing.agent` 覆盖模式保留、
    无临时文件残留、并发修改拒绝、两线程并发编辑不丢更新；
    `jing.remote_fs_edit` 覆盖经 unixd RemoteFileProvider 的原子编辑；
    `unixd.protocol` 覆盖 file.rename/file.remove 与打开句柄上限；
- 2026-12-21 Agent 可用性第二轮（高/中优先级全部完成）：
  - 跨进程 fs_edit 锁：`FileProvider::lock_path`（本地 flock 锁文件目录
    `$XDG_RUNTIME_DIR/libliui-jing-locks` 或 `/tmp/libliui-jing-locks-<uid>`，
    0700 校验属主；远程经 unixd 新 op `file.lock`/`file.unlock`，每连接上限
    64 锁）；fs_edit 先 `canonical_path` 解析真实目标（符号链接编辑目标而
    保留链接），再 `PathEditLock` + 跨进程锁；`replace` 直接遇 symlink 时
    解析后替换目标、悬空链接报错；
  - unixd `file.open` 拒绝 `flags=0` 与未知 flag 位（不再静默忽略）；
  - `EntryViewCache::source` 改为持有 `shared_ptr<const vector<Entry>>`
    快照（不再保存裸指针，消除写路径 reset 快照后的悬空窗口）；
  - 远端设置等待响应：`RemoteSessionLink::send_async`（async id、response
    经事件回调回主循环）；GUI 切权限/模型收到成功 response 或 state 回显后
    才更新，失败在状态栏提示；`apply_remote_agent_settings` 统一 state/
    response 同步；`SessionStore::set_session_settings` 单事务 upsert 三项
    设置，本地 `select_permission_mode` 与 RPC `settings.set` 均使用它；
  - 新客户端接入重放挂起 `approval_request`/`question_request`
    （`RpcClientEvent.connected`），`get_state` 增加 `approval_pending`/
    `approval_command`/`question_pending`；待处理审批/询问允许任意同 uid
    客户端回答（`answers_pending`），其它锁定期间写命令仍拒绝；
  - 审批弹窗新增“本回合全部允许”（A 键，回合开始/结束复位）与“本会话
    记住”（同命令不再询问），命令 >600 字节按 UTF-8 边界截断显示并注明
    原始字节数；World/命令新增 `jing.approval.allow_turn`/
    `jing.approval.remember`、`approval.allow_turn`/`approval.remember`；
  - `fs_edit` 结果增加有界 `context`（编辑行前后 ±2/±3 行，行 160 字节、
    总计 1 KiB 上限）；
  - 测试：`jing.agent`（symlink 保留、跨进程 flock 等待、context 片段）、
    `unixd.protocol`（非法 flags、file.lock 经 remote_fs_edit 覆盖）、
    `jing.rpc`（get_state pending 字段）、新增 `jing.rpc_pending_replay`
    （新客户端重放挂起审批、get_state 字段、非持锁客户端回答）、
    `jing.remote_fs_edit`（经 unixd 锁路径原子编辑）、`jing.agency`
    （新按钮/命令）；jing.*+unixd.*+unix.* 53/53 通过；
- 2026-12-21 聊天窗口格式化（第一阶段：文档块样式 + Markdown）：
  - 核心文本新增 `LIBLIUI_TEXT_STYLE_MONO`（bit 4，映射 text engine 的
    `mono` feature；canvas/text_layout/text 的 known flags 同步）；
  - `libliui_ui_document_block` 追加 `style`/`pad_x`/`pad_y`（struct_size
    版本化，旧 32 字节块仍接受）：`CODE`（fill 底色 + line 描边 + 6px
    圆角 + pad 内缩）、`QUOTE`（3px 竖条 + 文本右移）、`RULE`（1px 细线，
    run_count 0）；measure/draw/position_at/link_at/draw_selection 与
    DocumentHitTester 统一内缩/高度计算；`DocumentRun` 新增 `MONO` 别名；
  - `ui::DocumentBuilder` 新增 `add_runs`/`add_owned_runs`/`add_empty_block`
    与段落 style/pad；`DocumentBlock` 增加 style/pad_x/pad_y，
    `DocumentRun` 增加 mono；景的选择/复制路径按多 run 段落拼接文本；
  - 新增 `examples/jing/markdown.hpp`：轻量 Markdown → DocumentBuilder
    （ATX 标题、围栏代码块+语言标签、引用、列表、分隔线、GFM 表格、行内
    粗体/代码/链接）；景的 assistant 条目改走它渲染；
  - 测试：`ui.canvas_cpp`（document 块样式 measure/position/legacy/
    invalid/draw/selection）、新增 `jing.markdown`；ABI 头快照（ui/core）
    已更新；实测窗口截图 OCR 可见标题/列表/引用/表格/代码块/链接；
- 模型 fallback：`AgentSettings.fallback_models` +
  `JING_FALLBACK_MODELS`（逗号分隔）；主模型重试耗尽且非“已取消”时按候选
  顺序切换备用模型，切换成功后在当前回合保持活跃，`model_retry` 事件说明
  切换，`usage` 事件带实际 `model`；`JING_MODEL_RETRY_LIMIT` /
  `JING_MODEL_RETRY_BACKOFF_MS` 可调重试参数；`jing.agent` 覆盖切换/粘滞/
  主模型正常不切换/全失败/取消不切换，`jing.fallback` 在真实窗口里用假
  服务验证 503 切到 `backup-model`；
- HTTP 400 上下文超长重试：`model_error_context_overflow()` 识别
  `context_length_exceeded` 等文案；命中后 `compact_context()` 压缩历史，
  压不动则历史字节预算减半再截断，重建 `request["messages"]` 后重试同一步，
  最多 `context_overflow_retry_limit`（默认 2）次并发出 `model_retry` 事件；
  不消耗普通重试计数，`compaction_enabled=false` 时不重试；`jing.agent`
  覆盖压缩重试成功、普通 400 不重试、禁用压缩不重试；
- Agent 可信化第一批（B-491）：`desktop_control_status` 与 World 拆分
  portal 授权与数据面，当前 `data_plane=unavailable`/`ready=false`/
  `capabilities=[]`，`authorized_capabilities` 单列授权能力；景窗口
  `value/active` 随隐藏、focus、configure 激活同步，真实任务栏激活可恢复
  “显示/活跃”；搜索结果 UI/World 描述按命中频道写“聊天/控制流 · 事件 N”；
- World 可操作性补齐（B-492）：设置面板各页签都会发布当前页的字段、
  按钮、开关、复选框和列表项（含值、checked、disabled、bounds、动作）；
  目录选择、Git 备份、btrfs 快照/删除确认、恢复、状态备份均走 World
  action；审批弹窗增加 `jing.approval.allow`/`jing.approval.deny` 两个可
  invoke 的按钮节点，保留原有 dialog actions 与 Enter/Esc；
- 桌面/协议归属（B-493）：桌面捕获/输入已确定并入 Agency 的
  `observe`/`input` 并行来源，不另设 desktop capability/session；
  `libliui_desktop` 保留为低层实现 backend；Agency grant 与 portal 授权
  仍各自独立；
- 托盘体验（B-494）：景托盘的 64/32/22 `IconPixmap` 必须非空，IconName
  为 `libliui-jing`；菜单随窗口可见性动态切换“隐藏到托盘/显示窗口”；
  `libliui_tray_set_menu`（LayoutUpdated）与
  `libliui_tray_set_icon_pixmaps`（NewIcon）已追加；托盘像素回退现直接解码
  内嵌的 `assets/jing-icon/libliui-jing-{22,32,64}.png`（不再是临时的
  太阳/山景占位图）；
- 景的应用图标：`examples/jing-icon`（`libliui_jing_icon`）用公开 Canvas
  API 画“离卦之窗”图标并经 `capture_next` + `libliui_desktop_encode_bgra8`
  导出 16–512 的 `assets/jing-icon/libliui-jing-<N>.png`；
  `scripts/render-jing-icons.sh` 重新生成、`scripts/install-jing-icon.sh`
  安装到 `$XDG_DATA_HOME/icons/hicolor`（CMake install 同步安装）；景窗口
  `set_icon_name("libliui-jing")`，与 `.desktop` 的 `Icon=libliui-jing`
  共用；`jing.icon` 测试覆盖；
- 托盘复验残余（B-495）：SNI `ToolTip`（景/点击恢复窗口）已提供；
  首次用户隐藏到托盘发送一次性 `org.freedesktop.Notifications.Notify`
  后台运行通知；Agent 回合进行中托盘退出改为“确认退出”二次确认；
- 桌面能力探测层（B-496）：打开开关时自动探测当前环境的 KWin/
  portal/PipeWire/EIS/DMA 机制，输出 `available`/`implemented`/`reason`
  与 cache 报告；`desktop_control_status.capabilities_report` 和 World
  `jing.desktop.capabilities` 已接入；P1/P2 数据面由 B-497 落地；
- 桌面数据面模块层（B-497）：`libliui_desktop` 已加入 PipeWire
  捕获最新帧 API 和 libei/EIS 输入 API；Agency observe/input 桌面来源
  已由 B-498 接入，实现标志由 B-499 翻转；
- Agency 桌面协议接入（B-498）：新增 `observe.desktop` / `input.desktop`
  与 World desktop provider 回调；景 provider 转发到 `libliui_desktop`
  帧/EIS；核心协议测试通过，`implementation` 由 B-499 翻转；真实
  KWin/EIS 验收仍待完成；
- 桌面运行期真值（B-499）：数据面 readiness API 与景 status 的
  `data_plane`/`capture_ready`/`input_ready`/`capabilities` 已实时化；
  能力报告 capture/input implemented 翻为 true，DMA 保持 false；
- P2 触摸（B-500）：`libliui_desktop_session_touch` 与
  `input.desktop` touch down/move/up/cancel 已接入；真实 EIS 验收仍待；
- 数据面 fd 生命周期（B-501）：修复 portal fd 在复制前被 reply 释放的
  EBADF 阻塞；新增 capture/input 错误查询和景 status 错误字段；部分
  授权按实际 granted 子集进入 READY；新增 `desktop.portal_fd` 回归；
- ScreenCast 协议协商（B-503）：捕获 stream 改用 portal remote core、
  四像素格式/尺寸范围协商和 Buffers 参数；真实 KWin 探针已出 2560x1440
  帧，Agency observe 曾因 4 MiB 输出上限静默断连；
- 大帧传输（B-504）：`observe.desktop` auto 传输超过 2 MiB base64 的帧走
  artifact；Agency 超大响应返回 `-32002` 并保持连接；真实大帧 artifact
  读取待复验；
- 第三轮验收（B-505）：大帧 artifact/分段读取已端到端通过；报告
  `transports.artifact=true`；observe.desktop 参数错误映射 `-32602`；
  景只保留最近 2 个 frame artifact 并清理旧 blob；
- 第四轮验收（B-506）：artifact 保留从进程内队列改为 SessionStore
  持久裁剪（启动与每次 observe 后），跨重启仍只留最近 2 帧；
- 第五/六轮验收（B-508/B-509）：保留排序改用 rowid 并串行化并发
  observe；portal 会话在同一 D-Bus 连接上注册 host app `libliui-jing`；
- 帧编码预览（B-510）：`libliui_desktop` 新增 PNG/JPEG 编码和等比缩放
  预览 API；`observe.desktop` 支持 encoding/max 尺寸/quality，frame
  artifact 保留按三种图像类型共享最近 2 帧；
- 内置 OCR（B-511）：`libliui_desktop` 新增 Tesseract OCR API；
  `observe.desktop` 可用 `ocr=true` 取原始帧文字，真实字体 fixture 测试通过；
- KWin 窗口管理（B-512）：`windows_json`/`activate_window_json` 与景
  `desktop.windows`/`desktop.activate_window` 命令已加入；真实 KWin
  探针验证窗口列表、逻辑几何、DPR 和激活事务；
- 高层键盘/文本（B-513，B-767 更新）：键名映射、组合键和 ASCII 文本已
  加入；非 ASCII 改为 EIS text-capable 设备发送 UTF-8（等价文本 commit，
  非完整 IME）；旧 Klipper 剪贴板模式已禁用；
- 内部 Agent 桌面工具（B-514）：窗口/激活/观察/输入工具已接入 Agent
  工具循环；观察默认 OCR + JPEG artifact，不把图像字节放进文本上下文；
- UTF-8 容错（B-515）：工具/shell 输出和 Agent 历史在边界处清洗非法
  UTF-8；修复 `tail -c` 截断导致 `context_history` 抛 316、回合停止的问题；
- 键码/输入时序（B-516）：显式字母数字 keycode 表修复 ASCII text 乱码和
  ctrl+s 被当成 ctrl+b；EIS 同批事件严格递增时间戳并留 2ms 节奏；
- 本地优先优化（B-517/B-518）：B-517 的工具 schema 按任务/授权裁剪已被
  2026-12-20 工具常驻策略取代；`observe.desktop` 的 OCR 结果按原始帧内容
  hash 缓存，真实静态画面 2.354s→0.046s；
- 帧变更检测（B-519）：`observe.desktop` 返回 `frame_hash` /
  `frame_changed`；真实静态画面重复观察第二次为 false；与 OCR 缓存共用
  原始帧 hash；
- 工具结果引用化（B-520）：大型工具结果在模型历史中改为预览 + artifact
  引用；完整结果仍进入会话事件；失败时回退原文；
- 本地资源度量（B-521）：`memory_status.local` 报告缓存计数、CPU/RAM
  缓存资源和 ROCm/NPU 探测；真实隔离景验证 ROCm available、NPU device
  存在但 OpenVINO 未装，语义后端仍为 false；
- 本机校验（B-522）：文件写/截断/同步结果附带 stat；系统提示要求直接
  使用 exit_code/stat/active 状态验证，减少确认回合；
- 历史工具懒加载（B-523，历史，已被 2026-12-20 工具常驻策略取代）：
  普通消息 17 工具/9,232 字符，备份消息 25 工具/14,317 字符；
- OCR 缓存预算（B-524）：8 条 + 1 MiB 双上限，度量 entries/bytes/limit；
- SQLite L3（B-525）：热库配置 64 MiB page cache + 256 MiB mmap，并在
  `memory_status.database` 报告；
- 工具描述压缩（B-526，历史指标按当时裁剪后的 17 工具测得；描述压缩保留）：
  高频工具描述精简，核心 17 工具 schema 9,232→8,537 字符；
- 工具描述二次压缩（B-527，历史指标同上）：核心 17 工具 schema
  8,537→7,077 字符；
- 帧 hash 加速（B-528）：libxxhash 可用时用 XXH3，缺失回退 FNV；
  14.7MB 帧微基准 FNV 15.045ms、XXH3 0.205ms；
- 预览缩放（B-529）：整除比例 box 快路径与 span 预计算；
  1280x720 JPEG 42.52→38.49ms、PNG 94.90→89.95ms；
- base64（B-530）：修复余 2 字节多写 `=` 的 bug，预分配快路径；
  1MiB 微基准约 6.95→2.69ms，新增 `core.base64`；
- PNG 预览（B-531）：缩小预览启用 libpng fast 压缩，1280x720 合成
  基准 89.95→36.83ms；完整尺寸 PNG 保持原压缩；
- 文本 artifact 去重（B-532）：同内容/媒体类型复用同一 blob；大型
  工具结果的 preview 与完整事件从两份 artifact 合并为一份；
- 工具策略缓存（B-533，历史，已随 2026-12-20 工具常驻策略删除）：
  旧版每步只计算一次历史关键词/最近工具/桌面授权策略；当前只保留
  `desktop_*` 的数据面过滤；
- 静态工具目录（B-534）：内置工具 JSON 只构建一次，过滤后按需复制；
- base64 剩余路径（B-535）：backup_agent 与 unix client 也改为快速
  预分配编码；
- Agent 事件移动（B-536）：事件回调按值接收并 move 队列，工具结果
  直接 move 进事件；减少大结果的多层字符串复制；
- base64 解码（B-537）：共享预分配解码，1MiB 约 21.61→3.69ms，
  padding 校验更严格；
- unix base64 解码（B-538）：client/unixd 解码都去掉逐字节 push_back；
  远端 shell 测试通过；
- 全局 base64（B-539）：预分配编码/严格解码/base64url 统一到
  `src/core/detail/core/base64.hpp`，非 UI 层共用；删除 jing 私有头；
- base64 解码表（B-543）：字符值查找改为静态 256 项表；同输入 A/B
  约 2.07→1.14ms；
- artifact 删除保护（B-540）：仍被热/归档事件引用的 artifact 拒绝删除，
  避免共享文本 blob 被其他引用误删；
- image 像素变换（B-542）：PNG 编解码 premultiply/unpremultiply 增加
  AVX2 快路径，保留标量回退；
- 文本 artifact hash（B-544）：XXH3 128 优先、FNV-128 回退；
- artifact hash 兼容（B-545）：新 XXH3 行带前缀，查询兼容 B-544 裸
  XXH3 与 B-532 FNV-128 旧行；补 legacy FNV 复用测试；
- artifact 引用审计（B-546）：强引用（event.artifact_id）只做保护和
  FTS/blob 生命周期；frame artifact 仍是最近 2 帧缓存，JSON 旧 id 不保证；
- PNG 单遍编码（B-547）：image/desktop 共用一个压缩上界内存编码；
  不再做 size-query 压缩遍，image encode 约 1.9 倍、desktop full 约 2 倍；
- PNG level 4（B-548）：完整尺寸 PNG 使用 libpng 完整写入路径和
  compression level 4；预览 fast 不变；
- PNG Sub 过滤器（B-549）：完整 PNG 使用固定 Sub；真实截图编码
  2-4 倍加速，体积变化在实测样本 -4.8%~+7.4%；
- C++26 封装：`Application`、`Window`/`WindowState`、`Canvas`、`PointerEvent`/
  `KeyEvent`/`TextInputEvent`/`TextInputState`/`PasteEvent`/`Cursor`、
  `register_icon`/`unregister_icon` 以及
  `Error`/`std::expected`；
- 共享库只导出 `libliui_core_*` 符号，并与
  `tests/core/expected_core_abi.txt` 的排序基线自动比较（`core.abi_symbols`）；
  公共 C 头另由 `core.abi_headers` 比较函数签名、typedef、枚举值、版本宏和
  结构体布局快照；
  C ABI 头用 C11 编译测试，C++26 封装用 Clang 测试；安装导出
  `libliui::core`，启用静态选项时还导出 `libliui::core_static` 与
  `liblibliui_core.a`。

**内部实现 `libliui_core_internal`（静态库，不单独安装）**

- 从 Lyren 固定提交提取的 Wayland、Vulkan、HarfBuzz/FreeType/Fontconfig 文本
  和 Painter，清单见
  [`src/core/detail/LYREN-EXTRACT.md`](../src/core/detail/LYREN-EXTRACT.md)；
- 文本 grapheme 分段与行断使用系统 libunibreak 7（UAX #29 / UAX #14，
  zlib/libpng 许可，
  见 [`licenses/unibreak-zlib.txt`](../licenses/unibreak-zlib.txt)）；
- Unicode 双向级别分析使用系统 FriBidi（LGPL-2.1-or-later，动态链接），
  许可证副本见 [`licenses/fribidi-LGPL-2.1-or-later.txt`](../licenses/fribidi-LGPL-2.1-or-later.txt)；
- 内部 UI 的本地化格式化使用系统 ICU（Unicode-3.0，动态链接），许可证副本见
  [`licenses/icu-UNICODE-LICENSE.txt`](../licenses/icu-UNICODE-LICENSE.txt)；
- 本项目用 systemd `sd-event` 重写的事件循环；
- 链接进公开 `libliui_core`，不导出内部符号；
- 即时模式 UI 栈（`src/ui/detail`）已作为内部静态目标 `libliui_ui_internal`
  实现：`Ui`、按钮/输入框/菜单/模态/提示/滑块/标签页/开关/滚动、单行/多行
  文本编辑、cubic-bezier/spring 动画、`Frames` 帧调度、通用快捷键解析/录制/
  匹配、Paper/Obsidian 通用主题与 85 个通用图标；清单见
  [`src/ui/detail/LYREN-EXTRACT.md`](../src/ui/detail/LYREN-EXTRACT.md)；
- C 演示 `libliui_wayland_text_public_demo` 与 C++ 演示
  `libliui_wayland_text_cpp_demo` 使用公开 ABI，在 KWin 虚拟 Wayland 会话中
  显示 960×600 窗口并用 Vulkan 1.3 渲染 Obsidian/Paper 两套主题与中文文本；
- 公开 `libliui_ui` 本地化 C ABI/C++26 封装（locale/catalog、ICU
  MessageFormat、数字/日期格式）与 `ui.abi_symbols`/`ui.abi_headers`
  基线；工具链导出 `libliui_ui` 共享库与 pkg-config；`LIBLIUI_BUILD_STATIC=ON`
  还提供 `libliui_ui_static`；
- 公开 `libliui_ui` 主题 token C ABI/C++26 封装与 `libliui_ui_public_demo`：
  只用公开 UI Canvas/Button/Theme/Locale 绘制，点击按钮切换亮暗主题；
- 公开 UI 纯几何布局 API：`flow`、`grid`、宽度分类、浮层定位、像素吸附、
  重叠判定和最小命中目标，含 C ABI 与 C++26 封装；
- 公开 UI Canvas API：主题感知文本角色/颜色 token、填充/描边、焦点环、分隔线、
  图标、阴影、渐变、圆弧与文本测量；`libliui_ui_public_demo` 已改用公开 UI
  Canvas 绘制；
- 公开 UI Document 离屏布局/命中：`libliui_ui_document_hit_tester_*` 与 C++26
  `DocumentHitTester`，借用主题、持有离屏文本上下文，可在帧外 measure/
  position_at/link_at；景的会话与控制流选区已改用该公共对象，不再链接
  `libliui_core_internal`；
- 公开 UI 多条目文档流：`libliui_ui_document_flow_*` 与 C++26
  `ui::DocumentFlow`，调用方通过回调提供条目高度和位置；管理宽度重排、
  可见/后台测量、viewport/scroll、pointer hit 和跨条目 selection/drag；
  不拥有文档、不绘制；景的 `EntryViewCache` 已改为该对象的适配器，应用层
  滚动动画和跨通道选区语义仍由景持有；新增 `update_anchored`/
  `clear_scroll_anchor`，景的宽度变化会保持视口顶部条目锚点并从锚点局部
  测量可见区，后台测量上方条目按高度差调整滚动；
- 可选公开 UI 自绘文件选择器：`libliui_ui_file_picker_*` 与 C++26
  `ui::FilePicker`，支持打开多选/保存/选择目录、路径/过滤/文件名输入、
  懒加载目录树、键盘/IME 文本输入和 pointer/key/text-input 事件；目录和
  目录树在后台 worker 扫描，`libliui_ui_file_picker_poll` 交付结果/scanning
  状态，不接入 XDG portal 或 flatpak Document portal；
- 公共 UI 通用事件分发：`libliui_ui_event_*` 事件信封、目标回调与有序分发，
  `TextEdit` 与 `FilePicker` 提供适配器（TextEdit 仅 text-input 与可打印键
  文本回退）；全局焦点、键盘遍历、指针捕获和浮层仍由应用/UI 持有（可选用
  B-749 的 `InteractionContext` 托管交互法），C++26 封装为 `event.hpp`；
- 公共 TextEdit 键位助手（B-750）：`libliui_ui_text_edit_key` /
  `ui::TextEdit::handle_key` 映射逻辑行方向键、Home/End、Backspace/Delete、
  Ctrl+A、撤销/重做、Enter/Escape、可打印文本和 Ctrl+C/X/V 动作；不取焦点/
  路由/请求重绘，COPY/CUT 保留选区；IME `apply_text_input` 按字节删除并
  覆盖选区，按键文本回退在光标处移除；
- Wayland text-input-v3 配合（B-751）：协议绑定 2（旧合成器回退 1）；按
  surface 保存输入法状态、leave 清 preedit/pending、surrounding 按 UTF-8
  安全窗口截断；v2 光标矩形随下一个 `wl_surface.commit` 生效（核心在
  渲染提交前发送状态，应用自行 `request_frame` 也走同一帧路径）；
- 内部 Ui 按键 ingress（B-752）：`Ui::begin` 丢弃 `FrameInput.keys` 中的
  release 事件，保留 repeat；修复 Enter/方向键/Backspace 被处理两次；
  Notepad 仍转发完整 press/release 流，Jing 与 `TextEdit::handle_key` 已自
  过滤；回归在 `ui.focus`；
- 可选公开交互法层（B-749）：C++26 header-only
  `include/libliui/ui/interaction.hpp` 的 `ui::InteractionContext` 提供 Id、
  指针 hover/press/release/click/drag、focus/focus-visible、Tab/Shift+Tab、
  Enter/Space 激活、默认/取消动作、模态/浮层焦点陷阱与 roving focus；
  不绘制、不测量、不布局、不拥有控件值、无全局状态、不依赖 World/LAP；
  调用方按帧 `begin_frame`/`interact`/`end_frame`，可选用；示例
  `examples/ui-interaction`，测试 `ui.interaction`；无新增 C 符号；
- B3 状态：应用/UI 是焦点、文本、选区与 Canvas 状态的写入者，World 只保存
  共享语义快照并路由动作；公开 UI 的通用事件分发首版已实现，全局焦点/遍历/
  浮层仍由应用/UI 持有（可选用 B-749 的 `InteractionContext` 托管交互法，
  World 仍只保存快照和路由动作）；首轮完整 ABI/API 兼容性审计与增量审计已通过。
  当时的 v0.1 ABI 冻结（B-465）已被作者于 2026-12-20 明确推翻并认定为错误
  决策，当前公共 ABI/API 为实验性；见
  [`PUBLIC-UI-CONTRACT.md`](PUBLIC-UI-CONTRACT.md) 与
  [`ABI-COMPATIBILITY-AUDIT.md`](history/ABI-COMPATIBILITY-AUDIT.md)；
- B2 状态：用户选择的应用级滚动锚定/深度视口局部重排已实现（B-466）；
  sRGB 工作空间下的 HDR/宽色域输出格式与编码已实现（B-467）；内置
  HDR/宽色域窗口的线性 BT.2020 工作空间和最终合成已实现（B-468）；
  非 sRGB Texture/Image 公共入口已实现（B-469）；实际交换链原始像素/
  名义亮度软件校验已实现（B-470）；默认 SDR 的线性工作空间已实现
  （B-471）；应用级重新栅格化策略已实现（B-472）；真实显示器亮度/色彩
  测量明确不做（B-585）；tone mapping 和 color-representation 扩展仍开放；
- 公开 UI 多行 TextEdit 控制器：`libliui_ui_text_edit_*` 与 C++26
  `ui::TextEdit`，管理文本、grapheme 选区、撤销/重做、IME preedit、按键
  文本回退和单行/多行插入；`apply_text_input` 合并一次 IME 批次的撤销；
  景的输入框与搜索框已迁移（搜索框为单行），输入框折行/caret/selection/
  position 改用 `ui::TextLayout`；滚动/键位/绘制样式仍在应用层；
- 公开 UI 多行文本离屏布局：`libliui_ui_text_layout_*` 与 C++26
  `ui::TextLayout`，借用主题、读取 `ui::TextEdit` 的文本/选区/IME preedit，
  提供 measure、caret、selection rects、position_at；支持 bidi 亲和并与
  核心文本布局共用字形/换行语义；不绘制、不保存滚动或焦点状态；无 UAX
  #14 断点的超长词按扩展字素边界回退折行（B-755），景会话输入框不会横向
  溢出；核心与公开 `TextLayout` 均有 4000 字节回归；
- 公开文本样式扩展（B-757）：`libliui_text_style`/C++ `core::TextStyle`
  支持 italic、run 级 family/weight、line_height、letter_spacing、
  decoration_color/decoration_thickness；斜体通过 Fontconfig 字面选择；
  line-height 与 letter-spacing 进入核心布局/度量/caret/hit/selection；
  UI document 与 Markdown 支持 italic；旧 struct_size 兼容；xun 的公开
  节点样式不接入这些字段（IMP-37/B-778 已决定，原因见 XUN 文档 limitations）；
- 公开 UI 文档构建便捷器：`ui::DocumentBuilder` 提供 `add`/`add_owned`/
  `make`/`clear` 和只读 paragraph/run 访问；按 `\n` 拆成单 run 块，供
  `DocumentDesc` 使用；纯 C++ 头文件工具，不新增 C ABI；景的文档构建已迁移；
- Markdown 解析与编辑辅助（B-758）：`ui::markdown` 改用 vendored md4c
  0.6.0（MIT，CommonMark 0.31.2 + GFM 表格/任务列表/删除线/自动链接），
  新增 C ABI `libliui_ui_markdown_render`/`code_blocks` 与公开
  `markdown.h`；DocumentRun 增加删除线；图片先 alt+链接回退，原始 HTML
  按字面文本；`ui::markdown_edit` 提供 Ctrl+B/I 光标/选区强调、列表/
  引用 Enter 续行（常见子集，不是完整 Markdown 编辑器）；
- RPC/无窗口远端 unixd（B-763）：确认 `--mode rpc` 默认主机启动路径已接入 unixd shell/fs；补充默认主机 fs_edit 测试并修正 JING 描述。
- Canvas P1（B-764）：Image Paint 增加 CanvasPattern 模式（隐式逻辑原点、
  不随当前变换、独立 `pattern_matrix`/repeat）；预乘 stop 插值与“无全局
  Paint/文字/混合状态”成为明确契约；CanvasAgency 增加所有者作用域关联既有
  draw* 并发布 `:draw` 子节点；异步 capture；路径掩码/capture 性能复测。
- Material v0（B-765，IMP-26）：公开验收增加 Material Paint + 额外纹理、
  自定义顶点 + UBO 镜像；`material.h` 文档化 v0 硬限制；离屏测试补非法
  SPIR-V、非线性 Layer、设备丢失边界。完整盘点和 Batch C/D 待决见
  [`MATERIAL.md`](MATERIAL.md)。
- Material C0/D0（B-766）：范围决定见
  [`MATERIAL-C-DECISIONS.md`](MATERIAL-C-DECISIONS.md)；内部
  `window_canvas_bench` 增加 Material filter/Paint/churn 基准，数据见
  [`PERFORMANCE.md`](PERFORMANCE.md)。没有新增 Material 功能或公共 ABI。
- ask_user_question 自由文本（B-762）：schema/用户问题回调增加 `allow_free_text`，答案增加可选 `text`；GUI 模态、Agency 节点、RPC/远程请求字段同步；旧 `selected`/`skipped` 形状保持兼容。
- 定时器持久化（B-761）：Agent 定时器按会话写入 SessionStore `session_timers:<session>`；GUI/RPC 启动与切换恢复、调度/取消/取走写回、过期项立即触发；RPC 主机循环支持定时等待与 `timer_fired`；`jing.agent`/`jing.timer_persist` 覆盖。
- 手动压缩入口（B-760）：`Agent::compact_now()` 与 GUI `/compact`、RPC `compact`、远端异步请求；自动开关关闭时也可手动压缩；回合中拒绝，本地专属 worker 与可见事件，历史持久化；
- 桌面 window/mapping 与 text 输入（B-767，IMP-27/28）：
  `source_types` 请求 window 时校验 stream `source_type`；解析并校验
  `mapping_id` 与 EIS region，新增
  `libliui_desktop_session_streams_json`；输入前检查 EIS ready/映射存活。
  非 ASCII 文本走 EIS text 事件（`TEXT`），`CLIPBOARD` 兼容值返回
  `UNSUPPORTED` 且不再调用 Klipper；Agent schema/提示同步。已知边界：
  window source 只隔离捕获，输入仍是 seat 级；portal 不暴露被选窗口 UUID，
  不做 KWin active-window 身份比对，不承诺窗口级输入隔离。
- 原生多模态范围（B-768）：IMP-29 DMA-BUF 与 IMP-38 桌面音频归入未来
  原生多模态方向，当前不承诺；能力报告继续保持 `dma_buf=false`、
  `audio=false`。
- 桌面 EIS CI 验收（B-769）：新增 mock portal + libeis fixture；
  `desktop.portal_eis` 自动验证 pointer/button/keyboard/UTF-8 text/touch
  注入。真实 KWin 半自动 smoke 仍为后期待办。
- 远端进程观测边界（B-770）：RemoteFileProvider 下 process_* 明确拒绝，
  不回传本机 `/proc`；fs_watch 错误增加轮询/远端 shell 替代提示。
- 景 PNG-only snapshot 与图像格式边界（B-771）：`LIBLIUI_BUILD_IMAGE=ON`
  时景链接 `libliui_image`，只支持 `format:"png"` render snapshot；未启用
  时明确 unsupported。IMP-31 的 JPEG/WebP/GIF 解码暂缓，等真实消费需求。
- 媒体流式解码与参考播放管线（B-772/IMP-32）：audio_decode 增加
  `libliui_media_audio_decode_stream_*` 与 C++ `AudioStream`（分块读取、
  seek、调用方 buffer）；`examples/media-pipeline` 把 stream、PipeWire
  output 与 player 接起来；参考 lyren 分层但不引入其编解码器/事件循环；
  文档见 [`MEDIA-PIPELINE.md`](MEDIA-PIPELINE.md)。
- 文件选择器后台扫描（B-773/IMP-33）：目录与目录树扫描由后台 worker
  执行；`libliui_ui_file_picker_poll` 返回 changed/scanning；draw 与事件入口
  应用完成结果；2000 文件大目录、过滤和目录切换回归；保留键盘/IME/选择
  语义，不接 XDG portal。
- 无头 Wayland/软件 Vulkan CI 子集（B-774/IMP-35）：新增
  `scripts/ci_headless_wayland.sh`，Weston headless + lavapipe 运行
  `core.input_wayland`、`core.canvas_wayland`、`ui.button_wayland`；CI
  容器实测 3/3 通过；SKIP 视为失败，真实 KWin/Portal 等仍手动验证。
- 静态 target 补齐（B-777/IMP-34）：公开 UI 源已全部进入
  `libliui_ui_static`；新增 `libliui_agency_static`、
  `libliui_agency_atspi_static`、`libliui_agency_host_static`、
  `libliui_ui_agency_static`、`libliui_canvas_agency_static`、
  `libliui_unix_static`、`libliui_desktop_static`、`libliui_tray_static`，
  并补齐 CMake config 的依赖发现/`*_static_FOUND`、静态 pkg-config 与安装
  consumer。`jing-static` 全量构建及安装 smoke 10/10 通过；`static` 安装
  smoke 6/6 通过。静态 UI 的 `Theme` 内部/公开同名 ODR 冲突用内部
  `abi_tag` 隔离修复。
- 巽为风边界口径（B-778/IMP-37）：决定不接入文本样式覆盖、grid 跨格、
  flex wrap/min-max、RTL/绝对定位、复杂 paint、交互状态机、扩展
  validate/why/where、World/AT-SPI 投影；`catalog().limitations` 扩为
  10 条，XUN 文档逐项写明原因与替代路径；`core.xun`/`core.xun_json` 通过。
- 托盘隐藏口径（B-779/IMP-39）：接受当前 xdg-shell 最小化 + 激活恢复；
  当前只声明/验证 KWin，其他 Wayland 合成器尚未评估；不实现合成器私有
  路径或窗口重建，任务栏条目是否移除由 KWin/桌面设置决定。
- AT-SPI 能力（B-780/IMP-40）：World 显式 actions 按顺序投影为 AT-SPI
  多动作并路由回 World；`libliui_ui_a11y` 新增显式 action 请求回调，
  保留旧角色推导单动作路径；World 节点新增 `text.rects` 与 C descriptor
  `text_rects`，AT-SPI Text 字符几何使用该矩形。`agency.atspi` 覆盖
  多动作和字符矩形，`ui.accessibility` 等回归通过；C 符号 754→755。
- Path 布尔/变形评估（B-781/IMP-41）：当前不实现。Canvas 仿射变换已覆盖
  Path 绘制/描边/裁剪，Path 已有曲线、常用形状、填充规则、bounds/contains
  和 Text outline；没有真实 union/intersect/difference/xor 或 morph 消费者，
  不新增公共 ABI，等待具体需求。
- World 并发评估（B-782/IMP-42）：当前保持“一个 World 一个所有者、同一
  server 的 Session 串行处理”的模型，不增加事务或 `expected_seq`；`seq`
  继续用于快照/事件/动作响应的顺序与过期判断，原子复合操作由宿主显式原子
  命令提供。多个 server/外部并发写仍不在当前保证内。
- 文本轮廓能力查询（B-759）：新增 C ABI
  `libliui_core_text_outline_supported` 与 C++ `Text::outline_supported`；
  查询与 `outline` 共用字形检查（face/颜色位图、加载、outline format、
  decompose），不构造 Path；现有 `outline` 的 `UNSUPPORTED` 与 Path 不变
  语义保持；含彩色/位图字形时文档建议回退到 `libliui_core_text_draw`；
- 公开 UI Button 子集：`libliui_ui_button_measure`/`draw` 与 C++26
  `measure_button`/`draw_button`，支持 primary/secondary/ghost、状态与图标；
- 公开 UI Toggle 子集：`libliui_ui_toggle_measure`/`draw` 与 C++26
  `measure_toggle`/`draw_toggle`，支持 on/off 与状态/焦点环；
- UI 快速元素一行式入口（无 C ABI 变化）：Button/Label/Card/Toggle/Checkbox/
  Badge/Avatar/Chip/Link/Progress 的 C++26 便捷 `draw_*` 重载；完整 `*Desc`
  仍作为复杂形态逃逸口；真实窗口测试与公开契约验收场景均覆盖；
- 公开 UI Slider 子集：`libliui_ui_slider_measure`/`draw` 与 C++26
  `measure_slider`/`draw_slider`，支持归一化值、accent/普通填充与状态；
- 公开 UI Chip 子集：`libliui_ui_chip_measure`/`draw` 与 C++26
  `measure_chip`/`draw_chip`，支持 label/lead/trail 图标、selected 与状态；
- 公开 UI Checkbox 子集：`libliui_ui_checkbox_measure`/`draw` 与 C++26
  `measure_checkbox`/`draw_checkbox`，支持 label、checked、check 图标与状态；
- 公开 UI TextField 子集：`libliui_ui_text_field_measure`/`draw` 与 C++26
  `measure_text_field`/`draw_text_field`，支持 value/placeholder/icon/shortcut/
  secret 与焦点/裁剪；
- 公开 UI Link 子集：`libliui_ui_link_measure`/`draw` 与 C++26
  `measure_link`/`draw_link`，支持 text role/color、hover 下划线与 focus；
- 公开 UI Tabs 子集：`libliui_ui_tabs_measure`/`draw` 与 C++26
  `measure_tabs`/`draw_tabs`，支持 label 数组、selected/hovered 与 focus；
- 公开 UI Segmented 子集：`libliui_ui_segmented_measure`/`draw` 与 C++26
  `measure_segmented`/`draw_segmented`，支持 equal/proportional 与选中滑块；
- 公开 UI Spinner/Skeleton 绘制：`libliui_ui_spinner_draw`/
  `libliui_ui_skeleton_draw`、UI Canvas 主题色 arc 与 C++26 封装；
- 公开 UI Menu 绘制：`libliui_ui_menu_measure`/`draw`，label/icon/flags、
  checked/danger/disabled/separator、hover/focused 行高亮；新增无状态
  `libliui_ui_menu_item_rect`/`item_at` 条目几何与命中，定位继续复用
  `libliui_ui_layout_place_floating`；
- 公开 UI Tooltip/Toast 绘制：提示气泡与通知卡片测量/绘制、图标/error 色；
- 公开 UI Dialog 绘制：标题、显式换行 detail、primary/ghost 按钮、阴影与
  clip；
- 公开 UI TextArea 绘制：显式换行多行文本、placeholder、状态、固定测量
  宽度与焦点环；
- 公开 UI Select 绘制：value/placeholder、hover/focus/disabled、chevron、
  焦点环与测量；
- 公开 UI Label 绘制：text role/theme color、左/中/右对齐、显式换行、测量
  与 clip；
- 公开 UI Scrollbar 绘制：垂直/水平、value/extent、hover/dragging/
  disabled、轨道与滑块几何；新增无状态
  `libliui_ui_scrollbar_layout`/`hit`/`drag_value` 几何、命中与拖动值换算，
  由调用方保存滚动状态；
- 公开 UI Progress 绘制：确定值进度、轨道/填充与 disabled；
- 公开 UI Badge 绘制：neutral/accent/danger tone、20px 高、居中 label、
  胶囊背景；
- 公开 UI Radio 绘制：圆形按钮、checked 内点、hover/pressed/focus/disabled
  与标签；
- 公开 UI Avatar 绘制：圆形头像、initials label、neutral/accent/danger
  tone、默认 32px；
- 公开 UI Banner 绘制：可选 title/message/icon、tone、显式换行与 360px
  宽卡片；
- 公开 UI Icon 绘制：name/size/theme color、默认 20px；
- 公开 UI IconButton 绘制：active/hover/pressed/focus/disabled、图标尺寸
  与 36px 默认按钮、焦点环；
- 公开 UI NumberInput 绘制：减/加按钮、格式化数值、单位后缀、边界禁用、
  hover/focus 与焦点环；
- 公开 UI Stepper 绘制：已完成/当前/未完成节点、数字/check、连接线与
  居中标签；
- 公开 UI ProgressRing 绘制：限定值环形进度、LINE 轨道、ACCENT/FAINT
  前景、默认 64px/4px；
- 公开 UI Rating 绘制：star-fill/star、value/maximum、ACCENT/TEXT_DIM/
  FAINT、hover/focus/disabled 与焦点环；
- 公开 UI ColorSwatch 绘制：sRGB 填充、selected/hovered/focused/disabled、
  圆角色块与焦点环；
- 公开 UI Card 绘制：title/message/footer/icon、显式换行、ELEVATED 内联
  卡片与测量；
- 公开 UI Timeline 绘制：time/title/body、active/disabled、连接线/圆点与
  标签测量；
- 公开 UI TreeView 绘制：depth 缩进、has-children/expanded chevron、
  label/detail/icon、selected/disabled、hover/focused 与 40px 行高；
- 公开 UI RangeSlider 绘制：low/high、min/max、区间高亮、双滑块、
  hover/focused/disabled 与焦点环；
- 公开 UI MenuButton 绘制：Button + 尾部 chevron、label/icon、
  primary/secondary/ghost、hover/pressed/focus/disabled；
- 公开 UI ColorPalette 绘制：sRGB 色块网格、columns、selected/hovered/
  focused、宽度/高度测量与焦点环；
- 公开 UI MenuBar 绘制：条目、selected/open、hovered/focused、disabled、
  SURFACE 顶栏与焦点环；
- 公开 UI SplitButton 绘制：主操作区/箭头区独立状态、主按钮 + 分隔线 +
  chevron、primary/secondary/ghost 与 focus/disabled；
- 公开 UI StatusBar 绘制：左右可选文本、SURFACE 条、底部分隔线与内容
  测量；
- 公开 UI AppBar 绘制：title/subtitle、leading/trailing icon、可设高度、
  底部边框与内容测量；
- 公开 UI SearchField 绘制：搜索图标、value/placeholder、清除图标、
  hover/focused/disabled 与焦点描边；
- 公开 UI 控件画廊示例：`examples/ui-gallery` 在同一 Wayland 窗口组合
  AppBar/MenuBar/Breadcrumb/Pagination/SearchField/NumberInput/RangeSlider/
  ColorPalette/ProgressRing/Rating/Card/Accordion/List/Table/TreeView/
  Timeline/ScrollArea/按钮/StatusBar；
- 奇门原生只读切片：`examples/qimen` 可选接入独立 `libqimen`，渲染真实
  九宫盘面、Document 详情、DocumentTable 四柱和 Splitter；见
  [`QIMEN-NATIVE-SLICE.md`](QIMEN-NATIVE-SLICE.md)；
- 公开 UI ScrollArea 绘制：内容回调、viewport 裁切、纵横 scrollbar、
  偏移钳制与嵌套使用；新增无状态 `libliui_ui_scroll_area_layout`，返回
  viewport、纵横滚动条轨道与钳制后的偏移范围；
- 公开 UI Image 绘制：公开 core 纹理、默认纹理尺寸、圆角与着色；
- 公开 UI CalendarGrid 绘制：7 列月网格、公历/农历双行标签、today/selected/
  disabled、周起始日、336×288 测量；
- 公开 UI PillarStrip 绘制：1..5 柱（年/月/日/时/刻）、标题与两字竖排，
  对应四柱/五柱显示；
- 公开 UI DateTimePicker 绘制：年-月-日 时:分 五段选择器、focus/disabled、
  372×40 测量；
- 公开 UI List 绘制：主文本/副文本/图标、selected/disabled、hover/focused、
  48px 行高、卡片测量与 clip；
- 公开 UI Table 绘制：表头/列宽/行主文本、hovered/focused/selected 行、
  32px 表头 + 36px 行高、列内 clip；
- 公开 UI Breadcrumb 绘制：labels/separator、当前项 accent、hovered 项；
- 公开 UI Pagination 绘制：前后翻页按钮、当前页/总页文本、边界禁用与
  hovered/focused 按钮；
- 公开 UI Accordion 绘制：折叠分组、展开/禁用、chevron、hover/focus、
  显式换行正文与内容测量；
- 公开 UI Popover 绘制：title/message/icon、显式换行、固定宽度测量、
  ELEVATED 浮层卡片；定位/箭头/关闭由调用方负责；
- 可选 `libliui_ui_calendar`：tyme4cpp 集成，公历/农历互转、42 格月历数据、
  独立农历月网格、四柱/五柱（含刻柱）、年上取月/日上取时/时上取刻候选表、
  日级黄历数据与 420px 黄历卡片、黄历 JSON/中文文本导出、日期范围关键字
  搜索，以及九宫八卦扩展计算钩子；预设
  `calendar`/`calendar-static`（需要 tyme）；
- 可选 `libliui_image`：PNG 解码/编码与预乘 RGBA8 像素访问，独立共享/静态
  target、C ABI/C++26 封装、`image.abi_*` 基线和来源/许可证登记；
- 可选 `libliui_net`：基于 libcurl 的 HTTP(S) 请求，支持同步响应和分块流式
  回调（`libliui_net_http_stream` / `perform_stream`）、状态码/响应头/响应体、
  `libliui_net_request.cancel` 传输取消回调（C++ `Request.cancelled`）、
  独立共享/静态 target、C ABI/C++26 封装与 `net.abi_*` 基线；
- 可选 `libliui_unix`：当前用户/主机/shell/cwd 环境探测、系统工具能力清单、
  原生 shell 执行、输出/退出码/超时结果、逐段输出与可取消流、PTY 命令执行
  与 pid/master-fd 回调，独立共享 target、C ABI/C++26 封装与
  `unix.abi_*` 基线；原生文件句柄 open/pread/pwrite/ftruncate/fstat/close/fsync
  与目录句柄 open/next/close C ABI/C++ 封装；远端 unixd 客户端文件/目录
  句柄 open/read/write/truncate/stat/sync/close 与目录 open/next/close
  C ABI/C++ `RemoteFile`/`RemoteDirectory` 封装；同时提供服务客户端 C ABI/C++ 封装；不依赖
  core/UI/Agent；声明式能力描述（LibreOffice/pandoc/ffmpeg/ripgrep/jq）按
  PATH 探测后进入环境提示词；不包含 PAM 密码协议；
  shell/PTY 等待路径在 `waitpid` 失败（如宿主忽略 SIGCHLD）时返回平台错误，
  不伪造退出码 0；
- 可选 `libliui_unixd`：本地 UDS 能力服务，逐行 JSON 协议、SO_PEERCRED
  同 uid 认证、环境探测、shell 执行与流式输出、超时/退出码/输出转发、
  按连接隔离的远端文件/目录句柄（单次 8 MiB、系统错误携带 errno）；systemd user
  unit、SSH/PAM 转发边界和验收见 [`UNIXD.md`](UNIXD.md)；
- unixd 并发连接上限（B-627）：默认最多 64 个活动客户端连接，
  `LIBLIUI_UNIXD_MAX_CLIENTS` 可覆盖（1–4096）；超限返回
  `too many unixd clients`，连接断开后立即释放槽位；
- unixd 并发会话上限（B-628）：`sessions` 表默认最多 256 项，
  `LIBLIUI_UNIXD_MAX_SESSIONS` 可覆盖（1–4096）；超限 `shell.start` 返回
  `too many unixd sessions`，owner 断开释放该连接创建的会话槽位；
- unixd 客户端线程回收（B-629）：连接线程纳入 `ClientThread` 列表并在
  主循环/退出时 join；退出时先 shutdown 活动客户端 fd 再 join，避免阻塞
  send；同步 `shell.run` 使用 `continue_fn` 在服务退出或 peer 断开时取消
  命令组；`read_line` 以 poll 检查 `shutting_down`；
- unixd 随机 job_id（B-638）：`shell.start` 的 `job_id` 改为
  `getrandom` 128-bit token（`session-` + 32 位 hex），删除可预测的
  `next_session_id`；碰撞时重试，随机源失败返回
  `cannot generate session id`；同 uid 共享语义保留但不再可枚举。
- unixd 服务端发送总超时（B-639）：`send_line` 使用单一 deadline +
  `poll(POLLOUT)` + `send(MSG_DONTWAIT)`，默认 5000ms，
  `LIBLIUI_UNIXD_SEND_TIMEOUT_MS` 可调 1–60000ms；慢客户端停止读取时
  连接线程超时退出，避免永久占用连接槽位。
- unix client 写超时（B-630）：`send_line` 使用 `client->timeout_ms`，
  以 `poll(POLLOUT)` + `send(MSG_DONTWAIT)` 限制大请求发送等待；发送阻塞
  与响应读取一样返回 `PLATFORM`/`ETIMEDOUT`；`test_unix_client` 以只回
  hello 后不读的假服务端覆盖 2 MiB 请求；
- UNIX fd/信号卫生（B-610）：listener/client/accepted socket 与 OAuth
  loopback 使用 `SOCK_CLOEXEC`；shell runner 关闭传入 stdin fd、清空子进程
  信号屏蔽并重置 `SIGPIPE` 默认；unixd 先探测 live socket 再决定是否清理
  stale；`unixd.protocol` 增加 fd 继承与二次启动检查；
- unixd PTY 细节（B-614）：master 创建即非阻塞、`ptsname_r`、PTY 子进程清空
  信号屏蔽；`shell.start` 的 `timeout_ms: 0` 统一使用默认超时，tty 路径不再
  立即超时；`unixd.protocol` 覆盖该回归；
- unixd session 输出上限（B-615）：每 session `shell.output` 队列最多 256
  个事件，满后终止并返回错误；PTY 最终 stdout 捕获上限 4 MiB；普通与 PTY
  持续输出均有协议回归；
- unixd 持久 PTY 等待失败（B-616）：`waitpid` 失败时会话以
  `shell wait failed` 结束；SIGCHLD ignored 的 daemon 回归覆盖该路径；
- 远端 shell.poll 错误传播（B-617）：景的远端 ShellRunner 在 finished
  结果携带 `error` 时返回工具错误，不再把缺失 result 当作 `exit_code=-1`；
- unixd session 连接生命周期（B-618）：owner 连接断开时停止并移除该
  session，防止孤儿命令；其他连接仍可控制活动 session；
- unixd 服务退出停止会话（B-619）：关闭 listener 后停止所有 session 并
  等待 worker 结束；SIGTERM 不会留下运行中的 shell 子进程；
- LAP 单客户端输入边界（B-620）：`serve_unix`/`serve_stdio` 对未终止输入
  和单行限制 1 MiB，超限返回 `INVALID_ARGUMENT`；
- unixd 已完成 session 保留上限（B-621）：默认 5 分钟 TTL，主循环清理
  无人 poll 的 finished session；`LIBLIUI_UNIXD_SESSION_TTL_MS` 覆盖；
- LAP 单客户端输出边界（B-622）：`serve_unix`/`serve_stdio` 响应超 4 MiB
  返回 `-32002` 并保持连接；
- lap 客户端边界（B-623）：请求超 1 MiB 发送前拒绝，响应行读取限制
  4 MiB，错误为明确 `LapError`；
- 本地 UDS EINTR 重试（B-624）：单客户端 Agency accept4 与各处本地 connect
  不再因普通信号打断而失败；
- Material 延迟释放（B-625）：公开 Material 句柄最后一次绘制后可销毁，
  uniform slot 按 GPU 完成序号释放；离屏瞬态 Material 回归通过；
- 可选 `libliui_jing`（景）：libliui 当前持续维护、可验证的真实应用段与落地
  窗口；原生窗口、愿望输入、OpenAI-compatible 模型
  请求、Agent Loop、shell 审批与真实 `libliui_unix` 执行；默认 Light 三栏界面、
  服务端窗口装饰、会话列表与 Agent 历史恢复、右侧实时 shell 流；shell
  任务支持 Agent 的 `shell_poll`/`shell_stop` 和用户停止按钮；文件操作
  通过 `fs_open`/`fs_read`/`fs_write`/`fs_truncate`/`fs_stat`/`fs_sync`/
  `fs_close`/`fs_list` 直接使用原生 fd/目录句柄；低频复杂操作继续复用
  shell 工具；Agent 可用 `tool_create`/`tool_update` 持久化并迭代
  manifest + bash 脚本工具，动态进入工具列表；可选
  `--agency` World 投影（愿望/状态/审批/会话/对话与系统消息节点、Tab 节点、
  滚动节点、`focus`/`set_text`/`set_text_selection`/`scroll` action、
  侧栏/设置/权限/模型/发送/停止按钮、会话列表、搜索结果、菜单项和设置页签，
  `input.inject` 原生输入、
  `wish.submit`/`approval.allow`/`approval.deny`/`session.new`/
  `session.list`/`session.open`/`permission.set`/`model.set` 命令）；首版在 `examples/jing`，测试
  `jing.agent`、`jing.sessions`、`jing.ui_smoke`、`jing.agency`、
  `jing.agency_remote`、`jing.scroll`、`jing.icon`、`jing.instance`、
  `jing.notify`、`jing.timer`、`jing.jobs_view`、`jing.fallback` 与
  `jing.parallel`、`jing.background_modal` 与 `jing.session_delete`，
  `jing.atspi` 通过真实 AT-SPI
  客户端覆盖设置/页签；
- 与工具壳式 Agent 的最大区别：景把系统能力原生链接进 Agent 进程，默认
  本地不额外起 Node/DSH 工具运行时或 HTTP 桥；shell/PTY 任务、原生文件
  句柄和流式输出在进程内保持。性能取向是减少重复启动、跨层往返和数据
  复制；没有统一 benchmark 时不以倍数承诺（`JING.md` §1.1、B-437）；
- shell 作业默认无总超时（`AgentSettings.shell_timeout_ms = 0`；
  `shell`/`shell_tty` 的 `timeout_ms` 参数可设墙钟上限，0 为不限时，Agent
  层把 0 映射为最大超时传给 `libliui_unix`/unixd）；回合结束时仍在运行的
  作业转为后台作业继续运行，`shell_jobs` 列出本会话作业，后续回合可继续
  `shell_poll`/`shell_stop`；后台作业完成发 `job_finished` 事件（系统栏
  “shell · 后台完成”，窗口不在前台时桌面通知）；`request_abort` 只停止
  当前回合的作业，`cancel()`/析构才全部停止；`jing.agent` 覆盖
  `timeout_ms`、后台作业跨回合收取、`shell_jobs` 与中止语义，并校验每个
  offered tool 都有顶层 `function.name`（`shell_jobs` 不得二次包装）；
- 本地 shell 作业支持 `shell_input`（stdin，`stdin: true`）和
  `shell_signal`（进程组 INT/TERM/KILL 等）；native ABI 新增
  `libliui_unix_shell_run_stream_io`；unixd 通过持久 session 支持 stdio
  与信号；PTY 命令执行新增 `libliui_unix_shell_run_pty`，开始回调给出 pid
  与可复制的 master fd；
- 原生 PTY：`shell_tty` 通过 `libliui::native::shell_run_pty` 使用
  `libliui_unix` 的 PTY ABI，子进程 `setsid`/`TIOCSCTTY`，合并
  stdout/stderr 并复用 shell job 的 poll/input/signal/stop；`shell_input eof`
  在 PTY 发送 Ctrl-D；测试 `unix.shell` 与 `jing.agent`；
- 远端 session PTY：unixd `shell.start` 的 `tty: true` 走服务端 POSIX PTY，
  景的 `--unix-socket` shell_tty 已接入；协议测试覆盖 PTY 输入、Ctrl-D 与
  输出；
- 资源 GPU 延迟销毁（B-611）：Gradient/Image/旧式 Texture/Layer 句柄销毁时
  通过 renderer 延迟到帧边界释放；离屏瞬态 Gradient 曾可复现
  `VK_ERROR_DEVICE_LOST`，现与瞬态 Image/Texture、真实窗口瞬态 Gradient
  回归一起通过；B-625 起 Material 也延迟释放；
- 文本图集 sheet 替换（B-640）：`Atlas::clear` 增长或清空满 sheet 时旧纹理
  延迟到 draw 末回收，新纹理使用不同 ID；已记录在本帧的 glyph prims 不再
  因图集清空而引用已释放/被复用的纹理；`ui.graphics` 覆盖增长与满 sheet
  两条路径。
- 文件事件：`fs_watch`/`fs_watch_poll`/`fs_watch_close`/`fs_watch_list`
  基于 Linux inotify，支持 recursive、事件队列缓冲与 overflow 标记；
  watch 跨回合（及目标续轮）保持打开，只在 `fs_watch_close` 或 Agent 析构
  时释放；测试 `jing.agent` 覆盖普通事件、递归、真实队列溢出与跨回合
  存活；
- 定时触发：`schedule_timer`（delay_ms 0..86400000 + prompt）、
  `cancel_timer`、`list_timers` 由 `AgentSettings.timer_tool` 开启（窗口
  应用启用，RPC 未启用）；Agent 保存一次性定时器并暴露
  `take_due_timer(now_ms)`/`next_timer_due_unix_ms()`，窗口主循环的
  timer pump 线程在到点时唤醒 UI，空闲且非目标续轮优先时自动开启新回合，
  消息前缀“【定时触发 timer-N】”；定时器只在内存中，重启丢失；
  `jing.agent` 覆盖工具与 API，`jing.timer` 在真实窗口里验证自动新回合；
- 自动快照：每轮 Agent 完成后根据 `detect_storage_capabilities` 结果调用
  `SessionStore::automatic_snapshot(7)`；仅 btrfs 子卷生效，保留最近 7 个
  只读快照，其他文件系统为空操作；btrfs 子卷通过
  `BTRFS_IOC_GET_SUBVOL_INFO` 探测；已在 `/mnt/data/jing-log` 实际验证
  创建成功；
- 进程观测：`process_list`/`process_inspect`/`process_tree` 读取本机
  `/proc`；shell running 结果带 pid；测试 `jing.agent`；
- UI 长会话窗口化：每个条目单独测量并缓存高度，滚动时只构建/绘制可见
  条目，流式追加只测量新条目；会话切换默认只加载最近 1000 条，历史仍在
  SQLite 中按需检索；UI PageUp 每次向前加载 500 条；
- 景的会话存储：SQLite WAL 事件表、FTS5 trigram 中文检索、检索范围过滤、
  Agent 历史恢复、旧 JSONL 一次性迁移，以及文件系统能力探测/btrfs 子卷
  快照接口；打开会话默认滚到最底部，流式期间用户滚动预览不会被实时
  条目重排拉回顶部；超过 16 KiB 的事件正文自动转为 `artifact_id + preview`
  （`process` 思考过程条目保持正文内联，窗口完整显示不截断）；
  Agent 模型上下文有 `context_byte_budget` 和 `context_window_tokens`；
  `session_settings.prompt_tokens` 保存上次 usage 的 prompt_tokens，供恢复/
  分支会话首轮预检；测试 `jing.sessions`、`jing.storage`；
- 景的会话检索：Agent 工具 `session_search`/`session_read`/`artifact_read`
  和 World 命令 `session.search`/`session.read`/`artifact.read`，复用同一
  SQLite FTS5/artifact 数据；`session_search`/`session.search` 支持
  `since`/`until` 时间窗（`-30m`/`now`/`YYYY-MM-DD HH:MM[:SS]`/Unix 秒或
  毫秒，`parse_session_time`），query 可省略——只给时间窗时按时间列出该窗口
  的事件（旧→新，`events_ts` 索引）；测试 `jing.agent`、`jing.agency`、
  `jing.sessions`；
- 景的会话搜索界面：左侧 FTS 搜索框、当前/全部范围切换、结果列表、Enter/
  点击结果打开会话，并按命中频道滚动到主聊天或控制流；`jing.search` World
  节点暴露查询和结果数量，
  `jing.agency` 通过输入注入查询与点击结果验收；
- 景的操作账本：`operations` 表通过 `call_id` 配对 UI/RPC 的
  tool_call/tool_result，记录 tool/command/args/workspace_root/cwd、起止
  时间、事件序号、boot_id 与 pid；Agent 工具 `operation_search` 可跨
  本地会话查询；`jing.agency`/`jing.rpc` 校验 shell 落库，`jing.agent`
  校验 operation_search 回调；尚未做独立操作回忆 UI；
- systemd journal：Agent 工具 `journal_query` 用 libsystemd `sd-journal`
  按需查询外部日志，支持时间/boot/unit/comm/pid/priority/消息过滤和
  默认 24 小时窗口和 2 秒软超时；查询不进 SQLite；`operation_context`
  的 RPC 路径在 store 锁外查询 journal；`jing.journal` 通过 systemd-cat
  写入并查询唯一消息；
- AI 备份/恢复工具：`backup_status`/`backup_search`/`backup_inspect`/
  `recovery_preview`/`recovery_apply`/`backup_run`/`backup_verify`/
  `backup_drill` 直接读取、检查、恢复或演练 Git/btrfs/状态备份；
  `job_poll`/`job_cancel` 管理异步任务，恢复前自动 pre-restore，恢复需要
  workspace-write；
  没有删除备份/快照的 Agent 工具；状态备份只能离线恢复；`jing.agent`
  和 `jing.backup_agent` 验收；
- 记忆/日志定位：日志、操作账本、备份、artifact、jobs 和 journal 引用
  是机器记忆，只服务于回顾、恢复和溯源；项目关注存储安全与可恢复性，
  不把隐私/信息泄露防护、全面脱敏、加密存储、沙箱或防篡改档案作为
  设计目标（`JING.md` §6.1、`history/DECISIONS.md` B-436）；
- 记忆闭环与索引：`memory_search` 统一检索 events/operations/backups
  （支持 `since`/`until` 时间窗，`memory_search_json` 透传到
  `search`/`search_operations`/`search_backups`，`search_backups` 新增
  created_at 窗参数；query 可为空但有时间窗时列三类），
  `operation_context` 聚合操作、邻近事件、显式备份链接和 journal 窗口；
  `operations_fts`（FTS5 trigram + 触发器）与短查询回退；备份记录
  `turn_anchor_seq`、`backup_links`（created/restored/pre_restore）、
  `verified_at`/`verification`；`backup_verify` 检查 Git/btrfs/状态备份；
  `jing.memory`、`jing.backup_agent` 验收；
- 备份治理与操作级恢复：backups 增加 origin/deleted_at/
  deletion_note；自动 btrfs 快照按时间桶保留（新 helper 的
  snapshot-prune），旧 helper 仍保留超过 cap 停止自动快照的降级路径；
  Git 首次才
  init、结束后 maintenance；状态备份 blobs 用上一份硬链接去重；
  Agent 写类操作前建 Git checkpoint 并链接 operation；受保护路径
  guard 阻断 shell/写路径触碰备份库/快照根/状态备份及 helper delete/
  prune；快照删除写 deleted_at；operations command/args 常见秘密脱敏；
  `jing.retention` 验收策略；
- 备份授权缓存：备份页签 `btrfs_helper_authorization_cache` 开关；helper
  新增 `serve`，通过 `pkexec systemd-run` 启动 1800 秒 TTL 的临时 root
  服务，uid 专属抽象 socket + SO_PEERCRED，请求经白名单 helper 子进程
  执行；缓存关闭/TTL 到期退出，不改 Polkit 规则；`jing.backup_helper`
  验证用户命名空间下的 ping/list/shutdown；用户已确认重新安装 helper
  并实测真实 systemd-run/Polkit 启动；
- 状态备份自动保留：`state_retention_enabled` 默认开；保留最新一份，
  最近 24h 全部保留，其余按 14d 每日/8w 每周/6m 每月时间桶清理；启动、Agent
  状态备份、UI 状态备份后的异步维护任务都触发；删除 `jing-state-*`
  目录后才标记 deleted_at；`jing.retention`/`jing.backup_agent` 覆盖；
- Git 历史保留：`git_history_retention_enabled` 默认开；活动裸仓按
  2000 提交/180 天轮换到 `<repo>.archives/<timestamp>/`，原提交哈希保留；
  旧归档只清理 auto/checkpoint-only 且非最新存活备份，manual/agent/
  pre_restore 保护整个归档；启动、Agent Git 备份和 UI Git 备份维护任务
  执行；`jing.backup_agent`/`jing.jobs` 覆盖；
- 热库容量与降级：`SessionStore::storage_stats` + Agent 只读
  `memory_status`；`memory_db_limit_bytes` 默认 1 GiB、
  `memory_blob_limit_bytes` 默认 512 MiB；超限时 artifact 写入拒绝并
  明确报错，大事件回退为带标记的 2 KiB 预览；`jing.session`/
  `jing.memory` 覆盖；
- 冷归档：`archive/jing-archive.sqlite3` + `archive/blobs/`；启动和每轮
  按 `memory_archive_days`（默认 90）迁移非当前会话，热库超过
  `memory_db_limit_bytes` 时按最旧优先继续迁移；迁移 events/operations/
  session_state/user_checkpoints；热冷联合检索、session_read/
  operation_by_id/read_artifact 回退，`switch_to` 解冻；迁移后
  checkpoint+VACUUM；`state_backup` 采用在线备份复制 archive 数据库；
  `jing.sessions`/`jing.state_backup`/`jing.memory` 覆盖；
- 远端归因研究：[`JING-RESEARCH.md`](history/JING-RESEARCH.md) §5 记录现状、外部
  约束和建议（machine-id+boot_id、远端 pid 传播、operator host 字段、
  journal fail-closed）；本轮只研究，不改运行时；
- 异步 job：jobs 表 + 默认 3 worker 与 git/btrfs/state 资源锁；
  backup_run/recovery_apply/backup_verify/backup_drill 返回 job_id，
  job_poll 查询阶段进度，job_cancel 取消排队或安全阶段停止；自动备份以
  turn_backup 关联本轮全部 operation；自动快照最小间隔；`jing.jobs` 验证
  Git/状态并发、取消和恢复取消；
- 旧备份与演练：backup_search（query/kind/before_id 分页，覆盖旧记录）；
  backup_drill 将 Git/btrfs/状态备份真实恢复到临时目录并核对后删除，
  Git archive/tar、rsync、SQLite quick_check；`jing.backup_agent`/
  `jing.jobs` 验收；
- DeepSeek 账号管理：左栏“设置”打开账号面板，系统浏览器走公开
  OAuth/PKCE 登录，token 保存为 0600 的 `deepseek-account.json`；模型请求
  优先使用 `x-dsh-auth-token`，否则回退 API key；
- 当前会话模型/思考强度：发送按钮左侧模型按钮支持
  `deepseek-flash`/`deepseek-v4-pro` 与 `none`/`low`/`high`/`max`，设置
  存入 `session_settings` 并随会话切换恢复；
- UI 栈性能排查（2026-12-20）：纯 LTR 文本跳过 `bidi::analyze_line`
  （新增 `bidi::has_bidi_content()` 快速扫描，`build_line` 与
  `Shaper::shape` 都只对含 RTL/控制符的文本调 FriBidi）；纯 LTR 分组走
  `Painter::shape` 的 Shaper 字形缓存而不是每次重排的 `shape_directed`；
  景 `EntryViewCache::update` 不再因 live 条目或追加条目而 reset 整个会话
  视图（改为从旧 live 槽位 `invalidate` 尾部）；`CMakePresets.json` 新增
  `jing-release`（`build-jing-release`，Release）preset；详见
  `docs/PERFORMANCE.md` 的“UI 栈自下而上的排查”；
- 多主机 + 连接复用/超时/重连（2026-12-20）：`app_settings.remote_hosts`
  （JSON 名单，`socket` + 可选 `ssh`/`remote_socket`）与 `remote_host_default`；
  `--unix-host NAME`（`local` 强制本机）；启动与 `host.select` 在 socket 不可
  达且配置了 ssh 时启动 `ssh -N -L socket:remote_socket target` 隧道（10 秒
  就绪等待、退出时结束子进程）；RPC 新增 `host.list`/`host.add`/
  `host.remove`/`host.default`/`host.select`（select 重建 Agent、更新
  `exec_host`/system prompt/`file_provider`/`ShellRunner`，运行中拒绝），
  `get_state` 返回 `host`/`exec_host_kind`；`libliui_unix_client` 新增
  `set_timeout_ms`/`reconnect`（C ABI + `ServiceClient`，ABI 快照更新），
  远端请求 15 秒超时（`errno=ETIMEDOUT` → `request timed out`）；远端
  ShellRunner 的 `shell.input`/`shell.signal` 共用惰性重连的控制连接；
  测试 `jing.remote_hosts`（端到端：本地→select 远端→select 本机→default
  启动生效→ssh 隧道失败报错→remove）、`unixd.protocol`（客户端超时/重连
  假服务器用例）、`unix.abi_symbols`/`unix.abi_headers`；
- unixd 多客户端同步（2026-12-20）：`unixd.multiclient` 覆盖跨连接
  input、已结束 session 的 input/signal 返回 `already finished`、陈旧
  job 号只返回错误不关闭连接、owner 断开后 session 停止移除且其它连接
  可用；修复 poll 发送失败重排事件且成功后才删 session、`find_session`
  失败不再拆整条连接、`shell.input` 的 EAGAIN 用 `poll(POLLOUT)` 等最多
  5 秒并完整写入、finished 后 input/signal 返回 INVALID_STATE；
- 远端操作归因 + RPC 远端接线（2026-12-20）：unixd `hello` 增加
  `host_id`/`host_id_source`/`hostname`/`boot_id` 与 `host.identity`
  能力；`operations`/`archived_operations` 增加 `exec_host_kind`（旧行
  `unknown`）/`exec_host_id`/`exec_hostname`/`exec_boot_id`（PRAGMA 迁移）；
  `begin_operation` 接收 `ExecHostInfo`（默认 local 自动补本机 machine-id
  /hostname/boot id），`operation_json`/`operation_search` 输出新字段；
  `operation_context`/`operation_journal_json` 对远端或 unknown 操作
  fail-closed（`journal.available=false` + reason）；远端 ShellRunner 通过
  `ShellControl.started` 回写 `shell.poll` 的远端 pid 到 job 与账本；
  `--mode rpc` 接入 `--unix-socket`（抽出的 `make_remote_shell_runner`
  共用、RPC 也取远端 environment），RPC 的 begin_operation 传
  `settings.exec_host`；测试 `jing.remote_attribution`（新增 RPC+unixd
  端到端）、`jing.rpc`（local 归因 + pid）、`jing.sessions`（列读写、
  archive/thaw 保留、旧表迁移）、`jing.memory`（journal fail-closed）、
  `unixd.protocol`（hello 身份字段）；
- 历史压缩 zstd + storage 探测缓存（2026-12-20）：
  `compress_history` 改用 `ZSTD_compress(level 3)`（magic `JZ2`），
  `decompress_history` 兼容 `JZ1`（zlib）与明文；688KB history 压缩
  38.7ms → ~1–2ms；回合结束 49.2ms → 30ms，prompt→accepted 29–31ms；
  `SessionStore::automatic_snapshot` 缓存 `snapshot_supported`（探测 ~5ms/
  回合，含 `btrfs subvolume show` 子进程）；详见 `docs/PERFORMANCE.md` 第六轮；
- snapshot 预序列化、World 预览截断、启动 git 合并、按需 VACUUM
  （2026-12-20）：`World::snapshot_cached()` 返回 const 引用、
  `World::snapshot_dump()` 缓存序列化文本；`Protocol::enable_raw_snapshot()`
  让 observe.snapshot 走 `raw_response_`（`take_raw_response()`/`allocate_text`），
  单次往返 93.9ms → 78.2ms；`jing.message.*` 超过 16KB 给头尾 7KB 预览 +
  entry id（snapshot 1.06MB → 0.98MB，最大节点 113KB → 20.6KB）；
  `inspect_repository()` 合并为一次 `git rev-list --timestamp HEAD`；
  `archive_idle_sessions()` 用 `vacuum_would_reclaim()`（freelist ≥25% 或
  ≥4MB）按需 VACUUM；详见 `docs/PERFORMANCE.md` 第五轮；
- FTS5 索引合并、流式帧合并、单 run 免复制、agency snapshot 缓存
  （2026-12-20）：`SessionStore::maybe_optimize_search_index()` 每新增 2000
  条事件做一次 `optimize`+VACUUM（`app_settings.fts_optimize_events` 标记），
  本机库 75.4MB → 64.0MB；`drain_events` 对纯 delta 批次且 live 未到刷新点
  时不请求帧（改由 `live_refresh_due_unix_ms_` 定时泵唤醒）；
  `parse_runs` 单 run 借用字节不复制；`World::snapshot` 按
  `(seq, time_ms, include_host_only)` 缓存；详见 `docs/PERFORMANCE.md`
  第四轮；
- 历史 JSON 压缩（2026-12-20）：`user_checkpoints.history` 与
  `session_state.history` 以 zlib 压缩 BLOB（magic `JZ1`）存储，读取兼容旧
  明文 JSON；首次打开做一次性迁移（`app_settings.history_compression=1`，
  迁移后 VACUUM）。本机库：29.3MB+2.1MB → 6.7MB+0.46MB，文件 98.8MB →
  72.2MB，迁移约 1.2s，之后启动不变（~0.4s `--mode rpc`）；
  `session_store_test` 覆盖往返/类型/legacy 迁移；详见
  `docs/PERFORMANCE.md` 第三轮；
- 文本布局缓存重写（2026-12-20）：`cached_layout` 从 16 条线性 LRU +
  每次复制整段文本作 key，改为 64 位哈希分桶 + 完整键比较（不复制文本）、
  1024 条全局 LRU；`EntryViewCache` 增加 live 快照代际（`live_entries_generation_`），
  `update()` 在代际未变时跳过每帧 ~100KB 的 live 复制与全文比较；
  流式回合主线程 CPU 3–4% → 2–4%，详见 `docs/PERFORMANCE.md` 第二轮排查；
- 景的流式回合文本层优化（2026-12-20）：live 思考/回答快照按 100ms /
  增长 4096 字节 / 缩小即刷新（`refresh_live_conversation_entries`，推迟时
  由 timer pump 唤醒）；`EntryViewCache` 按槽位记忆化文档
  （`CachedDocument`，签名校验、64 条 LRU）供 `measure_flow`/`position_flow`/
  绘制复用；`process` 条目超过 8000 字节或 80 行时折叠显示头尾各 24 行/3000
  字节；流式回合主线程 CPU 见 `docs/PERFORMANCE.md`（Release 22–41% → 3–4%）；
- 景的 shell 作业视图：右栏标题行“作业”按钮（运行中数量）+ 模态作业
  面板（id/状态/耗时/pid/tty/退出码/命令 + 每行“停止” + 关闭/Esc）；
  `Agent::shell_job_snapshot()`（含 started_unix_ms）与
  `Agent::request_stop_job()` 非阻塞停止；agency World 暴露 `jing.jobs`、
  `jing.jobs.panel`、`jing.jobs.row.<i>`、`jing.jobs.stop.<i>`、
  `jing.jobs.close`；`jing.agent` 覆盖快照/停止 API，`jing.jobs_view` 在真实
  窗口里用 agency socket 走完打开→停止→已结束→关闭；
- 景的 shell 资源边界与背压：每个作业的 pending stdout/stderr 受
  `shell_pending_limit_bytes`（默认 1 MiB，超 125% 裁剪保留最新字节）限制，
  running 结果与 `shell_jobs` 报告丢弃字节数；本地 shell 作业创建 cgroup v2
  子组并设置 `memory.max`（默认 4 GiB，`memory.swap.max=0`）与 `pids.max`
  （默认 512），迁移 shell 进程与已 fork 的同组子进程，结束时 `cgroup.kill`
  残留并 rmdir；`jing.agent` 覆盖洪水输出丢弃计数与 64 MiB 内存上限下
  `bytearray(300MiB)` 被 OOM 杀死（cgroup 不可用时打印 skip）；
- 当前会话权限模式：`可查看`/`工作区内修改`/`完全权限`；默认工作区是
  `$HOME/jing`（`app_settings.workspace_root`，`JING_WORKSPACE` 可覆盖，
  启动时创建并切换进程工作目录），读文件免审批，工作区内写入免审批，
  工作区外写入和普通 shell 仍需审批；`workspace_write` 下
  `shell_command_read_only()` 白名单的只读检查命令（ls/cat/rg/git status/
  find/sed -n 等，拒绝重定向、命令替换、sed -i、find -exec/-delete、
  git --output 等）免审批，`readonly_shell_auto_approve` 可关闭；完全权限
  不弹审批；模式随会话持久化；
- 设置面板：账号/工作区/主机/备份/恢复五个页签；原生目录选择器修改工作区与 Git
  备份目录，工作区切换现行更新 cwd/Agent/设置；“备份”页合并原备份/快照/
  状态三页为一页两列（左列 Git 备份 + 状态备份，右列 btrfs 快照），可开关
  自动 Git 备份、历史轮换、立即备份（外部裸仓、标准 git、无变化不提交，
  `backups` 记录引用），初始化工作区子卷、创建/自动快照、列表与确认删除
  （root helper + pkexec/Polkit/PAM 认证），以及状态备份与自动保留；
  “主机”页用 World 节点 `jing.settings.hosts.item.<index>` 列出本机与
  远端主机（index 0 = 本机，当前窗口的主机带 selected）；另有
  `jing.settings.hosts.remote_toggle`（允许远程连接，app_settings
  `remote_connections_enabled`，默认关：关闭时 `--remote-session`/
  `--unix-host` ssh 隧道/RPC `host.select` 与窗口打开远程主机都被拒绝）、
  `jing.settings.hosts.input`（text_field，`focus`/`set_text`）、
  `jing.settings.hosts.add`（后台 ssh 探测远端 hostname/runtime/uid 后写入
  `remote_hosts`，JING_REMOTE_SSH 可替换 ssh 程序）和
  `jing.settings.hosts.delete.<index>`（二次确认）；点击某主机用
  `spawn_host_window` 启动独立 `libliui_jing --remote-session NAME` 客户端
  窗口（与本地窗口同时运行，本地窗口保持本机，每主机实例锁
  `jing-host-<name>.lock`）。**远程会话（server/client，2026-12-20 用户
  纠偏）**：`--remote-session HOST` 经 `ssh -T HOST libliui_jing --mode rpc`
  连接目标主机上的会话服务（目标机持有 SessionStore/Agent/模型/工具），本机
  只是客户端：启动时拉 `session.list` 与当前会话条目到镜像库
  `<state>/remote/<HOST>/jing.sqlite3`（`SessionStore::import_session`），
  发送/停止/审批/新建/切换分别发 `prompt`/`abort`/`approval`/`session.new`/
  `session.open`，服务器事件（含 delta/tool_call/tool_result/turn_finished）
  注入同一条 Agent 事件处理路径；RPC 新增
  `session.entries {session_id?, after_seq?, limit?}`；
  `jing.remote_session` 与 `jing.host_windows` 覆盖；窗口模式无
  `--unix-host` 时始终本机（`remote_host_default` 只影响 RPC）。
  **多客户端会话锁（2026-12-20）**：`--serve` server 在
  `<state>/rpc-server.sock` 接受同 uid 连接，拿不到 rpc-server 锁的新
  `--serve` 进程自动中继接入成为 B/C…客户端；`RpcServerHub` 广播事件、
  按请求方回响应；A 的回合运行时会话归 A 独占——其它客户端的写命令回
  “客户端 A 正在工作中（会话已锁定）”错误并推 error 事件，`prompt` 进
  `queued_prompts` 排队，A 的 `turn_finished` 后按序运行并广播
  `queued_message`；审批只发持有锁的客户端；`get_state` 加 `client`/
  `lock_owner`/`queued`；客户端 `shutdown` 只离开自己，最后一个客户端
  走后才收尾（持锁客户端断开时其排队项移除、待处理审批按拒绝收尾）。
  **状态/会话流式同步**：server 在状态变化时向每个客户端推 `state`
  （`you/busy/lock_owner/queued/session_id/title/host`），在会话操作/
  回合结束等时推 `session`（会话列表 + current + title）；窗口客户端
  据此更新 `busy_`/状态文本、镜像会话列表并在空闲时跟随远端当前会话切换。
  `jing.rpc_clients`（RPC 级，断言 state/session 流与空闲 session.new
  同步）与 `jing.remote_clients`（两个 --remote-session 窗口，断言
  锁定状态、B 新建会话 A 跟随切换）覆盖。
  **健壮性加固（2026-12-20 第二轮）**：每客户端有界写队列（8 MiB/4096 条）
  + 独立 writer 线程（非阻塞 write + poll 30s 超时；delta 可丢，关键消息
  放不下/写超时判死），`jing.slow_client` 覆盖“不读客户端不阻塞 server”；
  持锁客户端断线/退出把会话锁转交给下一个活跃客户端并重发待处理审批，
  `jing.rpc_clients` 覆盖；协议上限：单行 4 MiB（超限断开该连接）、
  prompt 1 MiB、排队 32 条；远程窗口 `link_closed` 显示“远端会话连接已
  断开”+错误条目，`jing.remote_clients` 覆盖；`session` 推送在窗口 busy
  时记 pending 空闲后补切；客户端 inflight 文本去重（直接 prompt 也广播
  queued_message 同步所有窗口），`jing.remote_clients` 镜像库断言；
  `host.select`/`session.export` 后台线程（完成后 post 回主循环响应），
  主循环不卡；accept/reader/writer 线程可 join（reader 用 wake pipe 唤醒），
  `turn_owner_label` 加 mutex（worker 线程读），`shutdown` 不再跨线程
  shutdown/close fd（writer 独占关闭），客户端编号回收复用。文档注明
  0600 + SO_PEERCRED 同 uid 即全权。
  **第三轮加固（2026-12-20）**：窗口 `remote_link_closed_` 真正生效
  （`send_wish`/`cancel_current_turn`/`new_conversation`/`open_conversation`/
  `mirror_remote_entries` 拒绝，`send_remote_command` 失败标断开，断线后
  输入不改本地状态）；`RemoteSessionLink::send` 改 poll(POLLOUT, 5s) +
  ≤4096 分块写（不阻塞窗口主线程），写失败与 reader EOF 共用一次性
  `report_link_closed`；`shutdown` 排空用 1.5s 短超时（`write_timeout_ms`
  每连接可调，不再 join 卡主循环 30s）；`hub->events` 上限 4096 条；
  `session.entries` 后台线程化（post 回主循环回复）；`emit`/`enqueue_line`
  共享 `shared_ptr<const std::string>` 编码缓冲；锁 owner 用不可复用
  `generation` 身份（`RpcClientConn::generation`、`hub->next_generation`），
  `state` 新增 per-client `mine`；`dropped` 暴露到 `state`；排队加 per-client
  8 条配额（`kMaxQueuedPromptsPerClient`，回“该客户端排队已满”）；prompt
  去重改 `client_msg_id`（窗口 `remote_inflight_msg_ids_`/`remote_msg_seq_`，
  server `queued_message` 两条路径回带 id，`QueuedPrompt` 记录 id）。
  `jing.rpc_clients`/`jing.remote_clients` 已补相应断言。
  **无界面服务端（--headless，2026-12-20）**：`libliui_jing --mode rpc
  --serve --headless` 不创建 stdin/stdout 客户端 A、仅从 `rpc-server.sock`
  接客户端；没有客户端时继续等待（closed 分支 headless 不 break，且若回合
  还在跑就 `stop_worker()` + `running=false` + `set_owner(0,"")` 再等），
  客户端 `shutdown` 在 headless 下只移除自己（不退出守护进程）；`--headless`
  只能配 `--mode rpc --serve`（否则 rc 2），`--serve --headless` 拿不到
  `rpc-server` 锁时不走 relay 而是报错 rc 3；`--serve` 进程在创建任何线程
  之前 `pthread_sigmask` 屏蔽 SIGTERM/SIGINT，sigwait 线程置
  `terminate_requested` 并唤醒主循环，统一清理后退出 0（`systemctl stop`
  干净收尾，删 `rpc-server.sock`）；新增 `contrib/systemd/libliui-jing-rpc.service`
  用户单元（`libliui-jing` 包安装到 `/usr/lib/systemd/user/`，ExecStart 即
  `--mode rpc --serve --headless`）。新增测试 `jing.rpc_headless`。
  **第四轮（2026-12-20）**：`SessionStore::append` / `append_to` 在
  `BEGIN IMMEDIATE` 事务内 `SELECT COALESCE(MAX(seq),0)+1 FROM events WHERE
  session_id=?` 分配事件 seq（不再用内存 `next_entry_id_`；提交后同步
  `next_entry_id_ = entry.id+1`），同状态目录多写入者不再撞
  `UNIQUE(session_id, seq)`；`RemoteSessionLink::start` 拆出 `spawn(argv)`，
  新增 `start_local()`（跑 `/proc/self/exe --mode rpc --serve` 中继进本机
  `rpc-server.sock`）；main() 在普通本地窗口（无 `--remote-session`/
  `--unix-host`/ad-hoc/`--serve`，`mode != rpc`）检测
  `host_window_running(session_root(), "rpc-server")` 为真时置
  `local_daemon_client`，把 `remote_session_host` 设为“本机服务端”走远程
  会话窗口路径（`configure_remote_session(host, link, true)`，`App::
  remote_local_daemon_`：description `实现愿望的窗口 · 本机服务端`、主机页
  显示“本机服务端”不追加“远程会话”、镜像目录 `remote/local-daemon`），
  实例锁仍用 `jing.lock`（`lock_host` 空）；`contrib/systemd/
  libliui-jing-rpc.service` 加 `RestartPreventExitStatus=3`；
  `contrib/systemd/libliui-unixd.service` 去掉 `After=/PartOf=
  graphical-session.target`；文档补 `loginctl enable-linger`、升级后
  `daemon-reload` + `restart`、GUI 开着时用 `--mode rpc --serve`。新增测试
  `jing.shared_state`（daemon+本机 `--mode rpc` 交替写同会话，seq 连续）
  与 `jing.local_daemon_client`（同状态目录守护+普通窗口：description
  本机服务端、镜像 `remote/local-daemon`、wish 经守护完成、关窗后守护还在）。
  恢复页签支持
  只读差异比较、单文件/
  全部文件恢复、恢复前 Git/btrfs 安全备份、操作账本记录；离线恢复包导出
  （Git bundle / btrfs 目录副本 + 恢复脚本已验证）。用户已确认重新安装
  helper 并实测真实 Polkit 启动，也观察到 btrfs 手动快照记录；真实
  root/Polkit 删除和系统级自动恢复仍未在自动测试中覆盖；
- 选择性状态备份：备份页的状态备份区选择状态备份目录并立即备份；SQLite online
  backup API 复制 jing.sqlite3，只复制 blobs/、tools/，排除账号凭据、
  exports/、snapshots/ 与未知文件；写 README 并记 backups kind=state；
  `jing.state_backup` 和 `jing.recovery_ui` 验收；
- 景的三栏布局：无外圈卡片/栏间空隙，1px 细线隔开侧栏、会话和系统栏；
  栏宽随窗口与全屏缩放，会话列/输入卡分别限制为 880px/912px 并保持居中对齐；
- 景已移除“聊天/轨迹”Tab 和独立轨迹窗口：主聊天、目标条带与右侧控制流
  分别承载原轨迹内容；搜索命中按频道滚动定位；历史事件仍在 SQLite events，
  分支/归档/导出/备份不变；
- 景的会话目标与询问：`session_settings.goal` 持久化会话目标；
  `create_goal`/`get_goal`/`update_goal` 跨自动续轮工作，目标条带支持
  暂停/继续/清除；`ask_user_question` 弹出单项选择模态框（1–8 个选项、
  Esc/跳过），结果返回模型；用户停止回合会把 active 目标暂停；测试
  `jing.goal`、`jing.ask`；
- 输入框自由编辑：加高的多行输入框、自动换行和纵向滚动；Enter 发送、
  Shift+Enter 换行、方向键上下跨行、Home/End 行首行尾、Ctrl+Home/End 文档
  首尾、Shift 选择、Ctrl+方向键、Backspace/Delete、Ctrl+Backspace/Delete、
  Ctrl+Z/Y 与 Ctrl+Shift+Z 撤销/重做、Ctrl+A/C/V/X、鼠标点击/拖动/双击
  选词/三击选行，以及输入框右键菜单（撤销/重做/剪切/复制/粘贴/全选）；
  文本/选区/撤销/IME 状态由公共 `ui::TextEdit` 维护；
- 输入回退：英文/关闭输入法时直接使用按键文本；中文预编辑/提交到达时
  移除对应的按键回退文本，兼容两种文本输入来源；
- 搜索框与输入框共用公共 `ui::TextEdit` 的文本/选区/IME 状态；搜索框仍由
  景绘制单行显示和搜索光标，查询变化后刷新 FTS 结果；
- 输入法候选窗光标跟随：输入框按折行、纵向滚动和 preedit 光标计算
  `set_text_input` 光标矩形，并同步周围文本/光标/锚点；搜索框按自身光标
  位置发送；
- text-input-v3 version 2 P0/P1（B-756）：公共 `TextInputState` 追加
  content_hint/content_purpose/change_cause/available_actions/field_id，公共
  事件追加 preedit_cursor_end/action/action_serial/preedit_hints，新增
  language 回调与输入面板显示 API；核心发送 content type/available
  actions/cause，并在字段 id 切换时 disable+enable；Notepad/景已映射
  单行/多行/隐藏字段与稳定字段 id；景按 preedit 范围画下划线。P2 与实验性
  项未做，原因和手测清单见 `history/IME-RESEARCH.md` §9；用户手测（2026-12-22）
  基础回归、字段切换和 preedit 范围通过；content hint 未单独确认；
  change cause 与 language/action/输入面板只实现、KWin 环境下未测到，
  均不能记为已验证；
- 景的模型流式过程：Chat Completions SSE 增量累积 reasoning/content/tool_calls，
  Agent 发出 `model_started`/`reasoning_delta`/`assistant_delta`/`tool_call_delta`
  事件；聊天区把推理、工具步骤和正在生成的回答作为临时尾部条目直接流式
  显示，不再使用独立实时面板；用户手动上滚后暂停跟随，并在最终回答前把
  推理和工具过程保存为聊天的 `process` 条目（临时条目随后由持久条目替换）；
- 景的联网搜索：Agent 工具 `web_search(queries[])` 调用 DeepSeek Search API，
  复用账号 token 或 API key，合并去重最多 10 个来源并返回标题、URL、摘要、
  日期；支持 `JING_SEARCH_ENDPOINT` / `--search-endpoint` 覆盖；外部内容
  带不可信提示并持久化到工具结果和过程条目；
- 景的上下文与排队：解析流式响应的 usage，在底部显示 prompt token 与
  `context_window_tokens` 的占用；运行中提交的消息通过 Agent 队列在下一步
  注入同一轮历史，进入历史时才写会话/UI；`jing.agent` 覆盖排队注入；
- 景的轮次中断：Agent 区分永久关闭与可恢复的当前轮 abort；UI 停止按钮、
  World `wish.cancel` 与 RPC `abort` 共享取消路径，模型流经 `Request.cancelled`
  进度回调中止；发出 `turn_cancelled` 后仍可开始新回合，未消费的排队消息
  退回输入或 RPC abort 响应；`jing.agent`、`jing.agency` 与 `jing.rpc` 覆盖；
- 景的上下文压缩（B-735）：`usage.prompt_tokens` 达到 `context_window_tokens`
  的 80%（或超过字节预算）时把较早消息生成摘要系统条目，保留近期消息并继续
  同一轮 Agent 循环；`context_byte_budget` 默认 0 时从窗口推导并计入
  system prompt 与工具 schema 字节，字节/token 按 usage 校准（0.35 指数平滑，
  初始 3.0、钳制 1.5..12）；压缩目标为预算的 60%，摘要单次 payload 上限
  max(64 KiB, 预算/2)，超限分块 map-reduce；超限裁剪一次落到 75% 低水位并
  固定 `context_prefix_start_`，压缩时保留段中较旧的 tool 结果（最新 4 条之外）
  缩成 artifact 指针；上次 `prompt_tokens` 随会话保存，恢复/分支后首轮也能
  预检；摘要失败回退到原有裁剪；原始 SQLite 事件不删除，Agent 发出
  `compaction` 事件并在系统栏记录；
- 景的系统通知：`send_desktop_notification` 支持 urgency 与
  `desktop-entry` hint；窗口不活跃或最小化时，审批/询问（urgency=2）、
  回合完成、错误与后台命令完成发 `org.freedesktop.Notifications.Notify`；
  `JING_DESKTOP_NOTIFY=0|off|false|no` 关闭；`jing.notify` 用私有
  dbus-run-session + dbus-monitor 覆盖 `--autostart` 回合完成通知与静默开关；
- 景的单实例与桌面集成：启动时对 `<state>/jing.lock` 加 `flock`
  （`LOCK_EX|LOCK_NB`，锁 fd `O_CLOEXEC`），重复实例打印提示并以退出码 3
  结束，`--mode rpc` 同样受锁保护（`jing.instance` 覆盖）；CMake 安装
  `libliui_jing` 二进制、`libliui-jing.desktop` 到 applications；
  `scripts/install-jing-desktop.sh [--autostart]` 写用户桌面/自启动入口；
  `--autostart`/`--hidden` 启动后最小化到托盘且不弹通知；
- 景的模型请求重试：HTTP 408/409/425/429/5xx 与传输失败（超时等）按指数
  退避重试 `model_retry_limit`（默认 2）次、起始 `model_retry_backoff_ms`
  （默认 800ms）；发出 `model_retry` 事件并在系统栏记录“模型 · 重试”；
  400/401/403 不重试；`jing.agent` 覆盖；
- 景的会话分支：`sessions.parent_id`、`SessionStore::fork_current()`、
  `fork_from_entry()` 与 `user_checkpoints` 保存/恢复每条用户消息之前的
  Agent 历史；侧栏“分支”按钮、`session.fork`、`session.fork_from`、
  RPC 会话命令和消息右键菜单；完整分支保留检查点，历史分支只复制选定用户
  消息之前的事件并返回原消息作为输入；侧栏按父子关系缩进；
- 景的会话归档：侧栏按“当前会话/已归档”分组，右键菜单可归档/取消归档；
  `sessions.archived` 只改状态，不删除事件、Agent 历史、artifact 和 FTS；
  归档当前会话时自动切换到另一个未归档会话；
- 景的已归档会话删除：已归档会话右键菜单多出“删除”，点击弹出一次确认
  对话框（显示标题、分支数，说明备份与冷归档存档保持不动），确认后
  `SessionStore::delete_session_tree()` 删除会话树（该会话及 `parent_id`
  后代分支的 events/events_fts/session_state/user_checkpoints/
  session_settings/operations/sessions），冷归档表、backups/backup_links、
  jobs 与 artifacts 不动；`session_store_test` 覆盖树计算/拒绝当前会话/
  FTS 清理/分支与根部分删除，`jing.session_delete` 通过右键注入在真实窗口
  验证菜单项、取消与确认流程及数据库结果；
- 景的会话导出：`SessionStore::export_jsonl()` / `export_html()` 生成完整
  可见事件（还原 artifact）；侧栏“导出”按钮与 `session.export` 命令写入
  `$JING_STATE_DIR/exports/<id>.jsonl` 和 `.html`；
- 景的 JSONL/RPC：`libliui_jing --mode rpc`（`--rpc`）无 Wayland 运行，标准
  输入接收 prompt/approval/get_state/abort/session.*/shutdown，标准输出发出
  response、Agent event 与 approval_request；复用 Agent 循环、SessionStore、
  DeepSeek 凭据、压缩和审批，并持久化用户/助手/工具事件；
- 会话与系统滚动条可点击轨道跳转、拖动滑块，修正了纵向溢出时误显示横向滚动条；
  滚动条几何、命中与拖动值换算复用公开 Scrollbar 无状态辅助，景只保存滚动
  目标和拖动状态；
- 会话与系统文本选区：拖选正文、选区高亮，右键菜单“复制”复制选中片段；
  无选区时复制项禁用；
- 滚动体验：滚轮直接消费像素增量（不再乘 48 倍），会话/系统/侧栏用独立
  目标值和 16ms 滚动泵平滑滚动；按住中键拖动会话或控制流背景可上下平移，
  使用 grabbing 光标并同步动画目标；
- 可选 `libliui_icons`：基于已 vendored nanosvg 的 SVG 栅格化、预乘 RGBA8
  输出、独立共享/静态 target、C ABI/C++26 封装与 `icons.abi_*` 基线；
- 可选 `libliui_media_core`：单曲目元数据、播放状态机与 position/duration/
  seek，独立共享/静态 target、C ABI/C++26 封装与 `media.abi_*` 基线；
- 可选 `libliui_media_audio_decode`：libsndfile 文件解码为交错 float32 PCM，
  提供整文件与分块流式入口（seek、EOF、调用方 buffer 有界内存），独立
  共享/静态 target、C ABI/C++26 封装与 `media.audio_decode.abi_*` 基线；
- 可选 `libliui_media_player`：在 media_core 之上维护队列、当前索引、
  repeat/off/all/one 与 next/previous/finish 推进，独立共享/静态 target、
  C ABI/C++26 封装与 `media.player.abi_*` 基线；
- 可选 `libliui_media_local`：TagLib 扫描本地音频文件并回调 path/URI/
  title/artist/时长，独立共享/静态 target、C ABI/C++26 封装与
  `media.local.abi_*` 基线；
- 可选 `libliui_media_audio_output`：PipeWire 拉取回调式 float32 音频输出、
  start/stop/state，独立共享/静态 target、C ABI/C++26 封装与
  `media.audio_output.abi_*` 基线；
- 参考播放管线（IMP-32/B-772）：`libliui_media_pipeline_demo` 把流式解码、
  PipeWire 输出与 player 的 play/seek/stop/finish 接起来；只做本地可 seek
  文件，不含网络缓存/重采样/gapless/EQ；见 [`MEDIA-PIPELINE.md`](MEDIA-PIPELINE.md)；
- 可选 `libliui_media_ui`：NowPlaying 卡片（公开 UI Label/Progress/Canvas），
  独立共享/静态 target、C ABI/C++26 封装与 `media_ui.abi_*` 基线；
- 可选 `libliui_media_providers`：基于 media_local 的本地 provider
  查询（title/artist/path ASCII 大小写不敏感过滤），独立共享/静态 target、
  C ABI/C++26 封装与 `media.providers.abi_*` 基线；
- 可选 `libliui_media_net`：基于 libliui_net 的远端 provider JSON 查询
  （`tracks` 数组、URL 编码 `q` 参数、可选 headers、回调轨道），独立
  共享/静态 target、C ABI/C++26 封装与 `media.net.abi_*` 基线；
- 可选 `libliui_media_accounts`：内存账号注册表（id/provider/label/token、
  set/replace/remove/count/get/find、token 擦除），独立共享/静态 target、
  C ABI/C++26 封装与 `media.accounts.abi_*` 基线；不做 OAuth；
- 可选 `libliui_media_accounts_keyring`：基于 libsecret 默认集合保存/加载
  账号，token 作为 keyring secret；独立共享/静态 target、C ABI/C++26 封装
  与 `media.accounts_keyring.abi_*` 基线；
- 可选 `libliui_media_oauth`：OAuth 2.0 PKCE S256 verifier/challenge、
  authorization URL、授权码交换与 refresh token（经 libliui_net）；不做
  令牌存储；提供 127.0.0.1:0 loopback 回调监听、state 生成/常量时间比较与
  xdg-open 浏览器启动，以及完整授权码流程编排；token JSON 序列化/反序列化
  便于写入账号注册表/keyring；token 含 expires_at 与 refresh_due 判断；
  RFC 8414 authorization server metadata discovery；
- 可选 `libliui_media_oauth_accounts`：把 OAuth token JSON 绑定到账号注册表
  的 token 字段，按 id 取回，到期时刷新并写回账号；与 keyring 模块组合
  可持久化；
- 可选 `libliui_media_lyrics`：LRC 时间标签/元数据解析、多时间标签展开、
  offset 语义、按时间查找当前句；
- 可选 `libliui_media_playlist`：M3U/M3U8 解析与格式化，支持 EXTINF
  时长/标题、注释跳过、字符串往返与文件加载/保存；
- playlist/library 均可转换为 `libliui_media_core_track` 数组，直接供
  `libliui_media_player_set_queue` 使用；
- 可选 `libliui_media_cover`：经 TagLib 通用 PICTURE 属性提取首张内嵌封面
  字节/MIME/描述/图片类型；
- 可选 `libliui_media_library`：内存媒体库按 uri 增改删除/查找，
  标题/艺术家/专辑/uri 的 ASCII 大小写不敏感搜索；
- 可选 `libliui_media_metadata`：TagLib 读取标题/艺术家/专辑/流派/年份/
  音轨号与时长/码率/采样率/声道数；
- 公开 UI 的完整控件交互/无障碍语义（含 C ABI 封装）、真实触控等硬件手动
  验证仍列为后续工作；Windows
  仅保留评估，不承诺支持；
  历史长期清单见 [`history/LONG-TERM-GOALS-2026.md`](history/LONG-TERM-GOALS-2026.md)。

![libliui 阶段 1 Wayland 窗口](images/stage1-wayland-window.png)

上图是 KWin 虚拟 Wayland 会话中的实际窗口截图；深色面板为 Obsidian 色值，
浅色面板为 Paper 色值，中文由 HarfBuzz/FreeType/Fontconfig 渲染。

**内部 UI 预览（`libliui_ui_internal`，尚未暴露公开 ABI）**

![libliui_ui 内部预览](images/stage2-ui-preview.png)

上图在 KWin 虚拟 Wayland 会话中由内部 UI 栈绘制：两套内置主题、按钮、开关、
滑块、标签页、分段控件、文本框、文本域、通用图标、spinner 和骨架屏均已
正常渲染。程序退出码 0；该演示不使用公开 `libliui_ui` API。

**UI 基础（进行中）**

![1.5x HiDPI UI 预览](images/stage2-ui-hidpi-1.5x.png)

已加入原生 UI 基础：

- `layout::flow`：行/列、自动换行、padding/gap、min/max、grow/shrink、溢出
  标记、主轴 justify/space-between；布局结果按构造保证不重叠，另有
  `overlaps`/`find_overlap` 碰撞检测；
- `layout::grid`：按容器宽度自动决定列数的等宽网格、行高自适应/固定下限，
  以及交叉轴 start/center/end 对齐；
- 自适应面板演示：窄窗口（`--width 900`）下两套主题面板从并排自动变为上下
  两行，窗口高度 680→1262，布局仍不重叠；
- `layout::snap_to_pixel` 物理像素吸附，测试覆盖 1x/1.25x/1.5x/2x 且吸附后无
  重叠；
- `layout::with_min_hit_target` 最小命中目标辅助（默认 28 逻辑像素）；
  `with_hit_target` 标记交互项后由 `flow`/`grid` 自动强制；
- 浮层定位 `layout::place_floating`：优先下方/上方翻转、跨轴平移、视口 clamp
  与超大尺寸收缩；tooltip 和锚点式 popover 使用；
- 容器宽度分类 `layout::width_class`：compact/medium/expanded 断点，阈值
  可配置；预览据此选择堆叠或并排布局；
- 布局调试覆盖层 `Ui::debug_layout`（项/重叠/裁剪/溢出）与 flow/grid
  黄金布局快照测试；
- 滚动调试覆盖层 `Ui::debug_scroll`（可见区、当前/目标偏移、滚轮目标）；
- 1 物理像素 hairline：`Painter::hairline` 按横/竖方向保持单物理像素，
  菜单分隔线使用；
- 内容测量基础 `Ui::measure_text` / `measure_wrapped_text` / `measure_button`：
  文本宽度、行盒、换行尺寸和按钮尺寸；预览按钮宽度已由测量驱动；
- 按钮、芯片、图标按钮和文本域测量；文本域行高/padding 已使用主题 token；
- 交互控件测量补齐 toggle、slider、tabs、segmented、text_box，并提供各自
  默认高度；文本框测量覆盖图标、清空按钮、快捷键与 secret；
- `layout::flow_measured` / `grid_measured`：把内容测量回调接入行列布局与
  自适应网格；flow 在 grow/shrink 后按最终主轴尺寸二次测量交叉轴，
  grid 在行列分配后按最终 cell 宽度与行高二次测量；
- 基础焦点系统：`Ui::interact` 登记焦点项，Tab/Shift-Tab/方向键导航，
  Enter/Space 激活，指针聚焦与通用焦点环；文本控件保留自身焦点环；模态焦点
  关闭后恢复，完全裁剪项不进入焦点链，部分裁剪焦点环按控件 clip 裁剪；
  slider 支持键盘增减/Home/End；滚动区
  内焦点项（含嵌套滚动）自动逐层滚入视口；自定义绘制控件可查询
  `focus-visible`，焦点环样式使用 Theme token；聚焦项消失后焦点自动清理；
  tabs/segmented 使用单一 Tab 停靠点的 roving focus；base 层支持默认/取消
  按钮与焦点激活优先；
- 系统辅助功能：启动时读取 XDG portal 的 `reduced-motion`/`contrast`，
  并通过 `AppearanceWatcher` 订阅 SettingChanged 运行时热切换；映射到
  `Theme::motion=0` 或高对比度主题；内部预览已应用；
- 本地化基础：`i18n::Locale` 环境 locale 选择/BCP 47 归一与子标签回退，
  `i18n::Catalog` 载入 `[locale]` 消息目录，ICU MessageFormat 处理复数/
  文本/数字/日期，`format_number`/`format_date` 提供直接格式化；catalog
  可接入 `Ui::translate`；
- 多行文本块 `Ui::label_block`：按矩形宽高/最大行数限制可见行，末行溢出
  显示省略号，并返回可见行数与截断标志；
- popover 可启用焦点陷阱：`set_popover(..., focus_trap=true)` 后浮层内控件
  进入键盘焦点链，Tab 循环、Enter/Space 激活，关闭时恢复原焦点；
- 菜单、popover、模态关闭后均恢复打开前焦点与焦点可见性；
- 菜单支持递归子菜单：`MenuItem::children` 与多层焦点/滚动状态，Right/Enter
  打开子菜单、Left 返回父项，子菜单内独立导航与 typeahead，指针点击父子
  菜单项；指针悬停在可激活父项时自动打开子菜单，沿用同一焦点/滚动路径；
- 内部无障碍语义：可选的逐帧语义节点（按钮、标签、输入、开关、滑块、
  chip、link、tabs 与菜单项的角色、名称、值、焦点与状态），dialog/menu/
  tab list/segmented/scroll 带父子层级；内部 AT-SPI 投影基础
  （`libliui_ui_atspi`，预览用 `--atspi` 启用）已可注册、发布语义树及
  焦点/状态/子节点变化事件，并提供 Component 的矩形、坐标、命中与图层
  查询、PropertyChange（accessible-name/role/parent/value）与 Action 接口
  （DoAction 转为 Ui 激活请求）；滑块节点声明 Value 接口，CurrentValue
  写入经 value_fd 队列到 `Ui::request_value`；Description/HelpText 属性与
  accessible-description/help-text 事件已接入，按钮 tip 可作为描述、文本框
  shortcut 可作为帮助文本；Text 查询、光标/选区修改队列与
  ScrollSubstringTo/ToPoint 滚动队列均已接入；应用还导出 Cache 接口（GetItems、
  AddAccessible/RemoveAccessible、Ready，状态为两个 uint32 位掩码字），
  libatspi 客户端可枚举并遍历树；Text 字符/范围/点几何使用实际排版矩形；
  GetBoundedRanges 使用相同几何；隐藏/截断和 IME preedit 几何均已映射到
  真实排版；Orca 51.2 真实进程已验证 active window 识别与 flat-review
  SayAll 读取；
- 输入状态：Ui 从帧时间与位置派生左键双击；文本框双击选词路径随之可用；
- 多击状态：`Interaction.click_count` 1–4，文本框三击全选/选行、四击及以上
  选择逻辑段落；
- 公开指针事件追加 `click_count`/`double_click`，左键连续点击按时间/距离
  推导，最多 4 击；
- 拖拽阈值：按下后最大位移超过 6 逻辑像素产生 `dragged`，释放不再合成点击；
- UI 触控映射：`ui::TouchPointer` 将单指触摸映射为左键按下/拖动/释放，
  触摸取消不合成点击；第二指中止指针按压并进入双指滚动，全部抬起后恢复
  指针；预览已接入；
- UI 输入适配器：`ui::PointerInput` 与 `ui::TabletPointer` 把指针/数位板
  事件转换为 FrameInput；取消 release 不点击，数位板压力进入
  `FrameInput.pressure`；预览已接入鼠标和数位板回调；
- 数位板：绑定 `tablet-v2`，tool 按 frame 缓冲、pad/group/ring/strip/dial
  按各自 frame 缓冲；公开 C/C++ 回调携带 tool 压力和 pad 按钮/mode/
  ring/strip/dial 值；UI 笔输入映射已接入；
- 拖放接收：窗口注册 drag 回调后接受 `text/uri-list` 或文本类型，公开
  C/C++ 回调提供 enter/motion/leave/drop、坐标、serial、MIME 与原始
  payload；
- 拖放源：窗口 `start_drag` 使用当前指针按压 serial，公开 C/C++ 回调
  报告 drop_performed/finished/cancelled；
- 公开 UI 主题：light/dark、high_contrast、颜色与度量 token 的 C ABI 及
  C++26 `Theme` 封装；追加 wood/fire/earth/metal/water 五行文字色 token；
  `libliui_ui_public_demo` 在 Wayland 中展示主题/本地化；
- 公开 UI 布局：`flow`/`grid` 纯几何布局、宽度分类、浮层定位、像素吸附和
  重叠判定；C ABI/C++26 封装不依赖 GPU 或字体测量；
- 指针约束：绑定 `pointer-constraints-v1`/`relative-pointer-v1`，公开
  lock/confine 与状态回调、`RELATIVE_MOVE` 指针事件；真实 lock/confine
  的 KWin 虚拟会话端到端已验证（TESTING §25），物理设备/真实 compositor
  仍未端到端验证；
- 嵌套滚动：滚轮/触控板优先滚动最内层，边界处向父容器冒泡；
- 文本语义：grapheme cluster 边界接入 TextEdit（libunibreak，UAX #29），
  鼠标命中与选词扩展到完整 grapheme；Painter 换行使用 UAX #14（libunibreak）；
  线程局部单条 grapheme 缓存（小文本精确比较，大文本 128 位指纹 + 边界
  数量上限）；bidi 级别/run 分析使用系统 FriBidi（UAX #9）；
  显示 Shaper 按 bidi level 分段并视觉排序；文本框光标/点击命中/选区按
  bidi run 映射，run 边界按前后字符亲和定位，跨方向选区按视觉区间高亮；
  方向键在视觉 grapheme 序列上移动并携带亲和（Shift 可扩展选区），多行
  在视觉行边沿跨到相邻行视觉对边；复杂 shaping cluster 内的光标优先使用
  字体 ligature caret 数据，缺失或数量不符时按字形跨度比例插值；
- KWin 虚拟输出真实 `scale=1.5` 验证：compositor 发送
  `preferred_scale(180)`，1120×680 逻辑窗口得到 1680×1020 物理窗口，截图
  1800×1200，字体/图标清晰且无重叠。

详见 [`UI-FOUNDATION.md`](history/UI-FOUNDATION.md)。

![窄窗口自适应预览](images/stage2-ui-adaptive-narrow.png)

构建与测试：

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

可选静态核心（系统依赖仍动态链接；默认关闭）：

```sh
cmake --preset static
cmake --build --preset static
ctest --preset static
```

可选 PNG 图片模块（默认关闭；`image-static` 同时检验共享/静态归档）：

```sh
cmake --preset image
cmake --build --preset image
ctest --preset image

cmake --preset image-static
cmake --build --preset image-static
ctest --preset image-static
```

可选同步 HTTP 网络模块（默认关闭；`net-static` 同时检验共享/静态归档）：

```sh
cmake --preset net
cmake --build --preset net
ctest --preset net

cmake --preset net-static
cmake --build --preset net-static
ctest --preset net-static
```

可选 SVG 图标模块（默认关闭；`icons-static` 同时检验共享/静态归档）：

```sh
cmake --preset icons
cmake --build --preset icons
ctest --preset icons

cmake --preset icons-static
cmake --build --preset icons-static
ctest --preset icons-static
```

可选传统历法 UI 模块（默认关闭；需要可用的 tyme CMake 包，`tyme4cpp`
本机构建时需启用 PIC 以链接共享模块；`calendar-static` 同时检验共享/静态
归档）：

```sh
CMAKE_PREFIX_PATH=/path/to/tyme-install cmake --preset calendar
cmake --build --preset calendar
ctest --preset calendar

CMAKE_PREFIX_PATH=/path/to/tyme-install cmake --preset calendar-static
cmake --build --preset calendar-static
ctest --preset calendar-static
```

可选媒体模块（默认关闭；包含 media core、libsndfile 音频解码、media player、
TagLib 本地扫描、PipeWire 音频输出、media UI、本地 provider、远端 JSON
provider 搜索、内存账号注册表、libsecret keyring 与 OAuth 2.0 PKCE，
`media-static` 同时检验共享/静态归档）：

```sh
cmake --preset media
cmake --build --preset media
ctest --preset media

cmake --preset media-static
cmake --build --preset media-static
ctest --preset media-static
```

ASan + UBSan 回归（核心/公开 UI 与全部可选媒体模块）：

```sh
cmake --preset asan
cmake --build --preset asan
ctest --preset asan

cmake --preset media-asan
cmake --build --preset media-asan
ctest --preset media-asan
```

运行时缩放集成测试（KWin 虚拟输出 + 外部 `kscreen-doctor`，不注册进 CTest）：

```sh
tests/integration/runtime_scale.sh build 1.5
```

自动回归（10 个核心/可选/静态预设 + 文档链接）：

```sh
bash scripts/ci.sh
```

安装到临时前缀并构建外部 C/C++ 消费者：

```sh
bash scripts/install_smoke.sh
```

当前 CI 范围与限制见 [`docs/CI.md`](CI.md)。

多输出 DPI 测试（两个 KWin 虚拟输出，1.0x → 1.5x，脚本移动跨输出窗口）：

```sh
tests/integration/multi_output_dpi.sh build
```

图形回归测试（离屏 Vulkan 固定 UI 场景 + 分块签名基线；`ui.graphics` 无
Wayland 时在 CTest 中跳过）：

```sh
tests/integration/graphic_regression.sh build
# 有意改变渲染/场景时更新基线：
tests/integration/graphic_regression.sh build --update
```

安装后可链接 `libliui::core_static`；也可以用
`pkg-config --cflags --libs libliui_core_static`。静态归档只包含项目自身
代码，不包含 glibc/libsystemd/Vulkan loader 等系统库；C 调用方需要注意
C++ 运行时和链接器语言。完整边界、许可证判断和消费方式见
[`docs/STATIC-LINKING.md`](STATIC-LINKING.md)。

在现有 Wayland 会话中运行公开 API 演示：

```sh
./build/libliui_wayland_text_public_demo --quit-after-ms 5000
./build/libliui_wayland_text_cpp_demo --quit-after-ms 5000
./build/libliui_ui_public_demo --quit-after-ms 5000  # 公开 UI 主题/本地化 demo
./build-calendar/libliui_ui_calendar_demo --quit-after-ms 5000  # 黄历/四柱 demo（需 calendar 构建）
./build/libliui_ui_preview_demo --quit-after-ms 5000  # 内部 UI 栈预览
./build/libliui_ui_preview_demo --atspi --quit-after-ms 5000  # 同时注册 AT-SPI 语义树
```

`--atspi` 通过 session bus 启动 accessibility bus 并向 AT-SPI registry 注册；
没有可用 accessibility bus 时打印 `atspi unavailable` 并继续运行。当前只
发布可查询语义树、Component 信息、焦点/状态/子节点/属性变化事件和 Action
接口，以及滑块节点的 Value 接口（CurrentValue 写入队列到下帧）；Text 接口
提供只读查询、光标/选区修改与 ScrollSubstringTo/ToPoint 滚动队列；另导出
Cache GetItems/增量信号，供 libatspi 屏幕阅读器客户端批量同步树。

当前唯一验收环境是 Arch Linux rolling + Clang 23+ + C++26 + libstdc++ +
x86-64-v3 + libsystemd 262+。`dev` preset 已固定使用 Clang/Clang++ 与 Ninja；
CMake 会拒绝非 Linux、非 Clang、非 x86-64-v3、非 C++26/libstdc++ 或不满足
systemd 版本的配置。

## 景：记忆、备份与恢复的巩固状态（2026-12）

本节合并并取代了原 `JING-CONSOLIDATION.md`；旧清单归档于
[`history/JING-CONSOLIDATION-2026-12.md`](history/JING-CONSOLIDATION-2026-12.md)。
景的记忆、备份与恢复主线已经闭环：会话/事件/操作账本/FTS/artifact、
Git/btrfs/状态备份、离线恢复、journal 查询、Agent 记忆工具、异步 jobs、
Git 历史轮换、状态备份保留、热库容量背压与冷归档均有实现和测试。
细节以 [`JING.md`](JING.md) 与 [`JING-RESEARCH.md`](history/JING-RESEARCH.md) 为准。

文本布局性能（B-446）：`wrap_paragraph` 先收集换行候选，再用指数探测+
二分查找最长可容纳前缀；短段整段快速测量；长单样式段用一次整段 shaping
估算换行点，再用 `build_line` 精确校验每条及下一候选，失败回退精确搜索。
本机 494 事件会话实测：最大化相关缓存布局约 2.6s→0.36s（Debug）/约 0.2s
（Release），左键拖选时帧约 80ms→9ms；测试仍覆盖长单样式和长多样式换行。

增量布局（B-447）：`EntryViewCache` 在宽度变化时保留旧高度作为估算并标记
条目失效；每帧只同步测量当前可见前缀，其余条目由后台按 2ms/帧预算补测并
请求下一帧；`scroll_to_bottom` 和搜索跳转显式全量测量。包含视口、选区与
命中测试的前缀总是精确，后台完成前总高/滚动条仍沿用旧高度估算。本机 494 事件 Debug 会话：从顶部最大化首帧约
28ms（随后后台补 87 个对话与 383 个系统条目）；视口在对话较深位置时首帧
约 182ms，因为视口以上条目仍需同步测量。没有公共 ABI/API 变化。

当前仍需区分的边界与缺口：

- helper 的常驻授权缓存（1800 秒 TTL）协议测试覆盖 `ping`/`list`/`shutdown`；
  用户已确认重新安装 helper 并实测真实 Polkit 启动。真实 root
  delete/`snapshot-prune`/`prune` 的系统级路径仍不纳入自动回归；
- jobs 仍没有跨进程 claim/lease、进程树强杀和大结果体积上限；job result
  直接存入 SQLite，长期仍需观察；
- schema 迁移主要依赖列探测，没有 `user_version` 和统一原子迁移框架；
- checkpoint 的只读/写分类仍是启发式；backup guard 和日志/事件脱敏是
  best-effort，不能当沙箱、DLP 或隐私保证；
- 定时验证、失败告警、异地备份、加密、在线状态恢复和语义回忆明确不做或
  暂缓（B-440）；恢复演练仍由用户/Agent 显式触发；
- 冷归档目前是单归档 SQLite，不是月度分片；sessions 行保留热库，归档本身
  不自动删除；
- 按项目决定，不提供首次运行法律告知/同意入口，也不提供数据主体请求或
  全链路删除工具；具体边界与部署者义务见 [`JING.md`](JING.md) §6。

验证基线仍为全量测试（排除依赖外部 Wayland 主选区预置的
`core.primary_selection`）和文档链接检查；最后一次冷归档提交为
`245b566`，后续文档合并会继续更新本文与 [`JING-RESEARCH.md`](history/JING-RESEARCH.md)。

Canvas 当前处于功能推进阶段（A-33）：继续补齐绘图功能、性能与扩展能力。
公共 ABI/API 当前为实验性：采用 ABI 方法论（快照、验证、索引、差异），
不设冻结目标；0.1.0 不是兼容承诺。这里的相容性指人与 LLM 从公开材料出发的
公共契约相容性。旧的维护目标清单见实验性 [`MAINTENANCE.md`](MAINTENANCE.md)；
ABI 快照、ASan/UBSan 与 CI 默认预设矩阵仍保留为测试门禁
（`calendar`/`calendar-static` 需外部 tyme，默认不纳入）。
