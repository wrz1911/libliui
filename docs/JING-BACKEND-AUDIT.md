# 景与 Libliui 后端问题审计与重构路线图（JING-BACKEND-AUDIT）

> 文档状态：**正式施工基准（Living Document）**
> 审计基线 commit：`ccde672`（第 63 批压缩与 RPC 历史紧急修复之后）
> 适用仓库：`/home/wrz/jing/libliui`
> 跨会话交接说明与当前开工指引：[景与 Libliui 后端审计改进 · 新会话交接报告](JING-BACKEND-HANDOFF.md)（环境速查、R1 详细施工图与踩坑备忘）。
> 维护规则：每完成一个改进批次，必须在本文件第 6 节进度表记录状态、commit hash 与验证结果，并同步更新第 3 节对应问题编号的状态。后续后端改进严格按本报告的批次顺序与依赖逐步推进。

---

## 0. 审计范围、方法与证据分级

本次审计覆盖景（Jing）后端全链路及 Libliui 原生支撑层：

- **对话与状态**：`examples/jing/agent.cpp`、`session_store.cpp`、`main.cpp`、`app_window_core.cpp`、`goal.cpp`。
- **存储与数据安全**：SQLite 表结构/事务/索引/FTS5、`session_state.history` 压缩快照、冷归档（`archive`）、artifacts/`blobs`、备份（`backup_agent.cpp`、`backup.cpp`、`git_history.cpp`、`state_backup.cpp`）、会话检索/合并（`session_recall.cpp`）。
- **工具链与进程作业**：shell / shell_tty / 后台 jobs / fs_* 句柄与编辑 / process_* / fs_watch / tool_create 自建工具 / 审批与沙箱（landlock、cgroup）。
- **网络与模型调用**：`src/net/http.cpp`（libcurl 封装）、SSE 解析、超时与取消、重试与 fallback、账号/Files/搜索接口、token 统计与日志。
- **原生服务与 IPC**：`unixd`（`src/unixd/main.cpp` 3475 行、systemd user unit）、`src/unix/` 与 `include/libliui/unix/` C/C++ ABI、远端 Provider 客户端。
- **Agency / LAP 与线程边界**：`src/agency/agency.cpp`、`src/core/detail/agency/`（protocol/world）、世界快照投影（`app_world_projection.cpp`）、UI 主循环与 worker 同步、远端会话客户端（`app_remote_client.cpp`、`app_rpc_server.cpp`）。

审计方式：5 路独立只读源码深读（每路产出带行号的证据清单）+ lead 对跨子系统状态机的独立核查与交叉复核。其中第 62、63 批已配合真实 DeepSeek API 与全新 SQLite 库做过线上实测复现。

**证据标记约定**：
- `[实测]`：已通过真实 API、真实进程运行或脚本等价复现确认的现象。
- `[码]`：已通过源码逐行阅读确认的机制与代码路径（行号对应基线 commit，后续改动可能漂移，以函数名为辅）。
- `[推]`：依据内核、systemd、SQLite、libcurl 语义推断，尚未在本机压测复现，实施前需先验证（文中给出验证方法）。

**总目标与约束**：
1. **用本地算力换效率、换稳定性**：用户明确「本地 CPU/内存/磁盘开销不用省，本来就该充分利用本地计算」。设计优先采用预计算、缓存、并行异步 IO、单写者串行化、内存池、预校验与冗余对账，而不是抠本地资源。
2. **允许大改**：用户明确授权修改架构、数据库 schema、IPC 协议以及公开 ABI（`include/`）。
3. **稳定性优先于前端美化**：本阶段不投入前端视觉工作，所有批次以后端不变量与可测试判据验收。
4. **安全边界**：施工与测试全程不得干扰用户桌面 KWin（以当时实际 PID 为准），集成测试一律在独立虚拟 KWin、LAP（临时状态目录）或 `--mode rpc` 无头环境运行；凭证 token 绝不打印明文（除下述明确授权删除 SQLite 库文件外，不得触碰桌面会话凭证文件 `deepseek-account.json`）。
5. **实验期「零兼容包袱」铁律（2027-01-01 用户当面拍板，优先级高于本文及本仓库任何旧文档中的迁移/shim/保留旧表条款）**：
   - **项目性质与数据定位**：本项目为**纯实验项目**，除作者本人（wrz）外**没有任何用户**；`jing.sqlite3`（含 `-wal`/`-shm`）里的所有会话、事件、历史、索引、归档数据**全部没有保留价值，可以随时直接删除**。唯一需要保留的是登录凭证 `deepseek-account.json`（不是库数据）。
   - **Schema 变更直接删库重建，绝不搞兼容**：凡改动 SQLite 表结构/列/FTS 表/索引布局，直接改最新 `CREATE` 定义并递增 `session_schema_version`（`PRAGMA user_version`）；`SessionStore::open` 已有的「版本不符直接删除库文件重建」分支会自动丢弃旧库。**禁止**编写 `ALTER TABLE` 历史补列迁移、跨版本数据搬迁 SQL、保留旧表只读回退、新旧双写、迁移前备份等一切兼容代码；测试中直接使用全新临时库。
   - **公共 C ABI 与 IPC 协议同样不背旧版兼容包袱**：允许按路线规划直接修改 `include/` 公共 ABI、内部 C++ 接口与 IPC 协议，本仓库内统一重编、目标机两个包一起重装升级。**不维护 0.1/0.2 双协议栈并行解析、不保留 0.1 NDJSON 协议 shim、不为旧二进制写旧符号 shim 包装**。IPC 协议升级直接切换版本串并在 `hello` 握手强校验版本与能力位，不符明确报错拒绝（绝不静默错帧）；公共 C ABI 做破坏性变更时升对应库的 `SOVERSION` 并在 commit message 写明变更点。纯新增且不改动旧布局的 C 函数自然兼容，无需包装。
   - **运行时不变量与「数据兼容」严格区分**：删旧数据是指不兼容旧库文件格式，**绝不等于放松运行时产生的消息不变量**——当前运行中因取消、超预算、length 截断、异常中断产生的孤儿 `tool_calls` 必须由 RAII/配对修复兜死（R1 核心）。

---

## 1. 总体诊断：五个跨子系统「根病」

单点 bug 修不完，是因为以下 5 个结构性根病不断制造新 bug。重构优先消灭根病，而不是在症状上无限打补丁。

### G1. 状态多副本 + 多进程共享同一 SQLite 的架构冲突（地基级）

- **多进程刻意共享一个数据库文件** `[码]`：`main.cpp:2880` 注释明确设计为本地窗口与 `--serve` 远程会话服务器同时运行、共享状态目录与 `jing.sqlite3`；每个 host 窗口使用独立锁文件 `jing-host-<name>.lock`（`app_ui_common.cpp:2233-2239`），`flock` 互不互斥。
- **每进程各持一份内存缓存与一份 Agent** `[码]`：`SessionStore` 缓存 `current_id_`、`entries_`、`history_`、`history_versions_` 及模型/权限设置；写库靠 `MAX(seq)` 撞 UNIQUE 约束后重算（`session_store.cpp:6057-6095`）与 `history_version` CAS 补救。
- **双份模型历史靠调用方手动同步** `[实测]`：`Agent::history_` 与 `SessionStore::history_` 是两份独立 JSON 数组，后者不随 `append()` 更新（`session_store.cpp:1904,4382,6581-6588`）。GUI 靠 `App::persist_agent_history()` 手动同步；RPC 路径此前漏调导致把空数组写库覆盖真实历史（第 63 批已紧急补 4 处同步，但「靠调用方自觉同步两份历史」的结构隐患仍在——任何新入口都可能再次漏调）。
- **事后指纹合并 `merge_diverged_histories` 是数据损坏放大器** `[码][实测等价复现]`：版本号分叉（`cur_version != expected`）时（`session_store.cpp:6497`），取最长公共前缀 `common`，以 `disk` 为底向尾部追加 `local[common:]`（`session_store.cpp:6331-6412`），会产生：
  - **孤儿或错位 tool 消息**：`local` 的 `assistant(tool_calls)` 若因指纹命中 `disk` 旧位置被跳过，而配对 `tool` 结果按 `tool_call_id` 判断不在 `existing_tool_ids` 被追加到末尾，后面隔着其它 user/assistant 消息，下轮必报 API 400；
  - **复活已删历史 / 抵消压缩**：对端做了 `compact` 或 `truncate`（前缀改变，`common` 很小甚至为 0）并推进版本，本端把本地未删的旧历史重新拼回末尾；
  - **多模态消息误互删**：`msg_fingerprint` 只处理字符串 `content`，数组形式的图片/多模态 user 消息 `content` 非 string 时指纹退化为 `"user\n"`，不同图片消息被当成同一条互删；
  - **复杂度 O(N·M)** 全量指纹比对，长会话冲突时极慢。

### G2. 会话归属与异步执行解绑（串台根病）

后端大量使用「执行那一刻去读全局 `current_id_` / `tag->id`」决定写哪个会话、跑哪份定时器，而异步任务（排队消息、后台 job、定时器）创建时没有绑定不可变的归属会话 ID：

- **排队消息无 `session_id`** `[码]`：`main.cpp:1154` 的 `struct QueuedPrompt` 没有 `session_id` 字段。多客户端共用全局 `current_id_` 与同一个 `Agent`；客户端 A 的 prompt 排队后，若期间客户端 B 执行 `session.open` 切走会话，`item.wake` 放行队列时直接把 A 的消息 append 并执行在 B 的会话里（`main.cpp:1535-1560`）。排队期间手动切会话也有同类风险。
- **后台 job 跨会话串台** `[码]`：`Agent::jobs_` 挂在共享 `Agent` 上，`set_history`（`agent.cpp:4090`）不清 jobs；A 会话启动的后台 shell 完成或输出事件触发回调时，RPC（`main.cpp:930,963`）与 GUI（`app_window_core.cpp:10397`）都 `store.append` 到切换后的当前会话 B，B 会话还能 `shell_poll`/`shell_stop` 操作 A 的 job。
- **定时器跨会话触发并覆盖目标会话定时器存储** `[码]`：
  - GUI 部分切会话路径（如 `app_panels.cpp:17` 等）改 `tag->id` 和 history，**未调用 `reload_timers()`** → A 的 `timers_` 留在内存里在 B 会话被 `App::maybe_fire_timer`（`app_window_core.cpp:2929`）触发；持久化时 `timer_save` lambda 又按动态 `store.current_id()`（`tag->id`）写入 `session_timers:<B>`（`main.cpp:3867`），**把 B 自己的定时器列表直接覆盖掉**。
  - 即便调了 `reload_timers()`，它也会把 `timers_` 整体替换为当前会话列表（`agent.cpp:6438`），非当前会话定时器被卸载出内存，离开期间到期不触发。
- **备份队列归属漂移** `[码]`：`job_service.cpp:119,488` 的 submit/retry 使用动态 `current_id()` 改写任务归属会话。

### G3. 回合生命周期「三轨状态」与无锁共享 `Agent`（并发 UB 根病）

- **「假空闲」窗口：业务事件先于线程收尾发出** `[码]`：
  - `Agent::run_turn_impl` 在内部就 `emit(turn_finished)`（`agent.cpp:11264` 等），随后 `run_turn_with_media` 还要执行 `mark_background_jobs`、`cleanup_files`、`cleanup_tool_runs` 并清 `abort_requested_`（`agent.cpp:9213-9222`）；GUI `launch_worker` 等 `run_turn` 返回后才置 `state->finished`（`app_window_core.cpp:2585,2605`）。
  - 但 GUI `drain_events` 处理 `turn_finished` 时**立刻把 `busy_ = false`**（`app_window_core.cpp:10439`），并在 `worker_.join()` 之前调 `persist_agent_history`（`10454`）。`Agent::history()` 返回无锁 `const json&`（`agent.hpp:588-590`）被深拷贝；CAS 合入分歧结果时还会调 `agent->set_history`（`app_window_core.cpp:9229`）写 `history_`——与仍在收尾的 worker 线程并发读写，构成**数据竞争 UB**。
- **三轨状态互相不同步**：`busy_`（GUI 成员）、`running`（RPC 原子布尔）、`state->finished`（worker 内部标记）各自置位；RPC `event` 回调在 `turn_finished` 里先同步写 SQLite 再 `running.store(false)`（`main.cpp:1017-1023`），早于 worker 线程体末尾。
- **RPC 主循环内直接做阻塞/并发操作** `[码]`：
  - `compact` 命令（`main.cpp:1890-1905`）只查 `running`/`queued_prompts`，**不查 `worker.joinable()` 也不 join**，直接在 RPC 主循环线程调 `agent->compact_now()`——既可能和未退出 worker 并发操作同一 `Agent`，又把整个 RPC 主循环（含其它客户端的 `abort`、审批、断开连接、退出信号处理）**阻塞一整次真实模型摘要请求**。
  - `settings.set`（`main.cpp:1964,2057`）只看 `running` 就 `apply_session_settings` → `set_history`；`session.open`（`2456`）在主循环 `worker.join()` 同步阻塞，再同步 `switch_to` + 冷归档解冻 + 解压全量 history；`artifact.read`（`2133-2151`）在主循环同步读最多 16MiB 并 base64。任一慢操作都卡死所有客户端与定时器泵。
