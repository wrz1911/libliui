# 景可观测性、用量台账与后端压测指南

本文档描述景与 libliui 后端在 R12 落地的可观测性基础设施：异步结构化日志（NT-09）、
`usage_ledger` 用量台账汇总与导出、DB-10 备份与在线存储对账，以及可重复后端压测套件
（含 ENOSPC 故障注入、kill -9 崩溃恢复、随机历史 fuzz、多客户端/慢消费者压测、
ASan/UBSan/TSan 与 1 小时连续模拟负载）。

## 1. 异步日志（NT-09）

实现位于内部头/源文件 `src/core/detail/core/log.hpp` 与 `log.cpp`（内部 C++ 符号，
`CXX_VISIBILITY_PRESET hidden` + `libliui_core.map` 约束，不导出公共 C ABI）。

### 1.1 有界环形队列与背压语义

- 队列采用 Dmitry Vyukov 有界 MPMC 环形队列（容量 **8192** 槽，预分配 POD 槽位，热路径零堆分配），
  多生产者 CAS 抢占入队、单后台消费者按序消费；槽位 `sequence` 序号用 acquire/release 同步，
  已通过 TSan 多线程洪峰压测（8 线程 × 10000 条零丢失、零重复、零数据竞争报告）。
- **级别预检零格式化**：`log::debug/info/warn/error` 与 `*_mod` 模板均先比较原子 `min_level`
  再调用 `std::format`；低于当前级别的日志连参数格式化器都不执行。
- **队列满策略（保 WARN/ERROR、弃 DEBUG）**：
  - `DEBUG` 在队列满时直接丢弃并累加 `dropped_low` 统计；
  - `INFO`/`WARN`/`ERROR` 在队列满时先 yield 短等消费者腾槽（INFO 最多 1ms、WARN/ERROR 最多 2ms），
    仍满则走加锁**同步兜底直写 stderr** 保证绝不丢失（`sync_overflow_warn_error` 计数）。
- **按模块令牌桶限流**：
  - 每个模块（module 字符串哈希分桶）独立令牌桶，默认速率 **20 条/s**、突发容量 **60 条**；
  - 环境变量 `LIBLIUI_LOG_RATE_PER_SEC`、`LIBLIUI_LOG_BURST` 可覆盖（设为 `0` 关闭限流）；
  - `ERROR` 级别**永不被令牌桶丢弃**；
  - 被限流丢弃的条数累计在桶内，在下一次放行消息末尾以 `(rate-limited omitted: N)` 汇总输出，不静默丢失可见性。

### 1.2 输出后端：sd_journal_sendv 与批量 stderr 退化

- 后台消费者优先使用 `sd_journal_sendv` 写 systemd journald，附带结构化字段：
  - `MESSAGE`（正文）、`PRIORITY`（debug=7, info=6, warn=4, error=3）、固定 `MESSAGE_ID`；
  - `JING_MODULE`（模块名）；
  - 非空时附带 `SESSION_ID`、`TURN_ID`、`REQUEST_ID`（大写字段名符合 journald 字段命名规范）。
- **启用 journal 的条件**：需满足 `LIBLIUI_LOG_JOURNAL=1`（显式强制开启），或默认环境下
  `sd_booted() > 0`、存在 `JOURNAL_STREAM` 环境变量、`/run/systemd/journal/socket` 可写、
  **且 stderr 文件描述符本身是 socket（`S_ISSOCK(fstat(2))`）**——这避免了由 systemd 派生但
  将 stdout/stderr 重定向到普通文件的进程（例如测试或管道工具）仅凭继承的 `JOURNAL_STREAM`
  变量把压测日志误灌进系统 journal。
- **非 systemd / 未直连 journal 退化**：自动使用批量 stderr（每批最多 64 条拼成一个缓冲一次
  `fwrite` + `fflush`，行间格式 `YYYY-MM-DD HH:MM:SS.mmm LEVEL [module] sid=... turn=... req=... 消息`）。
- 运行期 `sd_journal_sendv` 返回错误时自动降级到批量 stderr，不中断业务进程。
- 退出安全：日志单例在堆上常驻（避免静态析构期其它线程打日志触发 use-after-free），
  并通过 `atexit` 注册排空并 join 消费者线程。

### 1.3 线程关联上下文（ContextScope）

