# 实现现状

本文记录**当前代码基线**的实现范围、版本/协议/Schema 基线与增量验证入口。
精确行为契约以各 canonical 文档（[`PRINCIPLES.md`](PRINCIPLES.md)、[`AGENCY-PROTOCOL.md`](AGENCY-PROTOCOL.md)、
[`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)、[`UNIXD.md`](UNIXD.md)、[`ABI-POLICY.md`](ABI-POLICY.md)）与根目录 [`AGENTS.md`](../AGENTS.md) 为准。

> **历史快照已归档**：按日期累积的旧版《实现现状》（含 2026-12-25 功能盘点与各批次 B 编号历史复核记录）
> 已原貌归档至 [`history/IMPLEMENTATION-STATUS-2026-12.md`](history/IMPLEMENTATION-STATUS-2026-12.md)，
> 其中的多会话、SOVERSION 等表述已被后续批次超越，不作为当前契约来源。

## 1. 当前版本、协议与存储基线

| 项目 | 当前值与约束 |
|---|---|
| CMake 项目版本 | `project(libliui VERSION 0.1.0)`（严禁改 major；破坏性 C ABI 只升对应库自身 `SOVERSION`） |
| 公共库 SOVERSION | `libliui_agency` 为 **`SOVERSION=3`**（L1+L2 从 1→2，P3-G 加 `pending_auth_timeout_ms` 从 2→3）；`SOVERSION=1`：`libliui_agency_host`、`libliui_net`、`libliui_unix`；其余公共库跟随 `PROJECT_VERSION_MAJOR=0` |
| Agency / LAP 线协议 | **`libliui-agency/0.3`**（`session.hello` 强校验，0.2/0.1 回 `-32602`）：真推送、背压与游标、写租约（`lease_token`/`lease_epoch` + `stale_lease` fencing + `expected_seq` + `wait_ms` 队列）、`idempotency_key`、`act`/`command` 内嵌 `changes`/`semantic_changed`、`since_seq`/`diff`、`describe` 结构化方法与标准参数 schema 预检、能力位 `-32010`、错误带 `retryable`/`hint` |
| 景 RPC 线协议 | **`libliui-jing-rpc/2`**（R1 从 `/1` 升级并拒绝旧 `/1`）：`hello` 强校验；每连接独立 `viewing_sid`，省略 `session_id` 默认回退本连接视图；`session.open`/`session.new` 可选 `target`（默认 `self` 不劫持共享视图，`host_ui` 切共享视图并广播）；显式源 fork、会话级 `workspace_root` 与超时参数 |
| unixd 协议 | **`libliui-unix/0.2`**（32 字节 `JUN2` 小端帧头 + JSON 控制 + 裸 payload，多路复用与断线续传，0.1 NDJSON 拒绝） |
| 景存储 Schema | 主库 `session_schema_version = 5`（`PRAGMA user_version=5`），冷归档库 `archive_schema_version = 4`；版本不符直接删库重建，**严禁 `ALTER TABLE` 补列与旧 JSONL 迁移** |
| 模型历史与并发写 | R9 事件溯源：`session_messages` append-only + `history_snapshots`（ZSTD 基线快照）+ `is_barrier` 屏障，重建经 `read_history_from_messages` 并修复 `tool_calls` 配对；跨进程单写者 `jing-writer.lock`（后来者自动 RPC relay 接入 owner） |

## 2. 多会话「地天泰」已落地机制与真实剩余边界

以下能力**均已落地并有定点测试**（历史批次实测记录见 [`history/AI-FIRST-ALIGNMENT-2027-01-02.md`](history/AI-FIRST-ALIGNMENT-2027-01-02.md) 与 [`history/JING-BACKEND-AUDIT.md`](history/JING-BACKEND-AUDIT.md)）：

- **固定执行槽位（M1/M4）**：每会话由 `SessionRuntime` 终身固定 `session_id`、独占 `Agent`、`SessionInbox` 与工作循环线程；RPC 按 `session_id` 真并行路由；默认最大并行回合数 8（`JING_MAX_PARALLEL_SESSIONS` 1~32），超上限在有界收件箱排队并如实回排位；空闲 30 分钟（`JING_SESSION_IDLE_TTL_MS`）且无 pending/后台 job 时落盘回收内存、后续透明恢复。**GUI 已物理删除 detach/reattach 与 `App::worker_`**。
- **编译期窄接口与显式 sid（M1/R1）**：`SessionExecutionStore` 纯显式 sid 门面供执行路径使用；台账拒绝空 sid 写入并 WARN；R1 新增纯显式 `fork_session_at`/`create_new_for`（`switch_view=false` 不碰 `current_id_`），修复了 `settings.set` 指定 sid 却写全局视图的串写 bug。
- **每会话唯一收件箱（M3 + §4.1/§4.2）**：人输入、RPC `prompt`、LAP `wish.submit`、定时器统一进 `SessionInbox`（旧 RPC `queued_prompts` 与 Agent `queued_messages_` 已物理删除）；服务端 `client_msg_id` LRU+TTL 幂等。人回合中插话默认 `SteerNextStep`、定时器/外部消息默认 `NextTurn`，可用 `intent` 显式覆盖；定时器归属会话起回合（`timer_auto_run=false` 可关），后台 job 完成默认只备好摘要、不自动起模型（`auto_resume_on_job_done` 默认 `false`）。
- **审批与提问按 id 分槽（M2/P3-G）**：按 `request_id` 分槽挂起与唤醒、TTL 超时泄压、`answered_by` 与全链路 `actor` 留痕；`allow_turn`/`remember` 返回放权覆盖范围。审批卡默认对 LAP 开放（`HOST_ONLY` 默认 `false`，宿主可自行开启「仅人和 AT 可审批」）。
- **每连接视图隔离（R1）**：RPC 连接持有独立 `viewing_sid`（`hello` 初始化，`session.open` 默认 `target:"self"` 只改本连接视图，不广播也不改宿主 `current_id_`）；读接口在主线程固定目标 sid 后再进后台线程，消除跨连接 TOCTOU。
- **会话级工作目录与乐观写末检（R1）**：`workspace_root` 按 `app_settings` KV `workspace_root:<sid>` 存取；本地 shell 子进程显式 `cd` 到会话工作区执行；`fs_write`/`fs_edit` 支持 `expected_hash`/`expected_mtime_ns` 乐观末检，冲突返回结构化 `file_changed_since_read` 不盲写覆盖。
- **可选薄 worktree 隔离（M5）**：`workspace_mode` 默认 `"shared"`；显式 `"worktree"` 或 `session.workspace` 命令为该会话在 `<repo父>/.jing-worktrees/` 建独立分支 `jing/session-*`，槽位 shell cwd、`within_workspace` 与 Landlock 授权根对齐到该 worktree。只交付状态与 patch（不自动合并），回收保护未提交/未合并工作且不随槽位空闲回收自动删目录。

**真实剩余边界（未冒充已完成）**：
- 宿主 GUI 的显示视图仍是单一真源 `store.current_id_`；多个远端 GUI 窗口连同一服务端时默认跟随共享视图广播同步（投屏语义），RPC 客户端自身观察视图已通过 `viewing_sid` 独立。
- M5 worktree 属于显式可选机制：默认 `shared` 不强加；非 git 目录不做目录克隆，依靠 `workspace_root` 与 `expected_hash` 末检；框架不提供自动分支合并器（合并/冲突取舍交给上层或模型读 patch 处理）。

## 3. 时间逻辑钟与超时确定性的当前契约

- **TM-step1 已落地**：`World::step(ms)` 固定步进指定毫秒、**不受 `rate`（含 `rate=0`）缩放**；`frames` 参数明确回 `-32602`（`unsupported_parameter`）；时钟动作发 `time.changed` 事件并推进 `seq`。景宿主无 AT-SPI 时以 50ms 宿主时钟 timer 平滑推进逻辑钟、`pause` 时零周期唤醒；pause 下 `step` 即时结算滚动动画并请求一次底层重绘。
- **长期禁止半虚拟时钟（R2 起）**：socket/HTTP 超时、shell 子进程超时、租约安全 TTL（`steady_clock`）与 `sd_event` 定时器源一律使用真实单调时钟，**绝不改接逻辑钟或虚拟时钟**（详见 [`AGENTS.md`](../AGENTS.md) §4 时间红线）。
- **确定性替代原语**：纯内存逻辑支持显式 `now` 参数（如 `SessionInbox::try_push`）；4 个模型超时/退避参数支持会话级/全局 KV 配置并经 RPC `settings.set` 热改；`testkit` 假模型支持首字节延迟、断流 TCP RST 与 429 `Retry-After` 故障注入；复现包 v1 记录超时快照并由回放自动注入。

## 4. 核心框架、存储与可选模块能力概览

- **原生核心与 Canvas**：仅 Linux Wayland、systemd（`sd-event`）、Vulkan 1.3+（无 X11/OpenGL 回退）、Clang 23+/C++26/libstdc++；xdg-shell/toplevel、xdg-popup 与 layer-shell 窗口角色（[`LAYER-SHELL.md`](LAYER-SHELL.md)）、decoration-aware 窗口、IME text-input-v3、输入/触控/快捷键；Canvas Path/Paint/Layer/Image/Text/Material、裁剪与合成模式、离屏与设备丢失恢复、宽色域/HDR 输出路径（范围见 [`COLOR-MANAGEMENT.md`](COLOR-MANAGEMENT.md) 与 [`CANVAS-CONTRACT.md`](CANVAS-CONTRACT.md)）。
- **UI 与巽为风**：即时模式 UI、`ui::TextEdit`/`TextLayout`/`DocumentFlow`、公开 behavior reducer、可选 header-only `ui::InteractionContext`、主题/主题文件、Markdown/文件选择器、弹层与菜单/对话框组件；巽为风 `xun.hpp`/`xun_json.hpp` 布局与样式求解（不持有交互状态真源）。
- **World / Agency / 投影**：单一 `World` 语义内核（不依赖 core/ui），同时投影给外部 Agent（LAP）与 Linux AT-SPI；Grant 三层审核原语（连接准入、AT_HELLO 审批含 60s TTL 泄压与挂起回执、Session 能力位门禁）。运行期授权 UI 未推广到全部参考应用（Notepad/景已有入口）。
- **景（jing）应用**：原生 GUI + 无头 RPC/多客户端 serve、流式模型与工具过程、会话分支/检索/合并、目标/定时器/待办/长期记忆、操作账本与自动对账、备份恢复与冷归档、异步后台 jobs、远程 unixd、桌面控制、DeepSeek 与 Kimi（含 Batch）、原生图片视觉（按模型 `input_modalities` 自动开启与 Files API 复用）、PDF/Office `document_parse` 解析问答、联网问答模式、青瓷双主题与统一布局快照（详见 [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)、[`JING-OBSERVABILITY.md`](https://github.com/wrz1911/jing/blob/main/docs/JING-OBSERVABILITY.md)、[`MULTIMODAL.md`](https://github.com/wrz1911/jing/blob/main/docs/MULTIMODAL.md)）。
- **可选模块边界**：`libliui_image` 当前**有意 PNG-only**（JPEG/WebP/GIF 见 [`IMPROVEMENTS.md`](IMPROVEMENTS.md) IMP-31 暂缓）；`libliui_net` HTTP(S)；传统历法依赖外部 tyme；桌面捕获依赖 portal/PipeWire，托盘只声明/验证 KWin；原生视频/音频多模态不在当前承诺内。当前仍暂缓或明确不做的事项统一见 [`IMPROVEMENTS.md`](IMPROVEMENTS.md)，未拍板方向见 [`OPEN-QUESTIONS.md`](OPEN-QUESTIONS.md)。

## 5. 构建、测试与验证入口（增量优先）

- **常用 preset**：`jing-release`（构建目录 `build-jing-release`）、`dev`、`jing-image`（开启 image 模块测 PNG 截图正分支）等；增量构建只编受影响 target **及对应测试 target**（防拿旧测试二进制假通过）：
  `cmake --build --preset jing-release --target libliui_jing <测试target> -j "$(nproc)"`
- **定点测试纪律**：用精确 `-R` 点名，不默认跑全量 CTest/workflow（全量由 CI 跑）；本地多客户端/GUI 测试统一通过 `tests/testkit`（`ensure_isolated_display`/`VirtualKWinSandbox`）在私有虚拟 KWin 和临时 `JING_STATE_DIR` 运行。
  示例：`ctest --preset jing-release -R '^(jing\.r1_explicit_scope|jing\.m5_worktree|agency\.v03)$' --output-on-failure`
- **测试注册规则**：一律用顶层 `libliui_add_test`（自动带 `SKIP_REGULAR_EXPRESSION "SKIP:"`），开虚拟 KWin 的测试加 `RESOURCE_LOCK libliui_gui_display`；`SKIP:` 如实报 Skipped。
- **文档/World/ABI 检查**：纯文档改动跑 `python3 scripts/check_docs_links.py`（须 `missing=0`）与 `git diff --check`（改动命令/节点时加 `python3 scripts/check-world-coverage.py`）；涉及公共 C ABI 变更按 [`ABI-POLICY.md`](ABI-POLICY.md) 升单库 `SOVERSION` 并同步头/符号快照与 `core.llm_api_index`（索引只能由 `tests/core/check_llm_api_index.py --write` 生成）。
- 测试指南细节见 [`TESTING.md`](TESTING.md) 与 [`CI.md`](CI.md)；CI 全量预设矩阵见 [`CI.md`](CI.md)。