- **`timer_pump` 裸指针 UAF 风险** `[码]`：`app_window_core.cpp:2962-2963` 的 timer 泵线程直接读 `unique_ptr<Agent> agent`，而 UI 线程在 `2681,2687` 执行 `agent.reset()`/移动赋值，二者无同步；泵 CV 谓词只看 `stop.stop_requested()`（`2997-3000`），新定时器设置后不唤醒泵，延迟可达 0.5~1s。
- **`Agent` 内部锁覆盖不全**：`Agent` 只有 `event_mutex_`、`queue_mutex_`、`jobs_mutex_`、`timers_mutex_`，**`history_`、`settings_` 等核心字段无锁**；`files_` 是无锁 `std::map`（`agent.hpp:938`）跨线程访问无保护；`spawn_background` 每次新建线程只 push 不回收（`main.cpp:1411`）累积已结束未 join 线程栈；`JingRpcHub::accept_loop` 无连接数上限（每连接 2 线程，`app_rpc_server.cpp:399`）。

### G4. 同步 IO、fsync 与大事务直接放在 UI 主线程和关键读管线程（卡顿根病）

- **UI 主线程每回合末跑重存储收尾** `[码]`：`app_window_core.cpp:10454-10470` 在 UI 线程同步做 `persist_agent_history`（至少 5 次全量 JSON 深拷贝 + 全树比较）、两次 `archive_idle_sessions` 和 `automatic_snapshot`。冷归档全程持全局 `recursive_mutex` 跑跨库大事务且增量≥2000 就做 FTS optimize 和 `VACUUM`（`session_store.cpp:2647`）；快照在 UI 线程做 `probe_reflink`、`SQLITE_CHECKPOINT_TRUNCATE`、`syncfs`（整挂载点刷盘）并 `posix_spawnp("btrfs")` 阻塞 `waitpid`（`storage_capabilities.cpp:70-211`）。
- **history 全量读写放大与 fsync 风暴** `[码]`：`save_history_cas_merge`（`session_store.cpp:6486-6515`）**即使版本号没冲突也先 SELECT 整个磁盘 blob 解压 + `json::parse` 再丢弃**，随后全量 `dump()` + zstd 压缩 + 重写整行 blob + 提交 fsync；外层再叠加多份深拷贝。`append` 每条独立 `BEGIN IMMEDIATE` 事务（`6045-6160`），`operation` 开始/结束各一次 autocommit 且 `finished_at` 变化也触发全字段 FTS 重建（`1191,2965`），单工具往返约 5~7 次 fsync。
- **流式 shell 输出在 `synchronous=FULL` 下逐 chunk 同步落库反压** `[码]`：shell 读管线程 emit 时持 `event_mutex_` 同步跑回调（`agent.cpp:4447,4068`），RPC 每 chunk 写库（`main.cpp:930`）、GUI 在 UI 线程逐 chunk `append`（`app_window_core.cpp:10309`），每次 `fsync` + 脱敏扫描。磁盘写跟不上子进程输出时读管被拖慢 → 管道写满 → 子进程阻塞，且 2s 未结束退化为后台 job。
- **更多 UI 同步阻塞点** `[码]`：
  - 发消息在 UI 同步 `append` + 全量 checkpoint（每会话保留 64 份全量压缩 history，`session_store.cpp:504`；`app_window_core.cpp:2484-2490`）；切会话在 UI 串行存旧 history、`thaw_archived_session` + `load_current`（默认 1000 条事件 + 全量解压 parse history）+ `set_history` 深拷贝（`app_window_core.cpp:1975-2003`）；导出在 UI 逐个 `pread` artifact；启动开窗前主线程同步两轮归档、保留扫描并跑 `git rev-list` 子进程（`main.cpp:3370-3403`）。
  - 面板每 500ms 在 UI 跑全表 `sum(length(text))`（`app_window_core.cpp:7445`）；DB `open()` 同步跑 `quick_check` 与 `VACUUM`（`session_store.cpp:827,2647,2789`）；后台收尾在 UI 线程 `join` worker（`app_window_core.cpp:2722`）。
  - `SessionStore` 所有加锁方法共用一把 `std::recursive_mutex`（`session_store.hpp:612`），worker 持锁跑大事务时 UI 连只读 `current_id()` 都卡锁（`session_store.hpp:258`）。

### G5. 传输与队列缺乏多路复用、无损背压和真实推送（协议与连接根病）

- **模型 HTTP 无连接池、流解析与取消粗放** `[码][实测]`：
  - `src/net/http.cpp` 每次请求 `curl_easy_init` → 阻塞 `curl_easy_perform` → `curl_easy_cleanup`（:215,276,70），无连接池、跨请求 DNS 缓存或 TLS 会话复用；流式回调 `on_chunk` 同时仍把字节全量 append 到 `capture.body`（:90）并 `malloc+memcpy` 返回（流式场景白拷一份全量 body）。
  - `cancel()` 依赖 `XFERINFOFUNCTION` 检查标志：本机 libcurl 8.24 实测静默连接上该回调固定约 **1000ms** 一次，取消最坏约 1s 生效；未单设连接超时（默认 300s）；收到 `[DONE]` 或流内 error 后 chunk 回调仍恒返回 true（`agent.cpp:3637-3642`），服务端挂连接会白等 300s 空闲超时；`web_search`/`web_fetch`/账号请求未设 `cancelled` 回调，取消后最坏卡几十秒至数分钟（多 query 串行）。
- **unixd 协议与线程池瓶颈** `[码]`：
  - NDJSON 协议 `libliui-unix/0.1` **响应无请求 id**，客户端超时或收到超 16MiB 响应后不清缓冲不关 fd（`src/unix/client.cpp:160-162,277-280`）→ 迟到响应使后续请求全部错位且不重连；流式取消直接 `shutdown` 毁连接（:356）。同连接无多路复用，慢命令或 `journal`（可 `timeout_ms=0` 无限）堵死后续请求。
  - 每连接一线程（上限 64）串行处理；文件句柄存连接私有 `RemoteFileSet`（一句柄独占一连接一线程，`file_provider.cpp:398-399`），几十个句柄打满 64 槽拒连；Provider 几乎每次操作新建连接+hello（`file_provider.cpp:607-671`）。
  - 会话输出队列满 256 条**直接杀任务进程组**（`src/unixd/main.cpp:604-609`）而非背压；边推 base64 事件边攒全量捕获、结束再全量回传并 `dump` 后 `parse`，每次 poll 深拷贝。
- **RPC 流式队列丢字挖洞** `[码]`：`app_rpc_server.cpp:105-133` 有界写队列（4096 行 / 8MiB）满时**直接丢弃单条 delta** 而不合并相邻文本，慢客户端流式预览出现无位置标记的空洞。
- **LAP / Agency 假推送与 4MiB 静默漂移** `[码]`：
  - `observe.subscribe` 只置 `subscribed_=true`（`src/core/detail/agency/protocol.cpp:226-235`）；通知只在 `libliui_agency_session_handle_json`（`agency.cpp:2323`）被取走并**捎带在下一次请求的响应里**——纯订阅者不发新请求永远收不到 `observe.event`（与文档承诺不符），客户端被迫全量轮询 `observe.snapshot`（`include` 参数被忽略恒返回全量）。
  - `kServerOutputLimit = 4 MiB`（`agency.cpp:171`）：流水线积压超限直接 `close(fd)`，**不 flush 已生成的 `client.output` 响应**（`1285-1308`），客户端同批响应全丢并超时（此前测试偶发 `ConnectionResetError`/`BrokenPipeError` 的根因）；通知积压 4~8MiB 时 `take_notifications` 已把 `cursor_` 推进到最新，随后被 4MiB 门槛整体丢弃只回 `-32002`，且不触发 `events.dropped`（`protocol.cpp:611-639`）→ **客户端永久丢失该批增量且毫无察觉，World 状态静默漂移**。
  - 无写租约（多客户端 `act`/`input.inject` 交错改同一 UI）；`serve_unix` 用阻塞 socket 无写超时，慢读客户端可永久卡死调用线程。

---

## 2. 目标架构蓝图（大改方向与 ABI 演进策略）

设计主线：**「逻辑单写者 + 会话 Actor 路由 + 不可变快照分发 + 异步 IO 执行池 + 强不变量预校验」**。用本地 CPU/内存/线程预算，把串行正确性和并行吞吐同时做起来。

### 2.1 进程与状态所有权模型（消灭多进程写库脑裂）

- **一个状态目录同一时刻只允许一个写者进程**（后端 Session Host）：
  - 本机桌面形态：近期在 GUI 内嵌的 `SessionRuntime` 内实现逻辑单写者；中期目标为独立常驻 `libliui_sessiond`（GUI 通过本机 Unix socket 连本机 `sessiond`，多窗口、托盘、CLI、RPC 客户端共享同一会话而不争库）。
  - 远端/`--serve` 形态：`--serve` 后端作为该状态根目录唯一 owner（GUI 窗口不再绕过锁直写同一 DB，而是走 RPC 客户端接入）。非 owner 不再自行 `SessionStore::open` 写库。
- **锁与租约**：实例写锁统一为按状态根目录一把唯一的写者排他锁（`jing.writer.lock`），所有写者统一抢同一把；数据库内记录 owner PID/启动时间/心跳租约用于诊断，核心保证来自 OS `flock` 唯一写者锁。

### 2.2 会话路由 Actor 模型（消灭串会话与回合竞态）

- **所有异步工作单元携带不可变 `session_id`**：命令信封 `SessionCommand { session_id, generation, payload }`，覆盖用户 prompt、排队 prompt、job 完成回调、timer 到期、审批回执、标题返回、compact、settings 变更。
- **`SessionActor`**：每个活跃会话独立逻辑邮箱与状态机（`Idle → Running → Cancelling → Cleaning → Idle`）。同一会话严格按邮箱 FIFO 串行处理，**不同会话可在不同 worker 线程并行运行**。执行会话回合时绑定固定 `session_id` 与专属 `Agent`（切会话只是切换前端订阅哪个 `SessionActor` 的投影，不再把一个共享 Agent 的 `history_` 来回换血）。
- **状态机单一事实源**：废除 `busy_`/`running`/`state->finished` 三轨并存；只有 worker 函数体（含 `cleanup_*` 与存储 barrier）**完全退出并 join 后**状态才迁移回 `Idle`。业务完成事件 `turn_finished` 与线程可复用信号 `turn_reaped` 分离。
- **不变量前置校验**：进入持久化或发往模型的消息数组必须通过 `validate_message_invariants`：消息唯一标识、每个 `tool` 的 `tool_call_id` 与对应 `assistant.tool_calls[].id` 严格 1:1 配对、`latest_reminder` 后紧跟 `user`、合法 role 与 UTF-8。校验失败优先补齐取消占位或修复配对，绝不把非法历史发给模型制造 400 死锁。

### 2.3 存储层目标模型（`StorageActor` + 事件溯源增量日志）

- **单写者 IO 线程 + 只读连接池**：
  - 写：唯一 `StorageActor` 线程持有写连接，写操作投递不可变值对象进有界队列，按「满 16 条 / 20ms / 显式 barrier（工具执行前、回合末、进程退出前）」合并单事务批量提交；`PRAGMA synchronous=NORMAL` 配合显式 barrier 处落盘，保证关键数据持久性。
  - 读：`thread_local` 只读连接池（WAL 多读不阻塞写）+ `sqlite3_stmt` 语句缓存；UI 内存缓存改 `std::atomic<std::shared_ptr<const T>>` 不可变快照，UI 读状态零锁读取。
- **模型历史改「增量消息追加 + 周期压缩快照」**：
  - 新表 `session_messages`（append-only）：`(session_id, msg_seq, msg_uuid, role, payload_blob, created_at)`，每条消息 UUID 唯一，只写增量 Δ，不再每轮重写几 MB 全量 JSON。
  - 新表 `history_snapshots`：周期用常驻复用 `ZSTD_CCtx` 物化快照供快速启动；`compact`/`truncate` 以屏障操作记录表达。
  - **永久废除 `merge_diverged_histories` 指纹拼接**；冲突写入在单写者模型下不发生，异常冲突入 `history_conflicts` 隔离表供人工恢复，绝不自动拼坏历史。
- **Schema 与 C ABI / 协议政策（2027-01-01 已按第 0 节第 5 条「实验期零兼容包袱」定稿，取代原迁移/shim 方案）**：
  - SQLite：改结构即递增 `PRAGMA user_version`（`session_schema_version`），版本不符在 `SessionStore::open` 直接删除 `jing.sqlite3` 及 `-wal`/`-shm`/`-journal` 重建全新库（损坏库原有的隔离 rename 逻辑保留仅作排障）。不写迁移 SQL、不保留 `session_state` 旧表回退、不做 `ALTER TABLE` 补列兼容（R5 动存储结构时顺带清理 `ensure_schema`/`migrate_legacy` 遗留的历史补列代码）。
  - 公开 C ABI（`include/`）：允许直接修改结构与函数签名，仓库内全部目标一起重编；破坏性改动升对应 `SOVERSION` 并在 commit message 说明，**不保留旧符号 shim、不搞 `_v2` + 旧 shim 双符号并存**（`docs/ABI-POLICY.md` 的实验性定位与此一致，其中「旧符号保留至少一个发布周期」条款在实验期由本策略明确豁免）。`examples/jing/*.hpp` 内部 C++ 接口直接重构。
  - IPC 协议：`libliui-unix/0.2`、`libliui-agency/0.2` 直接以新版本串替代旧协议处理路径，在 `hello` 强校验协议版本与能力位（capabilities），版本/能力不符明确报错拒绝，绝不静默错帧；**不保留 0.1 双协议栈解析或 0.1 NDJSON 编码 shim**。

---

## 3. 分模块问题清单（编号归档，供批次勾选跟踪）

> 状态说明：`⏳` 未处理 / `🔧` 处理中 / `✅` 已修复验证（附 commit）/ `部分缓解`。编号一经分配永不复用。

### 3.1 历史、存储、数据库、Artifacts 与备份（DB 系列）

