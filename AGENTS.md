# libliui 项目记忆（AGENTS）

> **当前生效契约（2027-01-02 大整理重写）**。本文件只写**现在唯一生效**的规则、基线与仍然有效的工程教训，
> 不再叠「本条优先级高于下文」的补丁句，以保证 LLM 读到的口径单一、无歧义。
> 本文件刻意保持精炼（约 46KB，远低于约 65KB 的注入截断上限），确保每次会话注入时完整可见——**后续新增内容请优先写进对应专题文档，
> 只把跨会话必须常驻的硬约束与普适红线留在这里，不要把逐批流水账继续堆进本文件**。
> 整理前的 711 KB 全量历史原件（含 R1~R12 与 B 轮逐批细节、前人调研链接）完整存档于
> [`docs/history/AGENTS-FULL-LOG-2027-01-02.md`](docs/history/AGENTS-FULL-LOG-2027-01-02.md)；文档导航见 [`docs/README.md`](docs/README.md)。

## 1. 根定位与哲学落地（AI First · 转换层 · 地天泰 · Grant 是礼）

权威哲学总纲是 [`docs/PRINCIPLES.md`](docs/PRINCIPLES.md)（尤其 §4、§9、§10）与 [`README.md`](README.md)。
下面是最精炼的口径与边界，写代码和写文档都要与它一致：

- **AI First 根定位**：libliui 打造的是**人与 LLM 共同协作的世界**，围绕 **LLM 怎么用** 与 **LLM 怎么维护**（包括项目代码和景）。
  不是排斥人，而是不把「人是唯一使用者和维护者、人一次只看一个会话」当默认前提。**人的位置是提供愿望（许愿即编程）**：
  人说想法，Agent 负责实现；同时 Agent 自己也要用得顺手——原生 Agent First 环境由**整个 libliui 框架**提供，不只是景。
- **转换层定位与边界**：libliui 做的是连接心智与世界/系统能力的**转换层**，质量标准是让 Agent 觉得**够直接**：
  不绕截图/OCR/猜坐标的有损翻译，状态从 World 语义直读、动作直达真实状态机、结果与错误结构化可判；能语义化的给语义，
  本身只有物理语义的（如画布手绘）如实给物理接口。**像 Qt/GTK 一样不规定上层用户怎么用**：小白「做出来顺手用一遍满意」的
  自然闭环与严肃工程「动作留存附断言重放」的纪律闭环都支持——两者底层共用同一套动作原语与同一条状态机路径，
  区别只在于「顺手做的验证留没留下来变成可重放文件」，工程纪律可叠加而不必前置。
- **地天泰（实现方法论）**：「哲学只是指导，怎么实现、怎么实现不打架才是落地」。四条可检验判据：
  ① 意往下达用显式参数/载荷（显式 `session_id`、快照的 `owner_session_id`），执行路径不回读全局可变 `current_id_` 猜归属；
  ② 实往上达如实报结果、成本与缺口（compact 失败也落已耗 token 台账、溢出必发 `events.dropped`、无帧不伪造空帧）；
  ③ 交接只走唯一串行窄门（唯一收件箱、UI 主循环 `sd_event`、存储事务锁），不开侧门；
  ④ 能划所有权就不合租加锁，凡等待必有超时/TTL/取消唤醒/泄压口。
- **已实现 vs 演进方向必须分清（防文档与代码漂移的铁律）**：
  - **已落地**：R1~R12 后端审计十二批全部完成；R11 写租约 `lease_token` 与可选 `expected_seq`、LAP 0.2 推送/背压、
    视口窗口投影；R2/R3 显式归属与 `turn_loop_active_` 状态机修补；R9 `session_messages` 事件溯源与 `jing-writer.lock` 单写者；
    libliui Agency Grant 三层审核原语；M1~M4 多会话「地天泰」执行与视图解耦（M1 执行写路径 `SessionExecutionStore` 纯显式 sid 门面、回合 `active_turn_sid_`、台账空 sid 拒写+WARN、RPC 协议 `libliui-jing-rpc/1` 强校验；M2 审批/提问按 `request_id` 分槽 + TTL + `answered_by` 留痕、GUI 后台已挂起审批入队徽标不秒拒；M3 每会话唯一 `SessionInbox` 收件箱合并原 RPC/Agent 双队列、物理删除 `queued_messages_` 与 RPC `queued_prompts`、`client_msg_id` 服务端 LRU+TTL 幂等、`intent` 区分 steer/next_turn；M4 `SessionRuntime`/`SessionRuntimeManager` 固定执行槽位：RPC 按显式 `session_id` 真并行路由、GUI 已物理删除 detach/reattach 改为按会话终身固定槽位与视图订阅绑定、左栏实时显示 运行中/待审批(n)/空闲）；P3-G Grant AT_HELLO 默认 60s TTL 超时释放槽位与挂起期回执、慢 `authorize` >20ms WARN、`libliui_agency` SOVERSION=3（`server_desc.pending_auth_timeout_ms`）、景放权/审批全链路 `actor` 留痕与 `allow_turn`/`remember` 覆盖范围返回、可选审批 `HOST_ONLY` 开关（默认 false）、景 `--agency-ask` 连接准入审批入口、Notepad 授权队列与 `--agency` 参数收敛）；P3-T Time TM-step1 与 ST-01 开放导出储备（`World::step(ms)` 固定步进不受 `rate` 影响、`frames` 明确 `-32602` 拒绝、时钟动作发 `time.changed` 推 `seq`、无 AT-SPI 50ms 宿主时钟 timer 平滑推进且 pause 零唤醒、pause 下 `step` 即时结算滚动推进并请求底层重绘同步、`scroll_animation_active_` 全退出分支复位；CLI `--export-open-pack DIR [--export-session-id ID]` 导出自包含开放包 `manifest.json` + 每会话 `history.jsonl`（经 R9 `session_messages` 事件溯源重建）+ `events.jsonl` + `artifacts/`，只导出不写自动导入；测试 `jing.p3t_time_pack`）；R1 显式归属与冲突窄门收口（景 RPC 协议升 `libliui-jing-rpc/2` 拒绝 `/1`、每连接独立 `viewing_sid` 使省略 `session_id` 默认回退本连接视图、RPC `session.open`/`session.new` `target` 默认 `self` 不劫持共享视图、`target:"host_ui"` 才切共享视图并广播、纯显式 `SessionStore::fork_session_at`/`create_new_for` 支持显式源 fork 与 `open`、LAP `session.fork*` 支持 `session_id` 源与 `open` 参数、修复 `settings.set` 串写全局 `current_id_`、会话级 `workspace_root` 走 `app_settings` KV `workspace_root:<sid>` 且本地 shell 统一 `cd` 会话目录执行、`fs_write`/`fs_edit` 支持 `expected_hash`/`expected_mtime_ns` 乐观末检，schema 保持 5；测试 `jing.r1_explicit_scope`）；R2 诚实超时与确定性参数面（长期禁止给真实 I/O/安全 TTL 注入半虚拟时钟，纯内存 `SessionInbox::try_push` 支持显式 `now` 参数零 sleep 测 TTL，4 个模型首字节/流空闲/重试退避参数支持 `app_settings` KV 会话级 `<key>:<sid>` 覆盖与全局 `<key>` 覆盖、RPC `settings.set` 热改并在回合前唯一刷新点同步 `SessionRuntime.settings_` 与 `Agent.settings_`，`testkit` 假模型支持 `first_byte_delay_ms` 与 `drop_after_chunks` TCP RST 故障注入，复现包 `meta.json` 保存 `session_timeouts` 并由 `replay_repro` 自动注入/支持 `timeout_scale`，schema 保持 5；测试 `jing.r2_timeouts_repro`）；M5 薄 `git worktree` 可选原语（`workspace_mode` 默认 `shared` 不变、显式 `"worktree"` 在 `<repo父>/.jing-worktrees/<repo>-<token>` 建独立分支 `jing/session-<token>` 并把会话 `workspace_root:<sid>`/槽位 cwd/`within_workspace`/Landlock 根对齐到 worktree；`base_dirty` 如实报告、`include_uncommitted` 可选 patch 带入、`env_links` 显式白名单且 `build*` 不链；`session.workspace` 查询/patch 导出/安全回收——保护性拒绝返回 `cleaned:false,refused:true` 明细、worktree 不随槽位空闲回收删除、force 清理后恢复会话目录；不做自动合并器，测试 `jing.m5_worktree`）。
  - **尚未全面实施（演进方向，写文档/代码时不许冒充已完成）**：宿主 GUI 单一共享视图指针的多窗口策略（`store.current_id_` 仍是宿主 GUI 显示视图唯一真源；RPC 客户端连接级 `viewing_sid` 已于 R1 隔离，执行槽位、Agent、
    收件箱、审批分槽与台账归属已全部按显式 `session_id` 固定，执行路径不再回读 `current_id_` 猜归属；GUI 本地执行槽位已固定，`tag->id` 不再随切视图改绑）。