`libliui::log::ContextScope` 在构造时绑定当前线程的 `session_id`/`turn_id`/`request_id`
（支持嵌套：空参数保留外层值，析构恢复外层值）。F3 起景的关联链口径如下：
- `Agent::run_turn_with_media` 在**回合入口一次性捕获不可变 `origin_sid`**（不在回合中途
  动态重读 `current_session_id()`），生成 `turn_id`（`t-N`）与回合级关联 `request_id`
  （`turn_req_id = t-N-req`）建立 `ContextScope` 包住整个回合；
- `ModelRunner::run_with_retries` 新增可选参数 `correlation_id`：景主模型循环显式传
  `turn_req_id` 作为关联 `request_id`（而非只生成 `mr-N`），使「`turn.start` →
  `model.chain.begin` → `model.request.start` → `model.retry` → `model.stream_broken`」
  共享同一非空 `sid`/`turn`/`req` 三元组；内部自增 id `mr-N` 仍保留在 `model.chain.begin`
  日志的 `mr_id` 字段中用于区分内部 ModelRunner 实例；
- 断流保全结果（`partial_stream_preserved=true`）在 `ModelRunner` 与 `Agent` 层均会输出
  `model.stream_broken` WARN 日志，不再被 `r.has_value()` 分支吞掉成只有 `model.ttft`。
- 其它补齐的 scope/结构化日志：RPC `compact` worker（按捕获的 `compact_sid` 与独立
  `turn_id` 建立 `ContextScope`，输出 `compact.begin`/`compact.end`/`compact.failed`）；
  GUI 与 RPC 审批挂起与完成（输出 `approval.pending`/`approval.resolved` 带 `sid` 与
  `channel`/`allowed`）；`usage_ledger` 写失败 WARN 附带显式 `sid` 与 `request_id`；
  core 全局事件循环异常标注 `request_id=core-event-loop`（不伪造会话 sid）。
内层 `run_once` 仍通过线程级 `ModelLogScopeGuard` 去重，保证一次真实模型尝试只输出一条
`model.request.start` 和一条 `model.ttft` 包装日志。

### 1.3.1 `journal_query` 非 journald（stderr）日志回落（F3）

当本进程日志走 stderr（非 journald socket，即 `JOURNAL_STREAM` 为空或 fd 2 非 socket 且未
强制 `LIBLIUI_LOG_JOURNAL=1`）或显式设 `JING_LOG_SOURCE=stderr` 时，`journal_query` 自动
回落读取 stderr 日志文件（找不到文件再回退尝试 journald，找不到时报错）：
- 文件定位优先级：环境变量 `JING_LOG_FILE` → `/proc/self/fd/2` 指向的普通文件（即宿主
  把 stderr 重定向到的日志文件）→ `$JING_STATE_DIR/stderr.log`；
- 解析 stderr 行的 `LEVEL`、`[module]` 与 `sid=`/`turn=`/`req=` 前缀字段；结果 JSON 新增
  顶层 `source`（`stderr_file` 或 `journald`）与 `log_file`，以及每条目的 `session_id`、
  `turn_id`、`request_id`、`module` 字段（journald 分支也同步填同名 journal 字段）；
- 仍支持 `query`（子串过滤，`sid`/`turn`/`req` 亦在文本中可搜）、`priority`、`since`/`until`
  与 `limit`/`timeout_ms` 约束；最多读文件末尾 8 MiB 防止大文件扫描超时。

### 1.4 模型链关键状态结构化日志

模型链关键事件在 `model_runner.cpp`、`agent.cpp` 中发出（module 均为 `model`）：

| 日志事件 | 触发时机 | 主要字段 |
| --- | --- | --- |
| `model.request.start` | 每次模型尝试发起前 | `model`、`msgs`（消息条数）、`has_tool_choice` |
| `model.ttft` | 成功拿到模型响应 | `ttfb_us`、`http_status`、`total_ms`、`num_connects` |
| `model.retry` | 可重试失败准备退避重试 | `attempt`、`model`、`http_status`、`error_kind`、`backoff_ms`、`retry_after` |
| `model.fallback` | 主候选失败切换到备用候选 | `from_model`、`to_model`、`http_status`、`error_kind` |
| `model.stream_broken` | HTTP 200 流建立后断流/提前 EOF，或断流保全 | `http_status`、`ttfb_us`、`elapsed_ms`、`preserved`、`error_kind` |
| `model.cancel` | 用户取消回合/流 | `model`、`attempt`、`http_status` |
| `model.compact` | 上下文压缩成功提交 | `before_msgs`/`before_bytes`、`after_msgs`/`after_bytes`、`compacted_msgs`、`summary_chars` |