| 编号 | 级别 | 问题与代码证据 | 触发场景与后果 | 状态 |
|---|---|---|---|---|
| DB-01 | P0 | `merge_diverged_histories` 指纹拼接（`session_store.cpp:6331-6412`，冲突入口 :6497）[码/实测复现] | 并发写/压缩交叉产生孤儿 tool 400、复活已删历史、多模态图片消息误互删（content 数组指纹退化为 "user\n"） | ✅（R1 本批提交：彻底删除指纹拼接，真分叉保留 disk 已提交单时间线、纯追加取更长者，全路径内存回灌） |
| DB-02 | P0 | `Agent::history_` 与 `SessionStore::history_` 双份手动同步，RPC 曾漏调（第 63 批补 4 处应急）；CAS 分歧时 `persist_agent_history` 回灌 `agent->set_history`（`app_window_core.cpp:9222-9230`）[码] | 任何新入口漏同步即丢历史；合并坏数据回灌 Agent 导致后续每轮持续 400 | 部分缓解 |
| DB-03 | P0 | UI 主线程跑全量 history 多次深拷贝保存 + 两次冷归档 + `VACUUM` + `syncfs` + `btrfs` 子进程快照（`app_window_core.cpp:10454-10470`、`session_store.cpp:2647,6621-6648`）[码] | 每回合结束界面卡顿，慢盘/多文件系统下卡数秒 | ✅（R5 本批提交：新增 StorageActor 单后台维护线程（有界队列、同 dedupe_key 去重、run_barrier、析构 stop/join），GUI 启动/回合末的两次 archive_idle_sessions、automatic_snapshot（syncfs+btrfs 子进程）及启动 prune_state_backups/retain_git_history 与 RPC 对应维护全部移入 StorageActor 后台；GUI 回合末历史落盘移至回合 worker 尾部 save_history_snapshot_for（finished 置位前完成，UI 空闲时历史已落盘），JSON dump/配对修复/ZSTD 压缩全在 store_lock 外做、锁内仅整数版本比对与已压缩 blob 短 UPSERT，UI 见 history_persisted 跳过重复保存；archive_idle_sessions 收候选后放锁逐会话短事务、blob IO 移出锁外，snapshot 锁内仅 PASSIVE checkpoint 锁外跑 btrfs 子进程；VACUUM 改 auto_vacuum=INCREMENTAL+incremental_vacuum。实测 5 万 events+10MB history 下 UI 主线程存储阻塞 P95=0.0513ms） |
| DB-04 | P0 | 全局单 `recursive_mutex` + `synchronous=FULL` + 每 `append` 独立事务（`session_store.cpp:6045-6160`）；`put_artifact`/`read_artifact`/`search` 等不加锁直用 `db_`（`:6674`）及无锁读 `current_id_`（`:2124`）[码] | 慢写卡所有线程；跨线程无锁调用 SQLite/读写 string 构成 UB | ✅（R5 本批提交：PRAGMA synchronous 由 FULL 改 NORMAL（WAL 下断电不损库）；新增 SessionStore::run_write_batch 同事务合批（可嵌套、失败整体 ROLLBACK 并重载内存缓存），RPC tool_call/tool_result 事件与 RPC/GUI prompt_tokens+cursor 设置接入合批；24 个原先无锁公开方法（search/search_operations/put_artifact/add_backup_record/export_* 等）全部补 store_lock 消灭 db_ 与内存成员跨线程 UB；新增 prepared Statement 语句缓存（连接 clientdata 挂接、析构 reset 归还、上限 512、关库前 finalize 清空）。strace -e trace=fdatasync,fsync 实测稳态 100 轮工具往返：基线 FULL(4 独立事务/往返) fsync=401 次，景 NORMAL+写合批 fsync=27 次，下降 14.9 倍） |
| DB-05 | P1 | `save_history_cas_merge` 无冲突也读盘解压 parse 旧 blob（`:6486-6515`）；>64MiB 静默存明文（`:6432`）；checkpoint 每会话保留 64 份全量 history（`:504`）[码] | 写放大 O(H)、fsync 风暴、磁盘膨胀 | ✅（R5 本批提交：save_agent_history_cas 也先只读整数版本不符即 ROLLBACK 不读旧 blob；compress/decompress_history 改 thread_local ZSTD_CCtx/DCtx 复用（压缩 level 1 吞吐优先），save_history_cas_merge 全程只做 1 次 dump 复用指纹与写库；write_session_state_row 与 checkpoint 压缩失败不再静默写明文直接返回 false；新增 last_saved_hist_fp_ 指纹缓存同版本同内容跳过重压缩与全量重写；checkpoint 在 64 份数量上限外新增单会话 64MiB 总压缩字节预算（保底最新 8 个恢复点）超预算裁最旧） |
| DB-06 | P0 | 冷归档跨库非原子（主库 WAL、归档库 rollback journal，ATTACH 跨库事务掉电不保证原子；SQL 未加 `archive.` 前缀，`session_store.cpp:1823,4416-4565`）；手动归档只改标志不搬数据、冷归档搬数据不改标志，UI 按标志过滤致视图错位；thaw 撞主键会话永远打不开；删除会话漏删 `archived_*` 表/FTS（`:2566-2585`）致已删仍被搜出（`:6804`）[码] | 掉电丢事件、thaw 死锁会话、归档 UI 错乱、删除残留可搜出 | ✅（R5 本批提交：冷归档改两阶段可恢复协议——阶段 1 只写 archive.* 单库原子提交（全 INSERT OR IGNORE 幂等+行数校验）、阶段 2 只写 main.* 单库原子事务插映射+置 sessions.archived=1+删源，thaw 反向先写回主库（INSERT OR IGNORE 防主键冲突卡死、保留原 history_version）再删归档副本，掉电中断不丢主库数据且重跑幂等；归档业务 SQL 全显式 archive. 前缀；归档库独立 user_version（archive_schema_version=3）不符直接删归档库重建、开 WAL+synchronous=NORMAL、删最后一处历史 ALTER，主库删库重建时同步删归档库文件；新增启动 reconcile_archive_state 无损对账去重清孤儿映射；set_archived(false) 对已冷归档自动 thaw、reload_sessions 视图取 MAX 统一标志；delete_session_tree 清光 archive.archived_* 4 表、映射与全部 FTS（独立 backups 仍保留）） |
| DB-07 | P1 | Artifacts 无引用表：仅 `text/*` 去重；删除只查无索引 `events.artifact_id`（全表扫）且漏查 history 内 media；桌面截屏只留最新 2 张直接 unlink（`app_world_projection.cpp:2038`），history 仍引用旧图（`session_store.cpp:5994`）致后续轮降级占位；配额满 >16KB 原文静默砍成 2KB 预览（`:6080`）；blobs 写后未 fsync 目录（`:5729`）[码] | 模型上下文里的图片莫名消失；大工具输出静默丢原文；掉电 blob 悬空 | ⏳ |
| DB-08 | P1 | `session_merge_json` 只往 `events` 追加不更新模型 history（`session_recall.cpp:453-457`），且逐条独立事务非原子 [码] | 合并会话 UI 看得到模型看不到；中途失败留半截、重试重复插入 | ✅（R5 本批提交：新增 SessionStore::merge_events_atomic 单 BEGIN IMMEDIATE…COMMIT 事务内通过 insert_event_in_tx 写目标 events + 写 app_settings 幂等键 + 同步合并上下文到目标模型 session_state.history（history_version+1 并 repair_tool_pairing，只写模型上下文不往 events 塞说明行），失败整体 ROLLBACK 零半截、同范围重试命中幂等键不重复插入；session_merge_json 改先按 artifact_id 补全文再一次调原子接口并返回 history_synced:true） |
| DB-09 | P1 | FTS 为普通非 external-content 表手工同步；operation 更新 `finished_at` 也全字段重建 FTS（`:1191`）；检索 <3 码点或 FTS 空结果走 `LIKE '%..%'` 全表扫且只搜 2KB preview 漏全文（`:6783,6837`）；`UNION ALL` 后统一排序未先 LIMIT [码] | 中文 1~2 字搜索全库慢扫且漏结果；写放大 | ✅（R5 本批提交：events 与 archived_events 新增 preview 列存展示预览、text 列存全文（展示 3 处 SQL 用 COALESCE(NULLIF(preview,''),text) AS text 保持返回 preview 不变）；4 张 FTS（events_fts/operations_fts/archived_events_fts/archived_operations_fts）全部改 external-content 并配 AFTER INSERT/DELETE('delete')/UPDATE OF 列 WHEN 值变化触发器（update finished_at 等非索引列不再重建 FTS），删净全部手工 INSERT/DELETE FTS 代码，FTS5 官方 integrity-check 在单测/LAP/真实 API 全过；搜索全部改显式 main./archive. 前缀子查询（MATCH/bm25/snippet 操作数用裸表名）、过滤下推内层、UNION ALL 各分支 SELECT * FROM(...) 派生表先 LIMIT 再合并排序；1~2 字改走 (ts DESC,id DESC) 索引倒序+instr 搜全文（不 lower 不 LIKE 通配，命中 preview 后内文），≥3 字 FTS 空结果不再全表重扫；实测 5 万 events 2 字搜索 0.08ms） |
| DB-10 | P1 | 备份一致性：`git_backup_mutex` 仅进程内（`backup.cpp:22`），`git_history.cpp:303-311` 轮转不持锁 rename 活动 bare 库；`before_tool` 同步全工作区 `git add -A`+commit（`backup.cpp:320`）；`state_backup` 先备主库再 blobs 再归档库非同一时刻快照（`state_backup.cpp:357-392`），blobs 仅按 size 硬链接（`:249`）[码] | 并发备份/轮转损坏 git 库；工具前全仓 commit 卡回合；跨库备份恢复错位 | ⏳ |
| DB-11 | P2 | DB 未设 `auto_vacuum`/`wal_autocheckpoint`；语句每次临时 prepare/finalize 无缓存（`session_store.cpp:416`）；`summaries_` 缓存无 `data_version` 失效检测；`events` 缺 `artifact_id`/`kind` 索引；PRAGMA 现状 WAL、`synchronous=FULL`、cache_size=64MiB、mmap_size=256MiB、busy_timeout=5s（`:917`）[码] | 文件只涨不缩；prepare 开销；多窗口列表陈旧 | ✅（R5 本批提交：ensure_schema 前设 PRAGMA auto_vacuum=INCREMENTAL 并改 incremental_vacuum 替代整库 VACUUM；显式 PRAGMA wal_autocheckpoint=1000 与后台 PASSIVE checkpoint；加入 prepared Statement 语句缓存（上限 512、连接关闭前清空）；summaries_ 缓存加 PRAGMA data_version 失效检测（外部连接写库后 sessions()/sessions_snapshot() 自动 reload）；补 events_artifact_id 部分索引、events_kind 索引、events_ts(ts DESC,id DESC) 复合索引及归档对应索引） |

### 3.2 会话并发、生命周期与 RPC 多客户端（CC 系列）

