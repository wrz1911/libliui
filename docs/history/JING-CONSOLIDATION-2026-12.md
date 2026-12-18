# 景：备份/记忆/恢复的巩固清单

> 历史归档（2026-12）：本清单已被
> [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md) 的“景：记忆、
> 备份与恢复的巩固状态”取代；研究证据见
> [`../JING-RESEARCH.md`](../JING-RESEARCH.md)。

日期：2026-12-18
范围：对照 `JING.md`、`IMPLEMENTATION-STATUS.md`、`DECISIONS.md`、
`JING-MEMORY-SYSTEM-RESEARCH.md`、`JING-MEMORY-COMPARISON.md`、最近的提交
记录和真实交互测试，整理已有设计目标的完成状态。**不新增面向用户的新特性**；
只修既有契约、验证缺口、安全边界、生命周期和文档偏差。

> 安全范围校准（2026-12-18）：本清单中的日志、操作账本、备份、artifact、
> jobs 和 journal 引用属于“机器记忆”，只为回顾、恢复和溯源服务。这里的
> 安全是**存储安全与恢复安全**，不是**信息泄露安全**。项目不承诺隐私/
> 保密，不以沙箱、全面脱敏、字段级访问控制、加密存储或防篡改档案为
> 设计目标；下列脱敏/guard/沙箱风险只记录现状，不作为持续加固项。
> 详见 `JING.md` §6.1 与 `DECISIONS.md` B-436。

> 后续范围（2026-12-18，B-440）：btrfs 操作级 checkpoint 不单独实现，
> 统一用 Git checkpoint + btrfs 自动快照；继续做 helper 授权缓存、Git/状态
> 保留、数据容量/冷归档降级和远端 journal 归因研究；定时验证、异地/加密、
> 在线状态恢复和语义回忆不做或暂缓。helper 授权缓存已按 B-439 落地。

## 0. 当前结论

主线闭环已经存在，并且经过了真实景聊天 AI 的独立验证：

- 默认 `~/jing` 工作区、`backup_source`、设置持久化；
- 会话事件/FTS5、operations 操作账本、backup 引用；
- 外部 Git 备份、btrfs helper、状态选择性备份、恢复/离线包；
- systemd journal 按需查询；
- `memory_search` / `operation_context` / `backup_*` Agent 工具；
- 异步 jobs（默认 3 worker、阶段 progress、queued/安全阶段取消）、
  `job_poll`、`job_cancel`、`backup_drill`；
- 备份保留/容量边界的初步实现；
- AI 无删除工具、状态备份离线恢复边界。

但现在应该进入**巩固阶段**，重点不再是继续加工具，而是：

1. 让文档与真实状态一致；
2. 给已实现的边界补可重复验证；
3. 清理新引入表/文件的长期增长；
4. 标出不能宣称已经完成的部分。

## 1. 已完成且有证据