- **Grant 是「礼」，框架自带三层审核原语（已读码核实 `src/agency/agency.cpp`）**：
  ① 连接准入（socket `0600` + `SO_PEERCRED` 同 UID + `max_clients` + 宿主 `authorize` 回调，拒绝不建 Session）；
  ② `AUTHORIZE_AT_HELLO` 握手挂起人工审批（`handle_pending_hello` → `next_authorization` → `decide_authorization`，
  `DENY` 回 `-32001`，`ALLOW` 做 `decision.capabilities & requested` 只缩不放）；
  ③ Session 能力位与 Profile 门禁（生效能力 = Profile 固有 ∩ grant ∩ 请求 ∩ 批准交集，`hello` 后不可换 Profile，
  方法缺能力位回 `-32010`，且先查能力位再查租约）。测试 `agency.authorize`、`agency.authorize_hello` 覆盖。
  **区分层级**：景的「可查看 / 工作区内修改 / full_access」三档权限按钮 + Landlock 沙箱，以及 Notepad 的设置三档开关，
  都是**宿主在 Grant 原语之上自选的 demo/政策呈现**，不是 Grant 定义本身。Grant 不声称对抗 root 的物理安全保证
  （交出 root 密码后协议「礼」防不住恶意），剩余安全制度交给时间与真实使用验证，不提前做死工程边界。

## 2. 当前技术基线速查（2027-01-02 核准代码与 CMake）

- **硬平台基线**：仅 Linux（Arch Linux rolling 唯一验收目标）、Wayland（无 X11/XWayland 回退）、systemd 262+（`sd-event`/`sd-bus`）、
  Vulkan 1.3+（无 OpenGL 回退）、Clang 23+、C++26、libstdc++、x86-64-v3。不引入 Qt/GTK/SDL/GLFW/GLib/ImGui 依赖；
  Windows 仅保留评估，macOS 无限期延后。公共库语言与接口：`libliui_core`/`libliui_ui`/`libliui_agency` 等以 C ABI（`.h`）为二进制边界，
  C++26 封装（`.hpp`）为源码级 API；公共 C 头不得暴露 Wayland/Vulkan/systemd 类型，需同时通过 C11 与 C++26 编译。
- **版本与 SOVERSION**：`CMakeLists.txt` 为 `project(libliui VERSION 0.1.0)`（`PROJECT_VERSION_MAJOR = 0`）。
  - `SOVERSION = 3` 的 1 个库：`libliui_agency`（0.3 批次从 1 升 2：result 回调加 `out_error_message`、新增 `set_error_message`；P3-G 从 2 升 3：`server_desc` 尾部加 `pending_auth_timeout_ms` 默认 60s）；`SOVERSION = 1` 的 3 个库：`libliui_agency_host`、`libliui_net`、`libliui_unix`；
  - 其余公共库（`libliui_core`、`libliui_ui`、`libliui_agency_atspi`、`libliui_ui_agency`、`libliui_canvas_agency`、image/icons/desktop/tray/media_* 等）
    均 `SOVERSION ${PROJECT_VERSION_MAJOR}`（即 0）。生成 `.so` 文件名形如 `liblibliui_<name>.so.<N>`（双 `lib` 前缀）。
- **协议版本**：Agency / LAP = **`libliui-agency/0.3`**（`hello` 强校验 protocol 与 `push/lease/diff/blob_chunk` features，0.2/0.1 回 `-32602`）；
  `libliui-unixd` = **`libliui-unix/0.2`**（32 字节小端 `JUN2` 帧头 + JSON 控制 + 裸 payload，能力位 `mux/raw_payload/resume`，拒绝 0.1 NDJSON）。
- **景 RPC 协议版本**：**`libliui-jing-rpc/2`**（M1 起强校验 `protocol` 必填匹配，R1 起拒绝旧 `/1`；M1 `prompt` 支持显式 `session_id`；M3 `prompt` 支持 `intent` 与 `client_msg_id` 幂等；M4 `SessionRuntimeManager` 按 sid 真并行执行；R1 起每连接独立 `viewing_sid`，省略 `session_id` 默认回退本连接视图，`session.open`/`session.new` `target` 默认 `self`、显式 `host_ui` 才切共享视图，fork 支持 `source_session_id` 与 `open` 默认 `false` 不劫持视图，schema 保持 5）。
- **景存储 schema**：`examples/jing/session_store.cpp` 中 `session_schema_version = 5`（主库 `PRAGMA user_version`）、
  `archive_schema_version = 4`（归档库独立校验）；版本不符直接删旧库重建。
- **模块拓扑**：`libliui_core`（Wayland/Vulkan/Canvas/文本/输入）与 `libliui_ui`（即时模式 UI/公共行为/TextEdit/主题）为公共层；
  `libliui_agency` 是独立 World 语义内核（不依赖 core/ui）；投影模块 `libliui_ui_agency`、`libliui_canvas_agency`、`libliui_agency_atspi`
  把 UI/Canvas/AT-SPI 接到同一 World（AT-SPI 是兼容投影不是第二真源）；`libliui_agency_host` 是组合根（拥有 World/可选 server/AT-SPI，
  不拥有事件循环或 handler 路由）；`libliui_unix` 是独立 UNIX 系统能力模块，`libliui-unixd` 是可选本地 UDS 能力服务（不是 Agent Host）。
- **常用 preset 与构建目录**：CMake configure/test presets 有 `dev`、`jing`、`jing-release`（构建目录 `build-jing-release`，二进制 `./build-jing-release/libliui_jing`）、`jing-image`（继承 `jing-release` 加 `LIBLIUI_BUILD_IMAGE=ON`，构建目录 `build-jing-image`，专测 `render.snapshot format=png` 正分支）、
  `asan`、`static`、`image`、`net`、`icons`、`media`、`bench` 等（完整列表看 `CMakePresets.json`）。

## 3. Git、提交与文档纪律

- **远端与分支**：GitHub `origin` = `wrz1911/libliui`，分支 `main`。Gitee 同名仓库是**纯代码镜像与托管备份**（自动同步自 GitHub，
  不合并 Gitee PR），一切修改以 GitHub 主仓为准。
- **直接提交推送**：用户已授权每轮任务完成后直接 commit & push，无需再问。commit message 与文档用**简体中文**；
  把提交说明写到 `/tmp/<name>_commit_msg.txt` 后用 `git commit -F /tmp/<name>_commit_msg.txt`（避免 shell 转义问题）。
- **只 add 明确文件**：显式列出本次修改/新增/移动的文件路径执行 `git add <明确文件...>`（含 `git mv` 的原路径与新路径），**严禁 `git add .`**。
- **push 前检查远端，绝不 force**：先 `git fetch origin main` 并比较本地落后数；若远端有新提交（Gitee 镜像同步可能产生 README 文档提交），
  先 commit 本地改动后执行 `git pull --rebase`（或 `git rebase origin/main`）再正常 `git push`；**严禁 `--force` 或 `--force-with-lease`**。
  确认工作区干净、无残留测试进程、不提交 `build*` 或临时文件。