| 编号 | 级别 | 问题与代码证据 | 触发场景与后果 | 状态 |
|---|---|---|---|---|
| CC-01 | P0 | 排队消息 `QueuedPrompt` 无 `session_id`（`main.cpp:1154`），放行按动态 `store.current_id()` 写库与执行（`:1535-1560`）[码] | 排队期间切会话或另一客户端 `session.open`，消息串入别的会话执行 | ✅（R2 本批提交：`QueuedPrompt` 记录入队 `session_id`，放行不一致时完整 `switch_to+apply_session_settings` 切回归属会话执行；移除 turn_finished 回调提前 `running.store(false)` 斩断假空闲切走窗口，`session.new/open/fork` 同时拒队列非空） |
| CC-02 | P0 | `Agent::jobs_` 跨会话共享不隔离；后台 job 输出/完成事件写当前 `current_id()`（`main.cpp:930,963`、`app_window_core.cpp:10397`）[码] | A 的后台任务日志/结果串进 B 会话历史；B 可 poll/stop A 的任务 | ✅（R2 本批提交：ShellJob 记不可变 `owner_session_id`，事件携带归属 sid 并用现成 `SessionStore::append_to` 定向写归属会话 events（不碰 current_id_ 与模型 history_）；shell_jobs 按会话过滤，poll/stop/input/signal 校验属主拒绝跨会话操作） |
| CC-03 | P0 | GUI 部分切会话路径不 `reload_timers()`，`timer_save` 按动态 `current_id()` 写 `session_timers:<id>`（`app_panels.cpp:17`、`main.cpp:3867`）；非当前会话 timer 卸载出内存（`agent.cpp:6438`）[码] | A 定时器在 B 会话触发并覆盖 B 定时器存储；离开会话的提醒漏触发 | ✅（R2 本批提交：`timer_load/save(sid,…)` 绑定显式 sid 绝不动态读 current_id/tag->id；Timer 带归属 sid 且按桶驻留切会话不卸载其它会话桶，`persist_timers_for(sid)` 只写被改动桶；非当前会话定时器到期用 append_to 定向写归属会话事件流而不偷切前台跑模型） |
| CC-04 | P0 | 「假空闲」窗口：`turn_finished` 在 `run_turn` 内部 emit（`agent.cpp:11264`），UI 提前 `busy_=false` 并在 join 前深拷贝无锁 `Agent::history()`/调 `set_history`（`app_window_core.cpp:10439,10454`）；RPC `turn_finished` 提前 `running.store(false)`（`main.cpp:1017-1023`）[码] | UI 主线程与 worker 收尾（cleanup 等）并发读写 `Agent` 状态，数据竞争 UB | ✅（R3 本批提交：`history_`/窗口游标/last_prompt_tokens 加 history_mutex_ 且 `history()` 返回加锁快照；GUI turn_finished 只置标记，drain 确认 worker_state_->finished 后 join 再做持久化/清 busy_/退回排队，后台回合同理由 drain 扫描 finished 收尾；RPC 新增 turn_loop_active 区分循环活跃与线程收尾，消除 turn_finished 后 0.14ms 窗口把新 prompt 吞进已结束回合 pending_messages_） |
| CC-05 | P0 | RPC `compact`（`main.cpp:1890-1905`）不查 `worker.joinable()`、不 join，直接在 RPC 主循环同步跑 `compact_now()` 模型请求；`settings.set` 只看 `running`（`:1964`）；`session.open`/`artifact.read` 主循环同步阻塞 [码] | 与未退出 worker 并发改同一 `Agent`；一次摘要期间整个 RPC server（含 abort/退出）卡死 | ✅（R3 本批提交：RPC compact 改异步 worker 线程执行、主循环不阻塞，完成后经 post_to_main_loop 用 respond_to 给原请求连接回带 compacted 标志的 response（协议兼容）；settings.set/compact 先 reap 收尾并做队列/join 保护；artifact.read 改有界池异步读并补 read_artifact 锁后 post 主循环回指定连接） |
| CC-06 | P1 | `timer_pump` 线程裸读 `agent` unique_ptr 与 UI `agent.reset()` 无同步（`app_window_core.cpp:2962,2681`）；CV 谓词不监听新 timer 配置（`:2997`）[码] | 潜在 use-after-free；新定时器唤醒延迟最高约 1s | ✅（R3 本批提交：`App::agent` 与 `BackgroundTurn::agent` 改 shared_ptr，泵线程锁内拷副本后使用、4 处指针变更同锁保护；新增 timer_generation_ 代际计数（先快照再算 due）+ CV 谓词监听代际 + GUI timer_save 成功 notify_timer_changed 立即唤醒泵；shutdown 改先 request_stop 后 notify_all） |
| CC-07 | P1 | 多客户端共享全局 `current_id_` 与单一 `Agent`；`spawn_background` 线程只 push 不 join 回收（`main.cpp:1411`）；`JingRpcHub::accept_loop` 无连接数上限（`app_rpc_server.cpp:399`）[码] | 多客户端互抢当前会话；高频后台任务累积线程栈与句柄耗尽 | 部分缓解（R3 本批提交：spawn_background 改固定 4 线程 + 容量 64 有界队列线程池，满则回繁忙错误、退出统一停止 join；JingRpcHub accept_loop 加最大连接数上限（默认 64，JING_RPC_MAX_CLIENTS 可调）并在超限时不启线程直接关 fd、断连回收名额；剩余多客户端共享单一 Agent/current_id_ 待后续 SessionActor 多实例架构） |
| CC-08 | P2 | `Agent::files_` 无锁 map（`agent.hpp:938`）；`RemoteSessionLink::stop` 只 SIGTERM 就无超时 join/waitpid（`app_remote_client.cpp:137-147`），`read_fd_` 锁外写与锁内读有丢失唤醒隐患 [码] | 句柄表竞争；ssh 子进程不退导致 GUI 关闭永久挂起 | 部分缓解（R2 本批提交：`Agent::files_` 改为 shared_ptr 值 + 纯叶子 `files_mutex_`，锁内仅拷 shared_ptr/增删 map、放锁做 IO，消除无锁 map 竞争与并发 erase UAF；剩余 RemoteSessionLink::stop 超时回收与 read_fd_ 丢失唤醒隐患留后续） |

### 3.3 模型网络、SSE 流式、重试与统计/日志（NT 系列）

| 编号 | 级别 | 问题与代码证据 | 触发场景与后果 | 状态 |
|---|---|---|---|---|
| NT-01 | P0 | 孤儿 `tool_calls` 先写 history（`agent.cpp:11234`），取消或超工具预算直接 return false（`:10282-10288`、`:10437-10449`）不补配对 `tool` 结果；`context_history` 只滤首部孤儿 tool [码] | 多工具回合中途取消/超限后，该会话后续每次请求必返 API 400 永久卡死 | ✅（R1 本批提交：execute_tool_calls RAII ScopeGuard 全提前返回/异常补齐 + set_history/compact_context/rebuild_messages 三关口配对修复） |
| NT-02 | P0 | 流中断丢弃全部已生成内容（`http.cpp:283-293` 非 OK 丢弃局部 stream 缓冲；`agent.cpp:3643-3669` 返回错误串）；UI 清空预览（`app_window_core.cpp:10115`）；非 2xx SSE body 先触发 `on_delta` 后报错（`agent.cpp:3697`）[码] | 长文输出九成断流即作废重跑、重复计费；网关错误文本闪现又消失 | ✅（R4 本批提交：http.cpp 在 header/首块查 CURLINFO_RESPONSE_CODE 判定非 2xx 后只收完整错误 body 不喂 on_chunk；非用户取消且非 idle_timed_out 的真 TCP 断流若已有纯文本则剥除 tool_calls 保全为 finish_reason=length（partial_stream_preserved）并提示未盲目整轮重试重烧；空闲超时保留原超时失败契约） |
| NT-03 | P1 | 取消靠 `XFERINFOFUNCTION`（本机实测静默连接约 1000ms 一次回调）；未单设 connect timeout（默认 300s）；收到 `[DONE]`/流内 error 不短路（`agent.cpp:3637`）；`web_search`/`web_fetch`/账号请求未设 cancel 回调（`agent.cpp:3791,3913`、`deepseek_account.cpp:299`）[码/实测] | 停止按钮反应慢约 1s；搜索取消卡几十秒；收到结束标记仍挂到空闲超时 | 部分缓解（R4 本批提交：web_search/web_fetch 接取消回调并前置查取消；CURLOPT_CONNECTTIMEOUT_MS=min(timeout,10s)；SSE 收到 [DONE] 或流内 error 立即 on_chunk 返 false 短路、http.cpp 将主动短路的 CURLE_WRITE_ERROR 归正常完成；ModelRunner 退避改真 CV 立即唤醒。账号/files 独立取消回调与 <10ms 原生异步取消留 R10） |
| NT-04 | P1 | 对不可重试 400/401/402 内层 break 后仍切下一候选模型（`model_runner.cpp:257-315`），末候选错误覆盖主根因（`:208`）；退避 `sleep_for` 不可取消（`:289`）；联网问答（`agent.cpp:10122`）与摘要（`:7051`）无重试无 fallback；`Retry-After` 只认数字秒（`:589`）；`usage["provider"]` 恒取 `settings_.provider`（`:11209`）[码] | 401 换同账号模型再失败、掩盖根因；联网模式一次 429 整轮失败 | 部分缓解（R4 本批提交：ModelRunner 新增 same_provider_route 拦同 provider 400/401/402 内层 break 后盲切候选（503 与同/跨 provider 过载切换保留）；退避改真 CV 锁内置 backoff_cancelled_ 后 notify_all（Agent::cancel/request_abort 经 active_runner_ 调 cancel_backoff 立即唤醒）；摘要（保留 settings.summarize 测试 hook）与联网问答纳入 ModelRunner 统一重试；Retry-After 支持数字秒 + IMF-fixdate/RFC850/asctime HTTP-date（0..120s）。各候选错误汇总列表与 usage[provider] 动态校正待后续） |
| NT-05 | P1 | 摘要 DeepSeek 不开 `include_usage`（`agent.cpp:7030`），Kimi 的 usage 也被丢弃（`:7057`）；`web_search`/`fetch`/`files`/`models` 无指标；未采 `CURLINFO` 各阶段计时 [码] | 摘要/分块多次计费在回合统计里完全漏掉；网络握手占比不可知 | 部分缓解（R4 本批提交：摘要 include_usage 恒 true；新增 usage_ledger 表与 SessionStore::record_usage_ledger 单事务批量落库（session_schema_version 升 2、user_version=2 直接删旧库重建），记录 main/summary/merge/web_chat 每次尝试的 prompt/completion/cached/total tokens、elapsed_ms、http_status、ok、request_id、显式 session_id；usage 事件附 summary_* 增量供 GUI 累加进回合 token 与缓存命中率而不污染主 prompt_tokens 上下文占用口径。web_*/files/models 指标与 CURLINFO 各阶段计时留 R10） |
| NT-06 | P1 | SSE `erase(0, n)` O(n²) 搬移（`agent.cpp:3293-3305`）；工具增量反复构造+dump JSON（`:3523`）；`tool_call_delta` 未入 `delta_only_batch`（`:9774`）每 delta 触发整帧重绘；流式仍全量捕获 body（`http.cpp:90,303`） [码] | 长流 CPU 浪费、工具参数阶段界面频繁整帧刷新 | 部分缓解（R4 本批提交：SSE line_ 改 line_pos_ 偏移 + memchr 切行去 O(n²) erase 并处理 finalize 残余。工具增量反复构造/dump JSON、delta_only_batch 合批、流式全量捕获 body 留 R10） |
| NT-07 | P1 | HTTP 每次 `curl_easy_init/cleanup` 无连接池/共享 DNS/TLS 复用（`src/net/http.cpp:215,276`）；`web_search` 多 query 串行（`agent.cpp:7895`）[码] | 每次多付 TCP+TLS 握手；多查询搜索延迟叠加 | ⏳ |
| NT-08 | P1 | RPC writer 队列满按条丢弃 delta 不合并（`app_rpc_server.cpp:105-133`）；writer 逐行 poll+write 不拼批（`:304-320`）[码] | 慢客户端流式回复出现空洞缺字 | ✅（R4 本批提交：RPC droppable 队列满优先合并队尾同 event 相邻 delta（新建 shared_ptr 替换 back 不原地改广播共享串、校验合并后 ≤8MiB），失败才回退 dropped++；writer 单次批量取 ≤64 条或 ≤256KB 拼批一次 write_line。实测慢端慢速持续读下 30000 段小 delta 触发合并（实收 17656 帧）拼接 1890000 字节逐字节完全相等） |
| NT-09 | P2 | 日志仅同步 `std::println(stderr)`（`src/core/detail/core/log.cpp:15`），`min_level` 非原子且 warn/error 不检查级别（`core/log.hpp:20-38`）；cgroup 每次创建/附加打 stderr（`agent.cpp:453,518`）；GUI stderr 多被丢弃 [码] | 日志格式化开销与噪声；线上现场难追溯 | 部分缓解（R4 本批提交：内部 log.hpp min_level 改 std::atomic<Level> 且 warn/error 先判级别再 format（默认 info 行为不变，不动公共 ABI）；JING_DEBUG_CGROUP 仅非空且非 "0"/"false" 时打印 stderr。异步 MPSC 日志队列与 sd_journal 后端留 R12） |

### 3.4 工具链、Shell/作业、文件与自建工具（TL 系列）