| 设计目标 | 状态 | 证据/位置 |
|---|---|---|
| 默认工作区与备份范围为 `~/jing`，设置持久化 | 完成 | `JING.md`、`app_settings`、`jing.sessions` |
| 会话事件 SQLite WAL + FTS5 + artifact | 完成 | `SessionStore`、`jing.sessions` |
| 操作账本 + `operation_search` + operations FTS | 完成 | `operations_fts`、`jing.memory`、`jing.agent` |
| 查看/恢复/创建备份的 Agent 工具 | 完成 | `backup_agent.cpp`、`jing.backup_agent` |
| 外部 Git 裸仓备份 + 无变化不提交 | 完成 | `backup.cpp`、`jing.backup` |
| btrfs helper 初始化/快照/列表 | 完成；真实 root 删除未自动测试 | `backup_helper.cpp`、本机已观察到手工快照记录 |
| 用户主动分层恢复 + 恢复前安全备份 | 完成 | `recovery.cpp`、`jing.recovery`、`jing.recovery_ui` |
| 离线恢复包与恢复脚本 | 完成 | Git bundle / btrfs 目录副本测试 |
| systemd journal 按需查询 | 完成 | `journal_query.cpp`、`jing.journal` |
| 选择性状态备份，排除账号/设备凭据 | 完成 | `state_backup.cpp`、`jing.state_backup` |
| 状态备份时间桶自动保留 | 完成 | `retention.cpp`、`prune_state_backups_json`、B-441 |
| 备份授权缓存（TTL root helper serve） | 完成；真实 Polkit 启动未自动测 | `backup_helper.cpp`、`backup_agent.cpp`、B-439 |
| Git 历史轮换归档与自动/检查点归档清理 | 完成 | `git_history.cpp`、`retain_git_history_json`、B-442 |
| 热库容量观测与 artifact 写入降级 | 完成：`memory_status`、配额与预览回退；冷归档见 B-444 | `storage_stats`、`memory_status_json`、B-443 |
| 冷归档 events/operations/blobs/session_state/checkpoints | 完成：单归档 SQLite + archive/blobs，热冷联合检索，切换解冻，状态备份包含 archive | `session_store.cpp`、`archive_idle_sessions`、B-444 |
| 操作↔备份显式链接、`backup_links` | 完成 | `backup_links`、恢复/工具测试 |
| 操作上下文聚合操作/事件/备份/journal | 完成 | `memory_service.cpp`、真实 AI 交互 |
| 旧备份分页/搜索 | 完成 | `backup_search`、`jing.backup_agent` |
| 恢复演练（临时目录，不改 live 工作区） | 完成；Git/btrfs/state drill 均有测试 | `backup_drill`、`jing.backup_agent`、`jing.jobs` |
| 异步 backup/recovery/verify/drill jobs | 完成 | `job_service.*`、`jobs`、`jing.jobs` |
| 自动备份关联到 operation | 完成（关联本轮全部 operation；无用户事件时退回最后一个） | `turn_backup`、`operation_context` |
| 操作级 Git checkpoint | 完成 | `before_tool`、`origin=checkpoint`、真实 AI 测试 |
| 受保护路径 guard/删除审计/operations 脱敏 | 完成，但属于 best-effort、非隐私目标 | `backup_guard_*`、`deleted_at`、秘密脱敏测试 |
| 真实模型/工具交互 | 完成 | 独立临时景 RPC 实例 + 真实账号 token；见提交 `7b2b825` |

## 2. 尚未完成（不能宣称完成）

| 项目 | 缺口 |
|---|---|
| 新版 root helper 安装 | 本机安装的 helper 可能仍是旧版本；`snapshot-prune`/`prune` 自动清理需要重新安装后才生效 |
| 真实 root/Polkit 删除 | 真实 root 删除和 PAM 认证没有自动化测试；用户命名空间只能验证创建/列表，删除受权限限制 |
| btrfs 操作级 checkpoint | 不采纳：B-440 决定统一用 Git checkpoint + btrfs 自动快照 |
| 常驻 root helper 服务 | B-439 已实现 1800 秒 TTL 授权缓存 helper（默认关）；没有永久 systemd unit |
| Git 历史自动保留 | 已实现轮换归档与受保护 origin 的归档清理；活动仓过阈值后重建，原提交哈希保留；见 B-442 |
| 状态备份自动保留 | 已实现时间桶清理（最新必留，manual/agent 均参与，开关默认开）；见 B-441 |
| 定时验证/演练 | 不做（B-440）：`backup_verify`/`backup_drill` 仍由 Agent/用户触发 |
| 异地/加密 | 暂缓/不做（B-440）：无 btrfs send 异地、无加密状态/Git 备份 |
| 冷归档/容量配额 | 已实现热库/blob 阈值、写入降级与单归档冷库；归档自身不自动清理，sessions 行保留热库以维持侧栏，未做按月分片 |
| 远端 journal 关联 | 研究完成（`JING-REMOTE-ATTRIBUTION-RESEARCH.md`）：建议 unixd hello 增加 machine-id/boot_id/hostname，operation 增加执行 host 字段，journal fail-closed；运行时代码未改 |
| 在线恢复状态 | 保留离线恢复（B-440），不做在线替换 |
| 语义回忆 | 暂缓（B-440）：摘要/向量/图索引不做 |

## 3. 需要加固

### 3.1 刚发现并已经修掉的真实问题