- **文档链接与 World 覆盖检查**：移动或重命名任何 `.md` 时，必须用脚本按绝对路径重算相对链接（同时修正被移动文件内部的相对链接），
  再运行 `python3 scripts/check_docs_links.py`（扫描全仓含 `docs/history/` 的所有 `.md`，必须 `missing=0`）；
  改动 World 命令/节点清单后跑 `python3 scripts/check-world-coverage.py`（须 6 apps 全 `ok`）并更新 `docs/WORLD-COVERAGE.json`；
  提交前跑 `git diff --check`。`docs/history/` 内文件保留历史叙述原貌，不作为当前契约权威来源。
- **自动生成文件勿手改**：`docs/LLM-API-INDEX.md` 只能用 `python3 tests/core/check_llm_api_index.py --write` 生成（`core.llm_api_index` 校验）。

## 4. 实验期「零兼容直接重构」与存储/ABI/协议铁律

详细规则见 [`docs/ABI-POLICY.md`](docs/ABI-POLICY.md)。核心铁律：

- **架构大改直接重构**：遇到较大架构问题，选最合适的新结构直接破坏性重构，全仓调用方、测试、示例一起改一起重编；
  **不留旧符号 shim / 旧包装、不留双协议栈或 0.1/0.2 双解析、不做隐式降级回退**。
- **破坏性 C ABI 只升对应库自身 `SOVERSION`**：哪个库的 C ABI 被破坏性修改，就只把该库 target 在 `CMakeLists.txt` 的 `SOVERSION` 加 1
  （直接写数字如 `SOVERSION 1`）；**严禁修改 `project(VERSION)` 的 major**（否则所有写 `${PROJECT_VERSION_MAJOR}` 的几十个库会一起跳 SONAME）。
- **ABI 变更同步四件套**：改 `.h` 同时改 `.hpp` 封装与实现 → 升该库 `SOVERSION` → 重编全部链接它的目标并更新快照：
  ① 头布局快照：`python3 tests/core/abi_header_snapshot.py --root . --clang clang --surface <surface> --write <对应 expected_*_abi_headers.txt>`；
  ② 符号快照：按 `tests/core/check_abi_symbols.cmake` 规则（`nm -D --defined-only` 导出符号排序列表）更新对应 `tests/**/expected_*_abi.txt`；
  ③ 索引：`python3 tests/core/check_llm_api_index.py --write`；
  ④ 跑定点测试：`ctest --preset <preset> -R 'abi_symbols|abi_headers|abi_inventory|llm_api_index' --output-on-failure` 及本模块功能测试。
  注意 `-fvisibility=hidden` 下内部函数即使在 `.map` 加通配也不导出，导出内部跨库函数需显式 `__attribute__((visibility("default")))`。
  最后在 commit message 和对应契约文档写**变更说明**（改了什么、为什么、调用方怎么改——文档说明，不是 SQL 迁移）。
- **时间/时钟长期红线（R2 起，作者拍板修订路线图 §4.6）**：禁止将 socket/HTTP 连接与流空闲超时、`shell` 子进程超时、租约安全 TTL、`sd_event` 主循环定时器源改接 `World` 逻辑钟或虚拟时钟；禁止引入「I/O 等待空闲自动快进时钟」机制（Tokio/moq 实证 paused clock 等真实 socket 时会 auto-advance 抢跑 loopback，制造假超时竞态）。复现超时/退避只走三条诚实路径：① 纯内存函数显式传 `now` 参数（如 `SessionInbox::try_push` 默认 `now`、`model_retry_delay_ms` 纯函数）；② 会话级真实墙钟毫秒超时 KV（`model_first_byte_timeout_ms`、`model_stream_idle_timeout_ms`、`model_retry_backoff_ms`、`model_retry_max_backoff_ms` 存 `app_settings` 的 `<key>:<sid>` 或全局 `<key>`，RPC `settings.set` 热改，槽位每回合前统一在 `SessionRuntime::refresh_timeout_overrides_now()` 刷新——**只改 `Agent.settings_` 不够，模型桥闭包引用的是 `SessionRuntime.settings_`**）；③ 假模型故障注入参数与复现包超时快照。
- **数据库 Schema 零迁移**：改表结构/列/FTS/索引直接改 `CREATE` 定义并递增 `session_schema_version` 或 `archive_schema_version`；
  利用版本不符直接删除 `jing.sqlite3`（含 `-wal`/`-shm`/`-journal` 及关联 `blobs/`）或 `archive/jing-archive.sqlite3`（含 `archive/blobs/`）重建；
  **严禁写 `ALTER TABLE` 补列、`migrate_legacy`、旧库数据搬迁或旧 `sessions/*.jsonl` 自动导入**。代码里已无任何旧迁移路径，不要加回来。
- **区分「不兼容旧库文件」与「运行时不变量」**：允许删测试旧库**绝不等于**放松运行时数据安全：
  事务原子性、已提交数据的 WAL 崩溃恢复（`kill -9` 后 `PRAGMA integrity_check=ok`）、单写者保护、`tool_calls` 与紧邻 `role=tool` 结果配对不变量
  在取消、超预算、`length` 截断、断流、重试时都必须 100% 成立；`compact` 写屏障+完整目标快照而非只存前缀增量（因压缩会原地改尾部工具输出）。
  `repair_tool_pairing` 的 id 唯一性只在**单个 assistant 的 `tool_calls` 数组作用域内**处理，**绝不跨 assistant 全局改 id**。
  删库只是架构未收敛迭代期对测试数据的简单手段，存储足够稳定后自然不再删库（见 PRINCIPLES §10.4）。
- **凭证保护**：唯一必须保留的用户文件是登录凭证 `deepseek-account.json`（本机正式位置 `/home/wrz/.local/state/libliui/jing/deepseek-account.json`），
  **绝不删除它，绝不打印其 token，绝不提交进 git**。删库清理只针对 `jing.sqlite3*`、`jing-archive.sqlite3*` 等数据库文件。
- **协议升级**：直接换协议版本串并在 `hello` 强校验版本与能力位/features（如 `libliui-unix/0.2`、`libliui-agency/0.3`），
  不符明确报错拒绝（LAP 为 `-32602`），同步修改 `scripts/lap`、全部客户端与测试。

## 5. 增量测试、LAP、桌面与进程红线

### 5.1 测试范围纪律（增量优先，不默认全量）
- **纯文档/注释/说明文字改动**：直接改文档并提交，**不跑构建或测试套件**；只跑秒级 `python3 scripts/check_docs_links.py`、
  `git diff --check`（涉及 World 命令或 README 地图时加跑 `python3 scripts/check-world-coverage.py`）。