| 编号 | 级别 | 问题与代码证据 | 触发场景与后果 | 状态 |
|---|---|---|---|---|
| TL-01 | P0 | 孙进程漏杀：只在主 pid 未回收时发信号，主 bash 退出后孙进程持管固定等 500ms 且误标截断（`src/unix/unix.cpp:708-750`）；同时取消直接退出不补杀；`setsid` 逃逸；管道无 CLOEXEC（`landlock_sandbox.cpp:263,403-425`）[码] | 孤儿进程残留占端口/CPU；正常命令被误报 truncated；fd 泄漏给子进程 | ✅（R6 本批提交：unix.cpp 与 landlock_sandbox.cpp 管道全改 pipe2(O_CLOEXEC)；run_shell 开启 PR_SET_CHILD_SUBREAPER 并通过 /proc BFS 维护本 shell tracked 后代集合（含 reparent 后跟踪、发信号核对 start_time 防 PID 复用误杀、只对 tracked pid 非阻塞 waitpid 收割不误收并发 job 子进程）；循环严格以管道 EOF 退出不再因主进程 reaped 提前 break 漏杀，超时/取消即使 reaped 也执行 SIGTERM→200ms SIGKILL 升级并每 500ms 补杀；正常结束宽限后清理持管孙进程再读 EOF，去掉强关管时强标 Capture.truncated=true 的误标（truncated 现仅由字节超上限置位）；沙箱超时/取消发信号移出 !exited 限制且 150ms 后先杀组释放写端再读 EOF。test_unix.cpp 新增 setsid 逃逸孙进程正常结束被清理且 truncated==false、取消时普通孙与 setsid 逃逸孙全灭实测全过） |
| TL-02 | P0 | `tool_create` 仅验 schema 是对象类型（`tool_store.cpp:243`）入参不校验；工具名允许与内置 `process_list` 等重名并被内置分支遮蔽（`:26`）[码] | 坏 schema 入库后所有后续模型请求 400；自建工具命名冲突不可预期 | ✅（R1 本批提交：schema 递归元校验+入参校验+全内置名查重拦截，并在发往模型的工具表出口过滤存量坏 schema/重名自建工具） |
| TL-03 | P0 | 远端 unixd 队列满 256 条直接杀任务（`src/unixd/main.cpp:72,604-609`）；`shell.poll` 不校验属主且共享弹出队列互偷事件（`:1124-1175`）[码] | 日志突发误杀长任务；多客户端互相吞输出 | ⏳ |
| TL-04 | P1 | 自建工具按 name 排序插中段（`tool_store.cpp:226`）；版本号 `(vN)` 拼进描述（`:352`、`agent.cpp:6768`）；每模型步全量重读磁盘 manifest 深拷贝（`agent.cpp:10623`）[码] | 新增/修改一个自建工具即打断整段前缀缓存 | ✅（R6 本批提交：ToolStore::reload 保持 append-only 顺序——已有工具保留原位仅刷新字段、新增自建工具追加末尾绝不按 name 插中段，并加 manifest mtime/size/列表签名缓存未变时微秒级短路不再每模型步重读磁盘 JSON；dynamic_tools 自建段按 ToolStore revision 缓存且描述不再拼 (vN) 版本号（版本仍由 tool_list 返回）。采用 append-only 尾部追加替代硬回合冻结以保留现有「同回合下一 step 新建工具可见」测试契约。真实 DeepSeek API 实测：只改脚本 tool_update 后下一轮前缀命中率 97.71%、新建字典序第一的工具 r6_aaa_first 后下一轮前缀命中率 97.40%，均远超 >90% 指标） |
| TL-05 | P1 | `tool_create` 双层 bash 包装：默认无超时（`agent.cpp:4357`）、只读模式禁用（`:7499`）、审批串含自增路径使信任永不命中每次弹窗（`app_window_core.cpp:2121`），审批只见包装串不见脚本正文 [码] | 审批轰炸、超时失控、安全审批失效 | ✅（R6 本批提交：validate_tool_arguments 补全嵌套 required、数组 items 逐元素校验、additionalProperties:false 拒绝多余键、depth>32 拒绝不再放行；自建脚本默认超时 60s（可用 JING_TOOL_SCRIPT_TIMEOUT_MS 1000..300000 覆盖）不再无总超时；审批改为给 approval_ 传含工具名/脚本 FNV 哈希/入参/脚本正文的固定格式串（不含自增 args 路径，RAII 保护恢复原审批文本），既能在弹窗看到脚本正文又让同版本重复调用命中信任不弹窗、改脚本后旧信任自动失效。只读禁用与 /bin/bash 调脚本包装作为安全与兼容策略保留；LAP 端到端实测首次见 ALPHA 正文、remember 后同脚本 0 审批、改 BETA 后重新弹审批见新正文） |
| TL-06 | P1 | 输出预算冲突：24000 字节内联 vs 8192 折叠阈值且不含 shell（`memory_service.cpp:407-424`），8K~24K 被砍成头 1200+尾 800；包装前后及超 16KiB 共三次 `put_artifact`（`session_store.cpp:5729` 等）[码] | 预算内输出被二次折叠丢中间内容；重复哈希与写盘 | ✅（R6 本批提交：统一内联预算阈值 24000——tool_result_preview 阈值由 8192 改 24000，8K~24K 工具输出（含 shell）完整保留原文不再被砍成头 1200+尾 800；shell_result_text 改 stdout+stderr 合并 24K 总预算一次定型并附 artifact_id:，超限只存 1 份原文 blob；tool_result_preview 对已带 artifact_id: 的定型结果只提取已有 id 封装标准 JSON 引用格式（含 artifact_id/preview_head）绝不重复 put_artifact，兼容 RPC 折叠契约；SessionStore inline_text_limit 16KiB 提到 32KiB 使 ≤24K 定型文本入库不再触发第 3 次存 blob；put_artifact 新写 blob 补 blobs 目录 fsync。实测 20KB 输出完整连续入 history_ 不被二次折叠） |
| TL-07 | P1 | 后台 job 结果完成按值深拷贝驻留（`agent.cpp:4590`），不被 poll 永不移除（仅 :4595,4662,4719 删）；`ensure_utf8` 非法字节走 dump+parse（`:2515`）；jobs 纯内存不落库 [码] | 后台任务堆积吃内存；重启后后台作业记录消失 | ✅（R6 本批提交：ShellJob 记 finished_unix_ms 并新增 reap_idle_jobs（完成超 5 分钟 TTL 与已完成上限 32 个回收，绝不删运行中 job）防不 poll 永久驻留；poll/stop/observe 读取 job->result 改 std::move 消除按值深拷贝；ensure_utf8 改线性 UTF-8 校验替换 U+FFFD 替代 json::dump+parse 往返；后台 job 经新增 job_store_create/finish/recent 回调（RPC 与 GUI 均已接）写入 jobs 表（结果带 artifact 引用不超 8MiB），shell_jobs 返回新增 persisted_jobs 历史字段、UI 任务面板 refresh_jobs_snapshot 按 call_id 跳过内存仍在的 shell job 避免重复成行且重启后历史持久化 shell 记录仍可见） |
| TL-08 | P1 | `fs_edit` 校验后写临时文件+fsync 再 rename（`file_provider.cpp:573-599`）窗口可被覆盖；全文重读两遍哈希两次；`fs_write` 默认 offset=0 覆盖开头（`agent.cpp:5418`）；远端每操作新建 socket（`file_provider.cpp:610`）[码] | 并发外部写有覆盖竞态；远端编辑慢且易误覆盖 | 部分缓解（R6 本批提交：本地 replace_in_directory 在临时文件 fsync/close 后、紧贴 renameat 前新增 fstatat 版本末检（inode/device/size/mtime/ctime 与 expected 比对），不一致删临时文件拒绝覆盖；工作区外 fs_edit 改走 replace_checked 同样末检；fs_write 非空文件未显式传 offset 时拒绝覆盖开头并提示显式指定。远端 file_provider 每操作新建 socket 与远端 unixd stage rename 窗口留 R8 远端连接池/协议批处理） |
| TL-09 | P1 | `process_list` 全扫 /proc 后才按 PID 截前 50（`src/unix/process.cpp:24-90`、`agent.cpp:6490`）漏新进程；`environment` 每次扫 PATH 数百次 access（`src/unix/unix.cpp:164-182`）[码] | 进程列表多老进程；环境探测慢 | ✅（R6 本批提交：新增内部 scan_recent_processes(limit) 先列 /proc 数字 pid 降序排只对前 limit 个调 read_process_info 补详情，Agent::process_list 与 unixd process.list 均改用它（默认返回最新进程不再截 PID 最小最老的 50 个）；unix.cpp find_executable 加 thread_local PATH 查找缓存（PATH 变化自动清空、正命中复核一次 access、负缓存 1s TTL）减少 environment 数百次重复 access；实测 process_list 能列出刚 fork 的新高 PID） |
| TL-10 | P2 | 备份队列 worker 每 500ms 空醒且去重前先算配置（`job_service.cpp:384-391`），结果 >8MiB 直接丢弃（`:666`）[码] | 空转 CPU；备份结果无声丢失 | ✅（R6 本批提交：AsyncBackupJobs::recover_queued_jobs 循环开头先锁内预检 tracked_jobs_ 已跟踪即跳过（不解析 request/不查 backup/不算 config），入队前先原子 insert 占位去重成功后再算 config_factory_()；worker 空醒 wait_for 由 500ms 拉长到 1500ms（内部 submit/notify 仍即时唤醒）；任务结果 >8MiB 改为写 put_artifact 存全文 blob 并在 jobs.result 存 stored_as_artifact 引用描述，不再置 ok=false 丢弃结果） |

### 3.5 `unixd` 与 Libliui 原生服务层（UX 系列）

| 编号 | 级别 | 问题与代码证据 | 触发场景与后果 | 状态 |
|---|---|---|---|---|
| UX-01 | P0 | 文件锁裸阻塞 `flock(LOCK_EX)` 无超时不查断开（`src/unixd/main.cpp:2554-2565`），客户端 15s 超时放弃；同连接重复锁同路径自死锁 [码] | 每次锁超时留一个永久卡 flock 的线程与 fd；积满 64 槽全服务拒连 | ✅（R7 本批提交：RemoteFileSet 锁表改为 locks(handle->key) + locks_by_key(fd,count) 可重入计数，同连接同路径重锁计数+1立即返回不阻塞自死锁、每 fd 只关一次；flock 改 LOCK_EX|LOCK_NB 非阻塞重试（20ms 间隔），支持请求 timeout_ms 默认 5000ms（上限 60s）超时返回 EBUSY 释放，等待中每轮查 peer_closed(fd)/shutting_down/stop_requested 客户端断开立即 close 退出；断连统一由 ~RemoteFileSet 释放全部锁。新增 CTest unixd.r7_stability 实测 80 并发抢同一文件锁在 1.13s 内全部收到超时响应零挂死、holder 断连后新连接立即拿锁、后续 40 短连接全握手不拒连） |
| UX-02 | P0 | `accept4` 非 EINTR 错误直接 break 并 `return 0`（`src/unixd/main.cpp:3415-3420,3474`），systemd `Restart=on-failure` 不拉起；每轮只 accept 一个；无 `LimitNOFILE` [码] | 瞬时 EMFILE 就退出且 systemd 不重启，杀掉全部远端会话 | ✅（R7 本批提交：监听 socket 改 SOCK_NONBLOCK 并 backlog 16→128（probe 客户端 socket 保持原阻塞），accept 改内层 for(;;) drain 至 EAGAIN/EWOULDBLOCK；EINTR/ECONNABORTED 继续 accept，EMFILE/ENFILE/ENOBUFS/ENOMEM 指数退避 10ms→1000ms 打印限速诊断后回外层继续服务绝不退出进程，未知 accept/poll 错误同样退避重试不 break；仅在收到信号 stop_requested 时退出；启动 setrlimit 提 soft fd 至 min(hard,65536) 并给两个 unit 补 LimitNOFILE=65536。实测 soft/hard fd 限 36 注入 60 并发塞满 fd 触发 EMFILE，unixd PID 不变存活且释放后恢复 accept 新客户端） |
| UX-03 | P0 | 取消只杀主 pid，主 shell 回收即停发信号（`src/unixd/main.cpp:812-840`、`src/unix/unix.cpp:717-740`）；cgroup 失败静默裸跑（`main.cpp:194-202`），cgroup 生效 release 又无条件 `cgroup.kill` 误杀后台守护（`:318-321`）[码] | 孤儿孙进程逃逸或合法后台守护被误杀 | ✅（R7 本批提交：PTY 路径 run_pty_session 去掉 while(!reaped) 回收即停发信号的缺陷，改为信号/读 master 统一循环，主进程退出后给 200ms 排干并对 -pid 进程组补发 SIGKILL 清残留再最终非阻塞排干；非 PTY 经 R6 run_shell 已具 tracked 树清理，R7 去掉 continue_fn 的 !reaped 门控使收尾期 shell.stop 也生效；release_shell_cgroup 增加 kill_remaining 参数——仅在超时/取消/异常停止时写 cgroup.kill，正常完成时不再写 cgroup.kill 误杀后台守护，改为尝试把残留守护 pid 迁回父 cgroup.procs 后 rmdir。非 require 下 cgroup 不可写时仍回退用户态进程树清理以兼容本机无委派环境并已在注释与测试明确） |
| UX-04 | P0 | 会话绑死 `owner_fd` 断连即杀（`src/unixd/main.cpp:1408-1427,3034`），5min TTL 虚设；客户端 `shell.poll` 15s 超时即抛错（`app_remote_client.cpp:447-538`）[码] | SSH 瞬断杀死远端长任务，「远端后台保活」失效 | ⏳ |
| UX-05 | P0 | `fs_open` 无 `O_NONBLOCK` 预检（`src/unix/file.cpp:80-130`），打开 FIFO/设备文件线程永久卡内核 [码] | 远端打开一个命名管道就永久吃掉线程与槽位 | ✅（R7 本批提交：src/unix/file.cpp open_file 的 posix_flags 加 O_NONBLOCK 覆盖 openat2/beneath/openat 三条打开路径，打开后立即 fstat 类型白名单只放行 S_ISREG/S_ISDIR（FIFO/字符设备/socket 一律 close 返回 EINVAL），随后 fcntl 清除 O_NONBLOCK 恢复常规同步 IO 语义，零公共 ABI 变更。实测远端对 FIFO 分别用 READ 和 WRITE 打开均 <0.5s 立即返回错误响应、不卡线程且连接保持可用；真实 DeepSeek API 本地文件写入读取验证正常） |
| UX-06 | P1 | `shell.input` 持 `session->mutex` 写管道/poll 最长 5s（`src/unixd/main.cpp:1257-1305`）；主线程 sweep 持 `sessions_mutex` 逐个抢 `session->mutex`（`:1469-1475,3399`）；短连接断开全表扫 owner_fd [码] | 一次慢 input 停 accept 5s（backlog 16）冻结全局 | ✅（R7 本批提交：handle_session_input 在 session->mutex 内只校验状态并用 F_DUPFD_CLOEXEC dup 出独立写 fd（附 RAII close 防关闭复用竞态），释放会话锁后在锁外执行非阻塞 write+20ms poll（仍封顶 5s 且每轮查 shutting_down/stop_requested），锁内不再调 send_error/send_line；eof 的 PTY EOT 用 dup fd 写、关闭主 stdin 放回原短锁内；sweep_finished_sessions 改为先短持 sessions_mutex 拷快照放锁、锁外 try_lock 非阻塞判定过期候选，最后短拿 sessions_mutex 内部也只 try_lock 复核删除，绝不持表锁阻塞等会话锁。实测慢 shell.input（1MB 写满不读 stdin 管道）期间其它连接同会话 shell.poll 最大延迟 0.57ms、新连接 accept+hello 最大延迟 0.98ms（<50ms 指标）） |
| UX-07 | P1 | 无路径 stat（`src/unixd/main.cpp:2266`）；`directory.next` 一次一项还 base64（`:2376-2406`）；远端 `fs_watch` 全树快照轮询每文件新建连接 4 次 RPC、目录叠 N+3 次 list（`agent.cpp:2766-2818,5745-5758`）[码] | 千文件目录一次 watch poll 上万次 RPC | ⏳ |
| UX-08 | P1 | NDJSON `read_line` 每次读 4096B 从头 find 再 erase（`src/unixd/main.cpp:344-378`、`src/unix/client.cpp:151-177`）11MiB 帧重扫约 15GB；空闲每 100ms 空醒；流式读默认 `timeout_ms=0` 忽略超时（`client.cpp:33,188-233`）[码] | 大请求 O(n²) 烧 CPU；空闲句柄空醒；挂死连接永不超时 | ⏳ |
| UX-09 | P1 | `pipe()` 后补 CLOEXEC 漏 fd（`src/unix/unix.cpp:552-571`）、全拷 environ（`:640`）、PTY 无 close_range/resize（`:937-965`）、spawn 后才 attach cgroup 全扫 /proc（`agent.cpp:469-516`）；hello 每次重读 machine-id；commit 元数据吻合仍读 ≤64MiB（`src/unixd/main.cpp:2066`）[码] | 子进程创建 syscall 放大、fd 泄漏、元数据全中仍白读大文件 | ⏳ |
| UX-10 | P1 | systemd unit（`contrib/systemd/libliui-unixd.service`）`ProtectSystem=strict`/`PrivateTmp=yes`/`ProtectControlGroups=yes` 且无 `Delegate`；journal 未用 `add_match` 原生过滤（`journal_query.cpp:406-503`）可 `timeout_ms=0` 无限；procfs 按 st_size 判 EOF（`src/unix/file.cpp:238`）[码+推] | `[推]` /home 只读致远端写 EROFS 与 cgroup 限额失效（实施前本机实测验证）；journal 慢查询永久占连接 | ✅（R7 本批提交：本机 systemd-run 临时 user unit 实测证伪「/home 只读 EROFS」推测（ProtectSystem=strict 下 /home 与 /run 可写，故保留 ProtectSystem=strict 系统目录保护），证实根因是 ProtectControlGroups=yes 覆盖 Delegate 且与 PrivateTmp=no 组合下 /tmp 只读；unit 改为 Delegate=yes（去掉 ProtectControlGroups=yes）、PrivateTmp=no + ReadWritePaths=/tmp（实测共享宿主真实可写 /tmp 非私有隔离）、补 LimitNOFILE=65536（jing-rpc unit 同补）；journal_query.cpp 将 priority 过滤通过同字段自动 OR 下推 sd_journal_add_match、timeout_ms=0 不再无限改默认 5000ms 上限；file.cpp read 对 st_size==0 的 procfs/虚拟文件改按 received==0 判 EOF。新增 CTest unixd.r7_stability 用修改后 unit 参数起临时 user systemd unit 跑真实 unixd，实测远端写 /home 字节精确一致无 EROFS、远端 shell 执行完成、临时 unit stop 后 inactive 零残留） |
| UX-11 | P1 | 本地 C ABI（`libliui_unix.so`）无 cgroup 保护（仅 unixd 有）；客户端超时后 socket 状态不可信未统一关闭重连（`src/unix/client.cpp`）[码] | 本地与远端故障语义分裂 | ⏳ |