**零 token 明文铁律**：结构化日志绝不输出 `api_key`、`Authorization`、`used_account_token`
或原始错误响应体正文；`ModelRequestDiagnostics::used_account_token` 仅内存比对使用。
自动化测试（`jing.agent` 内 R12 用例与真实 DeepSeek API 端到端验证）使用明确的 secret token
串做负向断言，确认其绝不出现在 stderr/日志或用量导出文件中。

## 2. `usage_ledger` 汇总与导出

`SessionStore` 提供三个只读/导出方法（内部均持 `store_lock` 读快照，文件 IO 在锁外执行）：

- `usage_ledger_summary(filter)`：按 `session_id`/`kind`/`since_ms`/`until_ms` 过滤，
  返回 `totals`（rows、ok_rows、error_rows、prompt/completion/cached/total_tokens、new_connects、
  avg/p50/p95 TTFB、平均 total_us）以及 `by_kind`、`by_model` 分组明细。
- `usage_ledger_export(path, format, filter)`：导出为 `jsonl`（每行一条完整 19 列 JSON）或
  `csv`（带表头、RFC4180 引号转义），扩展名必须与格式匹配（`.jsonl`/`.csv`）。
  导出完成后自动重读同过滤条件下的 DB 汇总，比对行数与全部 token 总量，返回
  `reconciled: true/false` 与 `exported_totals`、`db_totals`。
- 对外暴露入口：
  - RPC（`--mode rpc` / `--serve` JSONL）：`{"type":"usage.summary","filter":{...}}`、
    `{"type":"usage.export","path":"/path/u.jsonl","format":"jsonl","filter":{...}}`、
    `{"type":"storage.reconcile","backup_path":""}`（`backup_path` 为空时做在线库对账）。
    三个命令均加入 RPC 忙碌期白名单，可在回合运行期间查询。
  - LAP `command`（Agency 0.2）：`usage.summary`、`usage.export`、`storage.reconcile`。
    例如：`python3 scripts/lap call command --socket <sock> --params '{"name":"usage.summary","args":{}}'`。

## 3. DB-10 对账与备份一致性核验

### 3.1 在线库对账 `reconcile_storage_integrity()`

- `PRAGMA main.integrity_check` 与 `PRAGMA archive.integrity_check` 必须为 `ok`；
- 主库 `user_version` 必须等于当前 `session_schema_version`（当前 5）；
- 检查 `session_messages` 无指向不存在会话的孤儿行（`orphan_session_messages == 0`）；
- 锁外逐条核对 `artifact_refs` 引用的 blob：热目录 `blobs/` 或冷目录 `archive/blobs/` 中
  必须存在且文件字节数严格等于 `artifacts.size`（输出 `bad_ref_blobs` 与样本）。

### 3.2 备份 manifest v2 与自动对账

- 修复了 R9 遗留的 manifest 硬编码 `user_version: 4` 问题：现在从导出的 SQLite 库实读
  `PRAGMA user_version`（主库为 5、归档库为 4）。
- `manifest.json` 新增 `manifest_format_version: 2`、`main`/`archive` 段（`integrity_check`、
  `user_version`、各非内部业务表行数 `tables`）以及 `blobs`/`archive_blobs` 段（文件数、
  总字节数、按相对路径排序的 `path:size\n` FNV-1a 64 摘要）。
- `create_state_backup` 在提交目标目录后立即调用 `reconcile_state_backup` 自动对账；
  对账不一致会自动删除坏备份目录并返回失败，不产出虚假「成功备份」。
- 独立调用 `jing::reconcile_state_backup(dir)`（或 RPC/LAP `storage.reconcile` 传 `backup_path`）
  可随时对已有备份做完整对账。测试已验证篡改备份库行数或增删备份 blob 都能被准确检出。

## 4. 可重复后端压测套件

### 4.1 组成