- **代码改动**：只验证改动相关的部分，**禁止默认跑全量 CTest、`scripts/ci.sh` 全预设矩阵或 `cmake --workflow --preset verify-jing-release`**
  （全量流程由 GitHub Actions CI 跑；本地仅当用户明确要求全量验证时才跑）：
  1. **增量构建**：只构建受影响的库/应用 target **以及对应的测试 target**（B-746：只编 `libliui_jing` 不会重编测试二进制或旧
     `libliui_unixd`，会拿旧测试假通过/假失败），例如：
     `cmake --build --preset jing-release --target libliui_jing <测试target> -j "$(nproc)"`
  2. **定点测试**：用 `-R` 精确点名（不要无过滤 `ctest`），例如：
     `ctest --preset jing-release -R '^(jing\.agent|core\.log_r12)$' --output-on-failure`；
     景的 Python 测试也可单跑：`python3 tests/jing/test_jing_smoke.py ./build-jing-release/libliui_jing`。
     公共 ABI 变更加跑全部 ABI 快照检查（见 §4），跨模块 ABI 大改也只需全仓重编受影响目标 + ABI 检查 + 定点功能测试，不必跑无关 GUI 全量回归。
  3. **`SKIP:` 如实报告与统一注册**：新增测试一律用顶层定义的 `libliui_add_test(...)`（**禁止裸 `add_test`**，旧的 `libliui_mark_skippable_tests` 已删除），它自动打默认 `TIMEOUT 120`（可被显式 `set_tests_properties` 覆盖）和 `SKIP_REGULAR_EXPRESSION "SKIP:"`——输出 `SKIP:` 显示为 Skipped 而非 Passed（B-747）。`testPresets` 已设 `execution.jobs = 4`；带 `RESOURCE_LOCK libliui_gui_display` 的 GUI/KWin 测试彼此串行（不阻塞无头测试并行），新增会开 Wayland 窗/虚拟 KWin 的测试必须加入该锁。9 个原游离景 Python 测试（8 个纯无头 RPC + `contract` 需 Wayland）与 `tests/integration/` 15 个 `.sh` 均已注册进 CTest；脚本内禁止内嵌 `cmake --build`，由 CMake 传精确二进制路径并靠 `test.status` 判真实结果。
- **善用 LAP 做增量冒烟与调试**：`scripts/lap` 是 LAP 的本地客户端，不是第二协议；支持 `run`/`probe`/`call`/`session`/`capture`/`stop`/`debug`。
  凡改景 UI、面板、World 节点、事件流、回合状态或工具，优先用 LAP 驱动真实景验证：
  - **`scripts/lap`（F2 起）已默认安全**：`lap run` 与所有 `--app`/`session --app` **默认自动创建并注入独立临时 `JING_STATE_DIR`**（覆盖外层环境变量），`lap stop`/会话结束自动清理（`--keep-state` 保留调试；只有显式 `--state-dir PATH` 或 `--allow-default-state` 才用外部状态）；传 `--virtual-display` 可自动拉起私有虚拟 KWin（不碰用户桌面）；
  - **`scripts/lap` Agent First 用法**：`LapClient` 为单后台 reader 按 `id` 路由响应、推送进独立队列（用 `client.next_event(timeout)` 读，不会串台）；stdout 恒为 JSON/JSONL，错误含完整 `error.data` 与非零 rc（stderr 仅一行提示、无裸 traceback）；`probe` 默认输出紧凑摘要（全量加 `--full`）；`session` 支持 `expect`/`expect_error`/`wait_for`/`save_as` 与 `$name.field` 引用、首行 `{"lease":true,"chain_seq":true}` 自动租约+链式 `expected_seq`、`--follow` 持续看事件；`lap debug` 所跑的 `gdb`/`lap` 任一失败即非零 rc（`--no-gdb` 只走 LAP 不暂停线程）；
  - 先调 `describe` 和 `observe.snapshot` 查节点 `id` 与 `action_details` 再 `act`/`command`，不要猜参数名；
  - `act` 对当前未投影到 World 的节点返回 `-32001 unknown node`（视口窗口化后滚出屏幕的行不在树中，这是防盲点安全特性，测试别期望它成功）；
  - 回合模型优先接本地假 OpenAI-compatible HTTP 服务（参考 `tests/jing/test_jing_smoke.py` 的 `JING_ENDPOINT` 假服务）做确定性验证；
  - `lap` 或测试清理用 `scripts/lap stop --pid-file ...` 并核对无残留子进程后再删临时目录。

### 5.2 用户桌面与虚拟 KWin 红线（绝不打扰用户桌面）
- **用户桌面 KWin 绝不能动**（当前桌面 KWin 常驻进程，绝不 kill、不重启、不发调试信号），**绝不直接在用户桌面 `wayland-1` 起测试窗口**；
  **绝不单独 `bash xxx_wrap.sh` 跑景**（只设环境变量的 wrapper 不起新合成器，会把窗口直接开在用户桌面 `wayland-1`！）。
- **Wayland/GUI 测试一律用独立虚拟 KWin**：`kwin_wayland --virtual --width 1800 --height 1150 -s <唯一socket名>`
  `--no-lockscreen --no-global-shortcuts --no-kactivities --exit-with-session <可执行 wrapper 脚本>`。