### 3.6 Agency / LAP、世界投影与 UI 事件循环（AG 系列）

| 编号 | 级别 | 问题与代码证据 | 触发场景与后果 | 状态 |
|---|---|---|---|---|
| AG-01 | P0 | LAP `observe.desktop` 在 UI 线程 `server_poll` 内同步执行 `desktop_observe_result`，`timeout_ms` 至 60000 持 `desktop_session_mutex_` 等帧并同步 OCR（`app_world_projection.cpp:1833-1846,1971`）[码] | 任意同 uid 客户端发大 `after_seq` 请求即冻结景窗口与审批最长 60 秒 | ⏳ |
| AG-02 | P0 | 4MiB 限流直接 close 丢弃未 flush 响应 + 4~8MiB 通知积压静默丢增量且游标已推进（`src/agency/agency.cpp:171,204-205,693,1056-1136,1285-1308`、`protocol.cpp:611-639`）[码] | 批量请求或大 blob.read 导致连接被关、同批响应丢失；订阅者静默漏事件后状态漂移（此前 ConnectionReset 根因） | ⏳ |
| AG-03 | P1 | `observe.subscribe` 假推送只在下次响应捎带、`include` 被忽略；通知与快照多次 `parse(dump())` 和整串拷贝（`protocol.cpp:208-235`、`agency.cpp:185-188,2323-2330`、`world.cpp:495,573`）[码] | 客户端只能全量轮询；单次快照多次序列化放大 CPU/内存 | ⏳ |
| AG-04 | P1 | Agency 未挂入 `sd_event`，由 `agency_pump_` 每 `sleep_for(16ms)` post 任务在 UI 线程执行（`app_world_projection.cpp:2118-2131`）；`wake_ui` 每事件 post 不合并；`Loop::process_posts` 无限排空（`src/core/detail/core/loop.cpp:354-368`）[码] | 空闲常驻 62Hz 唤醒 UI；高事件率下重复空跑抢 Wayland 输入绘制时间 | ⏳ |
| AG-05 | P1 | `World::remove_node` 每次 erase 后 O(N) 重建索引（`world.cpp:513-517`），切会话清千节点 O(N²)；`sync_world` 先算 layout 再判 dirty（`app_world_projection.cpp:2134`）、`request_frame` 恒置 dirty；`set_node` 比较前构造全串并重 parse `action_details` [码] | 长会话切会话与刷新大量不必要分配与 O(N²) 计算 | ⏳ |
| AG-06 | P1 | 多客户端无写租约/`expected_seq`（`protocol.cpp:67-69`）；`serve_unix` 阻塞 socket 无超时写（`agency.cpp:150-167,2443`）；`World`/`Protocol` 无锁，后台 serve 与 UI 并发写会竞争 [码] | 两个自动化客户端交错控制 UI；慢客户端卡死 serve 线程 | ⏳ |
| AG-07 | P1 | 远端会话操作在 UI 同步发请求与多页拉取（`app_window_core.cpp:1469,1951,8996-9045` 单次 15s，多页无上限）；`SshTunnel` 100ms 轮询且 fork 后做 std::string 分配（`app_remote_client.cpp:349,377`）[码] | 慢远端卡 UI 15 秒起；多线程 fork+malloc 死锁风险 | ⏳ |
| AG-08 | P2 | 周期 timer 按 `Clock::now()+delay` 重排漂移（`src/core/application.cpp:129-132`）；滚动 16ms sleep 线程（`app_composer.cpp:1275`）；LAP `artifact.read` 允许 16MiB 但 base64 后超 4MiB 必报 -32002（`app_world_projection.cpp:740`）[码] | 定时漂移；大 artifact 经 LAP 读取必失败 | ⏳ |

---

## 4. 分批实施路线图（R1 → R12）

执行原则：
1. **先止血保命，再换引擎**：R1~R4 先用局部、高确定性的改动根治「会话 400 死锁、跨会话串台/丢历史、并发 UB、断流丢文与漏账」，每步用回归测试锁死，不在烂地基上做危险大迁移。
2. **每批独立可编译、可验证、可推送**：每批通过后 commit & push，并更新本文第 3 节问题状态与第 6 节进度表。
3. **本地算力优先投入在并行与缓存上**：异步 IO 线程池、只读连接池、连接复用、内存池/缓冲复用、后台维护线程全部用上，不再让 UI 主线程或网络/管道读线程做同步 fsync 与子进程等待。
4. **实验期零数据/零旧协议兼容包袱，优先用 LAP 调试**：严格遵循第 0 节第 5 条（改 schema 直接删库重建、ABI/IPC 不留旧 shim）；每批除定点 CTest/Python 外，凡涉及回合、工具、会话切换、取消、事件流、UI 状态投影的改动，优先在独立虚拟 KWin + 临时 `JING_STATE_DIR` 下用 `scripts/lap` 驱动真实 GUI 做增量调试与冒烟（先 `describe`/`observe.snapshot` 核实 `action_details`，可用本地假 OpenAI HTTP 服务构造确定性时序，再上真实 DeepSeek API 验证）。