1. **只读备份工具被误当成写操作**
   - 真实景 AI 一轮里调用 `job_poll`、`backup_search`、`backup_drill` 时，
     创建了多余的 Git checkpoint 和重复 `checkpoint` 链接。
   - 修复：这些工具加入只读分类；提交 `7b2b825`。
   - 复测：同一个临时景实例再次执行 `backup_drill → job_poll → backup_search`，
     备份数和链接数保持不变。

2. **空 `string_view` 绑定成 SQLite NULL**
   - `finish_job(..., error = {})` 使用默认空 `string_view` 时，
     `sqlite3_bind_text` 可能绑定 NULL，而 `jobs.error` 是 NOT NULL。
   - 修复：`bind_text` 对空输入统一绑定 `""`。
   - 由 `jing.jobs` 的 jobs 清理测试覆盖。

3. **旧库补列顺序错误**
   - `ensure_schema()` 原先在补 `sessions.parent_id` 之前就创建
     `sessions_parent` 索引；真正的旧库没有该列，重新打开会失败。
   - 修复：索引移到补列之后创建。
   - 由 `jing.sessions` 的旧 SQLite schema 回归测试覆盖（先删新列，
     再重开检查列和数据恢复）。

4. **备份 JSON 引用字段歧义**
   - `backup_agent` 的 `ref` 是实际提交/快照名，`memory_service` 的 `ref`
     是稳定引用、`ref_value` 才是实际值。
   - 修复：两处都额外提供 `stable_ref` 与 `ref_value`，保留旧字段以兼容
     已接入的调用；`jing.memory`/`jing.backup_agent` 覆盖。

5. **多实例启动会误失败其他实例的 jobs**
   - jobs 增加 owner_boot_id/owner_pid/owner_started_at；启动清理只失败
     boot 不同或 owner 进程已退出/启动时刻不匹配的任务。
   - 由 `jing.jobs` 覆盖：同一存活 owner 的 running job 保留，stale owner
     的 job 被标 failed。

6. **operation_context 持锁查询 systemd journal**
   - RPC 回调现在先短锁取出 operation，释放锁后调用
     `operation_journal_json`，再短锁组装上下文；不再在持有 store mutex
     时跑 journal 查询。
   - `jing.memory` 验证预计算 journal 的上下文入口。
   - journal 查询增加 2 秒软上限；超时返回部分结果并带 `timed_out`。

7. **自动备份曾只关联 turn 的最后一个 operation**
   - 现在按“锚点前最后一条 user 事件”截取本轮，并链接本轮全部
     operation；没有 user 事件时仍退回最后一个 operation。
   - UI 已在回合开始时记录用户消息 event seq，并通过
     turn_start_seq/outcome 传入；旧会话仍走上述兼容回退。
   - `jing.sessions` 覆盖显式起点、同一轮两个 operation 与跨轮隔离。

8. **shell guard 只匹配绝对路径/helper 全路径**
   - 现在保护命令令牌还会包含工作区相对路径、家目录相对路径的
     `~/`/`$HOME/`/`${HOME}/` 变体，以及 helper basename 的 delete/prune。
   - `jing.backup_agent` 覆盖相对路径、home 变体和 helper basename；guard
     仍是 best-effort，不承诺对抗间接/编码绕过。

9. **事件表工具文本保存原始秘密**
   - 新写入的 `Entry::Kind::tool` 事件文本使用与 operations 相同的
     脱敏规则；用户/助手消息、process/error 事件、Agent 历史仍保留原始
     文本，既存事件与 artifact 不追溯重写。
   - `jing.sessions` 覆盖工具事件脱敏。
   - 此项与 guard 都属于误操作/运营风险的 best-effort 现状；不承诺全面
     脱敏或保密，不继续扩展为隐私安全设计。

10. **恢复演练临时目录可预测**
    - 原实现按 PID+时间戳拼目录名；现在由 `mkdtemp` 创建（0700），避免
      本地可预测目录与竞态。
    - Git/btrfs/state drill 测试覆盖创建、核对和清理路径。

### 3.2 仍需优先加固