- **虚拟 KWin 六条防坑（均实测踩过）**：
  1. **socket 名每次唯一**（带时间戳/PID）：`/run/user/1000/<name>.lock` 残留锁文件会让同名 KWin 秒退；
  2. **外层 Python 起 `kwin_wayland` 前必须从 env 清除 `WAYLAND_DISPLAY`、`WAYLAND_SOCKET`、`DISPLAY`、`XAUTHORITY` 四个变量**（`WAYLAND_SOCKET` 在 libwayland 里优先级高于 `WAYLAND_DISPLAY`——它是已连接 socket 的 fd 编号，只 pop `WAYLAND_DISPLAY` 若残留 `WAYLAND_SOCKET` 仍会连回用户桌面！前人教训见 [rinch #2429](https://github.com/joeleaver/rinch/issues/2429) 与 [cordial #147](https://github.com/luohoa97/cordial/pull/147)），并传 `XDG_RUNTIME_DIR=/run/user/1000`、
     `DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus`；**wrapper 脚本里绝不硬编码 export `WAYLAND_DISPLAY`**
     （KWin 会自动给 `--exit-with-session` 子进程注入正确 socket，覆盖会导致连错桌面或秒退）；
  3. `--exit-with-session` 必须传**可执行的 shell wrapper 脚本**（`chmod +x`，里面再 `exec python3 /tmp/real_test.py`），
     直接传无执行权限的 `.py` 会被静默跳过并拿旧截图造成假图；不要在 wrapper 里手动 `export LIBLIUI_EXPECT_PNG=1`（按构建/测试自身逻辑判断）；
  4. **外层 Python 驱动脚本一律写独立 `.py` 文件用 `python3 /tmp/outer.py` 执行**（不要用 `python3 - <<'PY'` heredoc 驱动 spawn KWin 的脚本——
     KWin 会抢读继承的 stdin 把 Python 后半截脚本吃掉，导致外层提前 EOF 退出码 0 假成功）；`Popen` 显式传 `stdin=subprocess.DEVNULL`；
  5. **内部 `p.wait(timeout=...)` 必须显著小于工具 `timeoutMs`**（例如工具 `timeoutMs: 60000` 配 Python `wait(timeout=25)`，
     超时用 `os.killpg(proc.pid, signal.SIGKILL)` 清理整个进程组并打印异常）：否则外层 bash 超时被杀会丢弃已捕获 stdout，
     出现 `exitCode=0 + 空输出` 的假成功。工具长任务超约 60s 被 promote 为后台 job 时，用 `tools.job_output(job_id, {wait:true, timeout_ms})` 收取；
  6. 全屏几何测试用景官方参数 `--fullscreen`（KWin `--width/--height` 只钳小不撑大）；测试结束核对虚拟 KWin 与其子进程全部退出。
- **景 GUI 测试默认沙箱隔离（F3 起）**：`tests/jing` 含 `WAYLAND_DISPLAY` 检查的脚本默认通过 `ensure_isolated_display()` 自动在私有 `VirtualKWinSandbox` 里跑——**不再直连外层 `WAYLAND_DISPLAY`，无外层 Wayland 但有 `kwin_wayland` 时也真跑**（只有显式 `JING_TEST_USE_CURRENT_DISPLAY=1` 才用当前桌面；无 `kwin_wayland` 如实 `SKIP:`）；
- 有 Wayland 测试需求的 Python 脚本可在虚拟 KWin 会话内运行；`test_jing_agency.py` 正常通过时 stdout 为 0 字节、`rc=0`，勿误判空输出为异常。

### 5.3 进程与临时目录清理红线（防自杀、防误杀并行测试）
- **清理进程只用精确名字或精确 PID**：`pgrep -x libliui_jing`、`pgrep -x libliui_unixd`、`pgrep -x libliui_stress_r12`（或脚本实际二进制 `comm` 名）
  拿到 PID 后核对 `/proc/<pid>/environ` 确认属于本次测试临时目录再 `kill`；
  **严禁 `pkill -f`、`pgrep -f`、`ps | grep` 匹配命令行后 kill**——会匹配到当前正在执行的 bash/python 命令行自身导致自杀或误杀别的任务。
- **清理临时目录只删精确路径**（记录本次 `mktemp` 返回的完整路径再删），**绝不用 `rm -rf /tmp/prefix-*` 通配删除**
  （曾把并行运行的 TSan 测试临时库误删导致假 `OperationalError`）；含凭证临时副本的目录删前先确认凭证路径精确无误。
- 清理完成后用 `pgrep -x libliui_jing` 等确认零残留，并确认用户桌面 KWin 未受影响。

### 5.4 真实 DeepSeek API 与 Shell 环境约定
- 需要真实模型验证时：**先用本地假模型验证逻辑分支**，再用真实 DeepSeek API 少量验证目标场景。
- **限流防 429**：遵守「先确认没有另一路模型压测在打同一账号，少量、串行、按需发请求」；不要对线上 API 跑高并发压测（高并发压测只用本地假 HTTP 服务）。
- GUI 需要账号登录态时，把凭证文件复制进**独立临时 `JING_STATE_DIR`**（绝不污染正式状态目录），测完随临时目录 `rmtree` 精确清理；
  token 走 `x-dsh-auth-token` 请求头 + `x-client-version`（账号 token 区别于普通 `sk-` API key），日志与错误摘要严禁写入 token。
- **401 防误删**：只有被拒绝的 token 仍是当前已保存 token 时才清除认证并提示重登（防旧请求迟到 401 把用户刚登录的新 token 删掉）。
- **Shell 工具 `-c` 固定用 bash**（4 条路径统一：`shell_run_stream`、PTY `run_pty_result`、Landlock `run_shell_sandboxed`、远端 unixd `pty_shell_path`，
  优先级 `bash` in PATH → `/bin/bash` → `/bin/sh`，环境提示里的 shell 路径必须与真实执行器一致）；测试脚本里探测 bash 直接看 `$BASH_VERSION`，
  别用 `ps -p $$`（包装层展开不可靠）。景工具的前台 `shell` 默认 `observe_ms=2000`（2 秒未完转后台 job），测长命令完整输出显式传大 `observe_ms`。

## 6. 跨批次仍然有效的工程踩坑精华（写代码前对照）

### 6.1 并发、锁、线程与对象生命周期
- **锁内不做外部回调/IO/重入加锁**：`Agent::history_mutex_`（`recursive_mutex`）绝不持锁调 `emit`、模型网络请求或工具执行（`emit` 会同步进 RPC 回调造成重入/AB-BA）；
  `compact_context` 在锁内拷快照 → 锁外跑摘要网络 → 写回段原子加锁，emit 放锁外。
- **同一 mutex 的锁内绝不再调用会加同一把锁的函数**：例如 unixd 客户端 `perform_call` 失败分支不能在持 `pending_mutex`/`write_mutex` 时调
  `mark_client_broken`（自死锁）——先存 `errno`、出锁再调；`jobs_mutex_` 锁块内不调用非递归锁的 `reap_idle_jobs()`。
- **条件变量改标志必须配 `notify`**：`std::condition_variable::wait_until` 谓词只在 notify 或超时时评估（如退避取消 `cancel_backoff()` 必须锁内置标志后 `notify_all`）；
  RPC join worker 前先释放悬挂的审批/提问等待（否则 worker 卡在审批 CV、主线程卡在 join 互等死锁）。
- **worker 起跑与收尾窗口**：spawn worker 前在主循环同步 `mark_turn_loop_starting`（防 `reap_if_turn_loop_finished` 把尚未起跑的新 worker 误 join）；
  `turn_loop_active_` 在 `emit(turn_finished)` 第一行（早于广播）置 false，`running.store(false)` 在 worker 函数体完全收尾后执行——
  测试客户端收到 `turn_finished` 后判断可发新请求应以 `get_state` 的 `busy == false` 为准。
- **跨线程回调 post 回主循环时捕获固定目标**：如 `respond_to(捕获的 client, reply_id, ...)`，不要在 post lambda 里读可变的 `current_client`。
- **资源所有权与析构顺序**：`StorageActor` 必须先于 `SessionStore` 停止/析构（成员声明顺序靠后利用逆序析构）；后台 lambda 只捕获 `SessionStore*` 不捕获 UI `App`；
  后台容器回调不碰已析构对象（用 `lifetime_token_` weak_ptr）；用 `weak_ptr` 打破引用环（`ShellJob → control → lambda → job` 曾导致 LSan 泄漏与 jthread 未析构 terminate）；
  `thread_local` 持有的 C 库裸资源（如 `ZSTD_CCtx*`）用 RAII holder 包装析构自动 free（裸指针 LSan 报泄漏）。
- **fd、锁与 `sd_event` 细节**：`pipe2`/`fcntl` 统一 `O_CLOEXEC` 防 exec 泄漏 fd；`FlockGuard` 进程内注册表必须核对 `owner_pid == getpid()`
  （否则 fork 子进程继承缓存误判已持锁绕过跨进程 flock）；`flock` 先于 `sqlite3_open_v2` 与删库重建获取；`ServerWake` 写 `wake_fd` 与关闭 fd 用同一把锁同步防 fd 复用误写；
  `application->watch_fd` 的 fd 回调里只做原子合并并 `post` 轻量任务，把重活与宿主资源变更放 post 任务执行（C API `libliui_core_event_source_cancel` 契约虽允许回调内调，
  但避免在回调栈内同步析构包装它的 C++ 上下文）；`add_timer` 把 `unique_ptr` move 进 map 后必须访问 map 内裸指针，不能再用原 `unique_ptr` 变量。

### 6.2 存储、SQLite FTS 与事件溯源
- **SQLite 性能与写合批**：`synchronous=NORMAL` + `busy_timeout=5000` + `wal_autocheckpoint=1000` + `auto_vacuum=INCREMENTAL`；用 prepared 语句缓存与
  `run_write_batch` 同事务合批（失败整体 ROLLBACK 并重载内存缓存）；`storage_stats()` 全表 `sum(length)` 别高频背靠背跑防锁饥饿。
- **重活放锁外**：JSON `dump`、配对检查、ZSTD 压缩（level 1）与内容 hash 都在 `store_lock` 外完成，锁内只写已压缩 blob；
  指纹缓存必须核对 `persisted_hash_version_ == cur_version`（防跨实例写入后拿旧指纹 diff 分叉）；冲突保留 disk 用 `force_version_bump` 只升版本不插行。
- **先落库成功再改内存状态**：`SessionStore::create_new` 等必须先等 SQL `INSERT` 成功再更新 `current_id_`/`entries_`（ENOSPC 失败时保留原会话可继续写）。
- **台账不丢不重**：`usage_ledger` 记录显式非空 `sid`（空 sid **拒写+WARN**，绝不 fallback 到 `current_id_`）；每次尝试入 `pending_ledger_`，`flush_usage_ledger` 写失败放回队首重试（上限 8192 防 OOM）并打 warn；
  `compact_now` 用 RAII ScopeGuard 全出口 flush（压缩失败但摘要 token 已消耗，漏 flush 会造成对账 missing）；`usage_ledger` INSERT 19 列占位符精确 19 个；
  摘要 token 以 `summary_prompt_tokens` 等增量字段传给 UI 统计，**绝不并入 `last_prompt_tokens_`/`prompt_tokens` 污染上下文占用条**。
- **FTS5 external-content 规则**：4 张 FTS 表由触发器自动同步，**严禁手工 INSERT/普通 DELETE `*_fts` 行**（维护用 `'rebuild'`/`'optimize'`/`'integrity-check'` 命令）；
  跨库归档表 `archive.*` 的 `MATCH`/`bm25`/`snippet` 参数里**不能带 `archive.` 前缀或表别名**（报 `no such column`），用子查询 `FROM archive.xxx_fts` 内写裸表名；
  `UNION ALL` 分支带 `ORDER BY...LIMIT` 要套 `SELECT * FROM (...)` 派生表；≥3 字走 trigram FTS，1~2 字走 `(ts DESC,id DESC)` 索引 + `instr`。
- **只读探测不抢写锁**：在抢 `jing.lock` 前探测设置必须用 `SQLITE_OPEN_READONLY` + `PRAGMA query_only=ON`（不能直接 `SessionStore::open` 把后来者卡在写者锁上）。

### 6.3 网络流式（libcurl）、模型链与工具系统
- **常驻 CURLM reactor 纪律**：`CURLM*` 只由 reactor 线程操作（跨线程往 `inbox_` 投 `Job` 并写 non-blocking `eventfd` 唤醒），
  **绝不跨线程 `curl_multi_add_handle/remove_handle`**，也绝不在 libcurl 回调栈里 `remove_handle`（`CURLMsg*` 字段先拷出来再 remove/getinfo）；
  不给 `curl_multi_poll` 传负 timeout（会 `CURLM_BAD_FUNCTION_ARGUMENT` 忙转）；唤醒用 `eventfd`（不依赖编译开关 `curl_multi_wakeup`）。
- **流式回调语义**：同步 `perform`/`http_stream` 的用户回调在调用者线程跑；非 2xx 响应只收错误体、绝不喂 `on_chunk`（防 429/502 文本伪装 SSE 闪进正文）；
  `on_chunk` 主动返 false 短路产生的 `CURLE_WRITE_ERROR` 归正常完成；**保留收到 `[DONE]` 立即短路结束**（不等对端 close）；
  delta 合批放在上层 `delta_coalescer.hpp`（`run_once` 后 `flush_now()`），**throttle 而非 debounce**（窗口起点固定不随新 delta 顺延）、leading 首条直发保 TTFT，
  且不要塞进底层 `perform_openai_stream`（有测试断言直连 delta 次数）。
- **SSE 与错误分类**：SSE 切行用偏移 + `memchr` 不用 O(n²) `erase`；SSE 词法快路径收齐局部变量再提交，遇 `usage`/`error`/`title`/`server_tool_*` 回退 DOM 路径；
  断流保全（保留已收纯文本、去 `tool_calls`、标 `partial_stream_preserved=true`）**严格排除用户取消与 `idle_timed_out`**（空闲超时必须保留超时失败契约）；
  候选切换只拦同 provider 的 400/401/402 盲切（`same_provider_route`），**503 切换绝不能拦**，`Retry-After` 支持秒数与 HTTP-date（封顶 120s）。
- **模型缓存与工具列表**：`reasoning_content` 按契约回传；工具列表保持确定性顺序（`ToolStore` 保留旧顺序、新工具只追加末尾、描述不带 `(vN)`）以保 DeepSeek 前缀缓存；
  工具输出统一 24K 预算（`tool_result_preview` **先判已含 `artifact_id` 再判长度**，已有 artifact 只封装 JSON 不重复 `put_artifact`）；
  自建工具审批 label 绑定工具名+脚本哈希+正文（RAII `pending_tool_approval_label_`），实现改脚本内容后旧信任自动失效；
  工具并发仅限相邻只读白名单（结果严格按 `tool_calls` 原顺序回写），写文件/shell/记忆待办/web 工具一律串行。
- **慢客户端保护**：RPC droppable 队列满先合并队尾相邻 delta（新建 `shared_ptr` 替换，不原地改共享串）再计 dropped；非 droppable 溢出踢掉慢连接是正常防 OOM 设计。

### 6.4 unixd 0.2、多路复用与进程回收
- **客户端连接管理**：单后台 reader 按 `req_id` 路由响应（`shared_ptr` 保活 pending + 各自 CV），`write_mutex` 原子写整帧；
  **超时/取消不是连接毒化**：只取消对应 `req_id` 并发 `CANCEL` 帧，迟到响应无 pending 直接丢弃；只有坏 magic/版本/EOF/写失败才 `mark_client_broken` 重连。
  测试模拟服务端 send 阻塞要用纯原生 socket（带后台 reader 的 `WireClient` 会自己读走数据）；0.2 首帧必须 `hello`。
- **服务端 accept 与 fd 安全**：监听 socket 本身设 `SOCK_NONBLOCK`（别误设在 probe socket 上）后 `accept4` drain 到 `EAGAIN`；EMFILE/ENFILE 指数退避（10~1000ms）不退出进程，
  仅信号退出；`LimitNOFILE=65536`；文件 `open` 先 `O_NONBLOCK` + `fstat` 只放行 `S_ISREG`/`S_ISDIR` 后 `fcntl` 清 NONBLOCK（防 FIFO 打开永久阻塞）；
  `shell.input` 用 `F_DUPFD_CLOEXEC` dup fd 后在锁外写；扫描会话清理用 `try_lock`（持 `sessions_mutex` 时绝不阻塞等会话锁）；
  跨连接句柄高 24 位编码连接号防旧句柄撞新连接同号句柄；`resume_token` 128-bit 随机常量时间比较，断连进 grace（默认 60s）内可续传，`shell.poll` 按 `offset` ack-and-release。
- **子进程树与 cgroup**：`PR_SET_CHILD_SUBREAPER` 收养 setsid 逃逸孙进程；维护 tracked `(pid, start_time)` 集合（发信号前核对 `start_time` 防 PID 复用误杀），
  只 `waitpid` tracked pid 绝不 `waitpid(-1)` 误收其它并发 job；管道 EOF 为准，超时/取消升级 SIGTERM→SIGKILL；
  `Capture.truncated` 只表示字节超上限，强关管道写端不能标 truncated；
  cgroup 正常完成不写 `cgroup.kill`（把残留守护 pid 迁回父 `cgroup.procs` 再 rmdir），只在超时/取消/stop 时 kill；迁移用 BFS 读 `/proc/<pid>/task/<tid>/children`；
  systemd unit 用 `Delegate=yes` 且**不能同时配 `ProtectControlGroups=yes`**（后者使 cgroupfs 只读）；共享宿主 `/tmp` 需 `PrivateTmp=no` + `ReadWritePaths=/tmp`；
  本地景自管 cgroup 时调 `libliui_unix_internal_set_builtin_cgroup_enabled(0)` 防双套限制。

### 6.5 Agency / LAP 0.3 与 World
- **队列与游标**：`resp_q`/`note_q` 分离、偏移读不 `erase(0,n)`；游标只在 peek → 入 `note_q` 后 `commit`；单条响应超 4MiB 只把该条换 `-32002` 错误响应不断连；
  积压 16MiB 高水位停该 fd `POLLIN`、4MiB 低水位恢复；`close_after_flush` 写完响应后 `shutdown(SHUT_WR)` 半关等 EOF/超时再 close。
- **事件缺口通知**：journal 溢出必发 `observe.event` 且缺口类型放 `params.type = events.dropped`（附 `snapshot_required: true`），**不改顶层 method 名**（防误撞 `core.agency_world` 覆盖测试）。
- **租约与并发参数位置（0.3 已落地）**：`lease_token`（或 `token`）、`lease_epoch` 和 `expected_seq` 均放 **params 顶层**。**先查能力位（缺位回 `-32010`）再查租约**。fencing 硬规则：params 出现 `lease_token`/`token`/`lease_epoch` 任一就必须带齐 token 与非负 `lease_epoch` 且匹配当前有效租约，否则（含过期后出示旧凭证、即使当前无持有者）回 `-32003` `reason="stale_lease"`；完全不带凭证走默认规则（他人持有回 `-32003` `lease_held`，无人持有自由写）。`expected_seq` 不符回 `-32009`。`lease_acquire` 返回实际钳制后 `ttl_ms`（[1000,120000]）并支持非阻塞 FIFO `wait_ms`（超时回 `-32003` `lease_wait_timeout`，租约失效推 `lease.revoked`）。**所有错误 `data` 恒含 `retryable`/`hint`**；生命周期错误码 `-32011`。
- **0.3 一次往返与输入无盲区**：`act`/`command` 响应含 `result`/`seq`/`time`/`semantic_changed`/`changes`/`visual_pending`，支持 `idempotency_key`（每 Session LRU 1024、TTL 60s，重发 `deduplicated:true`）；参数放 `args` 并在 handler 前做 schema（含 `items`）预检（失败 `-32602` 且 handler 0 调用）；`observe.snapshot` 只准 `include`/`since_seq` 键（支持 `diff` 增量与 `roles`），订阅 `diff:true` 默认只发精简 `params.diff`（`full_node:true` 才带 `changes`）；时钟动作发 `time.changed` 推 `seq`；人源键盘/指针/粘贴经 `schedule_agency_world_sync()` 合并 post 到主循环立即同步，无需 Agent 轮询。
- **多客户端协议测试写法**：LAP 有服务端主动推送通知，测试/压测客户端必须后台单 reader 线程按响应 `id` 路由请求（发送的 id 自增+组包+sendall 放同一把锁原子完成）。**id 绝不跨在途请求复用**（并发流共用 id 会互相吞事件，见 [embabel-agent #2247](https://github.com/embabel/embabel-agent/issues/2247)）；超时/取消只从 pending 表摘除对应 id，迟到的同 id 响应直接丢弃绝不投给新请求；带 `method` 的消息一律按通知/请求分流，绝不按「下一行必是响应」处理，
  不能主线程边读边发导致把推送当响应或 id 撞车；`makefile` 阻塞读时主线程先 `sock.shutdown(SHUT_RDWR)` 再关，不直接 `f.close()`（死锁）。
- **`blob.read` 响应 `id` 遮蔽已修复（2027-01-02）**：`protocol.cpp` 曾有局部 `const std::string id = params["id"]` 遮蔽请求 JSON-RPC `id` 导致 `blob.read` 响应顶层 `id` 变成 `"blob-1"`（按 id 路由的客户端必丢包超时）；已改为局部变量 `blob_id` 并恢复响应顶层 `id` 为请求 id。教训：协议分支内命名局部变量严禁复用外层请求 `id`/`seq` 等同名标识符。
- **World 与边界**：`HOST_ONLY` 节点对 Agent 的 snapshot/describe/act/event 隐藏，但 AT-SPI 仍可见（审批面板保护宿主与 AT，但拥有 `input` 能力的 Agent 仍可按坐标点击，属已知边界）；
  World 只保存带 `seq` 的公共语义快照并路由动作，不复制应用全部内部状态；不实现 MCP server，不建第二语义入口。
- **新增 C 头含 `bool` 时 `#include <stdbool.h>`**（C11 编译测试依赖）；内部异步日志通过 INTERFACE target `libliui_log_internal` 自包含编译（不跨 `.so` 链 hidden 内部符号）。

### 6.6 日志、UI/IME 与测试断言防坑
- **异步日志纪律（`src/core/detail/core/log.hpp`）**：模板入口先查原子 `min_level` 未达级别零格式化；队列满只丢 DEBUG，INFO/WARN/ERROR 短等后同步兜底直写保证零丢失，ERROR 永不被令牌桶限流；
  写 journald 必须满足 `LIBLIUI_LOG_JOURNAL=1` 或（`sd_booted()>0` 且 `JOURNAL_STREAM` 非空且 **`fstat(2)` 是 `S_ISSOCK`**）——shell 常继承 `JOURNAL_STREAM` 但 stderr 是 pipe，不查 socket 会误灌系统 journal；
  模型链日志用 `ModelLogScopeGuard` 保证只有最外层 `ModelRunner::run_once` 打 start/ttft（防嵌套 ModelRunner 重复打不同 total_ms）；任何日志绝不打印 API token。
- **LAP 抓图与视觉验收陷阱**：裸调 `render.snapshot` 返回最近缓存帧并触发刷新——动作后需轮询直到 `frame_generation` 大于 `g0`；`scripts/lap capture` 与 `session` 的 `capture` 已自动轮询到 `> base_generation` 的新帧再保存（返回 `frame_generation`/`base_generation` 可直接断言严格递增）；
  **模态框 Z 序被后画的业务面板盖住时，World 节点和 `act` invoke 测试照样全绿但人看不见弹窗**——模态/弹层/视觉改动必须至少拍一张截图确认像素真实可见；
  默认 dev 构建别假设 PNG 可用（`format=png` 依赖 image 模块）；UI 绘制、命中测试与 World `bounds` 必须读同一批 `xxx_rect()` 布局纯函数（布局同源），
  禁止绘制与命中两套硬编码坐标；弹层滚轮只改偏移不转移焦点，避免视口外幽灵焦点。
- **KWin virtual 帧调度与宿主重绘纪律**：`agency_poll_task` 或周期 timer 里严禁调 `App::request_frame()`（它会重新 post `agency_poll_task` 形成每秒数千次自旋饿死 Wayland dispatch），也不得在无实际变化时强制 `window->request_frame()` 空重绘（会打乱 KWin virtual 按需帧与 `frame_snapshot`，表现为 `frame_pending()` 恒真、`wl_surface_frame` 不再回 `done`、`render provider is not ready`）；仅当 world time 真实变化需同步画面时才调底层 `window->request_frame()`，且不 post `agency_poll_task`；`step` 滚动推进应在 `agency_poll_task` 中当场结算并 `sync_world()`，不依赖后续 `observe.snapshot` 轮询。
- **IME / Wayland / 文本铁律**：只走 `text-input-unstable-v3` v2（不回退 v1、私有 v2 或 X11）；`delete_surrounding_text` 长度是**字节**且选区存在时删除范围覆盖选区；
  `done` 批次应用顺序 preedit 清 → delete → commit → 新 preedit；v2 光标矩形随下一次 `wl_surface.commit` 生效（帧外改 `set_text_input` 需 `request_frame`）；
  `Ui::begin` 过滤 `pressed=false`（release 不当第二次按键）；`wrap_paragraph` 在 UAX #14 无断点超宽时按扩展字素边界回退折行；
  定位源码函数必须读到闭合 `}`（曾因漏读文件末尾 10 行的外扩焦点环多查数轮）；`string_view` 结构字段绝不赋临时 `std::string`（留意 `-Wdangling-assignment-gsl`）；

- **构建与测试目标一致性**：全仓当前未开启 C++ Modules（无 `CXX_MODULES`/`SCAN_FOR_MODULES`）；验证修复必须同时重编测试 target 并确认新二进制生效（防 B-746 拿旧测试假跑），不靠临时改回原文做 A/B 对比。
- **测试底座统一 `tests/testkit`（F3）与 CMake cache 防坑**：写测试统一用 `testkit`（`VirtualKWinSandbox`/`FakeModelServer`/`LapWorld`/`Agent`/`record_repro`/`replay_repro`），**禁止再从其它 `test_jing_*.py` import 脚手架**（14 个原借用脚本已改 testkit）。CMake preset 的 `cacheVariables` 未显式写 `OFF` 的布尔开关会被本地 CMakeCache 历史残留污染（`build-jing-release` 曾残留 `IMAGE=ON` 导致 `jing.agency` 正负分支翻转）——默认开关必须在 preset 里显式写出。
- **假模型断流模拟与日志关联（F3）**：模拟「流中途断掉」必须**只发正文 delta chunk、截掉 `finish_reason`/`usage` 收尾 chunk 并发 TCP RST**（`SO_LINGER` l_onoff=1/l_linger=0 后 close）——若发了 `finish_reason` 或只发温和 FIN，景会按正常完成/正常 EOF 收尾（`r.has_value()` 为 true）而不走 `!response` 断流保全。景回合日志用入口捕获的 `origin_sid` + `t-N`/`t-N-req` 作为 `sid`/`turn`/`req` 关联整轮（含 `model.stream_broken`），`mr_id=mr-N` 作内部 id 字段；`journal_query` 在非 journald/stderr 模式下自动回落读 stderr 日志文件（`JING_LOG_FILE`/`/proc/self/fd/2` 普通文件/`$JING_STATE_DIR/stderr.log`）并输出 `session_id`/`turn_id`/`request_id`/`module` 字段。
- **压测与对账防假阳性/假警报**：
  - 假模型 prompt 里写进完整「完成标记」会随用户消息回显/历史回传造成 0.5ms 假命中——标记/nonce 必须只在模型回复中出现且每次随机，nonce 解析正则包含 `-`；
  - 假模型的 `usage.prompt_tokens` 必须按实际输入规模估算（如 `len(raw)//4`），恒报几十 token 会让自动压缩永不触发、历史涨到上万条撑爆 RSS；
  - 压测「多会话切换/压缩确实压到」必须统计真实成功次数（如 `admin_open_ok > 0`、`admin_compact_ok > 0`），不能只发请求就假设成功（非 owner 会被会话锁拒绝）；
  - 台账对账按**非空 `request_id`** 双向匹配正 token 行（`COUNT(DISTINCT request_id)` 会把空字符串 `''` 也计 1 个 distinct）；假 HTTP 服务只在完整发出 usage 且未 BrokenPipe 时记 completed；
  - `COUNT` 与 token 总量误差都要求严格为 0；
  - 假 HTTP 服务写响应吞 `BrokenPipeError`（客户端取消模型流的正常现象）；
  - **复现包模型回放用按请求顺序索引匹配**（第 N 次请求回放第 N 条录制响应，可宽松校验消息数/工具名并告警），**不做请求体字节 hash 严格匹配**——prompt 含临时路径/`session_id` 每次必变会导致严格匹配必失败（[AgentEval ADR-004](https://raw.githubusercontent.com/AgentEvalHQ/AgentEval/refs/heads/main/docs/adr/004-trace-recording-replay.md)）；副作用重放在干净临时目录沙箱里跑。
  - 长时间内存泄漏判据看**后半程稳态窗口（`t >= 50%`）线性斜率与首尾增量**，不把冷启动 glibc arena 扩展爬坡算进首尾差（同时结合 LSan/ASan 独立验证）；
  - sanitizer（ASan/UBSan/LSan/TSan）压测用**独立构建目录**；LSan 下不能通过 gdb/ptrace attach 后再指望正常 leak 判定（环境限制）。

## 7. 环境角色、打包实测与 CI（按需使用）

- **本机（开发机，`~/jing/libliui`）**：改代码、增量编译、跑测试、`packaging/arch/` 打包都在这里做；**本机绝不执行 `pacman -U` 安装 `libliui`/`libliui-jing`**。
  `libqimen`、`daojiayinpan`、`yinpanqimen-qt`、`tyme4cpp` 同在 `~/jing/` 下。
- **打包硬规则**：只用 `packaging/arch/PKGBUILD`（split 产出 `libliui` 与 `libliui-jing` 两包），不新增 deb/rpm/AppImage/Flatpak；
  `source` 指向**本地 git `main`**（`git+file://...#branch=main`）——**未 commit 的工作区改动打不进包**；
  `pkgver` 恒为 `0.1.0-1`，必须指定干净输出目录 `PKGDEST=/tmp/jing-pkgs-$(git rev-parse --short HEAD)` 并核对新包时间戳与 `sha256sum`，严禁拿目录里旧同名包去装。
- **真实用户目标机 `ssh note`**（`192.168.1.3`，用户 `wrz`，免密，Arch + KDE Plasma Wayland）：把新打的 `libliui` 和 `libliui-jing` **两个包一起 scp** 过去、核对 sha256；
  安装前先停目标机景 GUI 与 `systemctl --user stop libliui-jing-rpc.service libliui-unixd.service`（确认无残留进程防新旧 `.so` 混跑），
  再用**同一条** `sudo pacman -U` 同时安装两个包（`libliui-jing` 依赖精确版本 `libliui`）；装后重启服务/GUI 实测，日志看 `journalctl --user -u libliui-jing-rpc`。
  注意：`note` 上旧的 `deepseek-account.json` token 可能已过期（401 属环境凭证问题，不要误判为代码 bug）。
- **CI 容器 `ssh libliui-ci`**（`192.168.1.1:2222`，root，Arch 容器 4 核 8 GiB，无 `/dev/dri`/Wayland）：与 GitHub Actions CI 一样跑预设矩阵与安装 smoke；
  容器无 Wayland，`jing.*` GUI 测试 Skipped 是设计使然，纯 C++ 单测照跑；拷源码用 `git archive HEAD | ssh libliui-ci 'tar -x -C /root/libliui-ci'`。

## 8. 考古档案与开放讨论索引（按需查阅，非当前契约）

只有在需要追溯「当初为什么这么定、当时踩过什么具体坑、某模块历史实现细节」时才按需阅读以下档案，**平时不要把它们当成当前规则来源**：

- [`docs/history/AGENTS-FULL-LOG-2027-01-02.md`](docs/history/AGENTS-FULL-LOG-2027-01-02.md)：整理前 711 KB 版 `AGENTS.md` 全量原件
  （B-465~B-820、UI 精致化第 1~63 批、R1~R12 每批完整实现细节、前人官方调研链接与实测数字）；
- [`docs/history/JING-BACKEND-AUDIT.md`](docs/history/JING-BACKEND-AUDIT.md)：63 个编号问题证据全集与 R1~R12 路线图逐批验收实测记录（已全部 ✅ 完成）；
- [`docs/history/JING-BACKEND-HANDOFF.md`](docs/history/JING-BACKEND-HANDOFF.md)：审计交接报告与各批施工备忘全集（使命已完成归档）；
- [`docs/history/AGENTS-ROUNDS-2026.md`](docs/history/AGENTS-ROUNDS-2026.md) 与 [`docs/history/README.md`](docs/history/README.md)：2026-12 逐轮记录与全部历史归档索引；
- **当前下一阶段改进工作总图（先读这里知道下一步干什么）**：[`docs/AI-FIRST-ALIGNMENT.md`](docs/AI-FIRST-ALIGNMENT.md)——
  R1~R12 之后的差距清单（全部带 `文件:行号` 证据）与分批施工图（P0 项目自身先落实 Agent First：F1 测试门禁 → F2 `scripts/lap` 重构 → F3 testkit/复现包；随后 P1 LAP 0.3 转换层、P2 多会话地天泰、P3 Grant/Time）。批次进度以该文件第 3 节总表为准；
- 当前各模块契约入口：[`docs/README.md`](docs/README.md)（文档地图）、[`docs/JING.md`](docs/JING.md)（景主书）、
  [`docs/JING-OBSERVABILITY.md`](docs/JING-OBSERVABILITY.md)（日志/台账/对账/压测）、[`docs/AGENCY-PROTOCOL.md`](docs/AGENCY-PROTOCOL.md)（LAP 0.3）、
  [`docs/UNIXD.md`](docs/UNIXD.md)（unixd 0.2）、[`docs/OPEN-QUESTIONS.md`](docs/OPEN-QUESTIONS.md)（尚未拍板的开放项）；
- 项目仓库之外另有一份本地开放探讨笔记（**不入 git、非定稿规范**，记录了 AI First、地天泰、转换层、Grant 与删库讨论的原始对话脉络；正式原则以 `docs/PRINCIPLES.md` 为准）：
  `/home/wrz/notes/景-哲学与实现-地天泰-开放探讨记录.md`。