- `tests/jing/stress_store_r12.cpp` → `libliui_stress_r12`（C++ 压测与不变量 harness）：
  - `concurrent-store <root> <sec> <threads>`：多线程并发 `append_to`、增量历史/compact 屏障快照、
    `usage_ledger` 批量写入、日志洪峰，结束校验引用归属零串会话与完整性；
  - `multi-agent <root> <endpoint> <sec> <threads>`：N 个独立 `Agent` 在 N 个独立会话上真正并行
    发起网络模型请求、执行 shell 工具 job、周期性 compact、写回台账；结束校验 R1 工具配对不变量
    与「其它会话专属 nonce 绝不出现」零串会话硬判据；
  - `child-writer` / `verify-crash`：供外部 `SIGKILL` 随机时刻强杀后校验库完整性与历史配对不变量；
  - `fuzz <seed> <iter>`：随机角色/tool_calls 复用/孤儿 tool/UTF-8 边界历史 fuzz，验证
    `repair_tool_pairing` 后满足不变量且二次修复幂等。
- `tests/jing/enospc_shim.c` → `libjing_enospc_shim.so`（LD_PRELOAD ENOSPC 注入器，仅测试产物）：
  拦截 `write`/`pwrite64`/`pwrite`/`writev`/`fsync`/`fdatasync`，仅当目标 fd 指向路径以
  `JING_ENOSPC_PREFIX` 开头且开关文件 `JING_ENOSPC_FLAG` 存在时返回 `ENOSPC`（直走 syscall，
  不影响测试框架或系统其它路径）。通过创建/删除开关文件可在运行途中动态开关磁盘满故障。
- `tests/jing/stress_backend_r12.py`：多进程/多 socket 综合编排器，配 Python 并发
  OpenAI-compatible 假模型服务（每次响应带唯一 `x-request-id`，精确记录**完整送达且未中断**的
  `usage` 到 `completed_usage`；非 2xx 与断流响应不发 usage 也不计入）。

### 4.2 运行方式

- CTest 快速基线（约 70 秒，串行不并发）：
  `ctest --preset jing-release -R '^jing\.stress_r12$' --output-on-failure`
- 手动指定时长与 soak 模式：
  ```bash
  python3 tests/jing/stress_backend_r12.py \
    --binary ./build-jing-release/libliui_jing \
    --stress-bin ./build-jing-release/libliui_stress_r12 \
    --shim ./build-jing-release/liblibjing_enospc_shim.so \
    --duration 3600 --mode soak --report /tmp/r12_soak_report.json
  ```
- sanitizer 模式（独立构建目录 `build-asan-r12`/`build-tsan-r12`）加 `--light`：
  保留全部 7 类场景（fuzz、并发存储、kill -9、ENOSPC、多客户端/慢消费者故障注入与对账、多 Agent
  并行会话），减小单次规模并将 RPC 超时放大 3 倍以适应插桩减速。

### 4.3 验收判据与对账口径

- **零串会话**：存储历史中每个会话专属的 `NONCESID<t>Z` token 绝不跨会话出现；
  并发存储事件的 `session_id` 与内容归属标记严格一致。
- **台账与 HTTP usage 总量误差为 0**：`usage_ledger` 中所有正 token 行的
  `(request_id, prompt_tokens, completion_tokens)` 集合与服务端 `completed_usage` 按
  `request_id` 双向集合完全相等（`missing=0, extra=0, mismatched=0`），从而 prompt/completion
  总 token 差严格为 0。断流/取消/非 2xx 响应因服务端不发 usage 故两边天然同时不计（ENOSPC 物理
  不可写窗口单独验证库完整性与解除后恢复写入，不混入该窗口的对账分母）。
- **进程与 fd 无泄漏**：关闭客户端后连续采样 `/proc/<pid>/fd` 与全系统 `ppid == owner_pid`
  子进程，残留子进程数为 0、fd 数稳定不持续上升。
- **1 小时连续负载**：多会话、后台 job、`schedule_timer` 定时器、周期压缩、429/503 重试、
  短暂断网（立即断开连接）与流中断周期性注入；连续 3600 秒不重启 owner 进程并跟踪 RSS 曲线，
  要求零超时卡死、零 HTTP 400 卡死、事后 `PRAGMA integrity_check=ok`、台账对账误差 0。

## 5. 本轮压测发现并根治的后端缺陷

可重复压测与 sanitizer 不仅验证结果，也直接暴露并推动根治了以下五个真实后端缺陷：