| 风险 | 建议 |
|---|---|
| jobs worker pool/取消/进度 | 已改为默认 3 worker + git/btrfs/state 资源锁；queued 立即取消，running 在安全阶段停止，进度按阶段写入 jobs。仍无跨进程 claim/lease、进程树强杀和结果体积上限 |
| 自动快照时间桶和 helper 新命令 | 需要补 `snapshot-prune`/`prune` 的 helper 集成测试；旧 helper 降级路径已写但未自动验证 |
| checkpoint 分类启发式 | 只读/写 shell 分类是保守启发式，可能误判/漏判；自定义工具默认当写操作为安全，但不能承诺精确 |
| guard 不是沙箱（非目标） | 直接相对路径/home 变体已补，但间接命令、变量展开和编码仍可能绕过；不把 guard/脱敏当隐私承诺，不再为“像沙箱”继续加码 |
| jobs/操作结果体积 | job result 直接存 SQLite；大结果没有截断/外置策略，长期可能膨胀 |
| 并发测试 | 旧库列迁移已补回归；“空 string_view”、会话索引顺序等说明还需要更多并发、锁和空值回归测试 |
| schema 版本 | 目前靠列探测迁移，没有 `user_version`/原子迁移；未来新增列需要统一迁移流程 |

## 4. 能力不足（与设计目标或同类相比）

- **操作粒度**：没有 Claude Code/Cursor 那种每次文件编辑的 checkpoint；
  目前是操作前 Git checkpoint、轮级/自动快照和手动备份。
- **层级化记忆**：没有 turn/session 摘要、来源链摘要或向量索引；只有 FTS
  和结构化字段。当前这是有意权衡，但长期召回体验仍不足。
- **状态恢复**：状态备份不能在线恢复，必须停景；AI 不能自动替换运行中的数据库。
- **删除边界**：Agent 没有删除备份工具；这是正确边界。但通用 shell/完全权限
  仍是另一层问题，guard 只能算工具层 best-effort。
- **备份完整性**：Git/btrfs/state 校验和 drill 可以手动/异步执行，但缺少定时
  验证、失败告警和恢复 SLA；btrfs drill 未单独端到端。
- **跨机与异地**：没有 remote host 记账、btrfs send、异地增量、加密备份。
- **存储生命周期**：Git 历史、State 备份、事件库、blobs、jobs 保留策略不统一；
  当前有 jobs 最近 2000 条清理，但不覆盖 Git/State/events 的长期归档。

## 5. 巩固顺序（不新增特性）

### P0

1. 重新安装更新后的 root helper 并验证 `snapshot-prune`/`prune`；在此之前
   保留旧 helper 降级逻辑。
2. 自动化验证：旧数据库迁移已补 `jing.sessions`；jobs 重启中断和 jobs 清理
   已补 `jing.jobs`；helper 目前只自动检查 `snapshot-prune`/`prune` 出现在
   帮助输出中，真实 root 删除仍需手工/系统级验证。
3. 修正文档与真实状态不一致处（已同步：真实模型账号 token 已验证；本机
   helper 手动安装/快照观察与自动化测试边界）。

### P1

1. 增加自动验证/演练调度与失败可见性。
2. 【非目标】Agent 运行时/持久化历史、用户/助手消息和非 tool 事件未做
   全面脱敏；文档已明确它不是保密系统，不再作为加固任务。

### P2（只有需求明确后才做）

- 冷归档、事件/操作/备份保留策略；
- btrfs send/异地、状态备份加密、更多去重；
- turn/session summarization、向量索引；
- 更细的操作级 btrfs checkpoint（需要常驻 helper 和保留策略）。

## 6. 验证基线

- 全量 `ctest`：**91/91 通过**（排除依赖外部 Wayland 主选区预置的
  `core.primary_selection`）。
- 文档链接检查通过。
- 真实独立景实例交互：创建 Git 备份 → 预览/恢复 → 恢复演练 →
  `backup_search` → `operation_context`；没有删除工具，也没有执行删除。

本次真实交互记录：`/tmp/jing-peer-ai-transcript.jsonl`（临时实例路径；
不含账号 token；验证后账号副本已清理）。