| 批次 | 名称与目标 | 覆盖问题 | 主要改动内容 | ABI / Schema 影响 | 验收标准 |
|---|---|---|---|---|---|
| R1 | **历史与工具配对保命批**（杜绝 400 死锁与合并损坏） | DB-01、NT-01、TL-02（schema 预检） | ① Agent 工具执行加 RAII/集中收尾守卫，任何取消/超预算/异常返回前都为未配对 `tool_call_id` 补「已取消未执行」`tool` 结果；② 新增消息序列配对与顺序校验修复函数，在 `set_history`、`compact_context` 与 `rebuild_messages` 关口保证 1:1 配对与紧邻连续（tool 按声明顺序整块对齐，跨 assistant 同 id 不全局改名）；③ 彻底废除 `merge_diverged_histories` 指纹拼接——版本冲突时纯追加取更长者、真分叉保留 disk 已提交时间线（不复活 compact 已删历史、不落备份垃圾文件），GUI/RPC 所有保存路径在落盘结果与本地不同时统一 `set_history` 回灌收敛内存；④ `tool_create`/`tool_update` 写入前做 JSON Schema 结构元校验与全工具名查重，入参在脚本执行前按 schema 校验，且在发给模型的工具表出口过滤存量坏 schema/重名自建工具 | 纯内部 C++，不动公共 ABI 与 DB schema | 单测：超预算/截断终止配对 1:1 且下轮真实 API 不返 400；随机分叉/压缩交叉 fuzz（≥500 组）零孤儿 tool、真分叉零复活已删/已 compact 历史；坏 schema 与内置重名拒绝且存量坏工具不进模型请求；LAP 冒烟多工具取消/超预算后 UI 正常追问 |
| R2 | **会话隔离与异步归属绑定批**（根除跨会话串台） | CC-01、CC-02、CC-03、CC-08（files_ 锁） | ① `QueuedPrompt` 等排队/延迟结构体强制携带创建时 `session_id`，放行前切到或定向到归属会话执行；② 每个后台 job 绑定不可变 `session_id`，`shell_jobs`/`shell_poll`/`shell_stop` 按会话隔离，job 输出/完成事件携带归属 `session_id`，UI/RPC 落库按事件归属会话定向写入（新增 `SessionStore::append_for(session_id, ...)` 或等价接口）；③ 定时器持久化/加载绑定固定 `session_id`，切会话同步刷新或独立调度，绝不写进别的会话 `session_timers:<id>`；④ `files_` 加互斥锁 | 纯内部 C++ | 多客户端 RPC 测试：A 排队消息在 B 切会话后仍写进 A；A 后台 job 完成时切在 B，B 历史/事件零污染；A 定时器触发不覆盖 `session_timers:B` |
| R3 | **回合状态机与 Agent 并发安全批**（消灭假空闲 UB 与 RPC 阻塞） | CC-04、CC-05、CC-06、CC-07 | ① `Agent` 增加 `history_mutex_` 保护 `history_` 及窗口游标，`history()` 提供加锁快照拷贝（新增 `history_snapshot()` 或改返回类型同步所有调用点）；② 移除 `turn_finished` 回调提前 `busy_=false`/`running.store(false)`，只在 worker 完全收尾退出并 join 后归空闲；③ RPC `compact` 改走异步 worker 通道（同状态机互斥），`settings.set`/`session.open`/`artifact.read` 加 join/代际保护或异步化，主循环只做非阻塞派发；④ `timer_pump` 不再裸读 `agent` 指针，CV 谓词加 timer 代际计数；⑤ `spawn_background` 改有界线程池，`JingRpcHub` 加最大连接数上限（默认 64） | 内部 C++（`examples/jing/*.hpp` 内部签名可调，不动 `include/`） | 并发压测 200 轮「回合中切会话/compact/abort/settings.set」零 crash/UB；RPC 压缩摘要进行中其它连接的只读状态查询不被整轮摘要卡死；线程与连接上限生效 |
| R4 | **网络流式稳定、重试门控与用量台账批** | NT-02、NT-03、NT-04、NT-05、NT-08、NT-09（部分） | ① SSE 缓冲改偏移读+定期 compact、memchr 切行去 O(n²)；② 收到 `[DONE]`/流内 error 立即短路结束；非 2xx 在 header 阶段即判定不进入 `on_delta`；③ 断流时已收到纯文本保全为中断内容/草稿不静默丢弃重烧；④ `web_search`/`web_fetch`/账号/files 接取消回调与连接超时，退避改 CV 可唤醒；⑤ `ModelRunner` 门控修正：同 provider 400/401/402 不盲目切候选、汇总各候选错误码、`Retry-After` 支持 HTTP-date，摘要与联网问答纳入统一重试；⑥ 摘要所有 provider 开 `include_usage` 并将摘要/merge 的 token 计入回合累计统计（`usage` JSON 附 `summary_prompt_tokens` 等明细），新建增量表 `usage_ledger` 记录每次模型/摘要/工具 API 用量与耗时；⑦ RPC 队列满合并队尾相邻文本 delta 不挖洞；日志 `min_level` 原子化并降噪 | DB 新增 `usage_ledger` 表并递增 `session_schema_version`（旧库直接删库重建，不写迁移）；net ABI 留到 R10 | 假模型发 90% 文本后断流，UI/落库保留已生成文本；非 2xx 不闪错误预览；含摘要回合的台账 input+output 与实际请求累计完全相等；web_search 取消 <1s 生效；4xx 不误切同账号候选 |
| R5 | **存储异步化、fsync 治理与归档安全批** | DB-03、DB-04、DB-05、DB-06、DB-08、DB-09、DB-11 | ① `StorageActor` 单写者写线程 + `thread_local` 只读连接池 + 语句缓存，写队列按 16 条/20ms/barrier 合批单事务（工具前、回合末 barrier 落盘），`synchronous=NORMAL`；② 所有公开方法线程安全（补锁或走连接归属），消灭无锁 `put_artifact`/`current_id_` UB；③ 历史快照版本一致时不读盘解压旧 blob（整数版本比对或条件 UPDATE），复用 `ZSTD_CCtx`；④ `archive_idle_sessions`/`automatic_snapshot`/`VACUUM`/optimize/导出/git 扫描全部移到后台 IO 线程池；⑤ 冷归档改「复制校验→标记→异步删源」可恢复状态机（或主库内单事务状态标记优先），归档库开 WAL、显式 `archive.` 前缀、启动对账，统一归档视图；`delete_session_tree` 清光 `archived_*` 与 FTS；⑥ `events_fts` 直接按 external-content + 触发器 `WHEN` 全新建表（旧库随 schema 版本升级直接删库重建，迁移时顺带清理 `ensure_schema`/`migrate_legacy` 里的历史 `ALTER TABLE` 补列代码），检索过滤下推先 LIMIT，1~2 字中文不裸扫全库；补 `artifact_id` 索引 | 递增 `session_schema_version` 直接删旧库重建（零迁移代码） | 5 万 events + 10MB history 压测：回合末 UI 主线程存储阻塞 P95 <10ms；单工具往返 fsync 次数下降 ≥10 倍；归档中断对账与删除零残留测试全过；中文 1~2 字搜索命中全文 |
| R6 | **工具链输出、进程回收与自建工具稳定批** | TL-01、TL-04、TL-05、TL-06、TL-07、TL-08、TL-09、TL-10 | ① 进程收尾对整个进程组/cgroup 升级信号直到管道 EOF 且进程组空（无 cgroup 时用进程组信号或专用 subreaper 兜底），消除 500ms 假截断与 setsid 孤儿；管道全部 `pipe2(O_CLOEXEC)`；② 统一输出预算口径消除二次折叠，一次定型入 `history_`，超限只存一份 blob 并 fsync 目录；③ 后台 job 结果落盘/引用化与闲置回收；④ 自建工具全量入参校验、审批展示脚本正文且信任键绑内容哈希、默认合理超时；⑤ **回合开始冻结工具表快照**、自建工具 append-only 追加、描述去掉 `(vN)` 版本号（版本只在 `tool_list` 返回）防前缀断链；⑥ `fs_edit` rename 前最后复核 fstat/hash，`fs_write` 非空文件未显式 offset 拒绝误覆盖；⑦ `process_list` 先轻量筛选再补详情；备份队列事件唤醒先去重再算配置 | 内部为主；若动 `libliui_unix_run_result` 所有权再按 ABI 政策扩字段 | 忽略 SIGTERM 的孙进程脚本取消后 1s 内全灭且无假截断；改/增自建工具后下一轮真实 API 前缀命中 >90% 不掉链；8K~24K 输出不被二次折叠 |
| R7 | **unixd 稳定性急修与沙箱修正批** | UX-01、UX-02、UX-03、UX-05、UX-06、UX-10（unit 与内部点） | ① `flock` 改 `LOCK_NB` + poll 断开与超时 + 连接内路径可重入计数锁，断连统一释放；② `fs_open` 加 `O_NONBLOCK` + fstat 类型白名单防 FIFO 卡死；③ accept 循环 drain 至 EAGAIN，EMFILE 退避不退出，仅信号退出；补 `LimitNOFILE=65536`；④ `shell.input` 移出 `session->mutex` 临界阻塞，主循环清理用分片锁/try_lock 不持 `sessions_mutex` 等会话锁；⑤ 子进程 reaped 后仍对进程组兜底清理，修正 cgroup release 误杀守护；⑥ unit 修正沙箱（去 `ProtectSystem=strict` 或配 ReadWritePaths、补 `Delegate=yes` 等）——**先在本机临时 user unit 实测挂载与写权限验证 UX-10 推测再定稿** | unixd 内部 + unit 文件；0.1 协议错误码兼容小修 | 临时 socket 测试实例：80 并发抢同一文件锁超时后线程与槽位全回收不拒连；开 FIFO 立即返回；EMFILE 注入服务存活；慢 input 时其他请求延迟 <50ms；unit 下远端写 /home 实测通过 |
| R8 | **unixd v2 多路复用协议、连接池与断线续传批** | UX-04、UX-07、UX-08、UX-09、UX-11、TL-03 | ① `libliui-unix/0.2`：定长小头（magic/ver/flags/req_id/len）+ 控制 JSON/CBOR + 裸字节 payload 去 base64，`hello` 强校验版本与能力位（不兼容直接明确报错），直接替换 0.1 处理路径、不留 0.1 NDJSON shim；② 同连接多 req_id 并发 in-flight 与 cancel 帧，超时/错帧标记 poisoned 自动重连；③ `file_provider` 改 4~8 条常驻多路复用连接池；④ 会话脱离 socket，断连进 grace（默认 60s）凭 resume_token+offset 续拉；⑤ 输出三级缓冲（内存环→磁盘溢写限额→停读子进程 fd 内核背压），绝不因队列满杀任务，`shell.poll` 严格校验属主；⑥ unixd 原生非阻塞 inotify `fs.watch`（去抖合并、溢出 resync）替代全树轮询；⑦ 批量 `fs.stat_path`/`fs.list_batch`；⑧ 客户端 C ABI 直接更新为 0.2 语义并升 `libliui_unix` `SOVERSION`（不留旧符号 shim），仓库内全部调用点同步重编 | unixd 0.2 协议（强版本校验）+ `include/libliui/unix/` ABI 更新并升 `SOVERSION`（旧 ABI 不保留） | 新旧版本握手明确拒绝测试；单连接 32 并发乱序响应零错位；断连 5s 续传长任务零丢失；千文件 watch RPC 从上万降为单次订阅；二进制传输无 33% base64 膨胀 |
| R9 | **存储事件溯源增量历史与单写者收口批** | DB-02、DB-07、DB-10、G1（多进程共享库） | ① 新表 `session_messages`（append-only + UUID + msg_seq）与 `history_snapshots`、`artifact_refs`，替代每轮全量重写 blob（直接升 `PRAGMA user_version` 删旧库重建，旧库数据不迁移）；② compact/截断记屏障操作；③ `artifact_refs` 同事务登记引用，后台宽限 GC 回收无引用 blob，废除截屏硬删 2 张外旧图与配额静默砍原文；④ 修复 `session_merge_json` 同步模型消息并单事务完成；⑤ 备份改同一时刻快照导出各库与 blobs（reflink 优先），Git 备份/轮转跨进程 flock 且异步合并；⑥ GUI/`--serve`/host 对同一 `state_root` 强制单写者，非写者走本地 RPC 接入不再直写 SQLite | 递增 `PRAGMA user_version` 删旧库直接建新表 + 部署单写者约束 | 全新 schema 下写入/重启/compact 后消息逐条一致；kill -9 崩溃恢复后历史满足配对不变式；history 引用图片永不误删；第二进程无法直写库而自动接入 owner |
| R10 | **模型网络常驻连接池与高速流解析批** | NT-06、NT-07、NT-05（连接计时） | ① `src/net/http.cpp` 实现常驻 `CURLM` + 专用 reactor 线程，按 origin/凭据池化 keep-alive 连接与 easy handle，`curl_share` 共享 DNS 缓存，启用 H2/TLS 复用，禁 `Expect: 100-continue`；② `include/libliui/net/http.h` 直接加入 `connect_timeout_ms`/`idle_timeout_ms`/`capture_body`/`on_headers` 字段与 eventfd 异步流句柄 C API（取消 <10ms），仓库内调用点统一重编（如需区分旧二进制升 `libliui_net` SOVERSION，不写旧符号 shim）；③ SSE 常见字段轻量提取减少全量 DOM 与 tool dump；④ 解析侧按 16ms 或 4KB 合批 delta，`tool_call_delta` 纳入 `delta_only_batch`；⑤ 采集 DNS/TCP/TLS/TTFB 指标入台账 | `http.h` 直接扩展 + 升 `SOVERSION`（实验期不留旧 ABI shim） | 同 origin 连续 20 请求新建 TCP/TLS 连接 ≤2；空闲取消到回调退出 <30ms（原实测约 1s）；大流量 SSE 解析 CPU 显著下降且逐字节无损；`capture_body=false` 生效 |
| R11 | **Agency/LAP 0.2 真推送、背压、租约与虚拟化批** | AG-01~AG-08 | ① server fd 挂入 `sd_event` 或独立 IO 线程 epoll，删除 16ms `agency_pump_` 与滚动 sleep；`wake_ui` 原子标志合并投递；② `observe.desktop` 等长等待移出 UI（后台等帧后异步回响应）；③ 协议 `libliui-agency/0.2`（握手强校验版本与能力位，不支持旧版本时明确报错拒绝，不维护 0.1 双栈）：订阅主动推送、通知队列与响应队列分离、游标仅在入出站队列后推进，溢出必发 `events.dropped` 或强制快照重同步；④ 4MiB 改单响应上限 + 暂停该 fd recv 的内核背压，断开前 `close_after_flush` 写完已生成响应，写缓冲去 O(n²) erase；⑤ 落实 `include` 过滤与字段 diff，大 blob 走二进制帧/零拷贝块；⑥ 写租约 `session.lease_acquire/release`（token + 可选 `expected_seq`）；`serve_unix` 非阻塞写超时；⑦ World 内部批量增删接口一次重建索引、`action_details` 预解析缓存、先判 dirty 再 layout、消息节点视口虚拟化；⑧ 远端 `RemoteSessionLink` writer 队列异步化，`stop` 先 shutdown socket 限时 join 后 SIGKILL，fork 改 posix_spawn | Agency 0.2 协议（强版本校验）+ 少量 C API 变更 | 纯订阅不发请求 50ms 内收主动推送；慢客户端积压与批量 pipeline 不丢响应不静默漂移；大 `after_seq` 桌面观察期间 UI 不冻结；无租约第二客户端写操作被拒；切会话投影节点 O(可见数) |
| R12 | **可观测性、异步日志与全量压测基线批** | NT-09、DB-10（对账）、全局 | ① 有界 MPSC 环形日志队列 + 后台写 `sd_journal_send`（带 session_id/turn_id/request_id 字段，非 systemd 退化批量 stderr），队列满保 WARN/ERROR 弃 DEBUG，未达级别零格式化、按模块令牌桶限流；② 模型链关键状态（请求发起、TTFT、重试、fallback、断流、取消、压缩前后 token）结构化日志（绝不记 token 明文）；③ `usage_ledger` 汇总查询与导出命令；④ 可重复后端压测套件（多客户端、慢消费者、ENOSPC 注入、进程泄漏、kill -9 崩溃恢复、随机历史 fuzz），在 ASan/UBSan 与 TSan 各跑一轮 | 内部 | ASan/UBSan/TSan 压测 0 报告；连续 1h 模拟负载（多会话/job/timer/压缩/断网）零 400 卡死、零串会话、内存无持续泄漏；台账与 HTTP usage 总量误差为 0 |

### 4.1 批次依赖关系说明

- **R1 → R2 → R3** 是 P0 地基三连：先保证历史合法不拼坏（R1），再保证每条消息/任务去对会话（R2），最后保证并发访问 Agent 无竞态（R3）。三批均可在不改公共 C ABI、不改 DB schema 下完成。
- **R4** 依赖 R1 配对不变量与 R3 worker 生命周期（断流保全与重试操作历史需要一致的状态机）。
- **R5** 在 R1~R4 之后做，此时历史写入与回合收尾已有明确 barrier 语义，引入 `StorageActor` 不会与散乱写库冲突；R9 在其异步写队列上演进增量消息表与单写者收口最自然。
- **R6**（本地工具/进程监督）先于 **R7/R8**（unixd），成熟机制平移到 unixd v2。
- **R10/R11** 是连接引擎与协议升级，放在业务语义稳定之后按能力协商灰度启用，避免与状态机问题叠加难定位。

---

## 5. 统一测试与验收纪律

1. **环境红线**：
   - 绝不触碰用户桌面 KWin（每次记录并核对原 PID）；集成测试用 `kwin_wayland --virtual --no-lockscreen --no-kactivities --no-global-shortcuts` 独立实例或 `--mode rpc` 无头。
   - 测试状态用独立临时 `JING_STATE_DIR`；仅在用户授权时动默认目录，旧库清理需授权后执行。
   - 真实 API 凭证只从文件内存读取，绝不打印明文；测试 prompt 控制规模与输出上限。
2. **善用 LAP 做增量调试与冒烟（2027-01-01 用户明确要求，叠加在定点基线之上）**：
   - 在**独立虚拟 KWin**（`kwin_wayland --virtual ... --exit-with-session`）下运行景 GUI，环境设独立临时 `JING_STATE_DIR`（**绝不触碰默认 `~/.local/state/libliui/jing` 正式库**），可用 `JING_ENDPOINT` 指向本地假 OpenAI HTTP 服务做确定性多工具/断流/取消测试，也可复制 `deepseek-account.json` 进临时目录做真实 API LAP 验证。
   - 标准入口：`python3 scripts/lap run --app ./build-jing-release/libliui_jing --socket "$SOCK" --pid-file "$PIDF" --log "$LOG"`；随后 `describe`、`observe.snapshot` 查看节点 `id` 与 `action_details`，再用 `lap call` / `lap session`（JSONL 批量操作与截图）调用节点动作或命令（景常用命令：`wish.submit` 参数 `{"text":"..."}`、`permission.set` 参数 `{"mode":"full_access"|"workspace_write"|"read_only"}`，节点 `jing.send`/`jing.stop` 用 `action:"invoke"`），收尾 `python3 scripts/lap stop --pid-file "$PIDF"` 并确认无残留进程。
   - 默认 SQLite 库与测试库均按第 0 节第 5 条授权可随时直接删除（保留 `deepseek-account.json`）。
3. **每批必过基线**：
   - CTest：`jing.agent`、`jing.markdown`（涉及模块追加对应 CTest）；
   - Python 定点（独立虚拟 KWin）：`render`、`observability`、`contract`、`smoke`、`jobs`、`process_fold`、`agency`（`LIBLIUI_EXPECT_PNG=1`）、`atspi`、`rpc_headless`；
   - 静态检查：`check_docs_links.py`、`check-world-coverage.py`、`git diff --check`；改公共 `include/` 必须在提交说明写清 ABI 兼容策略（`struct_size` / 新符号 / SOVERSION / shim）。
