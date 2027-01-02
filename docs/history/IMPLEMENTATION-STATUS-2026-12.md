> **归档说明（2027-01-02）**：本文是原《实现现状》按日期累积复核的快照存档（含 2026-12-25 功能盘点与各批次历史复核记录），其中多会话/SOVERSION 等表述已被后续批次超越。
> 归档后正文保留历史原貌（内部相对链接已按新位置重算）；当前实现现状见原位 [`IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)。

# 实现现状

本文记录当前代码基线的实现范围、构建与测试入口。设计依据见
[PRINCIPLES.md](../PRINCIPLES.md)，模块拓扑见
[ARCHITECTURE.md](../ARCHITECTURE.md)，Agent/Canvas 契约见
[AGENCY-PROTOCOL.md](../AGENCY-PROTOCOL.md) 与
[CANVAS-CONTRACT.md](../CANVAS-CONTRACT.md)。

## 当前基线快照（2027-01-02 核准）

> **体裁说明**：本文下方各节是按日期累积的模块复核记录（主要日期为 2026-12-25 前后及各批次落地时），
> 反映的是各自复核时点的事实（例如下文的 IMP-50..54 优先批次说明与「166/167 通过」是 2026-12-25 当轮结果，
> 现均已闭合或随测试扩充变化）。**查某模块当前精确行为请以对应 canonical 契约文档（`AGENCY-PROTOCOL.md`、
> `UNIXD.md`、`JING.md`、`JING-OBSERVABILITY.md` 等）和本节当前基线为准**。

- **AI First 定位与转换层**：libliui 是人与 LLM 共同协作世界里的原生 Agent First **转换层**——人提供愿望，
  Agent 实现并顺手使用；框架追求让 Agent「够直接」，不规定上层用法（见 [`PRINCIPLES.md`](../PRINCIPLES.md) §9）。
- **后端审计 R1~R12 十二批已全部完成并推送**（2027-01-01～2027-01-02），原始路线图与逐批验收实测数据已归档至
  [`history/JING-BACKEND-AUDIT.md`](JING-BACKEND-AUDIT.md)，压测与可观测性说明见
  [`JING-OBSERVABILITY.md`](https://github.com/wrz1911/jing/blob/main/docs/JING-OBSERVABILITY.md)。
- **版本基线**：CMake `project(VERSION 0.1.0)`；`SOVERSION=2` 的库为 `libliui_agency`（0.3 从 1 升 2），
  `SOVERSION=1` 的库为 `libliui_agency_host`、`libliui_net`、`libliui_unix`（其余公共库跟随 `PROJECT_VERSION_MAJOR`=0）。
- **协议与 Schema**：Agency / LAP 为 **`libliui-agency/0.3`**（真推送、内核背压、写租约 fencing 与 `wait_ms` 队列、
  `expected_seq`、`idempotency_key`、`act` 内嵌 `changes`/`semantic_changed`、`since_seq` 增量、结构化 `describe.methods`、标准动作 schema 预检与错误码细化（能力拒绝 `-32010`、生命周期 `-32011`、所有错误带 `retryable`/`hint`）；0.2/0.1 明确 `-32602` 拒绝）；`libliui-unixd` 为 **`libliui-unix/0.2`**
  （32 字节 `JUN2` 小端头 + JSON 控制 + 裸 payload，支持多路复用与断线续传，0.1 NDJSON 明确拒绝）。
  景主库 `session_schema_version=5`、冷归档库 `archive_schema_version=4`，版本不符直接删库重建，**无 `ALTER TABLE`
  补列、无旧 `sessions/*.jsonl` 自动导入迁移**；模型历史采用 `session_messages`（append-only）+ `history_snapshots`
  （ZSTD 基线快照）事件溯源重放，跨进程单写者由 `jing-writer.lock` 保证（后来者自动 RPC relay）。
- **多会话并发边界**：当前景 RPC 仍为单一主 `worker` 线程 + 全局 `running`/`owner_generation` 会话锁（后台回合
  用 detach/reattach 容器），RPC 审批存在进程级单槽状态；按 `session_id` 固定执行槽位（SessionRuntime）与按
  `approval_id` 分槽审批是已明确的演进方向，尚未全面实施（见 [`PRINCIPLES.md`](../PRINCIPLES.md) §10.3）。

## 功能盘点（2026-12-25 复核，历史快照）

本表区分“已经落地的能力”和“仍存在或可验证性不足的边界”，不把设计目标
当作已实现功能。逐模块明细和构建入口见后续章节。

本表按最新代码、测试与文档复核（2026-12-25）。2026-12-24 按作者
调整，待办优先转向底座基础能力：当前优先见
[`IMPROVEMENTS.md`](../IMPROVEMENTS.md) 的 IMP-50..54（UI 公开行为层、巽为风
收尾与对外接口、GFx 收尾、弹层窗口）；原 IMP-30/31/45/49 暂缓，IMP-48
并入 IMP-53。

| 功能面 | 已落地 | 当前边界或风险 |
|---|---|---|
| 原生核心与 Canvas | Wayland 窗口、xdg-popup/参数校验/关闭策略（B-806..818）、decoration-aware Window 测试（B-819）、输入/IME、Vulkan、字体与文本；颜色字形纹理回退（B-808）、Display P3 compositor applied（B-809）、Material 限制定案（B-810）、真实窗口帧/掩码 p95 基准（B-811）、Path/Paint/Layer/Image/Text/Material、路径裁剪、13 种合成模式、自定义 shader、离屏与设备丢失恢复 | 真正新几何的掩码仍同步生成；Path 布尔/变形和更多 Material 扩展按真实需求再开；颜色/位图字形没有矢量 outline |
| UI 与巽为风 | 即时模式 UI、参考控件、主题/主题文件、动画、焦点/交互法则、DocumentFlow、Markdown（inline code、结构化表格、可选扩展与真实图片，B-784..786）、文件选择器、公开控件行为、measured 布局、滚动状态机与控件无障碍生成（B-791..794）、巽为风布局/样式、itemized 交互与公共几何契约（B-795..820）、C ABI、World/AT-SPI、why/where 与 patch；`xun.hpp`/`xun_json.hpp` 为 header-only 求解器与 JSON 投影 | 不是 Qt/GTK 式保留控件树；巽为风不持有交互状态真源，值由宿主经公开 behavior reducer 驱动；真实 IME 的 action/cause、available actions 与 OSK 尚未完成端到端验证 |
| World / Agency / LAP | 稳定节点、快照、动作/命令、Grant、多客户端 Session、时间控制、输入注入、render/blob、UI/Canvas/AT-SPI 投影与 LAP 客户端 | IMP-44 已按多动作契约修正四项 Notepad 验收（B-783）；运行期授权 UI 尚未推广到全部参考应用 |
| UNIX、桌面与托盘 | 原生文件句柄、shell/PTY、进程、inotify、journal；portal/PipeWire 捕获、OCR、KWin 窗口、EIS 输入和 KWin 托盘 | 远端 `fs_watch` 使用持久化快照轮询，`process_*` 经 unixd 读取对应主机 `/proc`；真实 KWin/EIS 半自动 smoke 待补；托盘只声明/验证 KWin |
| 景 | 原生 Agent GUI/RPC、流式模型与工具过程、会话/FTS/分支比较与合并、目标/定时器/待办/长期记忆、操作账本、备份恢复、异步 jobs、远程 unixd、桌面控制、DeepSeek/Kimi 与 Kimi Batch；原生图片附件/artifact 输入（B-790，`DS-C1` 已扩展为按模型 `input_modalities` 默认自动开启、`tool` 截图图片直传、像素预算确定性缩放与量子 offload，并实测 `deepseek-flash` 两轮看图正确、`deepseek-v4-pro` 自动占位 200 通过；`DS-C2` Files API `file_id` 上传复用与本地索引隔离缓存已接入并实测官方上传/引用/删除闭环 200；`DS-C3` 文档解析 `document_parse` 工具与 RPC `file_path` 已落地并实测 PDF 两种 purpose 与自主工具问答通过；`DS-C4` 独立联网问答模式（服务端搜索/读链接与引用展示）已落地并真机实测，云端 OCR 经评估记录明确取舍不重复造入口）；DeepSeek 协议 P0/B 类增强（`reasoning_content` 回传、流空闲超时、`content_filter`/`length`/空响应治理、`Retry-After` 退避、中文错误与 401 防误删认证三档、`web_fetch`、`title.enabled` 原生标题、`latest_reminder` 模型能力守卫、凭据 origin 守卫与匿名 `user_id`、追踪 ID 与缓存命中率、`/models` 动态目录缓存与窗口/菜单驱动；模型历史持久化 `session_state.history_version` 版本 CAS 乐观锁与冲突合并；相邻白名单只读工具确定性并发执行且结果严格按 `tool_calls` 原顺序回写；模型候选/重试/退避与单次流式汇总收口到独立可单测的 `ModelRunner` 组件；RPC 命令/帧类型/事件常量与关键载荷编解码收敛到共享 `rpc_messages.hpp`；多客户端 RPC hub 与远程会话连接 `RemoteSessionLink` 已拆为独立 TU `app_rpc_server.cpp`/`app_remote_client.cpp`，基础 JSON/环境纯函数归入 `app_common.cpp`；模型回调凭据/Provider 装配与图片附件解析收口到 `app_model_bridge.cpp` 并经 `ModelRunner` 执行；远程主机/隧道/远端 shell 桥归入 `jing_app_state.cpp` 与 `app_remote_client.cpp`；布局矩形/文本格式化/条目渲染辅助层拆入 `app_ui_common.cpp`，主窗口拆为 `app_window.hpp` + `app_world_projection.cpp`/`app_panels.cpp`/`app_composer.cpp`/`app_window_core.cpp` 四个独立翻译单元，`main.cpp` 收敛至约 4,000 行；前端视图状态收口到 `app_view_state.hpp` 的 `JingUiViewState`，帧前 `prepare_frame_data` 统一刷新数据快照且 `compute_layout_snapshot` 同源供绘制/命中/World 取值；主题已切换为 `JingThemeManager` ThemeSet 青瓷双主题（清纸/墨渊青碧 accent）跟随系统亮暗、支持 `theme.ini` 覆盖，公共按钮扁平纯色并按类型区分 hover/press 叠加（修复主按钮 hover 浅底白字失读）；全部按钮接入 `reduce_behavior` 交互状态桥与 Tab 焦点环/Escape 关闭，模型菜单在回合运行中不再禁用，运行中主按钮可停止回合；左栏已组件化为 `SearchField`、应用层扁平双行分组列表（行步距 48 与命中/World bounds 同源，去托盘扁平自绘）、带 `plus` 图标主按钮新对话与 2×2 `ghost` 导航网格，三栏接入 `Splitter` 拖拽调宽并经 `app_settings` 持久化、窄窗临时 clamp 不覆盖偏好；底部 Composer 重做为圆角卡片 + 1～8 行自适应无框多行输入（发送后自动回落最小高度）+ 单行集成工具行（权限/模型中性 secondary `menu_button`、紧凑桌面控制按钮、固定规格发送/停止主按钮）；模型/权限/会话菜单统一改用 `ui::Menu`（`checked`/`separator`/`danger` 与 `measure_menu`/`place_floating` 定位）并支持方向键/Home/End/Enter/Space/Escape 键盘导航；消息流层级重做：用户消息独立圆角卡片、思考过程带统一卡片背景的折叠/展开卡片（支持 World invoke 切换与完成折叠策略持久化开关）、代码块圆角头部栏、底部精简复制/导出操作行；工具/shell 执行条目升级为带状态 Badge 与 chevron 的圆角卡片并用统一 `card_expanded_map` 管理展开，审批请求改为 Composer 上方无黑遮罩的会话内吸底操作卡片且保留全部 `jing.approval.*`/`approval.*` 兼容入口；右栏支持一键折叠/展开与默认按作业分组的终端卡片视图（含状态 Badge、实时尾行预览、停止按钮与 shell_input PTY 输入行），`ui::Segmented` 可切回原始实时流；删除会话/删除主机/恢复覆盖统一 `ui::Dialog` 确认框含焦点陷阱与焦点归还，右下角 Toast 队列、首字节 Spinner/Skeleton、上下文细进度条与图标按钮延时 Tooltip 已接入）；World 核心 `jing.*` 节点 bounds 已与屏幕绘制统一从 `compute_layout_snapshot` 布局快照读取并新增契约一致性测试通过（`FE-00`～`FE-12` 前端升级全部完成，已更新浅色/深色/窄窗折叠实拍截图并通过长会话滚动零全量重排验证）；已在目标机 `note` 用 `makepkg` 两包正常 Arch `pacman -U` 安装并实测工具执行、图片视觉、多轮回传与 Landlock 内核沙箱；前端全部完成后已用最终 `main`（`009f763`）重打双包在 `note` 更新安装并完成终验（后端 DeepSeek 工具/多轮视觉/Landlock 实测通过，且在 `note` 真实 Wayland 下新装 GUI 运行 `test_jing_contract.py` 全过并实拍验证） | 原生图片默认按模型能力开启（非 DeepSeek 的自定义 provider 可注入 `media_encoder`）；shell 免审批只读执行已接入 Linux Landlock 内核沙箱（ABI ≥ 3，限制文件系统写入类操作，可用 `JING_LANDLOCK_SANDBOX=0` 关闭回退字符串分类器）；沙箱不防读取/网络/`chmod` 元数据，日志脱敏和 backup guard 仍是 best-effort，不构成数据保密 DLP |
| 可选模块 | PNG image、HTTP(S) net、SVG icons、传统历法，以及媒体解码、播放、PipeWire 输出、本地库、provider、账号/OAuth、歌词/歌单/封面等 | image 当前有意 PNG-only；日历需要外部 tyme；DMA-BUF、桌面音频和原生多模态不在当前承诺内 |
| 工程与公共边界 | 实验性 C ABI + C++26 封装、ABI 快照/索引、共享/静态构建、安装 smoke、ASan/UBSan、CI、性能基准与 181 项 `jing` 测试 | 公共 ABI/API 不设冻结承诺；完整流程仍单列 `core.primary_selection` 的外部环境依赖，不能用历史通过记录替代本轮结果 |

### 本轮实测基线

初次 `cmake --workflow --preset verify-jing-release` 为 162/167 通过，暴露四项
Notepad AT-SPI/Agent 验收失败和既有 `core.primary_selection` 环境项失败。
经 AT-SPI 树与 LAP 对照定位后，B-783 修正了测试对多动作索引的旧假设：

- Release 与 Debug 的 `ui_agency.notepad_atspi`、`notepad_agent_protocol`、
  `notepad_agent_prompt`、`notepad_agent_persistence` 分别串行复跑，均 4/4 通过；
- 修复后的完整 `verify-jing-release` 为 **166/167 通过**，四项 Notepad 在完整
  套件中也通过；唯一失败仍是 `core.primary_selection` 的
  `read_external`/`copied`/`read_self`，它依赖外部 Wayland 主选区预置，不计为
  已通过；
- 其余核心/Canvas、Agency、UI preview、桌面、unixd、景、远程归因与
  `world.runtime_coverage` 均通过；另运行
  `ctest --preset jing-release -E '^core\\.primary_selection$' --output-on-failure -j1`，
  **166/166 通过，退出码 0**。IMP-12 后续批次完成后，包含新增
  `ui.document_image` 的工作流为 **167/168 通过**；加入图片输入闭环后，当时含
  `jing.image_input` 的完整工作流为 **168/169 通过**，仍只有同一外部环境项；
- IMP-47 已完成（B-789）：CMake 全面改用 `SQLite3::SQLite3`，弃用警告消失；
  `bench-local` 补齐 ZLIB/ZSTD 真实链接依赖，`jing-release` 安装与外部
  consumer smoke 通过。
- 2026-12-23 复核（无 Wayland 会话的本机会话）：`ctest --preset jing-release
  -j 4` 为 **116 通过、53 按机制 Skipped、0 失败**（退出码 0）；跳过项是依赖
  Wayland/合成器/显示会话的 GUI 测试。它不替代有会话时的 168/169 基线，
  也不能把按机制跳过的项目记为已验证。
- 2026-12-24 复核（B-791..B-804，本机无 Wayland 会话）：`ctest --preset
  jing-release -j 4` 共 **177 项：124 通过、53 按机制 Skipped、0 失败**
  （退出码 0）；`core.llm_api_index` 的索引已按 771 符号 / 247 头重新生成。
  跳过项仍是依赖 Wayland/合成器/显示会话的 GUI 测试，不得记为已验证。
- 2026-12-25 复核（B-805..B-811，本机无 Wayland 会话）：`ctest --preset
  jing-release -j 4` 共 **181 项：126 通过、55 按机制 Skipped、0 失败**
  （退出码 0）；`core.llm_api_index` 已按 774 符号 / 248 头重新生成。跳过项
  仍是无 Wayland/合成器/显示会话的 GUI 项（含 popup_wayland、color_wayland、
  window_state）；`docs/POPUP.md` 记录的真实 KWin 会话下 `core.window_state`
  `shadow_margin == 24` 失败属该测试对 CSD 的环境假设，本会话未复现。
- 2026-12-25 复核（B-812..B-819，本机无 Wayland 会话）：`ctest --preset
  jing-release -j 4` 仍为 **181 项：126 通过、55 按机制 Skipped、0 失败**
  （退出码 0）；IMP-55..62 全部完成，`core.llm_api_index` 保持 774 符号 /
  248 头。`popup_wayland`/`window_state` 的真实 KWin 验证由 B-818/B-819 记录，
  本会话无 Wayland 未复跑；`window_state` 已按 decoration 模式条件化断言。
  IMP-63 已由 B-820 完成（itemized 绑定禁止 `layout_exempt` 子项；公开几何
  契约补齐），本轮全量测试仍为 181 项：126 通过、55 Skipped、0 失败。

详细根因与防回归规则见 [`AGENCY-AT-MAPPING.md`](../AGENCY-AT-MAPPING.md) 和
[`history/IMPROVEMENTS-2026-12-22.md`](IMPROVEMENTS-2026-12-22.md) 的
IMP-44 完成记录。

## LLM 语言层与 LAP 本地入口

- `scripts/lap` 是 LAP 的本地客户端（Python stdlib，无第三方依赖，F2 起完成
  Agent First 重构）：单后台 reader 按响应 `id` 路由、推送进独立事件队列；
  stdout 恒为 JSON/JSONL，错误含完整 `error.data` 与非零退出码；默认注入临时
  `JING_STATE_DIR` 并支持 `--virtual-display`；`probe` 默认紧凑摘要（`--full`
  全量）；`call` 可调用任意 LAP 方法。它不是新协议；协议、Grant、World 语义
  仍归 `libliui_agency`。
- 首批入口文档：`llms.txt`、`docs/LLM-NATIVE.md`（原则与验收清单）、
  `docs/LLM-LEXICON.md`（规范词表）、`docs/LLM-RECIPES.md`（可执行 recipe
  索引）；LLM-NATIVE §1.1 明确“LAP/World/原则统一，美术风格/控件库/recipe
  表现自由”，控件与快速入口是 demo/reference。
- 公开 API 索引（B-634；2026-12-25 重新生成）：`docs/LLM-API-INDEX.md` 由 ABI 符号基线与公开头
  文件自动生成（32 个共享库、774 个 C 符号、248 个头文件），
  `core.llm_api_index` 检查漂移；它只提供 C ABI/头文件可发现性，不替代自然
  语言词表。
- 巽为风求解器（header-only，B-647 起；B-791..820 继续补齐交互与公共接口）：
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
  B-791..B-820 期间公开 UI 补上行为归约、measured flow/grid、滚动状态机与
  控件无障碍生成，巽为风补上 min/max、wrap、grid 跨格、文本样式覆盖、
  虚拟化 source index、itemized 控件的真实几何与 `EQUAL_WIDTH` 契约；
  新增交互绑定（`InteractionBinding`）、`xun_interaction.hpp`、C ABI 会话
  （`ui/xun.h`/`ui/xun.hpp`）、World/AT-SPI 投影（`xun_accessibility.hpp`）、
  why/where、`set_interaction` patch 与 `grid_span_invalid` 诊断。
  真实窗口示例 `libliui_xun_card_demo` 已验证；尚未
  实现 global role registry，以及高度 Hug 的 grid 行高 Fill。不改变
  现有 ABI/World/LAP。
- 已用 `core.lap_client` 对真实 `libliui_ui_preview_demo` 验证 LAP 握手、
  capability 检查、World snapshot、渲染帧和 PNG 捕获；`core.lap_recipe`
  验证 `libliui_llm_recipes_demo`，`core.lap_debug` 验证可选 debug sidecar。
- 持久入口：`scripts/lap run` 启动并保留应用/World（默认自带临时 `JING_STATE_DIR`；
  JSON PID 状态文件含 starttime/socket/log/state_dir/auto_state_dir；`lap stop`
  校验进程身份后停止应用与虚拟 KWin，默认清理自动临时 `JING_STATE_DIR`，
  `--cleanup-temp` 同时删 socket 临时目录，`--keep-state` 保留库）；
  `lap session` 在同一条 LAP 连接中执行 JSONL 步骤（支持 `capture` 新帧、
  `expect`/`expect_error`/`wait_for`/`save_as`/自动租约与 `$` 引用，`--app` 可
  直接拉起并自动停止，`--follow` 流式打印订阅事件），`lap call`/`capture`
  每次新建 Session 但操作同一 World，`lap stop` 收尾；`core.lap_persistent`、
  `core.lap_cli_headless`、`core.lap_cli_display` 覆盖。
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
  多客户端 `libliui_agency_server_*`（每客户端独立 Session、共享 World、Grant
  三层授权原语、`set_fd_listener` 宿主事件循环 fd 集成与 `server_poll` 驱动、
  LAP 0.2 推送/背压/租约）；server 支持 `authorize` 连接准入回调与
  `AUTHORIZE_AT_HELLO` 握手挂起人工审批（`next_authorization`/`decide_authorization`）；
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
  覆盖 poll/serve。Notepad 以 `--agency SOCKET` 和设置面板三档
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
  [AGENT-ACCEPTANCE.md](../AGENT-ACCEPTANCE.md)；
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
  [`MATERIAL.md`](../MATERIAL.md)）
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
| 许可证 | MIT，见 [`LICENSE`](../../LICENSE) |

> 逐项实现明细（原“当前实现（0.1.0）”章节，含各模块/功能/B 记录）已归档到
> [`history/IMPLEMENTATION-DETAIL-2026.md`](IMPLEMENTATION-DETAIL-2026.md)。
> 本页保留当前摘要、入口与仍需区分的边界。

## 景：记忆、备份与恢复的巩固状态（2026-12）

本节合并并取代了原 `JING-CONSOLIDATION.md`；旧清单归档于
[`history/JING-CONSOLIDATION-2026-12.md`](JING-CONSOLIDATION-2026-12.md)。
景的记忆、备份与恢复主线已经闭环：会话/事件/操作账本/FTS/artifact、
Git/btrfs/状态备份、离线恢复、journal 查询、Agent 记忆工具、异步 jobs、
Git 历史轮换、状态备份保留、热库容量背压与冷归档均有实现和测试。
细节以 [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) 与 [`JING-RESEARCH.md`](JING-RESEARCH.md) 为准。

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
- jobs 已支持跨进程原子 claim、lease 续租、空闲 worker 领取数据库中的 queued
  job 与 `job_retry`；外部进程支持超时和进程组回收。结果超过 8 MiB 仍拒绝
  持久化，而不是写入 SQLite；恢复执行不绕过审批与既有安全边界；
- 会话数据库主库 `PRAGMA user_version` 由 `session_schema_version`（当前 5）管理，冷归档库独立
  `archive_schema_version`（当前 4）管理；任一版本不符直接删除对应旧库（含关联 blobs）重建，
  **不再保留列探测 `ALTER TABLE` 补列逻辑，也不再自动导入旧 `sessions/*.jsonl`**（零兼容铁律）；
- checkpoint 的只读/写分类仍是启发式；backup guard 和日志/事件脱敏是
  best-effort，不能当沙箱、DLP 或隐私保证；
- 定时验证、失败告警、异地备份、加密、在线状态恢复和语义回忆明确不做或
  暂缓（B-440）；恢复演练仍由用户/Agent 显式触发；
- 冷归档目前是单归档 SQLite，不是月度分片；`archive_retention_days` 默认
  365 天，归档维护会删除超期会话及其冷库数据，设为 0 可关闭自动清理；
- 按项目决定，不提供首次运行法律告知/同意入口，也不提供数据主体请求或
  全链路删除工具；具体边界与部署者义务见 [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) §6。

验证基线仍为全量测试（排除依赖外部 Wayland 主选区预置的
`core.primary_selection`）和文档链接检查。2026-12-23 的实测结果及 IMP-44
修复记录见本文开头“功能盘点”与
[`history/IMPROVEMENTS-2026-12-22.md`](IMPROVEMENTS-2026-12-22.md)；
后续修改必须重新运行相关测试，不能沿用历史通过记录。

Canvas 既定功能路线（P0–P4）已完成，后续按真实需求驱动补齐与优化。
公共 ABI/API 当前为实验性：采用 ABI 方法论（快照、验证、索引、差异），
不设冻结目标；0.1.0 不是兼容承诺。这里的相容性指人与 LLM 从公开材料出发的
公共契约相容性。旧维护目标清单已归档为历史记录（[`history/MAINTENANCE.md`](MAINTENANCE.md)）；
ABI 快照、ASan/UBSan 与 CI 默认预设矩阵仍保留为测试门禁
（`calendar`/`calendar-static` 需外部 tyme，默认不纳入）。