1. **RPC 新回合启动竞争死锁**：`turn_loop_active_` 原本在新 worker 线程内部（`run_turn_with_media`
   入口）才置 true，而 `running=true` 在主循环先置位。主循环紧接着处理下一条命令调用
   `reap_if_turn_loop_finished` 时，会撞进「已 spawn 未起跑」窗口误判回合已结束并对新 worker
   `join`；新 worker 随后进入工具审批 CV 等待主循环派发 `approval` → 双向死锁。
   **修复**：在 `spawn_turn_worker` 创建线程前由主循环同步调用 `mark_turn_loop_starting()`
   置位 `turn_loop_active_`；并在 `reap_if_turn_loop_finished` 的 join 前非阻塞释放可能悬挂的
   审批/提问等待做防御兜底。
2. **ENOSPC 下 `SessionStore::create_new` 清空当前会话 ID**：旧实现在 SQL INSERT 前先改内存
   `current_id_`，INSERT 因磁盘满失败时执行 `current_id_.clear()`——磁盘恢复后所有 `prompt`
   都因空 session_id 永久报「无法写入用户消息」。
   **修复**：先在局部变量执行 INSERT，仅在数据库写入成功后才替换内存当前会话状态，失败保持原会话不变。
3. **`ShellJob` ↔ `ShellControl` 三方 `shared_ptr` 引用环**：started 回调以 shared_ptr 捕获 job
   使 `job → control → lambda → job` 永不释放，导致 `ShellJob` 内存泄漏（LSan 报告）且 `job->worker`
   （`std::jthread`）永不析构、已退出线程既不 join 也不 detach（TSan `thread leak`）。
   **修复**：lambda 改捕获 `std::weak_ptr<ShellJob>` 并在 lock 后操作；线程体结束前清空
   `control->started`。修复后 TSan `multi-agent` 与 ASan+LSan `agent_test` 均零报告退出。
4. **`thread_local` 裸指针缓存 ZSTD 上下文泄漏（1h 负载 RSS 增长根因之一）**：
   `session_store.cpp` 原以 `static thread_local ZSTD_CCtx *cctx` / `ZSTD_DCtx *dctx` 裸指针缓存
   压缩/解压上下文，线程退出时 TLS 指针本身销毁但不调用 `ZSTD_freeCCtx`/`ZSTD_freeDCtx`——
   短生命周期回合 worker 每压缩/解压一次历史就泄漏一套 zstd 上下文（LSan 实测每套约 63KB）。
   **修复**：改为带析构释放的 RAII holder（析构调 `ZSTD_freeCCtx`/`ZSTD_freeDCtx`）。
5. **`compact_now` 在压缩未提交时漏冲刷摘要台账（压测对账偶发 missing=1 根因）**：
   `compact_context` 的摘要请求发出即真实消耗 API token 并推入 `pending_ledger_`，但
   `compact_now` 原先只在 `compact_context` 返回 true（压缩后体积缩小提交成功）时才调用
   `flush_usage_ledger()`——若 `compact_context` 因压缩后体积未缩小返回 false，此后若无普通回合
   触发 RAII 冲刷就直接空闲/退出，该批摘要 token 记录会永久滞留并丢失（造成台账与 HTTP usage
   对账偶发差 1 条摘要记录）。**修复**：在 `compact_now` 入口加 RAII `ScopeGuard` 保证所有退出路径
   （含返回 false 与异常展开）都冲刷台账；同时 `Agent::flush_usage_ledger` 在底层写库返回 false
   时把该批次放回队首重试（上限 8192 条防止磁盘永久故障 OOM），`record_usage_ledger` 失败时发出
   `[storage]` WARN 结构化日志（含 sqlite 错误文本，绝不包含凭据）。

## 工程易错点：异步日志与 journald 判定（自原 AGENTS 迁入）

- **异步日志纪律（`src/core/detail/core/log.hpp`）**：模板入口先查原子 `min_level` 未达级别零格式化；队列满只丢 DEBUG，INFO/WARN/ERROR 短等后同步兜底直写保证零丢失，ERROR 永不被令牌桶限流；
  写 journald 必须满足 `LIBLIUI_LOG_JOURNAL=1` 或（`sd_booted()>0` 且 `JOURNAL_STREAM` 非空且 **`fstat(2)` 是 `S_ISSOCK`**）——shell 常继承 `JOURNAL_STREAM` 但 stderr 是 pipe，不查 socket 会误灌系统 journal；
  模型链日志用 `ModelLogScopeGuard` 保证只有最外层 `ModelRunner::run_once` 打 start/ttft（防嵌套 ModelRunner 重复打不同 total_ms）；任何日志绝不打印 API token。