4. **专项测试矩阵（随批次固化进仓库）**：
   - 历史不变式 fuzz：随机多工具调用、取消、compact、截断、并发分叉序列后强制满足配对与顺序不变式；
   - ASan/UBSan/TSan 独立构建目录压测并发与存储（R3/R5/R9/R11 重点）；
   - 性能与延迟基准：连接复用率、cancel P95、回合末 UI 存储阻塞 P95、单工具 fsync 次数、切会话耗时、RPC 吞吐与背压行为（随批次记录实测前后对比）。

---

## 6. 批次执行进度总表

| 批次 | 状态 | 完成 Commit | 验证摘要与日期 |
|---|---|---|---|
| R1 历史与工具配对保命批 | ✅ 已完成 | `7a73858` | 2027-01-01 验证全绿：CTest jing.agent / jing.sessions / jing.markdown PASS（含 500 组分叉/压缩/截断 fuzz 零孤儿零复活、双实例 SessionStore CAS 冲突集成、全内置名拒绝与入参拦截脚本未执行）；test_jing_shared_state.py rc=0；独立虚拟 KWin 下 9 项 Python 回归全 rc=0 零 SKIP（用户桌面 KWin PID 1216 未变、零残留进程）；LAP 驱动真实 GUI（独立虚拟 KWin + 严格配对 400 门禁假服务）4 工具超预算（限 2）后追问、3 工具执行中 wish.cancel 后追问均正常恢复且补齐配对（门禁 0 次 400）；真实 DeepSeek API（临时 JING_STATE_DIR）超预算场景 3 个并行 call 1 个执行 2 个补齐落盘配对合法、追问 HTTP 200，abort 终止 sleep 后追问恢复回复「恢复成功」无 400；直连对照确认 unknown_tool 兜底名与跨轮复用 tool_call_id 均 HTTP 200；check_docs_links / check-world-coverage / git diff --check 通过 |
| R2 会话隔离与异步归属绑定批 | ✅ 已完成 | `6b72f34` | 2027-01-01 验证全绿：CTest jing.agent / jing.markdown / jing.sessions 及新增 jing.session_affinity（无头多客户端与 RPC 端到端验收 CC-01/CC-02/CC-03）全 PASS（新增定时器分桶归属、后台 job 属主隔离与事件 sid 归属单测）；独立虚拟 KWin 下基线 9 项 + timer / timer_persist / rpc / rpc_clients / remote_clients / background_modal / parallel / rpc_pending / shared_state 共 18 项 Python 全 rc=0 零 SKIP（rpc_clients 因去掉假空闲改为等 busy:false 状态广播后确认，连跑 3 次全过；用户 KWin 1216 未动、零残留进程）；LAP 驱动真实 GUI 两场景通过（A 定时器在 B 期间到期不覆盖 session_timers:B 且写回 A 事件流、A 后台 job 在 B 期间完成时 B 界面与事件零污染）；真实 DeepSeek API（临时 JING_STATE_DIR）A 后台 job 切 B 后完成，B 污染事件为 0、A 收到归属后台完成记录，A/B 对话均正常无 400 |
| R3 回合状态机与 Agent 并发安全批 | ✅ 已完成 | `6c8fa57` | 2027-01-01 验证全绿：CTest jing.agent / jing.sessions / jing.markdown / jing.session_affinity / jing.rpc_stress 全 PASS（新增 history() 多线程快照并发测试；test_jing_rpc.py 连跑 10/10 PASS）；新增 jing.rpc_stress 压测：慢摘要 5.4s 期间其它连接 40 次只读查询 3~24ms 完成（单次最大 <1.5ms）且摘要成功；200 轮回合中并发切会话/compact/abort/settings.set + 60 并发 prompt 零 crash/零断连/零配对违规且压后立即恢复对话；JING_RPC_MAX_CLIENTS=3 拒绝第 4 连接且断开后名额回收；40 并发导出固定池线程数零暴涨；独立虚拟 KWin 下基线 9 项 + 状态机关联 9 项 Python 回归全 rc=0 零 SKIP（用户 KWin 1216 未变）；LAP 验证取消归位后立即追问 0.45s 恢复、新建 1s 定时器泵 1.22s 触发；真实 DeepSeek API abort 后追问 0.68s 恢复、真实异步 compact 成功且压缩 3.15s 期间 62 次查询最大延迟 1.2ms、压缩后对话正常 0 次 400 |
| R4 网络流式稳定、重试门控与用量台账批 | ✅ 已完成 | `9f4cff9` | 2027-01-01 验证全绿：定点 CTest 11 组（jing.agent / jing.sessions / jing.recovery / jing.state_backup / jing.memory / jing.retention / jing.markdown / jing.jobs / jing.storage / jing.session_affinity / jing.rpc_stress）全 PASS，零新增编译警告（含新增 Retry-After HTTP-date、非 2xx 不喂 on_delta、[DONE] 短路、chunked 断流保全、web_search 取消、台账与主+摘要 usage 总和精确对账、summary_* 不污染主 prompt_tokens、门控 5 场景与 CV 退避取消单测，及 schema v2 直接重建测试）；jing.rpc_stress 新增 S4 慢客户端合并场景：30000 段小 delta 在慢速持续读下触发队列满合并（实收 17656 帧 < 30000）拼接 1890000 字节与原始逐字节相等；独立虚拟 KWin 下基线 9 项 + stream / fallback（503 切备用保留）/ slow_client / auth_401 / rpc / rpc_clients 共 15 项 Python 全 rc=0 零 SKIP（用户 KWin 1216 未变、零残留进程）；LAP 在独立虚拟 KWin 下三场景全过（正常流式 usage_ledger 精确落库 prompt=777/completion=33/cached=600 且 GUI 缓存命中 77.2% 正确；真 TCP 断流保全「断流前半段正文已生成保留。继续输出到一半」且 HTTP 仅 1 次请求零盲重烧；伪装成 text/event-stream 的 HTTP 429 只产生 error 条目、assistant 历史 marker 数为 0）；真实 DeepSeek API（临时 JING_STATE_DIR）首轮 main 台账 prompt=13340/completion=52/http=200/request_id 与 usage 事件完全一致，真实 compact（compacted=True）产生 summary 台账行（prompt=5057/completion=698/cached=3200/http=200）且压缩后追问正常，用完已删临时库与凭证副本；check_docs_links / check-world-coverage / git diff --check 通过 |
| R5 存储异步化、fsync 治理与归档安全批 | ✅ 已完成 | `02ae865` | 2027-01-01 验证全绿：定点 CTest 14 组（jing.agent / jing.sessions / jing.recovery / jing.state_backup / jing.backup_agent / jing.memory / jing.retention / jing.markdown / jing.jobs / jing.storage / jing.storage_snapshot / jing.session_affinity / jing.rpc_stress / 新增固化 jing.storage_perf）全 PASS，零相关新增警告、include/ 公共 ABI 零改动（session_schema_version 升 3、archive_schema_version=3 均直接删旧库重建，不写迁移）；实测指标：5 万 events+10MB history 下 UI 主线程回合末存储阻塞 P95=0.0513ms（<10ms 指标），strace 稳态 100 轮工具往返 fsync 由基线 401 次降至 27 次（下降 14.9 倍，≥10 倍指标），5 万 events 灌入含 FTS 触发器 2.08s、2 字中文搜索 0.08ms 且命中 40KB 大文本 preview 之后内文，4 张 external-content FTS 官方 integrity-check 全过；新增单测覆盖写合批回滚、归档阶段 1 中断启动对账自愈、两阶段幂等与 thaw 保持 history_version、物理归档删除清光归档行/映射/FTS、merge_events_atomic 同步模型 history 与幂等防重；独立虚拟 KWin 下基线 9 项 + session_delete（适配删会话清归档预期）/ shared_state / recovery / timer_persist / rpc / rpc_clients / stream / fallback / slow_client / auth_401 共 19 项 Python 全 rc=0 零 SKIP（用户 KWin 1216 未变、零残留进程）；LAP 在独立虚拟 KWin 下验证 schema v3 下 UI 空闲后 0.4ms 历史已在库、StorageActor 后台自动冷归档且 session.list.archived=true 视图统一、2 字 session.search(貔貅) 命中冷归档会话、session.open 切回 thaw 恢复 UI 与模型 history 且标志清零、4 张 FTS integrity-check 全过；真实 DeepSeek API（临时 JING_STATE_DIR）工具往返正常、后台自动冷归档 B 后切回 thaw 追问精确答出「蓝莓电吉他」（HTTP 200 无 400、上下文完整恢复），用完已删临时凭证副本；check_docs_links / check-world-coverage / git diff --check 通过 |
| R6 工具链输出、进程回收与自建工具稳定批 | ✅ 已完成 | `020ad62` | 2027-01-01 验证全绿：定点 CTest 14 组（jing.agent / jing.sessions / jing.jobs / jing.backup_agent / jing.memory / jing.storage / jing.session_affinity / jing.rpc_stress / jing.storage_perf / unix.shell / unix.abi_symbols / unix.abi_headers / unixd.protocol / unixd.multiclient）全 PASS，include/ 公共 ABI 零改动（unix ABI 测试通过，session_schema_version 保持 3）；新增单测覆盖 setsid 逃逸孙进程正常清理不误标 truncated、取消时普通孙与 setsid 逃逸孙全灭、嵌套/数组/additionalProperties/超深校验、append-only 顺序与去 (vN)、20KB 输出完整入 history 不二次折叠、fs_write 非空拒未显式 offset、replace_checked rename 前末检拒绝覆盖并保留外部写、process_list 抓新高 PID；独立虚拟 KWin 下基线 9 项 + session_delete / shared_state / stream / fallback / rpc / rpc_clients / timer_persist / remote_fs_edit（双二进制参数）/ web_search 共 18 项 Python 全 rc=0 零 SKIP（用户 KWin 1216 未变、零残留进程）；LAP 在独立虚拟 KWin 下自建工具闭环全过（首次审批弹窗见脚本正文 ALPHA marker、approval.remember 信任后同脚本第二次 0 审批 0.29s 完成、tool_update 改 BETA 脚本后旧信任失效重新弹审批见 BETA 正文执行成功）；真实 DeepSeek API（临时 JING_STATE_DIR）自建工具创建与调用成功，只改脚本 tool_update 后下一轮前缀命中率 97.71%、新建字典序第一工具 r6_aaa_first 后下一轮前缀命中率 97.40%（均 >90% 指标），0 次 error，用完已删临时凭证副本；check_docs_links / check-world-coverage / git diff --check 通过 |
| R7 unixd 稳定性急修与沙箱修正批 | ✅ 已完成 | 本批 R7 提交（main，代码/测试/文档同一 commit；R6=020ad62 已回填左栏） | 2027-01-01 验证全绿：定点 CTest（unixd.protocol、unixd.multiclient、新增固化 unixd.r7_stability、unix.shell、unix.abi_symbols、unix.abi_headers、jing.journal）全 PASS，独立虚拟 KWin 下 jing.agency_remote（顺手补对称 LIBLIUI_EXPECT_PNG=1 环境）、remote_session、remote_clients、remote_hosts、remote_fs_edit 全真实通过零 SKIP，用户 KWin 1216 未变、零残留进程与零临时 unit（include/ 公共 ABI 零改动）；新增 unixd.r7_stability 五项专项实测全过：80 并发抢同一文件锁 1.1s 内全部超时响应零挂死且锁回收不拒连、可重入同连接加锁立即返回；FIFO 读写 open <0.5s 拒绝不卡线程；fd soft=36 EMFILE 注入 unixd PID 不变存活并恢复服务新连接；慢 shell.input（1MB 填滿不读 stdin）期间其它请求最大延迟 0.57ms、accept+hello 最大 0.98ms（<50ms 指标）；修正后 unit 沙箱参数起临时 user systemd unit 跑真实 unixd 实测写 /home 字节一致无 EROFS、unit 内 shell 执行完成且 stop 后 inactive 无残留；UX-10 的 /home 只读推测经本机临时 user unit 实测证伪并保留 ProtectSystem=strict；真实 DeepSeek API 验证本地文件工具写入读取正常；check_docs_links / check-world-coverage / git diff --check 通过 |
| R8 unixd v2 多路复用协议、连接池与断线续传批 | ⏳ 待开始 | — | — |
| R9 存储事件溯源与单写者收口批 | ⏳ 待开始 | — | — |
| R10 模型网络常驻连接池与高速流解析批 | ⏳ 待开始 | — | — |
| R11 Agency/LAP 0.2 真推送、背压、租约与虚拟化批 | ⏳ 待开始 | — | — |
| R12 可观测性、异步日志与全量压测基线批 | ⏳ 待开始 | — | — |

---

## 附录 A：第 62、63 批已完成的相关前置改进（不重复计入 R 批次）

- 回合统计改未命中与缓存互斥口径（对齐 DSH `TokenUsage`）；原生标题回调绑定固定会话 ID；shell/system prompt 统一优先 bash（commit `8b6f051`）。
- 压缩默认比例由 80%→60% 调优为 65%→25% 并开放 5 个环境变量；预算字节剔除 `reasoning_content`；裁剪省略提示移到请求尾部；裁剪游标入 `session_settings` 持久化；默认模式单次摘要容量放宽；修复部分路径压缩后漏清 `last_prompt_tokens_` 导致的二次压缩（commit `ccde672`）。
- 紧急修复 `run_rpc_mode` 在四处未同步 `agent->history()` 导致空数组覆盖 `session_state.history`（同属 `ccde672`，并在 `test_jing_rpc_headless.py` 加防回归断言）。根本性的双份历史合一与单写者收口列于 R5/R9。
