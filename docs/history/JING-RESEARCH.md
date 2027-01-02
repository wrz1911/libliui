# 景：研究与调研附录

> 归档说明（2026-12-20）：本文已移入 `docs/history/`；它是历史调研附录，
> 不是当前设计规范或安全承诺。当前行为以 [`../JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) 与
> [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md) 为准。

> 状态：research appendix。本文是 2026-12 的历史调研、假设与证据，
> 不是当前设计规范或安全承诺。当前行为以 [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) 和
> [`IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md) 为准；本文中
> 的“尚未”“下一步”可能已被后来的 B 决策和实现取代。
>
> 第 1–5 章由五篇旧调研文档合并；原始文件保留在 Git 历史中。各章保留
> 原稿的内部编号与日期，便于回看当时的判断。第 6 章是 2026-12 补充的
> 法律/用户知情调研。

## 目录

1. 记忆、备份、回溯系统研究
2. 同类实现对照
3. 异步 job：并发、进度与取消
4. 备份 helper：常驻授权与 Polkit 交互
5. 远端 unixd 操作归因：boot_id / PID / journal
6. 法律、用户知情与安全边界研究
7. 四层记忆、CPU cache 与 NPU/ROCm 调研
8. DSH 上下文 token 管理调研


## 1. 记忆、备份、回溯系统研究

> 原稿：`JING-MEMORY-SYSTEM-RESEARCH.md`（2026-12-18）。

日期：2026-12-18
范围：聊天窗口中的 AI 能否直接使用景已集成的操作账本、备份、恢复、
日志与状态能力。本文不把设置面板/按钮的易用性作为约束；设置界面只是
人工兜底入口，不是 AI 能力的来源。

> 定位说明（2026-12-18）：本文讨论的会话、操作账本、备份、artifact、
> jobs 和 journal 引用是机器记忆，用于后续回看、恢复与溯源。项目关注
> 存储安全（不丢、不坏、可恢复、删除可审计），不承诺隐私，也不把
> 泄露信息安全、沙箱、全面脱敏或加密存储作为设计目标。详见
> `JING.md` §6.1；现有脱敏/guard 只是 best-effort 运营措施。

进展（2026-12-18）：第 3.3 节的备份工具已首先落地为 `backup_status`、
`backup_inspect`、`recovery_preview`、`recovery_apply` 和 `backup_run`；
AI 可以检查和恢复 Git/btrfs 备份、检查状态备份并创建三类备份，但没有删除
工具。随后已落地 `memory_search`、`operation_context`、`backup_links`、
`operations_fts`、turn 锚点和 `backup_verify`；随后又补了自动 btrfs
时间桶保留、Git maintenance、状态 blobs 去重、操作级 Git checkpoint、
受保护路径 guard、快照删除审计与 operations 秘密脱敏；异步 job、常驻
helper、操作级 checkpoint 的 btrfs 后端与冷归档仍待后续阶段。随后又
落地 jobs 异步 backup/recovery/verify、job_poll、自动快照最小间隔与
auto turn_backup 关联；随后补上旧备份分页/搜索、恢复演练、jobs 默认
3 worker 与进度/取消、job_cancel、journal 软超时和显式 turn_start_seq。
当前仍需后续的是常驻 helper、真实 root 删除验证、btrfs 操作级 checkpoint、
冷归档/长期保留与语义召回；隐私/沙箱/全面脱敏不是设计目标（见
`JING.md` §6.1）。本文第 4 节中的部分性能建议是研究阶段的建议，现状以
`JING.md`/`IMPLEMENTATION-STATUS.md` 为准。

### 0. 结论摘要

当前已经实现“底层能力很多，但 AI 看不到完整闭环”：

- AI 可以直接用 `session_search`、`operation_search`、`journal_query`、
  `session_read`、`artifact_read`；
- Git 备份、btrfs 快照、状态备份、恢复和离线导出目前主要只存在于设置
  面板，Agent 没有等价的结构化工具；
- 操作账本、备份引用、恢复操作和 journal 之间只有零散字段，没有稳定的
  互相引用接口；
- 自动备份没有按时间桶保留；操作检索没有 FTS；状态备份是全量拷贝；
  btrfs 自动快照每次都要重新请求 Polkit 认证；
- 当前真实状态数据很小（见第 1.3 节），但每条路径都没有明确的长期保留、
  冷归档或容量上限。

建议顺序不是先加向量检索，而是：

1. **Memory Kernel / 统一读模型**：给 AI 一个稳定的 `memory_search` +
   `memory_get`（或 `operation_context`），把会话、操作、备份、恢复和
   journal 引用统一起来；
2. **结构化关联**：备份与操作、turn、恢复前安全备份、验证/删除状态之间
   增加显式链接；
3. **AI 可调用动作**：备份/快照/验证/恢复作为工具，长任务走 job/poll，
   不阻塞模型回合；写操作沿用权限与审批边界；
4. **性能与保留**：operation FTS、Git 维护/批处理、btrfs 时间桶保留、
   状态备份去重、数据库归档与配额；
5. 向量检索继续暂缓；如果以后上，应作为现有结构化索引之外的增量索引，
   不替代消息/操作/备份的来源链。

### 1. 现状审计

#### 1.1 AI 当前能用的能力

| 能力 | AI 当前入口 | 结论 |
|---|---|---|
| 会话历史 | `session_search` / `session_read` / `artifact_read` | 可用，带 FTS5 范围和 artifact 分页 |
| 操作账本 | `operation_search` | 可用，但无 FTS，跨字段全表扫描 |
| 系统日志 | `journal_query` | 可用，按需读 `sd-journal`，默认 24 小时窗口 |
| Git 备份 | 无 Agent 工具，设置页“备份” | AI 不可直接列举、创建、验证或恢复 |
| btrfs 快照 | 无 Agent 工具，设置页“快照” | AI 不可直接列出、创建或删除；helper 需经 `pkexec` |
| 用户恢复 | 无 Agent 工具，设置页“恢复” | AI 不可做差异预览、恢复或读取恢复结果 |
| 状态备份 | 无 Agent 工具，设置页“状态” | AI 不可直接触发 |
| 当前备份配置 | 仅启动时写入系统提示的少量路径 | 运行时变化后可能过期；没有实时状态工具 |
| 运行结果/失败诊断 | 普通 shell 工具可以绕行 | 需要了解 SQLite/路径/helper，结果非结构化，不适合长期记忆 |

AI 只能看到 system prompt、工具 schema 和工具返回值。没有工具的能力对
聊天 AI 来说等于不存在；AI 不会知道设置面板里有某个目录或开关。

#### 1.2 数据模型现状

`operations`：

```text
session_id, call_id, tool, command, args, workspace_root, cwd,
started_at, finished_at, event_seq, result_seq, boot_id, pid
```

`backups`：

```text
kind, source, target, ref, message, session_id, created_at
```

目前缺少：

- `backups` 到 `operations` / 具体 turn 的显式引用；
- 恢复操作的 `backup_id`、`pre_restore_backup_id` 或结构化关联表；
- 备份健康字段（verified、failed、deleted、size、duration）；
- 自动 Git/btrfs 备份的 operation 记录和 turn 锚点；
- `operations` 的全文索引；`operation_search` 现在对
  `tool/command/args/workspace_root/cwd/call_id` 做 `instr(lower(...))` 扫描；
- journal 查询和操作账本之间的关联工具：AI 需要手动从
  `operation_search` 取 boot_id/pid/time，再拼一次 `journal_query`。

恢复操作目前只把 `restore <kind> <ref> ...` 放进 `operations.command`；
查询可以读出来，但无法可靠地按 backup 外键反查，也不方便按结果过滤。

#### 1.3 本机实测规模

2026-12-18 在本机状态目录观察到的数据：

```text
状态目录              ~3.7 MiB
jing.sqlite3          ~3.1 MiB
events 行数           337
operations 行数       2
backups 行数          3
events_fts_data       ~1.25 MiB
events_fts_content    ~0.40 MiB
exports/              ~650 KiB（可重建）
外部备份目标           /mnt/data/jing-back，约 3.1 MiB
```

当前规模远未触及 SQLite 极限，问题主要是增长趋势和 AI 入口，不是今天
的磁盘空间。

一次本地合成基准（10 万条 operations，当前 `instr(lower(...))` 六字段
扫描、取 20 条）约为 60 ms/查询；扫描成本随行数和 `args` 平均长度线性
增长。这不是生产数据，只用来确认检索路径不能长期停留在全表扫描。

#### 1.4 现有执行路径的瓶颈

#### Git 备份

- 每次备份都执行一次 `git init --bare`，即使外部裸仓已经存在；
- `git add -A` 需要遍历工作树并对变更文件 lstat；大型工作树会受到
  filesystem scan 成本影响；
- 每轮结束自动备份，线程忙时直接跳过，可能丢掉一次应记录的备份；
- 没有 Git maintenance/commit-graph/对象打包策略；
- 没有自动备份的时间桶/保留策略，也没有对超大 blob 的策略；
- Git 仓库对象增长主要是数据本身；真正容易失控的是每轮扫描与
  commit 数量，以及状态备份的全量复制。

#### btrfs 快照

- 快照本身是 CoW、创建成本低，但每个快照都有元数据成本；
- 自动快照按 turn 触发会无限积累，当前没有 workspace 快照保留策略；
- 每次创建/删除都重新经 `pkexec`，对自动循环和 AI 工具都不可用；
- btrfs 快照不包含嵌套子卷，`~/jing` 是子卷后仍要显式避免把
  `.cache`/构建产物当普通目录/子卷混用；
- btrfs qgroup 会引入额外元数据开销，不能为了统计就无条件启用；
- 本地快照不是异地备份；要跨磁盘/离线恢复需要 `btrfs send` 或目录导出。

#### 状态备份

- 当前每次全量复制 `blobs/` 与 `tools/`；长期会产生重复数据；
- 数据库用 SQLite online backup，正确；但 blobs/tools 没有增量或去重；
- 状态备份的保留、验证和配额尚未定义；
- 状态备份的恢复目前是离线复制，不能由 AI 在应用中直接替换当前数据库。

#### 会话库与操作库

- 会话事件已有 FTS5，但 `events_fts_content` 与正文重复，索引随正文增长；
- `events`、`user_checkpoints`、`session_state`、`blobs` 没有热度/冷归档；
- `operations` 没有 FTS、没有归档、没有按行数/时间分页的稳定 cursor；
- `history`/exports 可重建，但没有单独的保留策略。

#### 日志

- `journal_query` 默认 24 小时窗口和 limit 是正确方向；
- 不能把 journal 复制进 SQLite，否则会复制系统已有的轮转/压缩；
- 但没有“给我某次操作的上下文”的组合工具，AI 需要手动关联
  boot_id、pid 和时间。

### 2. 外部经验

#### Git

- Git 官方 `git-maintenance` 把优化从每次写入中拆出来，提供
  commit-graph、loose-objects、incremental-repack、gc 等后台任务；
  Linux 上可通过 systemd user timer 定时执行。
  <https://git-scm.com/docs/git-maintenance>
- 大型工作树可用 `core.fsmonitor` 避免每次全量 lstat；
  `core.untrackedCache` 也可降低未跟踪文件扫描成本。
  <https://git-scm.com/docs/git-update-index>
- Git 邮件列表中的实际案例显示，`git add .` 在大型仓库中可能极慢，
  fsmonitor/untracked cache 主要改善 `status`/`add` 的全树扫描。
  <https://lore.kernel.org/git/CAOHNGAW7ucD+xqvEuvq2GHMc42+WdKJX44XGguadK_y=pMf0Vg@mail.gmail.com/T/#u>

#### btrfs / Snapper

- Snapper 用时间线/编号快照和数量/年龄限制控制快照空间；长期运行的快照
  必须有清理算法，否则快照会持续占用空间。
  <https://documentation.suse.com/zh-cn/sles/15-SP7/html/SLES-all/cha-snapper.html>
- ArchWiki 明确警告：qgroup 在大量快照/频繁删除场景会增加元数据开销和
  性能影响，不能默认开启。
  <https://wiki.archlinux.org/title/Btrfs#Quota_groups_(qgroups)>
- btrfs 快照只复制子卷，不包含嵌套子卷；“快照能回滚”不等于“异地备份”。

#### SQLite / FTS

- FTS5 是独立全文索引；对长期日志应优先把索引和正文分离/外部内容化，
  只索引需要检索的字段，控制索引增长。
  <https://www.sqlite.org/fts5.html>
- 有项目把热任务索引和冷归档索引拆成两个 SQLite 数据库，并对 FTS 大小
  设定重建阈值；这支持“热库 + 冷归档 + 统一读模型”的方向。
  <https://github.com/Runfusion/Fusion/blob/6a019f60148575f682691908848b52db37609917/docs/storage.md>
- SQLite 官方论坛也提醒 FTS5 查询计划和选择率需要用真实数据验证，不能
  只凭“建了索引”推断性能。
  <https://www2.sqlite.org/forum/info/ccbfae0399dd3235?t=c>

#### Agent memory

- 近期 Agent 记忆研究强调 provenance-aware 和结构化事件帧，而不是只靠
  一个扁平向量库；稳定引用、来源链和可回溯展开是长期记忆的关键。
  <https://browse-export.arxiv.org/abs/2608.29606?context=cs>
  <https://aclanthology.org/2026.acl-long.277/>
- 对景的启发：先建立“事件 / 操作 / 备份 / 恢复”的结构化来源图，再用
  FTS 做检索；向量索引以后可以附加在这个来源图上，不替代它。

### 3. 目标：AI 优先的记忆核心

#### 3.1 Memory Kernel

新增一个供 Agent 工具、设置面板和恢复 UI 共用的服务层；不要让 UI 自己
实现备份/恢复逻辑。建议拆成四个服务：

1. `EventStore`：现有 sessions/events/FTS、artifact；
2. `OperationStore`：operations、对操作的过滤/检索和状态；
3. `BackupStore`：backups、备份健康、保留、快照/仓库查询；
4. `MemoryRecall`：统一读模型与 context 组装。

它们的返回值都应该包含稳定引用，例如：

```text
event:<session_id>:<seq>
operation:<id>
backup:<id>
blob:<artifact_id>
journal:<boot_id>:<cursor>
```

引用只带必要的摘要，详细内容由后续读取工具展开，避免把长数据塞进模型
上下文。

#### 3.2 数据模型建议

#### 关联表

```sql
CREATE TABLE backup_links (
    operation_id INTEGER NOT NULL,
    backup_id INTEGER NOT NULL,
    role TEXT NOT NULL, -- created / restored / pre_restore / source
    PRIMARY KEY (operation_id, backup_id, role)
);
```

写入时同时记录：

- Git 手动/自动备份：`created`；
- btrfs 快照创建/删除和状态备份：`created`；
- 恢复：`restored` + `pre_restore`；
- 可选 `source` 指向恢复前来源备份。

#### backups 增量字段

建议逐步增加：

```text
origin              manual / auto / pre_restore / state
turn_anchor_seq    自动备份对应的会话事件序号
operation_id       产生该备份的内部/工具操作
status             ready / failed / deleted
verified_at        最近一次验证时间
size_bytes         估算/实际占用
duration_ms        生成耗时
deleted_at         删除快照/恢复点的时间
```

#### operations 增量字段

当前已有 `boot_id`、`pid`；建议补充：

```text
kind       tool / backup / restore / snapshot / maintenance
status     running / ok / failed / cancelled
error      短错误摘要
turn_anchor_seq  自动动作对应的最后会话事件
remote_host      远端 unixd 执行时标记 host；当前远端 PID 可能不存在
```

这样 `operation_search` 返回的是统一的活动记录，AI 不需要先猜是哪一种
表，再拼查询。

#### 自动备份与 turn 的关联

每轮结束的自动备份不应只有 `session_id`。增加 `turn_anchor_seq`（或
等价 turn id），使 AI 可以从“某条用户消息/最后事件”精确找到那一轮产生
的备份，也可以从备份反查对话。

#### 3.3 Agent 工具面

工具数量要克制。建议把读和写分开，并用一个小的动作工具面暴露执行能力。

#### 只读工具（建议优先级 P0）

```text
memory_search(query, kinds?, since?, until?, limit?, cursor?)
memory_get(ref)
backup_status()
operation_context(operation_id)
```

- `memory_search` 汇总 session/operation/backup 搜索命中；返回类型、稳定
  引用、时间和简短摘要；默认不过度返回正文。可保留现有细粒度工具作为
  低层工具。
- `memory_get` 按 `event:...` / `operation:...` / `backup:...` 读取详情，
  或至少复用 `session_read`/`operation_search`/`backup_status`。
- `backup_status` 返回当前工作区、备份源、Git 目标、btrfs/helper 状态、
  最近备份、保留策略、数据库/磁盘占用；让 AI 不必依赖启动时的过期
  system prompt。这是解决“设置改了但 AI 不知道”的关键。
- `operation_context` 是“回溯”核心：输入一个操作 id，返回操作本身、
  对应事件、关联备份、恢复前安全备份，以及以该操作的时间/boot/pid 为
  过滤条件的 journal 查询结果或摘要。

#### 写入/动作工具（建议优先级 P1）

```text
backup_run(kind=git|state)
snapshot_run()                 # 或 backup_run(kind=btrfs)
backup_verify(backup_id)
recovery_preview(backup_id, paths?)
recovery_apply(backup_id, paths?, all=false)
snapshot_delete(backup_id)     # 需要显式确认
job_poll(job_id)
```

- 长任务不能阻塞 Agent 回合：创建备份、导出、恢复、删除快照都返回
  `job_id`，由 `job_poll` 轮询；操作账本和 backups 表同步记录状态。
- 写操作仍遵守现有权限/审批边界；读操作不需要 UI。恢复和删除是变更类
  动作，不能让工具参数“悄悄”产生破坏性后果，建议统一走确认回调或
  强制 `confirmed=true` 并使用现有审批路径。
- 动作工具内部直接调用 `BackupStore`/恢复服务，而不是重新拼一套 UI
  逻辑；UI 和 Agent 得到相同结果。

#### 系统提示

启动时只放“如何使用工具”和通用约定，不把路径当成长期事实。当前
system prompt 里的 Git 路径是启动时快照；设置运行期修改后，Agent
应通过 `backup_status` 获取最新状态。类似地，btrfs/helper 状态、状态
备份目录和保留策略都应由工具返回。

#### 3.4 典型回溯闭环

1. **“上次让我改了什么？当时备份了吗？”**
   `memory_search(query)` → `operation_context` → 操作、对应事件、
   `created` backup、时间线；必要时 `git show`/快照差异。
2. **“为什么那条命令失败？”**
   `operation_search` → `operation_context` → 用 boot_id/pid/时间调用
   `journal_query`；输出紧凑摘要，不复制 journal。
3. **“恢复到昨天下午的版本。”**
   `memory_search(kinds=backup)` → `backup_status` → `recovery_preview` →
   `recovery_apply`；先记录 pre-restore，再执行，最后把结果和操作引用
   返回给模型。
4. **“长期历史里有没有类似的事？”**
   `memory_search` 查询热/冷归档的热点索引；结果只给引用和摘要，避免
   把长期数据全部塞入上下文。

### 4. 性能与效率

#### 4.1 优先级矩阵

| 问题 | 现状 | 建议 | 目标 |
|---|---|---|---|
| 操作检索 | `instr(lower(...))` 全表扫描，6 个字段 | `operations_fts`（trigram）+ 外部内容/触发器；只索引可搜索字段 | 百万级操作下检索仍为索引查询；限制返回摘要 |
| 会话/操作正文重复 | `events_fts` 与正文同时增长 | 评估 external-content FTS；FTS `optimize` 按阈值执行；定期重建/冷归档 | 控制索引相对正文倍率 |
| Git 自动备份 | 每次 `git init --bare`、`add -A`、每轮 | 初始化一次；配置/使用 `core.untrackedCache`（大工作树可选 fsmonitor）；后台 `git maintenance`；同一仓库单写队列 | 空闲/未变更备份只做轻量检测；对象库定期整理 |
| 备份触发 | UI 自动备份忙时跳过；Agent 备份经 jobs 队列 | 默认 3 worker + 资源锁、progress/cancel、job_cancel；自动备份仍需 AI/用户触发 | 不丢应记录的备份，不阻塞模型 |
| btrfs 快照 | 每次经 pkexec；按 turn 无上限 | 时间桶保留；常驻最小权限 helper/服务或受控免交互创建；删除仍走授权 | 自动快照可运行且磁盘可控 |
| 状态备份 | 全量复制 blobs/tools | reflink/hardlink/内容寻址增量；仅复制变更或链接未变文件；保留策略 | 备份大小不再随次数线性膨胀 |
| journal | 默认 24h；按需读 | 保持外部存储；`operation_context` 自动组装条件 | 不引入日志副本，查询可预测 |
| AI 上下文 | 工具可能返回大段 args/message | 摘要+引用+分页；详情按需取；统一输出预算 | 同等信息使用更少 token |

#### 4.2 Git 性能建议

- 外部裸仓只在不存在 `HEAD` 时初始化；已存在则跳过 `git init --bare`；
- 保持同一个 Git index；大工作树用 `git status`/`git add` 的缓存机制；
  对巨大的生成目录配置明确排除（`.gitignore`/应用默认 ignore）；
- 在备份完成后按阈值运行 `git --git-dir=... maintenance run --auto`，
  长期定时执行 `commit-graph`、`incremental-repack` 等任务；避免每次
  commit 都触发完整 `gc`；
- 自动备份可以按时间窗口去抖：短窗口内多次回合的变更合并为一次
  commit，或至少保证上一次备份未完成时排队而不是丢弃；
- 对 `git add -A` 的耗时记录到 backup record，超过阈值时提示/降低频率。

#### 4.3 btrfs 与状态备份

- **自动快照保留**：建议至少按时间桶，例如保留最近 24 个每小时、
  14 个每日、8 个每周、6 个每月；pre-restore 单独保留 7 天。具体数值
  应以实际快照元数据和磁盘占用调整，不能无上限按 turn 增长；
- **Polkit 认证**：`pkexec` 每次操作都弹出认证，不适合每轮自动快照，
  也不利于 AI 自主使用。可研究一个小的 systemd root helper 服务，
  使用受限 D-Bus/Unix socket、Polkit 动作和 `auth_admin_keep`，只有
  白名单 snapshot 操作；删除仍单独确认。此方案需重新做安全评审；
- **状态备份去重**：同一文件系统优先 reflink，跨文件系统可用内容寻址
  store + manifest；无法去重时至少记录总量和基线，超过阈值暂停；
- **空间卫生**：避免启用 btrfs qgroup 作为默认统计手段；用
  `btrfs filesystem usage`、subvolume 元数据和备份元数据做粗粒度监控；
- **异地恢复**：本地快照不能当异地备份；可以增加 `btrfs send --parent`
  增量到另一块 btrfs 磁盘/远端，同时保留现有离线导出脚本。

#### 4.4 Agent 调用效率

- 工具返回稳定 ID，不返回无界文本；限制单次 result 大小，详情二次取；
- 备份/恢复/导出使用 job，返回进度/阶段，不占用模型回合；
- `journal_query` 保持默认 24h 窗口和合理 limit；操作上下文组合查询
  由服务端完成，减少模型多次调用的 token/延迟；
- 在 DB 层预编译/缓存常用查询；对 `operations`/`backups` 增加必要索引；
- 自动维护任务（FTS optimize、WAL checkpoint、Git maintenance、保留
  清理）放进后台，不阻塞聊天回合。

### 5. 长期数据增长

#### 5.1 数据分类

| 数据 | 增长来源 | 建议保留/归档 |
|---|---|---|
| `events` + FTS | 每轮对话/工具输出 | 热窗口（例如时间/大小阈值）；更早按月份冷归档 DB，保留会话 ID/seq 可检索 |
| `user_checkpoints` / `session_state` | 每轮/每条用户消息 | 随会话归档；保留分支必要的最新状态 |
| `operations` | 工具调用/内部动作 | 热窗口 + 按月冷归档；先建 FTS，支持跨热/冷统一查询 |
| `backups`/`backup_links` | 每次备份/恢复 | 元数据小，随引用保留；删除的引用标 deleted，不静默消失 |
| `blobs`/`tools` | 大输出、Agent 工具 | 按引用 GC；归档时搬迁，不能删除仍被热/冷事件引用的 blob |
| Git 对象 | 工作区变更 | 不自动重写历史；按阈值维护/打包；超大 blob 纳入排除/配额策略 |
| btrfs 快照 | 自动/手动 | 时间桶 + 数量/空间上限；旧快照按策略删除并记录 |
| 状态备份目录 | 每次状态备份 | 保留最近 N 个 + 时间桶；增量/去重；与凭据排除规则一起测试 |
| `exports/` | 用户导出 | 可重建，单独保留/清理策略 |
| systemd journal | 系统持续写入 | 不复制；依靠 journald 轮转，继续按需查询 |

#### 5.2 冷归档与统一检索

推荐“热库 + 月度冷归档库”两段结构：

- 热库保留最近会话/操作和当前 FTS；
- 超阈值后把完整事件、操作移动到冷归档 SQLite（保留原 id/ref）；
- 冷归档同样带 FTS，`memory_search` 通过 ATTACH/路由并行查热与冷；
- 归档只移动可重建/过期数据，不改变来源链；源引用仍可解析；
- 归档操作本身进入 operations，支持“归档发生在什么时候、影响了哪些
  会话”。
- 不把长期数据全部载入内存或模型上下文；AI 只看命中和摘要。

#### 5.3 汇总与来源链

- 保留原始事件/操作作为不可变来源；派生摘要（turn/session digest）
  只作为附加索引，不替换原始记录；
- 每条摘要带 `source_refs`，可以下钻回原始事件、操作和备份；
- 这符合近期 Agent memory 研究中 provenance-aware/structured episodic
  memory 的方向；后续若加 embedding，只对摘要/事件建增量索引，来源链
  仍以 SQLite 结构化记录为准。

#### 5.4 容量与背压

需要 `backup_status`/`memory_status` 暴露：

- 热库/冷库大小、各表行数、blobs/tools 大小；
- 最近备份耗时、失败、跳过原因；
- btrfs 快照数量和估计占用；Git 对象库大小/last maintenance；
- 当前保留策略和下一次清理；
- 磁盘剩余空间/配额阈值。

达到阈值时应停止/降级自动动作并返回明确错误，不静默失败；例如暂停
自动 btrfs 快照、只保留手动备份，或跳过新的状态备份。

### 6. 建议落地顺序

#### Phase 0：让 AI 能看到（只读、低风险）

1. 增加 `backup_status`（当前路径/目标/helper/计数/保留/健康）；
2. 增加 `memory_search` + `memory_get`（先聚合 session/operation/backup，
   返回 refs 和摘要）；
3. 增加 `operation_context`（operation + 事件 + backup 链接 + journal
   关联），复用现有 journal 查询；
4. 增加 `backup_links`、backup 的 status/verified/size/duration/
   turn_anchor_seq 字段；
5. 自动 Git/btrfs/state 备份写入可检索的 backup 记录并关联 turn。

验收：对任意一次历史操作，AI 无需读 UI 即可回答“当时执行了什么、
哪个备份/恢复点对应、日志里发生了什么”。

#### Phase 1：让 AI 能做（动作、异步、保留）

1. `backup_run` / `snapshot_run` / `backup_verify` / `snapshot_delete`；
2. `recovery_preview` / `recovery_apply`（复用当前预恢复安全备份）；
3. job 表和 `job_poll`，长任务不阻塞模型回合；
4. Git maintenance、自动 backup coalescing、btrfs 时间桶保留、状态备份
   去重；
5. 操作/backups 的索引、FTS 和基本配额。

验收：AI 可以在一次聊天回合中触发备份并拿到 job_id，稍后查询结果；
自动流程不因线程忙静默丢备份；长期运行不会无限保留快照/副本。

#### Phase 2：长期记忆与冷数据

1. 热库/冷归档库、ATTACH 路由、FTS 重建阈值；
2. blobs/tools 引用 GC、容量/磁盘阈值、`memory_status`；
3. session/turn 汇总表（带 source_refs）与长期摘要；
4. btrfs send 增量异地备份；
5. 最后再评估向量索引，作为摘要/事件的附加索引。

验收：数据超过热库阈值后仍能查到历史；归档/清理不影响恢复与审计；
数据库/备份大小在长期使用下有界或按策略受控。

### 7. 非目标与注意事项

- 不把 systemd journal 复制进 SQLite；
- 不先引入向量数据库；先解决结构化来源链和 FTS；
- 不因为“保存状态”而把账号 token、设备凭据、私钥带入备份；
- 不自动挂载/覆盖用户根文件系统；离线恢复脚本由用户主动执行；
- 不依赖启动时写死的路径；AI 通过状态工具读取当前配置；
- 远端 unixd 的 boot_id/PID 目前是景宿主的值/可能缺失，关联 journal
  时要标明 remote，避免错误归因；
- 长期历史不要全部塞进模型上下文：工具返回摘要和引用，按需展开。

### 8. 参考资料

- Git maintenance：<https://git-scm.com/docs/git-maintenance>
- Git update-index / fsmonitor：<https://git-scm.com/docs/git-update-index>
- Git 大型仓库 `git add` 讨论：
  <https://lore.kernel.org/git/CAOHNGAW7ucD+xqvEuvq2GHMc42+WdKJX44XGguadK_y=pMf0Vg@mail.gmail.com/T/#u>
- Snapper 快照保留/清理：
  <https://documentation.suse.com/zh-cn/sles/15-SP7/html/SLES-all/cha-snapper.html>
- ArchWiki Btrfs / qgroups：
  <https://wiki.archlinux.org/title/Btrfs#Quota_groups_(qgroups)>
- SQLite FTS5：<https://www.sqlite.org/fts5.html>
- SQLite FTS5 query-plan 讨论：
  <https://www2.sqlite.org/forum/info/ccbfae0399dd3235?t=c>
- 热/冷 SQLite FTS 索引实践：
  <https://github.com/Runfusion/Fusion/blob/6a019f60148575f682691908848b52db37609917/docs/storage.md>
- Agent Zero Memory（provenance-aware memory）：
  <https://browse-export.arxiv.org/abs/2608.29606?context=cs>
- Structured Episodic Event Memory：
  <https://aclanthology.org/2026.acl-long.277/>

---

## 2. 同类实现对照

> 原稿：`JING-MEMORY-COMPARISON.md`（2026-12-18）。

日期：2026-12-18
范围：对比公开的 Agent checkpoint、长期记忆、审计、系统快照和备份实现，
判断景这套“备份 + 操作账本 + 回溯 + AI 工具”的原生闭环是否有同类，以及
优势和下一步改进方向。

### 0. 结论

单点同类很多：

- Agent checkpoint/rewind（Claude Code、Cursor、Aider）；
- 长期记忆框架（Mem0、Letta、Zep、OpenHands）；
- Agent 审计/可观测性（agent-ledger-guard、LangSmith/Langfuse/OTel）；
- 系统快照/备份（Snapper、btrbk、restic、borg）。

但**把操作系统级恢复点、结构化操作账本、systemd journal、选择性状态备份
和 AI 可直接调用的检查/恢复工具放在同一套本地来源链里的实现很少**。

景的优势不是“发明了 Git/btrfs/FTS”，而是：

1. **来源链完整**：会话事件、工具操作、备份记录、pre-restore、journal
   查询之间存在真实的 id/时间/boot/pid 关联，而不是只有一个扁平记忆库；
2. **AI 原生**：`backup_status`、`backup_inspect`、`recovery_preview`、
   `recovery_apply`、`backup_run` 直接进入 Agent 工具面，不依赖设置面板
   或 MCP；
3. **OS 原生恢复物**：外部 Git 裸仓、btrfs 快照、普通目录备份、离线恢复
   脚本；没有私有快照格式；
4. **数据处置与恢复边界清楚**：Agent 无删除工具、状态备份排除凭据、
   恢复前自动 pre-restore、btrfs helper 白名单和路径/UID 校验；
   这些是存储/恢复与数据选择边界，不是隐私或信息泄露防护承诺；
5. **本地自主**：不依赖 MCP、云端记忆、向量数据库或第三方 Agent memory
   服务；SQLite、Git、btrfs、rsync、libsystemd 都是本机原语。

劣势也同样明确：

- 这是“按轮/手动”的恢复粒度，不是 Claude Code/Cursor 那种编辑级
  checkpoint；
- 还没有操作级/命令级自动恢复点，shell 的副作用只能靠轮级快照兜底；
- 审计没有哈希链或防篡改，操作库没有 FTS；
- 备份没有成熟工具的加密/异地/去重/校验体系；
- 没有通用保留、冷归档、容量配额和恢复演练；
- 长期记忆没有语义摘要/图/向量，只有 FTS + 结构化字段；
- 状态备份不能在线恢复。

### 1. 景的系统到底是什么

不是“备份工具”，也不是“向量记忆”。更准确的定位是：

> 面向本地 Agent 的 **可审计、可回溯、可恢复的执行与记忆层**。

它把五类对象放在一套文件/数据库系统中：

| 对象 | 存储 | 作用 |
|---|---|---|
| 会话事件 | `events` + FTS5 + artifact | 对话与工具输出 |
| 操作账本 | `operations` | 哪个工具、什么命令、何时、何 cwd、哪个进程/boot |
| 备份引用 | `backups` | Git 提交、btrfs 快照、状态备份、pre-restore |
| 文件状态 | 外部 Git 裸仓、btrfs 子卷快照 | 可检查、可恢复的工作区 |
| 状态 | 选择性状态备份目录 | SQLite + blobs + tools，不含账号/设备凭据 |
| 系统日志 | systemd journal（不复制） | 通过时间/boot/pid 关联外部日志 |

Agent 通过这些对象回答：当时做了什么、影响哪个工作区、是否能恢复、
恢复前有没有安全点、外部系统日志说了什么。

### 2. 同类实现对照

#### 2.1 Agent checkpoint / rewind

| 系统 | 做法 | 与景重叠 | 景的差异 |
|---|---|---|---|
| Claude Code | 每个用户 prompt 前捕获文件 checkpoint；`/rewind` 恢复文件和会话；保留约 30 天；**Bash 命令独有的修改不追踪** | 对话 + 文件恢复 | 景是外部 Git/btrfs 原生恢复，带操作账本、journal、pre-restore、状态备份和 AI 检查工具；但没有编辑级 checkpoint |
| Cursor | 聊天消息 hover 后 Restore Checkpoint；文件级快照；独立于 Git；终端命令不覆盖 | 文件回滚 | 景把 Git 提交作为一等备份、支持 btrfs 和选择性状态；备份目标在工作区之外；支持 CLI/AI 检查和恢复 |
| Aider | 每次 AI 修改自动 Git commit；`/undo` 回退最近一次 | Git 自动 checkpoint | 景不依赖项目内 `.git`，外部裸仓 + 多备份类型 + 结构化审计；但 Aider 的每编辑粒度更细 |

来源：

- Claude Code Checkpointing：<https://code.claude.com/docs/en/checkpointing>
- Cursor Agent：<https://cursor.com/ja/help/ai-features/agent>
- Aider Git integration：<https://aider.chat/docs/git.html>
- Claude Code checkpoint 与 Bash 限制的说明：
  <https://www.eon.io/blog/claude-code-rewind-bash>

**结论**：checkpoint 赛道已经很成熟，但主要是**文件编辑的回退**。景的
“操作 -> 备份 -> 恢复演练 -> 系统日志”更接近可审计恢复系统。Claude Code
明确不追踪 Bash 造成的文件修改；景如果实现操作级 btrfs/Git checkpoint，
在这个方向上可以超过它们。

#### 2.2 长期记忆

| 系统 | 做法 | 与景重叠 | 景的差异 |
|---|---|---|---|
| Mem0 | 抽取式记忆，向量/图检索；OSS 当前移除图记忆，图在 Platform | 跨会话召回 | 景以事件/操作/备份的结构化来源链为主，不依赖向量/云；但语义召回弱 |
| Letta | 持久化 memory blocks，逐块存在 DB，可 API 修改 | 持久上下文 | 景记录真实执行结果、文件恢复点和系统状态，不是只存摘要事实；没有 memory block 编辑模型 |
| Zep/Graphiti | 时序知识图谱 + 向量 | 时序记忆 | 景用真实 Git/btrfs/journal 作证据；没有图抽取和语义检索 |
| OpenHands persistent memory | `MEMORY.md` 等纯 Markdown 文件，启动时载入 system prompt | 跨会话记忆 | 景有机器可查询的账本和可恢复文件；Markdown 方案简单但不可审计执行 |

来源：

- Mem0 OSS v2→v3（graph 移除）：<https://docs.mem0.ai/migration/oss-v2-to-v3>
- Letta memory blocks：<https://www.letta.com/blog/memory-blocks>
- OpenHands persistent memory：<https://docs.openhands.dev/sdk/guides/persistent-memory>
- 记忆框架对照（Mem0/Zep/LangMem/Letta 等）：
  <https://github.com/HimClix/agentic-ai-system-design-primer/blob/main/resources/memory/long-term/comparison.md>

**结论**：长期记忆框架解决“记住什么”，景解决“发生过什么、证据在哪里、
能不能恢复”。两者可以互补，不能用 Mem0/Letta 替代景的执行审计与恢复层。
景的缺点是缺少语义摘要和语义召回。

#### 2.3 审计与可观测性

| 系统 | 做法 | 与景重叠 | 景的差异 |
|---|---|---|---|
| agent-ledger-guard | hook 记录 prompt/工具调用/决策/结果到 SQLite；每行 sha256 链，可验证篡改；脱敏 | 本地操作审计 | 景有 cwd/workspace/boot_id/pid、事件序号、备份、恢复和 journal 关联；没有哈希链/脱敏策略 |
| LangSmith / Langfuse | 云端/自托管的 trace、工具 span、评估和成本 | 工具调用追踪 | 景是本地持久账本，不依赖外部服务；没有完整 dashboard/评估体系 |
| OpenTelemetry GenAI | 标准化模型/Agent/tool span 和属性 | 可观测性协议 | 景目前不是标准化 trace 导出，也没有 span 聚合；可接 OTel exporter |

来源：

- agent-ledger-guard：<https://pypi.org/project/agent-ledger-guard/>
- Agent observability 工具对照：
  <https://www.promptise.com/guides/view/best-ai-agent-observability-tools>
- OpenTelemetry GenAI 语义约定：
  <https://safeguard.sh/resources/blog/opentelemetry-genai-semantic-conventions-explained-tracing-llm-calls-and-agents>

**结论**：同类审计工具通常只做“记录/观察”，不把记录连接到真正的
文件恢复点。景的 `operation` -> `backup` -> `restore` 链接是独特价值。
但景缺少 agent-ledger-guard 那样的防篡改链，也没有标准化导出。

#### 2.4 系统快照与备份

| 系统 | 做法 | 与景重叠 | 景的差异 |
|---|---|---|---|
| Snapper | 定时/手动快照，timeline/number 清理算法，支持 hourly/daily/weekly/monthly/yearly | btrfs 快照和保留 | 景的 btrfs 由 AI 工具和设置共同管理，绑定操作账本；尚未实现完整清理算法 |
| btrbk | 快照、`btrfs send/receive` 增量、远程目标和保留策略 | btrfs 备份、增量、保留 | 景目前只做本地快照，没有 send/offsite 和保留；但景有 AI 查询/恢复与状态审计 |
| restic | 内容分块去重、快照、加密、校验、可挂载/恢复 | 文件级备份 | 景用 Git 外部裸仓，天然可 diff/checkout，且与 AI 工具融合；但没有内容去重、加密和跨设备仓库管理 |
| borg | 分块去重、压缩、加密、归档校验 | 文件级备份 | 同上；景有 btrfs/Git/状态三种异构恢复点，但成熟度和去重/加密不足 |

来源：

- Snapper：<https://manpages.debian.org/unstable/snapper/snapper.8.en.html>
- btrbk：<https://manpages.debian.org/testing/btrbk/btrbk.conf.5.en.html>
- restic：<https://restic.readthedocs.io/en/stable/>
- borg：<https://borgbackup.readthedocs.io/en/stable/>

**结论**：成熟备份工具在去重、加密、保留、校验、异地方面明显强于景；
景强在**Agent 可直接读取、解释和恢复**，以及 Git/btrfs 恢复物不需要
第三方解析器。两者不应重造，景可以吸收它们的策略或调用它们作为后端。

#### 2.5 给 Agent 使用的快照插件

| 项目 | 做法 | 与景重叠 | 景的差异 |
|---|---|---|---|
| Claude-Snap-It-Plugin | 通过 Claude Code 插件调用 Snapper/btrfs，支持创建/列表/diff/rollback/prune | 让 AI 操作 btrfs 快照 | 景是应用原生工具，不依赖 MCP/插件运行时；景有操作账本、状态备份、Git、pre-restore 和无删除边界 |
| snapper-mcp | MCP server，向 Agent 暴露 Snapper 快照和磁盘健康 | AI 快照管理 | 景没有 MCP 依赖，直接使用实际配置和 root helper，且把恢复和数据来源分开管理 |

来源：

- Claude-Snap-It-Plugin：<https://github.com/danielrosehill/Claude-Snap-It-Plugin>
- snapper-mcp：<https://pypi.org/project/snapper-mcp/0.1.0/>

**结论**：这些项目证明“AI 操作快照”是真实需求；景已经覆盖其中大部分，
而且更强调权限、审计和多备份类型。它们也说明景的 btrfs 能力并非空中
楼阁，但景不应退回到插件/MCP 依赖。

#### 2.6 Shell 历史

Atuin 把 shell 历史存进 SQLite，支持搜索、同步和端到端加密。景的
`operations` 不只是命令文本，还带 workspace/cwd、开始/结束时间、
call_id、事件序号、boot_id、pid 和结果序号，能与会话和 journal 对齐；
但 Atuin 的端到端加密/同步/模糊搜索更成熟。

来源：<https://docs.atuin.sh/>

### 3. 景的相对优势

#### 3.1 同一套来源链，而不是四个孤岛

大多数实现只覆盖一层：

- checkpoint 只覆盖文件；
- memory 只覆盖摘要/向量；
- audit 只覆盖 trace/日志；
- backup 只覆盖快照/仓库。

景用 `session_id`、`call_id`、event `seq`、`backup`、时间、`boot_id`、
`pid` 把四层接起来。当前最直接的体现是：

- 会话事件可以按 seq 回读；
- 操作按 call_id 配对开始/结果；
- 备份可以通过 id 被列出、检查、恢复；
- journal 可以按操作的时间/boot/pid 查询；
- pre-restore 本质上是恢复操作的安全锚点。

这是景最值得保留和加强的东西，而不是再增加一个向量库。

#### 3.2 AI 直接操作真实 OS 状态

Agent 可以使用：

- `backup_status` 看当前配置和最近恢复点；
- `backup_inspect` 看 Git/btrfs/状态备份的文件内容和文件列表；
- `recovery_preview` 比较当前工作区与备份；
- `recovery_apply` 恢复选中/全部并自动 pre-restore；
- `backup_run` 创建 Git/btrfs/状态备份；
- `journal_query` 查询 systemd journal。

这类“检查、比较、恢复”能力通常只在专用备份 GUI 或系统管理工具中出现，
而它们不在 Agent 的调用面上。景的工具化和动态 `backup_status` 避免了
启动时写死路径的脆弱性。

#### 3.3 安全模型不是“备份出来就完事”

- **不给 Agent 删除入口**；
- **状态备份白名单排除凭据**；
- **btrfs root helper 只白名单操作**，校验 UID、路径、快照名；
- **恢复前强制 pre-restore**；
- **恢复不删除新增文件**；
- **btrfs helper 的 root-owned / 不可被普通用户写入检查**；
- **恢复受 workspace-write 权限约束**。

和“把整个 home 直接 btrfs snapshot 或 Docker volume 挂载给 Agent”的
方案相比，这些边界更细。这个安全模型本身是景的自主设计和优势。

#### 3.4 本地自主与可移植恢复物

- Git 外部裸仓不污染工作区，标准 Git 可读；
- btrfs 快照原生可检查/删除/发送；
- 离线导出是 `.bundle`/快照目录 + 可读脚本，不是私有格式；
- 状态备份是普通目录 + SQLite + blobs + tools；
- 不依赖云端记忆服务、MCP、向量数据库。

这使系统可审计、可离线恢复、可自行扩展，也避免了第三方 memory/agent
服务的协议、配额和数据边界。

#### 3.5 互补而非重复的三种状态

- Git：文本/代码文件的版本历史与 diff；
- btrfs：接近 O(1) 的整个工作区时间点；
- 状态备份：应用自己的状态，显式排除凭据。

三者不是互相替代，而是按恢复粒度和数据类别分层。多数同类只做其中一种。

### 4. 明确短板与差距

#### 4.1 检查点粒度

Claude Code/Cursor 在用户每次 prompt 或文件编辑时捕获；景目前主要靠：

- 每轮结束自动 Git/btrfs；
- 手动/手动工具触发；
- 恢复前 pre-restore。

因此，同一轮里连续多个工具修改，景通常只能回到轮开始/上一个备份，无法
精确回退到第 N 个文件编辑。Aider 的 per-edit commit 粒度更细。

**最重要的差距：没有“操作级 checkpoint”**。

#### 4.2 Shell 副作用

操作账本记录了 shell 命令、cwd、pid 和结果，但如果 shell 修改了文件，
景不会在命令前自动为工作区创建恢复点。Claude Code 也明确不追踪
Bash-only 修改；景有机会用 btrfs snapshot/Git 做得更强。

#### 4.3 审计与防篡改

`operations`/`backups` 是本地 SQLite，可被本地进程直接修改；当前没有
hash chain、签名或 periodic integrity proof。agent-ledger-guard 这类项目
已经用每行哈希链防“悄悄改历史”。景如果需要“可证明的历史”，要补这一层。

#### 4.4 保留、冷归档与配额

Snapper/btrbk/restic/borg 在长期保留和空间治理上成熟得多。景目前：

- workspace 自动 btrfs 没有时间桶保留；
- 自动 Git 没有 maintenance 策略和去重/大文件策略；
- 状态备份是全量复制 blobs/tools；
- events/operations/FTS/exports 没有冷归档或配额；
- 没有磁盘水位、容量账单和自动降级。

#### 4.5 备份完整性

景会记录备份，但尚未系统性地验证：

- Git 仓库 `git fsck`；
- btrfs 快照可读性/可恢复演练；
- 状态备份 SQLite 完整性；
- 定期恢复演练和验证时间。

`backup_status` 目前只是展示存在/路径，不等于验证过。

#### 4.6 语义记忆与统一检索

Mem0/Zep/Letta 提供更强的语义召回/图/记忆块。景目前：

- 会话有 FTS5；
- 操作只有全表扫描；
- 没有 `memory_search` 统一搜索；
- 没有摘要/图/向量；
- 没有 `operation_context` 跨操作、备份、journal 的组合视图。

景有意优先 provenance，但“能查”与“容易查”之间仍有距离。

#### 4.7 状态恢复与跨机

- 状态备份只支持检查，不能在线恢复；
- btrfs 本地快照不能当异地备份；
- 远端 unixd 的 boot_id/PID 不一定是被连主机上的值，journal 关联可能
  误归因；
- 没有多主机备份/恢复目录。

### 5. 下一步改进建议

#### P0：把“时间线”真正打通

1. `operation_context(operation_id)`：一次返回操作、对应事件、关联备份、
   pre-restore 和 journal 窗口；
2. `memory_search`：统一搜索 events/operations/backups；
3. `backup_links`：operation ↔ backup（created/restored/pre_restore/source）；
4. 自动 Git/btrfs/状态备份记录 `origin=auto`、`turn_anchor_seq`；
5. operations FTS5（至少 command/tool/workspace/cwd/call_id）。

这是把现有“能查”变成“AI 自然会用”的最低成本路径。

#### P0/P1：操作级 checkpoint —— 最有差异化的一步

为可能修改工作区的操作在前后创建轻量恢复点：

- 优先用 btrfs 快照（CoW，成本低）；
- 非 btrfs 环境退回 Git；
- 记录为 `backup kind=btrfs/git`，`operation_id` 直连；
- 只对“修改类操作”创建；写操作、shell 写、恢复前；
- 配合保留策略，避免每个命令一个永久快照。

这能覆盖 Claude Code/Cursor 明确不追踪的 Bash 副作用，是景相对同类最
自然的超越点。

#### P1：保留、去重、异地与校验

- workspace btrfs：时间桶保留（例如 hourly/daily/weekly/monthly）；
- Git：`git maintenance`/commit-graph/repack，避免每次完整 GC；
- 状态备份：reflink/hardlink/内容寻址增量；
- 异地：btrfs `send --parent` 或受控的 restic/borg 后端；
- 校验：定期 `git fsck`、快照恢复演练、SQLite integrity_check，并写入
  `verified_at`/`last_restore_test_at`；
- `backup_status` 增加容量、龄期、失败、下一次清理/校验。

#### P1：长期数据治理

- events/operations 月度冷归档 SQLite，热/冷统一搜索；
- artifacts/blobs 引用计数与 GC；
- 自动备份时间桶 + `backup_links` 保留；
- 磁盘水位、库大小、备份总数阈值和背压；
- 避免把全部历史塞入模型上下文，继续“摘要+引用+按需展开”。

#### P1：减少 Polkit 干扰

btrfs 自动快照/操作级 checkpoint 不应每轮都弹一次认证。可考虑：

- systemd root helper 服务 + 受限 Unix socket/D-Bus；
- Polkit action `auth_admin_keep` 或会话内授权；
- 只允许白名单 snapshot/delete 操作，继续做 UID/路径/名称校验；
- Agent 仍无删除入口。

这比每轮 `pkexec` 更适合真正自主运行的 AI；但需要重新做安全评审。

#### P2：语义记忆

在 provenance 之上派生：

- turn/session 摘要；
- 操作结果的短摘要；
- 备份/恢复摘要；
- 摘要记录带 `source_refs`，可下钻回原始事件/操作/备份；
- 需要时再接 embedding；向量只作为附加索引，不作为来源。

#### P2：统一回放/时间旅行

提供类似 `recall_at(time)`/`replay_turn`：

- 当时的对话/操作；
- 工作区在 Git/btrfs 的最近恢复点；
- 日志窗口；
- 哪个备份/恢复点能回到那一刻；
- 是否需要恢复演练。

这会是景独有的“Agent 时间机器”，而不是普通备份工具。

#### 其他值得补

- 对操作/备份记录加哈希链或周期性签名；
- 把 operation/backup 事件导出为 OpenTelemetry/JSON trace，保留本地账本；
- 记录 `remote_host`，区分本地 boot_id/PID 与远端 unixd；
- 给状态备份增加离线恢复脚本/校验，AI 可以生成计划但不自动替换运行中 DB；
- btrfs send/异地目标、加密和大文件策略。

### 6. “完全自主开发”意味着什么

景没有使用 Mem0/Letta/Zep/LangMem 这类 memory 框架，也没有 MCP 快照
插件、向量数据库或云端可观测性后端。它复用的只是本机基础原语：
SQLite、Git、btrfs、rsync、libsystemd、pkexec、systemd。

真正自主设计并实现的是：

- 数据模型和来源链；
- 备份/恢复与 pre-restore 安全流程；
- Agent 工具语义、权限边界和无删除约束；
- 选择性状态备份/凭据排除；
- btrfs root helper 的最小权限协议；
- SQLite/事件/操作/日志/备份之间的关联方式。

这带来控制力、可移植性和可审计性；代价是必须自己补齐成熟备份/记忆
生态已有的部分（保留、去重、加密、校验、语义检索、标准导出）。

因此更准确的判断是：**单点功能不是全世界唯一，但景的组合方式与
“本地 OS-native Agent 来源链”定位少见，而且已经形成了自己的安全与
恢复语义。** 下一步的重点不是再造更多概念，而是把操作级 checkpoint、
统一时间线、保留与校验补齐，形成真正闭环。

### 7. 参考资料

- Claude Code Checkpointing：<https://code.claude.com/docs/en/checkpointing>
- Cursor Agent：<https://cursor.com/ja/help/ai-features/agent>
- Aider Git integration：<https://aider.chat/docs/git.html>
- Claude Code rewind 限制：<https://www.eon.io/blog/claude-code-rewind-bash>
- OpenHands persistent memory：<https://docs.openhands.dev/sdk/guides/persistent-memory>
- Mem0 OSS v2→v3：<https://docs.mem0.ai/migration/oss-v2-to-v3>
- Letta memory blocks：<https://www.letta.com/blog/memory-blocks>
- agent-ledger-guard：<https://pypi.org/project/agent-ledger-guard/>
- Agent observability 对照：
  <https://www.promptise.com/guides/view/best-ai-agent-observability-tools>
- OpenTelemetry GenAI：
  <https://safeguard.sh/resources/blog/opentelemetry-genai-semantic-conventions-explained-tracing-llm-calls-and-agents>
- Snapper：<https://manpages.debian.org/unstable/snapper/snapper.8.en.html>
- btrbk：<https://manpages.debian.org/testing/btrbk/btrbk.conf.5.en.html>
- restic：<https://restic.readthedocs.io/en/stable/>
- borg：<https://borgbackup.readthedocs.io/en/stable/>
- Claude-Snap-It-Plugin：
  <https://github.com/danielrosehill/Claude-Snap-It-Plugin>
- snapper-mcp：<https://pypi.org/project/snapper-mcp/0.1.0/>
- Atuin：<https://docs.atuin.sh/>

---

## 3. 异步 job：并发、进度与取消

> 原稿：`JING-JOB-CONTROL-RESEARCH.md`（2026-12-18）。

日期：2026-12-18
范围：`AsyncBackupJobs` 从单 worker 队列扩展为可并发、可观察、可取消的任务执行；
不做脱敏、不引入沙箱，不把真实 root/btrfs/helper 验证纳入本轮。

### 调研来源

- [runway-queue-manager](https://packagist.org/packages/bad_cluster/runway-queue-manager#1)：
  SQLite/MySQL 后台队列，任务有 queued/running/done/failed/cancelled 状态、
  progress 与 cancellation；同一包声称由 worker 逐个执行、支持进度和取消。
  对本项目的意义：任务状态应包含 `cancelled`，进度/取消请求要成为持久化任务状态，
  不能只留在某个线程内存里。
- [lq](https://pkg.go.dev/github.com/oneapplab/lq#1)：多 worker、原子 claim、
  renewable lease、context-driven worker pool。
  对本项目的意义：多 worker 并发必须有明确的资源/任务所有权；本项目目前只有
  单进程内的队列，数据库 jobs 表只负责持久化和观察，因此先用进程内资源锁，
  不假装实现了跨进程原子 claim。
- [honker](https://pypi.org/project/honker/0.2.1/#1)：`claim_batch`、`ack`、
  visibility 超时和 WAL 唤醒。
  对本项目的意义：一旦未来允许多个进程同时消费 queued job，需要数据库级 claim
  和 lease；当前先不扩大到这个范围。
- [Windows Job Object / 子进程退出传播预览](https://zenodo.org/records/22279487/preview/2026-03-20-001-windows-app-safe-child-process-handling-job-object-exit-propagation-stdio-watchdog-zh-TW-2026-09-03.jekyll-source.md?include_deleted=0#1)：
  进程句柄、进程组与 Job Object 不是一回事，停止一个 future 不保证子进程已退出。
  对本项目的意义：现有 `run_process` 没有取消；在 btrfs/pkexec、Git、rsync 运行中
  强杀可能留下不完整状态。本轮不把“取消”宣称为能立即终止正在执行的写操作。

### 结论

1. **并发**
   - 使用小 worker pool（默认 3），但不是无约束并发。
   - 资源锁键：
     - `backup.git` → `git`
     - `backup.btrfs` → `btrfs`
     - `backup.state` → `state`
     - `verify` / `drill` → 目标备份 kind 对应的键
     - `recovery` → 同时取得 `git`、`btrfs`、`state`
   - 因而不同备份类型可以并行；同类操作和恢复仍互斥。不能为了“多 worker”
     让恢复和另一个 Git/状态备份同时改同一工作区。

2. **进度**
   - jobs 表增加 `progress`（JSON 文本），`job_poll` 返回结构化进度。
   - 进度是粗粒度阶段（例如 `pre-restore`、`restore`、`git-backup`、
     `verify`、`drill`、`cleanup`），不宣称精确百分比表示字节进度。
   - 进度更新只能放在有意义的阶段边界，避免把“线程已启动”误报成完成度。

3. **取消**
   - 状态集合增加 `cancelled`；queued job 可直接移除并标为 cancelled。
   - 运行中的 job 使用 `cancel_requested`，各操作在下一个安全阶段边界检查；
     btrfs/pkexec、Git、rsync 当前进程调用不保证可中断。
   - 取消请求需要持久化到 jobs 表，这样另一个景实例也能请求，同进程 worker
     也能在阶段边界观察；不把它做成纯内存 flag。
   - 不引入进程树强杀和回滚协议之前，不把运行中取消承诺为“立即停止写操作”。
   - 恢复任务如果在 pre-restore 之后、实际恢复之前取消，应保留 pre-restore
     安全备份并报告 cancelled，不继续修改工作区。

4. **跨实例**
   - 现有 owner_boot_id/owner_pid/owner_started_at 只用于启动清理。
   - 多个实例不能同时消费数据库里的同一 queued job；当前队列是进程内队列，
     因此不会出现数据库级 claim 冲突。若未来改为数据库 claim，需要 lease/
     heartbeat 和幂等操作。

5. **journal 与 turn 关联后续**
   - journal 查询已移出 store 互斥锁；加入 2 秒软超时，超时返回部分结果
     与 `timed_out`。
   - 自动备份以 UI 回合启动时记录的用户消息 event seq 作为
     `turn_start_seq`，随 outcome 传递；旧数据继续按最后 user 事件回退。

### 备注

以上是外部资料的结论与项目映射，不是直接照搬。实际实现以当前代码和测试为准。

### 已落地（2026-12-18）

- `AsyncBackupJobs` 默认 3 个 worker，`git`/`btrfs`/`state` 资源锁；
  `recovery` 同时取得三类锁，同类备份和恢复互斥。
- jobs 增加 `progress`、`cancel_requested` 和 `cancelled` 状态，`job_poll`
  返回进度/取消请求；`job_cancel` 工具接入 RPC/UI。
- queued job 立即取消；running job 在 pre-restore/restore、备份阶段、
  drill 阶段等安全边界检查取消。正在运行的 btrfs/pkexec、Git、rsync
  不会强杀。
- `jing.jobs` 用慢速 Git wrapper 验证 state 备份与 Git 备份并行、排队
  Git 任务取消、progress 可见和运行中恢复取消；`jing.agent` 覆盖
  `job_cancel` 分发。

---

## 4. 备份 helper：常驻授权与 Polkit 交互

> 原稿：`JING-HELPER-AUTH-RESEARCH.md`（2026-12-18）。

日期：2026-12-18
范围：在保持 helper 操作白名单和本地用户身份校验的前提下，减少自动 btrfs
操作的重复 Polkit 授权次数；不改变存储安全/信息泄露安全的定位（见
`JING.md` §6.1）。

### 调研来源

- [asuvpn 对 pkexec 授权的说明](https://pypi.org/project/asuvpn/0.13.3/#files#3)：
  `pkexec` 统一经过 `org.freedesktop.policykit.exec`，polkit 每次重新评估规则，
  只有在当前评估返回 `_KEEP` 时才使用临时授权的缓存；缓存规则按路径配置时
  会影响该路径上的所有 pkexec 调用。对本项目的意义：依赖全局 polkit 规则
  缓存会把授权范围扩大到所有 pkexec，而不是只授权这个白名单 helper。
- [sudo-proxy 的 pkexec 缓存说明](https://github.com/tarides/sudo-proxy/blob/e4250d7a06b1815a26b2b2734188ff3eae7e402/docs/pkexec.md#1)：
  为 pkexec 增加 polkit rule 可缓存几分钟，但规则对用户的所有 pkexec 生效，
  且没有区分调用程序；这是用户决策，不适合作为景的默认方案。
- [polkit-agent-helper issue #169](https://github.com/polkit-org/polkit/issues/169#1)：
  socket activation 可以由 systemd 启动一个受限 helper 实例，而不是 setuid
  helper。对本项目的意义：临时 root helper 服务可以由 systemd 管理生命周期，
  不需要把 root 能力暴露成长期用户态进程。
- [hermes-agent 的 SO_PEERCRED + capability gate](https://github.com/NousResearch/hermes-agent/commit/0e7639202a929d268c376f620840fe17a6dc6f77#1)：
  daemon 在接受连接时用 `SO_PEERCRED` 校验可信 uid，并绑定 uid 能力。
  对本项目的意义：uid 专属 socket + peer credentials 是本地授权通道的基础；
  但 uid 相同仍意味着同一用户的进程共享信任，不能把它描述成对抗同 uid
  恶意进程的沙箱。
- [same-UID peer broker gate 问题](https://github.com/Unjuno/agent-interface/issues/594#1)：
  仅依赖 UID 的 `SO_PEERCRED` 不能在同 uid 内区分调用方。对本项目的意义：
  这正好与 B-436 的定位一致——保护边界是避免无授权提权和误操作，不是
  同 uid 内的保密/沙箱。

### 结论

1. **不用全局 Polkit 规则缓存。** 按路径写 pkexec 缓存会影响同一用户的全部
   pkexec 调用，范围超过景的 helper 白名单。B-439 采用专用 helper socket，
   不改 `/etc/polkit-1` 规则。
2. **缓存是 helper 服务的有限授权。** helper 新增 `serve` 模式，由
   `pkexec systemd-run` 启动为 root 瞬态服务；TTL 1800 秒，加载 runtime 上限
   和 daemon 自身 TTL 双重兜底；设置关闭时发送 shutdown。服务退出后 unit
   随 `--collect` 清理，不常驻登录会话或重启。
3. **最小授权面仍是白名单。** 服务只接受同 uid 连接（`SO_PEERCRED`），
   每个请求 fork/exec 原 helper，只允许
   ensure-subvolume/snapshot/snapshot-prune/prune/delete/list；子进程使用请求
   方 uid 的 `PKEXEC_UID`。服务本身不执行任意 shell。
4. **接受同 uid 共享信任。** 设计目标不是防同 uid 进程泄露或防恶意本地进程；
   这是存储安全/授权边界，不是信息泄露安全（B-436）。
5. **实现选择直接、可核查。** 每次 helper 请求仍走原 CLI 白名单代码，daemon
   只负责 socket、UID 验证、TTL 和子进程管理；代价是每次多一个短命 helper
   子进程，换来更小的改动面和更可复用的原有校验。

### 验证

- `jing.backup_helper` 在用户命名空间验证 `serve` 的 ping/list/shutdown；
- helper 与客户端协议使用 `libliui-jing-backup-<uid>` 抽象 Unix socket；
- 真实 `pkexec systemd-run` 启动需要重新安装 helper 并在当前用户 Polkit
  会话中验证；自动测试不执行真实 Polkit。

---

## 5. 远端 unixd 操作归因：boot_id / PID / journal

> 原稿：`JING-REMOTE-ATTRIBUTION-RESEARCH.md`（2026-12-18）。

日期：2026-12-18
范围：景通过 `--unix-socket` 连接远端 `libliui-unixd` 时，操作账本和
journal 关联如何区分本机与远端；本轮只研究，不改变行为。

### 结论摘要

1. 现有 `operations.boot_id` 恒为**景进程所在主机**的 boot id；远端
   `shell.poll` 虽然返回远端 cmd 的进程组 pid，但景的远端 ShellRunner
   没有把它写回 `RunResult`/job，所以操作账本的 `pid` 为空。远端操作
   因此不能安全地用当前 `operation_context` 去查本机 journal。
2. journal 的 `_BOOT_ID` 是内核每次启动的随机 128 位 boot id，`_HOSTNAME`
   只是主机名；两者都不足以单独作为跨主机归因键。systemd 的 journal
   合并代码只在 machine id 相同时比较 boot id 时间戳，`journalctl --merge`
   在多机器日志交错时也有已知问题。因此需要 **host identity（machine-id）
   + boot id + hostname** 同时存在，并按 host 决定 journal 是否可查。
3. 文件句柄、process_* 仍访问景所在主机，只有 shell 能力转到 unixd。
   host 必须是**每个 operation** 的属性，不能是整个会话的全局开关。
4. helper/agent 的 job owner 字段（`owner_boot_id`）表示调度进程，不应
   改成远端执行主机；执行归因单独放在 operation。
5. 当前推荐的默认行为是 fail-closed：远端操作的 journal 关联显示
   “远端 host，未接入远端 journal”，不把本机同时间 journal 结果当远端
   结果；如果远端 journal 已导入本机（systemd-journal-remote 等），再
   通过明确的 host/machine 过滤进行关联。

### 代码现状

- `examples/jing/session_store.cpp` 的 `read_boot_id()` 读取
  `/proc/sys/kernel/random/boot_id`；`begin_operation()` 把该本地值写入
  `operations.boot_id`，`finish_operation()` 只记录从 shell 结果文本解析
  出的 `pid`。
- `examples/jing/main.cpp` 的 Agent 事件处理用
  `operation_pid_from_text(event.text)` 填 `operations.pid`；其中没有 host
  信息。
- `src/unixd/main.cpp` 的 `hello` 只返回 `protocol`、服务进程 `uid`/`pid`、
  `capabilities`；`environment` 返回的文本有 hostname，但没有 machine id、
  boot id 或可持久化的结构化 host 身份。
- `src/unixd/main.cpp` 的 `shell.poll` 返回 `pid`（`session->pid`）；但
  `examples/jing/main.cpp` 的远端 ShellRunner 构造
  `libliui::native::RunResult` 时只复制退出码/信号/截断/stdout/stderr，
  没有读取 response 中的 `pid`，也没有 `started` 回调。
- `examples/jing/memory_service.cpp` 的
  `operation_context_journal_json` 直接用 `operation.boot_id` 调本地
  `query_journal`，所以当前远端操作实际会以本机 boot id 去查本机 journal，
  存在误归因窗口。
- `libliui_unix` 已提供远端文件/目录句柄 provider（`RemoteFile`/
  `RemoteDirectory` 与对应 C ABI）；景在 `--unix-socket` 下已把 shell 与
  fs_* 接入远端 provider（远端文件工作区根为 unixd cwd），process_* 仍只
  观测本机；`fs_watch` 在远端模式下返回不支持。

### 外部约束

- [systemd journal-fields](https://manpages.ubuntu.com/manpages/xenial/man7/systemd.journal-fields.7.html#1)：
  `_BOOT_ID` 是“消息生成时的内核 boot id”，`_HOSTNAME` 是来源主机名；
  两者都不是跨机器唯一身份。
- [systemd 的 sd-journal 合并逻辑](https://github.com/systemd/systemd/blob/d0168f4d/src/libsystemd/sd-journal/sd-journal.c#L223-L260#2)：
  不同 machine id 的 journal 文件不比较 boot id 的新旧，说明 machine id
  是区分主机侧 boot id 的必要维度。
- [systemd-devel: Improve boot ID lookup](https://lists.freedesktop.org/archives/systemd-devel/2015-April/030352.html#1)：
  journal 可以包含多个 machine id，单纯按 boot id 搜索可能在多机器日志
  中命中错误的主机。
- [journalctl --merge 多台机器交错问题](https://github.com/systemd/systemd/issues/34169#issue-2494083412#1)：
  多主机 journal 合并时 boot id/时间排序需要机器维度；不能把“能查到
  一条 boot id 相同的结果”当作跨主机关联。

### 建议的归因模型

#### unixd 身份字段

`hello` 追加（可向后兼容）：

```json
{
  "host_id": "<machine-id，缺失时为空>",
  "hostname": "<gethostname>",
  "host_id_source": "machine-id|hostname|unknown",
  "boot_id": "<本机 /proc/sys/kernel/random/boot_id>",
  "capabilities": ["host.identity", ...]
}
```

- `host_id` 优先 `/etc/machine-id`（`/var/lib/dbus/machine-id` 可兼容），
  缺失时用 hostname，但必须标 `host_id_source`；
- remote host 身份是归因线索，不是安全认证；unixd 仍由 SSH/PAM/UDS
  peer uid 保证连接认证；
- 不在 `environment` 文本里塞机器可读身份；模型提示词可以引用文本，
  但 operation 需要结构化字段。

#### Shell pid

- 在景的远端 ShellRunner 中保留 `shell.poll` 返回的 `pid`；
- 给 `ShellControl` 或 `ShellRequest` 增加 started/pid 回调，Agent 的
  本地和远端 shell 共用它，让 `job->pid` 在首次收到 pid 后设置；
- 本地 API 现有 `libliui_unix_shell_run_stream_io` 的 started 回调继续使用；
- 远端 `shell.run`/`shell.run.stream` 若要返回 pid，需要在服务端新增
  result 字段或让调用方走 session；首版可只覆盖景实际使用的
  `shell.start/poll` 路径。

#### Operation schema

推荐显式区分执行主机，而不是复用本地 boot_id：

```text
exec_host_kind       local | remote | unknown
exec_host_id         machine-id（或明确的 hostname fallback）
exec_hostname        显示名
exec_boot_id         remote boot id；本机操作填本机 boot id
exec_pid             local/remote pid
```

迁移策略：

- ALTER 添加新列，旧行 `exec_host_kind='unknown'`；
- 旧 `boot_id`/`pid` 保留为历史字段，不能作为跨主机 journal 依据；
- 新本机操作的 `exec_host_kind='local'`，新远端 shell 操作的
  `exec_host_kind='remote'`；文件/process 操作仍为 local；
- operation_search/memory 返回执行 host 字段，但不改变 owner job 字段。

可选简化：如果暂时不引入新列，可把 `boot_id`/`pid` 的语义改成“执行
主机”，增加 `host_id`/`host_scope`。但旧数据无法判断是否为远端，必须
标 unknown；新增显式列更容易保留历史语义，推荐新增列。

#### journal 关闭误归因

- `operation_context` 仅在以下条件查本机 journal：
  - `exec_host_kind='local'`，或 `exec_host_id` 与当前本机 machine id
    相同；
  - `exec_boot_id` 等于本机当前 boot id（或明确请求 historical 本机 boot）。
  否则返回 `journal_unavailable` + 原因/远端 host 信息，而不是拿本机
  boot id 查询。
- `journal_query` 增加可选 `host`/`machine_id` 过滤前，保持“本机 journal”
  语义；若本机导入了远端 journal（如 systemd-journal-remote），后续必须
  同时按 machine id 和 boot id 过滤后再合并。
- 跨主机真查询属于后续 unixd `journal.query`/日志导入能力，不应在本轮
  假装完成。当前的目标是**不产生误归因**，能标记就足够。

#### 测试切面

1. unixd 协议测试：`hello` 返回 host_id/boot_id/hostname；
2. 远端 agency/stream 测试：`shell.poll` 的 pid 进入 Agent job/操作；
3. `operation_context`：远端 operation 不再用本机 journal 结果；
4. schema 迁移：旧 operation 为 unknown，新本地/远端 operation 字段正确；
5. 本机到本机（localhost）unixd：host_id 相同，允许（但仍按本地
   boot id/journal 规则）；
6. journal 合并测试（如引入远端日志）：machine id 不同时不能用同一
   boot id 过滤误命中的记录。

### 推荐实施顺序

1. unixd `hello` 增加 host 字段，更新协议文档和测试；
2. 远端 ShellRunner 保留 `pid`，补 started 回调；
3. operations 增加执行 host 字段和旧数据 unknown 迁移；
4. `operation_context`/`memory_search` fail-closed；启动/前端展示 host；
5. 之后如确实需要，再做远端 journal provider 或日志导入检索。

本轮没有改动上述运行时代码；第 1–4 步留待实现。

> 2026-12-20 更新：第 1–4 步已实现——unixd `hello` 增加
> `host_id`/`host_id_source`/`hostname`/`boot_id` 与 `host.identity` 能力；
> 景的远端 ShellRunner 把 `shell.poll` 的 `pid` 经 `ShellControl.started`
> 写回 job 与账本；`operations`/`archived_operations` 增加
> `exec_host_kind`/`exec_host_id`/`exec_hostname`/`exec_boot_id`（旧行
> `unknown`）；`operation_context` 对远端/unknown 操作 fail-closed
> （`journal.available=false` + 原因）；`--mode rpc` 也接入了远端
> shell/environment。

---

## 6. 法律、用户知情与安全边界研究

> 状态：2026-12 的调研底稿，默认以中国法为主要参照，不是法律意见。用户
> 可见的规范表述在 [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) §6；法源链接也在 §6.9。这里保留
> 研判过程、实现事实和后续需要由部署者/产品补足的部分。

### 6.1 研判结论

1. **“不保证信息安全”只能限定产品能力边界，不能免除法定义务。**
   MIT 许可证的 AS IS/no-warranty 条款限制的是软件作者在许可范围内的
   保证责任；它不能替代个人信息处理者、网络运营者或网络数据处理者的
   法定安全、告知、留存、事件报告、影响评估和合规审计义务。
2. **“用户知情”不是一篇免责声明。** 《个人信息保护法》第 17 条要求在
   处理前明确告知处理者身份/联系方式、目的、方式、种类、保存期限和
   权利行使方式；第 44–48 条赋予个人知情、决定、限制/拒绝、查阅复制、
   更正补充、删除和解释等权利。上游项目不知道部署者的主体信息与实际
   处理场景，不能替部署者完成这些流程。
3. **景不是个人信息处理者的当然替身。** 上游只提供本地软件；部署者通常
   决定处理目的和方式。个人/家庭事务可能落入《个人信息保护法》第 72 条
   的不适用情形，但员工、客户、第三方数据或对外服务场景不能依赖该例外。
4. **模型/搜索/账号/远端服务是独立第三方。** 它们的数据留存、训练使用、
   跨境传输和安全行为以各自协议为准，景无法替其承诺。
5. **存储安全仍是产品目标，但必须与保密安全分开。** 景继续追求不丢、
   不坏、可恢复、可追溯；不把对同 uid/root/物理访问/恶意模型/第三方
   的保密，以及加密、DLP、沙箱、防篡改档案作为承诺。

### 6.2 当前实现事实（2026-12 核对）

- 景的示例代码中没有单独的遥测/统计上传代码路径；真实外部路径是模型
  endpoint、Web 搜索、DeepSeek 账号登录和远端 unixd，用户也可自定义
  endpoint。该判断只描述当前可见代码，不是对第三方/依赖的安全保证。
- 本地状态、blobs、Git/btrfs/状态备份和冷归档没有项目级加密；访问控制
  依赖 OS 账号与文件权限，不承诺同 uid 隔离。
- 选择性状态备份排除 `deepseek-account.json`/`deepseek-device.json`；
  状态目录上的 btrfs 自动快照复制整个状态目录，可能包含账号相关文件。
  文档必须区分这两种边界。
- 工作区 Git/btrfs 备份可能包含 `.env`、私钥、令牌等；冷归档会把旧会话
  数据从热库迁移而非删除；删除工作区/会话不保证历史副本消失。
- 按项目决定，景不提供首次运行法律告知/同意入口，也不提供数据主体请求
  或全链路删除工具；当前示例代码/界面没有这些独立流程，也没有 DPIA、
  合规审计报告或安全事件响应流程。用户须知是透明说明，不是这些法定
  流程的替代。
- journal 查询、文件/进程/远端 shell 的输出进入会话后，可能被保存并
  发给模型；模型系统提示词还包含环境/主机/路径信息。
- 备份授权 helper 使用 root TTL 服务减少重复 Polkit 授权；它只改变授权
  次数，不改变数据保密边界。

### 6.3 适用法律要点（中国法）

- **告知与权利**：PIPL 第 17、44–48 条；自动化决策说明/拒绝见第 24 条；
  敏感个人信息和不满十四周岁未成年人见第 28–31 条；跨境见第 38–40 条。
- **合法性基础与最小必要**：PIPL 第 5–7、13–19 条；第 19 条要求保存期限
  为实现目的所必要的最短时间。
- **影响评估、审计、事件通知**：PIPL 第 51–57 条；合规审计触发与
  《个人信息保护合规审计管理办法》（2025-05-01 施行）；个人信息保护
  合规审计不是景自动完成的能力。
- **网络运营者**：修订后的《网络安全法》（2026-01-01 施行）继续要求
  网络安全等级保护，并留存相关网络日志不少于六个月（第 23 条），另有
  安全事件处置/报告等义务；适用性取决于实际活动，不能从“本地应用”
  直接推断。
- **网络数据**：《网络数据安全管理条例》（2025-01-01 施行）要求安全
  管理制度/技术措施、事件通知、第三方处理记录等（第 9、11、12 条）；
  个人信息处理规则见第 21 条。
- **生成式 AI**：《生成式人工智能服务管理暂行办法》面向境内公众提供
  生成式 AI 服务的提供者；本地个人/内部使用不当然适用，但对外服务要
  评估。其第 9、11 条分别涉及处理者责任和输入信息/使用记录保护。
- **生成内容标识**：《人工智能生成合成内容标识办法》（2025-09-01 施行）
  对对外发布生成合成内容的显式/隐式标识提出要求；景当前不自动添加
  合规标识。
- **跨境**：《促进和规范数据跨境流动规定》用于判断数据出境路径；使用
  境外 endpoint 时需评估，景不做跨境屏蔽/本地化。
- **重要数据/国家秘密/其他法域**：需要另行评估；本附录只覆盖中国法
  一般框架，不覆盖行业监管、标准、合同或 GDPR/UK GDPR 等法域。

### 6.4 不由景提供的部分与部署者责任

以下事项明确不由景提供；适用时属于部署者责任：

- 首次运行告知/同意入口、可留存的同意记录、数据主体请求（查阅/复制/
  更正/删除）入口及对应人工流程；
- 全链路删除工具（状态、Git/btrfs、状态备份、冷归档、导出物）；当前
  没有安全擦除承诺，项目也不提供全链路删除工具；
- 部署者的隐私政策/用户协议、与模型/搜索/代理之间的合同与监督、
  跨境评估、DPIA、合规审计和事件响应；
- 账号凭据边界按现状保留：选择性状态备份排除凭据，但状态目录 btrfs
  自动快照可能包含账号凭据文件；不把“所有备份都不含账号凭据”作为统一
  承诺；
- 若对外提供生成式 AI 服务或发布生成内容，评估生成式 AI 服务义务与
  标识办法，并由部署者自行满足可能的内容标识等要求。

### 6.5 调研来源

法源链接与生效时间见 [`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) §6.9。法律会变化；具体是否适用
应由部署者结合业务、数据类型、处理规模和法域咨询合规/法律人员。本文档不
构成法律意见。

---

## 7. 四层记忆、CPU cache 与 NPU/ROCm 调研（2026-12-19，待决策）

> 本节是架构调研，不改变 B-440（向量检索暂缓）、B-448 的维护边界或
> B-436 的记忆定位。以下为建议方向，不是已批准实现。

### 7.1 本机事实

- CPU：Intel Core Ultra 7 270K Plus，24 线程，单 NUMA 节点；
  L1d 768 KiB、L1i 1.3 MiB、L2 40 MiB（12 个实例）、L3 36 MiB。
- RAM：30 GiB（当前可用约 21 GiB），15 GiB swap。
- GPU：AMD Radeon RX 9070 XT（Navi 48 / gfx1201，16 GiB VRAM，
  64 CU）；本机 ROCm 栈可用，`torch 2.15.0 + HIP 7.17.0` 能枚举该卡。
- NPU：Intel Arrow Lake NPU（PCI `8086:ad1d`），内核 `intel_vpu` 已加载，
  `/dev/accel/accel0` 存在，用户属于 render 组；但 OpenVINO / NPU
  用户态插件与 compiler 尚未安装（发行版仓库有对应包）。
- 景当前数据库约 80 MiB；其中 `events_fts_data` 50.4 MiB、
  `events_fts_content` 22.4 MiB、`events` 17.5 MiB；冷归档 88 KiB。
- 当前 Agent 上下文预算为 240000 字符，保留最近 60000 字符做压缩；
  记忆检索以 SQLite FTS5 和结构化来源链为主，向量检索暂缓。

### 7.2 结论

**四层作为逻辑缓存/工作集层次可行；但不能把 CPU L1/L2/L3 cache
当作可分配、可寻址、可持久化的“第二层存储”。**

1. 把 L1 定义为模型上下文窗口可行：它是模型的临时工作集，受 token
   预算和 compaction 约束，不是权威存储；上下文为空/模型换后端时
   必须能从下层重建。对远端 DeepSeek API，KV cache 在服务端，景
   看不到也不能直接换出；只有未来本地推理时 KV cache 才归本机管理。
2. CPU 的高速缓存由硬件透明管理，保存的是主存中某些缓存行的副本；
   程序不能把数据“直接存进 L2/L3”，也不能指定驻留、驱逐或保证命中。
   它随上下文切换、核迁移和其他进程的竞争而失效，掉电即失；没有
   CPU cache 层的 API。可做的是让工作集布局对 cache 友好，让硬件
   自动命中。`mlock` 锁的是物理内存页，不是 CPU cache。
3. RAM 作为第三层可行，并且已经存在：OS page cache、SQLite page
   cache、进程内历史都在 RAM；需要的是显式预算、淘汰和失效规则。
   30 GiB 内存足以容纳当前 80 MiB 数据库，L3 36 MiB 则装不下完整
   FTS 索引（50.4 MiB），不应把完整索引硬塞进 cache 层。
4. 日志/账本/artifact/归档/备份作为 L4 可行且必须是唯一权威来源；
   L1–L3 都是派生缓存，写入先落 L4，再使上层失效。
5. NPU/ROCm 不是存储层。它们是计算加速器；NPU 有独立的片上执行
   内存，GPU 有独立 VRAM 和 L2，但不能替代系统记忆的持久化或一致性
   层级。GPU VRAM 可以作为可选的向量/embedding 计算缓存，但不是
   通用记忆层，且必须能回退到 CPU。

### 7.3 推荐的落地分层

建议把“四层”定义成下面这套**可管理的逻辑层次**；CPU cache 仍然在
最下面自动工作，不作为单独的软件层：

| 层 | 含义 | 介质/归属 | 生命周期与规则 |
|---|---|---|---|
| L1 | 模型上下文/工作集 | 远端模型或本地模型（KV cache） | token 预算；压缩/摘要；不持久；按需从 L2–L4 组装 |
| L2 | 进程内热工作集（cache-aware hot cache） | 进程地址空间（底层仍是 RAM，由 CPU cache 自动加速） | 小容量（建议从 8–32 MiB 量级开始）；LRU/会话范围；不持久；写后失效 |
| L3 | RAM 缓存/映射视图 | OS/SQLite page cache、只读 mmap、FTS/向量视图 | 256 MiB–2 GiB 预算；可重建；按数据库 generation 失效；不持久 |
| L4 | 持久存储 | SQLite WAL + FTS5 + artifact/blob + 冷归档 + 备份 | 唯一权威来源；WAL 提交后写穿/失效上层；可审计、可恢复 |

CPU 的 L1/L2/L3 hardware cache 位于 L2/L3 之下，自动服务所有访问。
它可以因局部性被利用，但不能作为可编程存储层；有需要时用
`perf stat` 观察 cache miss，用紧凑数组、按 64 字节对齐、减少指针
追逐和 JSON 拷贝来改善热路径，而不是伪造“cache API”。

### 7.4 NPU 与 ROCm 的定位

- **ROCm/GPU**：本机可以直接做 HIP/PyTorch 计算，16 GiB VRAM 可承载
  embedding、rerank、OCR 加速或本地小模型；适合把语义索引的**计算**
  卸载到 GPU，索引本身仍应作为 L4 的可重建派生数据。GPU 显存可以是
  语义检索的 L2.5 缓存，但不是通用记忆层；必须有无 GPU 的 CPU 回退。
- **NPU**：当前只有内核驱动和设备节点，用户态栈尚未安装。可走
  OpenVINO + NPU plugin 的路线，适合始终在线的低功耗小模型/后台
  任务；它不是 FTS/账本/备份的加速器，也不能替代 RAM 或持久存储。
  需要先安装并验证 OpenVINO/NPU 插件后，才谈接入。
- **当前不建议**把 NPU 或 ROCm 作为 L1–L4 的正确性依赖，也不建议
  为了“用了加速器”而引入向量索引；先用显式 L2/L3 缓存和可测量的
  命中率证明瓶颈，再决定是否值得做语义检索/GPU。

### 7.5 下一步 prototype

1. 给 `memory_search` 加只读观测：结果数、耗时、缓存命中/失效原因、
   是否走 SQLite page cache；不改变返回结构。
2. 做一个小容量 L2 hot cache（当前会话事件摘要、最近查询的 top-k
   引用），只缓存引用和摘要，不缓存权威正文；用 generation/rowid
   失效；验证 SQLite 写入后不会读到旧值。
3. 调整并测量 L3 的 SQLite `mmap_size`/`cache_size`；不要把完整 FTS
   强行塞进 36 MiB L3 cache。
4. 若上述仍不能解决语义召回，再评估 embedding：L4 存向量与来源，
   L3 存索引，ROCm 只负责批量编码/查询编码；NPU 作为可选低功耗
   后端。保持 B-440 的来源链优先原则。

### 7.6 来源

- MemGPT（context window / external storage 两级虚拟上下文）：
  <https://ar5iv.labs.arxiv.org/html/2310.08560>
- MemoryOS（short-term / mid-term / long-term + 分层更新）：
  <https://arxiv.org/abs/2506.06326>
- CPU cache 由硬件透明管理、不能直接寻址：
  <https://cs.colostate.edu/~cs250/lectures/CS250-L10-Memory-PartD.pdf>
  与 AMD 程序员手册（cache 是主存中部分数据的副本）：
  <https://www.amd.com/content/dam/amd/en/documents/processor-tech-docs/programmer-references/24593.pdf>
- ROCm 官方兼容矩阵（RX 9070 XT / gfx1201）：
  <https://rocm.docs.amd.com/en/latest/compatibility/compatibility-matrix.html>
- Intel Linux NPU driver（Arrow Lake、`intel_vpu`、OpenVINO NPU 插件）：
  <https://github.com/intel/linux-npu-driver/blob/main/docs/overview.md>

### 7.7 日常高频工作：把开销从模型移到本机（2026-12-19 补充）

优先级不是“多用加速器”，而是**减少远程模型调用与上下文 token**，
再把确实需要并行浮点计算的工作下沉到本机加速器。

#### 7.7.1 实际请求构成（r7 内部 Agent 记录）

在一次真实的内部 Agent 桌面任务中，模型请求的固定成本已经很明显：

- 每次请求携带 **50 个工具**，工具 schema 约 **30,921 字符**；
- system prompt 约 **5,866 字符**；
- 16 次模型请求中，工具 schema 每轮都重复；
- 会话历史从约 5,892 字符增长到约 16,483 字符；
- 也就是说，**单次请求的固定工具声明比当时历史正文还大**。

因此只压缩历史并不能解决模型开销。更优先的是：

1. 按任务/能力/只读范围裁剪工具清单；用本地工具检索或显式工具组，
   而不是每轮向模型暴露全部 50 个工具；
2. 把工具描述压缩为短契约，把长示例放到按需工具文档；
3. 对同一任务复用稳定前缀，确认 provider 是否支持 prompt/prefix
   caching；没有缓存时，减少可变前文更有价值；
4. 工具结果只回传“变化、错误、关键事实和稳定引用”，原始输出留在
   L2/L3/L4，按需再读。

#### 7.7.2 A/B/C 路由

任何高频任务先走最便宜的一层，只有必要时升级：

- **A 确定性本机**（微秒到毫秒级）：FTS、窗口枚举、文件 stat/hash、
  目录列表、JSON/文本解析、diff、artifact 读写、状态校验、备份；
- **B 本机神经计算**（毫秒到秒级）：OCR、embedding、rerank、小分类器、
  本地小模型；CPU/GPU/NPU 谁快用谁，必须有 CPU 回退；
- **C 远程大模型**（秒到分钟级）：规划、歧义解释、跨领域推理、最终
  语言回答。传给 C 的应是 A/B 产生的压缩事实、引用和开放问题，不是
  原始日志或完整屏幕。

这条原则直接对应“不是所有事情都依赖上下文窗口”：上下文只保存当前
目标、未决问题和证据引用；事实和计算留在本机。

#### 7.7.3 CPU cache / RAM / GPU / NPU 的具体用法

| 资源 | 最适合的高频工作 | 不适合 |
|---|---|---|
| CPU cache | 紧凑检索热路径、最近命中数组、窗口/文件元数据、排序和差分的局部性；用 64 字节布局、连续内存、SIMD、减少 JSON 拷贝 | 不能作为可分配的“第二层存储”，也不能保证驻留 |
| RAM | 当前会话热缓存、OCR 文本缓存、窗口/画面 hash、FTS/page cache、只读 mmap、embedding 索引；给 L2/L3 明确上限与失效 | 不能把 RAM 当唯一持久源；不能让缓存无限增长 |
| GPU/ROCm | 批量 embedding、rerank、图片/OCR 模型、本地 VLM/小模型；16 GiB VRAM 可作语义计算的 L2.5 | 小任务上的 kernel/传输启动成本可能高于收益；不能替代 CPU/FTS，也不能是唯一实现 |
| NPU | OpenVINO 支持的常驻低功耗小模型、后台分类/embedding；设备存在才启用 | 不是通用 LLM/ROCm 设备；当前用户态栈未装；不能成为正确性依赖 |

GPU/NPU 的价值在于**减少远程模型调用、减少进入上下文的原始材料**，
而不是让记忆本身变快。80 MiB 的 FTS/SQLite 用 CPU 已经足够；把
50 MiB 的 FTS 塞进 36 MiB L3 也不会更便宜。

#### 7.7.4 最小改造顺序

1. **工具裁剪与本地路由**：先测量每次请求的工具 schema 字符数，
   把未使用的 38 个工具从该轮移除或按组懒加载；这是纯本机、无 GPU
   依赖、最容易量化的 token 节省。
2. **结果压缩与引用化**：工具返回结构化结果 + artifact/事件引用；
   原始 stdout/文件/画面只在本机缓存，模型按需读取。
3. **高频结果缓存**：OCR 文本按源帧 hash/区域/语言缓存，窗口与
   文件元数据缓存；写入事件时按 generation 失效。
4. **本机检查替代模型检查**：保存后查文件 hash/大小、点击后查窗口
   状态、命令后读 exit code；只在失败时询问模型。
5. **GPU/NPU 可选路径**：把 embedding/rerank/OCR 等批处理接到能力
   探测；没有 ROCm/NPU 时走 CPU，功能必须一致。
6. **语义记忆再评估**：只有 A/B 层无法满足召回时，才加向量索引；
   L4 存向量与来源，RAM 存索引，GPU 负责计算，NPU 作为低功耗后端。

这些改动比“重写四层存储”更接近日常收益：先砍掉每次请求的固定
token 开销，再减少重复 OCR/工具往返，最后才用加速器扩大本机计算
能力。

落地进展（2026-12-19）：B-517 已实现宿主侧工具 schema 裁剪，普通消息
从 50 工具/30,921 字符降到 23 工具/14,351 字符；B-518 已实现按原始帧
内容 hash 的 OCR 进程内缓存，真实静态画面首次 2.354 秒、第二次 0.046 秒。
B-519 增加 `frame_hash`/`frame_changed`；B-520 把 8 KiB 以上工具结果在
模型历史中替换为预览 + artifact 引用，真实 `fs_list` 结果从 74,779 字符
降到模型可见 2,374 字符。B-521 在 `memory_status.local` 暴露缓存计数、
CPU/RAM 和 ROCm/NPU 探测（当前 ROCm available、NPU 驱动存在但
OpenVINO 未装，语义后端仍 false）。B-522 把 fs 写入/截断/同步附带
stat，并在系统提示中要求优先使用本机 exit_code/stat/active 状态验证。
B-523 进一步把历史/记忆工具懒加载，普通消息降到 17 工具/9,232 字符；
B-524 给 OCR 缓存增加 1 MiB 文本预算。下一步：语义后端（需要本地
embedding 模型/运行时决策）和更长周期的缓存策略。B-525 已把热库
SQLite page cache 设置为 64 MiB、mmap 设置为 256 MiB，并在
`memory_status.database` 报告实际值。B-526 进一步压缩高频工具描述，
核心 17 工具 schema 9,232→8,537 字符；B-527 再压缩到 7,077 字符，
不删除工具、参数或约束。B-528 将 `frame_hash` 在 libxxhash 可用时改用
XXH3_64bits，14.7MB 帧微基准 FNV 15.045ms→XXH3 0.205ms，并保留 FNV
回退。B-529 让 box 缩放的整除比例走固定块快路径、非整除预计算边界；
2560x1440→1280x720 JPEG 42.52→38.49ms、PNG 94.90→89.95ms。B-530 修复
多个 base64 实现余 2 字节时多写 `=` 的错误，并用预分配快路径把 1MiB
编码基准从约 6.95ms 降到 2.69ms。B-531 缩短 PNG 预览使用 libpng
fast 压缩，1280x720 合成基准 89.95→36.83ms（字节 5,393→27,750）。
B-532 给文本 artifact 加内容 hash 去重；大工具结果的 preview 与完整
事件共享一个 blob（真实 fs_list 用例 2→1 个 artifact）。B-533 把工具
过滤策略按 history 状态缓存，单次请求只扫描一次历史。
B-534 将内置工具 JSON 目录改为静态缓存，请求只复制过滤后的工具。
B-535 将 backup_agent 和 unix client 的 base64 编码也改为预分配快路径。
B-536 把 Agent 事件回调/App 队列改为移动语义，减少大工具结果的多层复制。
B-537 用预分配解码替换 main/agent 的 base64 push_back 解码；
1MiB 输入约 21.61→3.69ms。B-538 把 unix client/unixd 的解码也改为
预分配并保持合法输入结果；B-539 最终把编码、解码和 base64url 沉淀到
`src/core/detail/core/base64.hpp`，避免重复实现再次分叉。
B-540 给 `delete_artifact` 加事件引用检查，避免共享文本 artifact 被误删。
B-541 把 base64 测试迁到 core，测试名改为 `core.base64`。
B-542 给 image 模块的 premultiply/unpremultiply 增加 AVX2 快路径，
保留标量回退并保持 alpha=0/255 语义。
B-543 给共享 base64 解码增加 256 项查找表，同输入 A/B 约 2.07→1.14ms。
B-544 把文本 artifact 的内容 hash 在可用时切到 XXH3 128，74,779 字节约
0.626→0.016ms，并保留 FNV 回退。
B-545 给 XXH3 记录加格式标签，并让查询兼容旧的裸 FNV-128 与裸 XXH3。
B-546 记录 artifact 强引用/缓存引用边界：frame 只保留最近 2 帧，旧 id
不保证可读，调用方需重新 observe。
B-547 消除 PNG 内存编码的 size-query 双遍压缩：image encode
104.60→54.45ms，desktop 完整 PNG 260.52→131.90ms。
B-548 将完整尺寸 PNG 压缩级别调为 4：image encode 54.45→47.28ms，
desktop 完整 PNG 131.90→129.91ms，文件约大 2.2%。
B-549 把完整 PNG 固定为 Sub filter：合成 image encode 47.28→15.23ms、
desktop full 129.91→9.19ms；真实截图编码 2-4 倍加速，体积 -4.8%~+7.4%。

## 8. DSH 上下文 token 管理调研（2026-12-22）

> 调研对象：`~/.cache/yay/deepseek-harness-git/src/deepseek-harness-dsh-v0.3.0-rc.1`
> （yay 源码快照；已安装 dsh 0.3.0-rc.2）。只看方法，不照搬实现——景的落地按
> 景自己的单 `history_` 字节预算架构来（见 JING.md 的上下文/压缩段落）。
> 本章是调研记录，不代表已决定实现。

### 8.1 构件一览

DSH 把上下文 token 管理拆成一族可选插件：

| 包 | 职责 |
|---|---|
| `packages/llm/token-meter` | 单一计量服务 `ctx.tokenMeter`：回放会话日志、给每条 surface 节点计价、给出 `totalTokens` / `contextPressure` / `contextBreakdown` |
| `packages/compaction/compaction-basic` | 自动压缩后端：阈值/保留选择、摘要调用、溢出恢复、模型切换预检 |
| `packages/compaction/compaction-tool-result-pruner` | 无模型调用的工具结果修剪（压缩触发后才跑） |
| `packages/compaction/compaction-image-offload` | 路由拒绝图片时把图片换成占位文本 |
| `packages/compaction/command-compact` | 手动 `/compact` |
| `packages/context/*` | 时间、提醒、工作目录、指令文件等持久上下文注入 |

### 8.2 token-meter 的计价模型

- 固定启发式：`CHARS_PER_TOKEN = 4`、每块 `BLOCK_OVERHEAD = 4`、每条消息
  `ROLE_OVERHEAD = 4`。text/reasoning 按 `ceil(len/4)+4`；tool-call 按
  `ceil(name/4) + ceil(arguments/4) + 4`；其它块按 `JSON.stringify` 的结构价；
  system message 按 trim 拼接后的字符数 `ceil(chars/4)+4`；tools schema 按
  `ceil(JSON.stringify(tools).length/4)+4`。图片按路由适配器声明的视觉 token
  定价，文件按模型可见的句柄文本计价。
- `measure(session, requestHeader?)` 回放持久日志（确定性、不调模型），返回
  逐节点价格与总量。**只有**「最新一次成功调用的 canonical request envelope
  与当前 header 完全一致、且 usage 总量 ≥ 该 anchor 的完整 route-priced 估算」
  时才复用 provider usage 作基线，否则整体重估；anchor 取 assistant 消息之前
  的全部 surface 节点（含 step/start 后提交的输入）。
- surface 增量价格用纯 fold 缓存（projection，可从日志重建）。三个投射：
  `tokenUsage`（四桶互斥：未缓存输入 / 输出 / 缓存读 / 缓存写，reasoning 已含在
  output 里不重复计）、`contextPressure`（`pressureTokens` 是最新 provider 报告的
  prompt 规模；`projectedTokens = pressureTokens + surfaceTokens −
  sampledSurfaceTokens`，即下一请求预计压力）、`contextBreakdown`
  （system/tools/messages 三块）。

### 8.3 compaction-basic 的阈值与触发

- 阈值公式：`floor(min(W × thresholdRatio, W − O − headroomTokens))`，
  `W` = 路由模型的 contextWindow，`O` = 生效请求的 `maxTokens`（输出预留，
  缺省取 adapter 默认），`headroomTokens` 默认 65,536，`thresholdRatio` 默认 0.8。
- 逐字保留：`floor((W − O) × retainRatio)`，`retainRatio` 默认 0.16（或显式
  `retainTokens`，必须小于阈值）。配置加载时快速失败：未知键、保留量不小于
  阈值、窗口减输出预留为负等。
- 触发点：
  - `agent/pre-step`：每步请求前量压；超阈值 → 先跑 tool-result pruner
    （模型无关）→ 重新测量 → 仍超阈值才摘要压缩；`compactionRetries` 默认 1
    （首次压缩后再试 1 次），直到低于阈值，否则报错。
  - 模型切换：在 pre-step 按目标模型容量量压，必须先降到目标阈值内，否则
    `MODEL_SWITCH_COMPACTION_FAILED`（保留原请求头）；摘要由上一个给出回答的
    模型做。
  - 溢出恢复：`agent/request-error` 收到 `CONTEXT_WINDOW_EXCEEDED` 时绕过阈值
    与保留策略，用保留量 0 选最大平衡头缩减；`maxOverflowRetries` 默认 1；
    只有 surface 的 replaceGeneration 前进才允许重试；成功响应清空计数。
  - `/compact`：空闲会话 `compactNow`（runMaintenance 预留接纳）；运行中或
    压缩进行中报 busy，期间发送的提示词排队到压缩结束。
- 范围选择：从尾部往前累加 priced token 直到 `>= retainTokens`；再用
  `toolPairingBalancedBefore` 调整边界（不拆开 assistant tool-call 与工具结果
  配对）；永不包含 surface 节点 0 的 system/message。
- 摘要调用复用热前缀：把节点 0 的 system prompt、header 的 tools、被压缩区消息
  按 surface 顺序**原样重放**，最后才追加一条 user 的 COMPACTION_INSTRUCTION——
  让摘要调用成为上一个请求的真实前缀，命中 provider 的 KV cache。输出只保留
  text block；max-tokens 截断算失败；摘要被 `<compacted-summary>` +
  CHECKPOINT_PREAMBLE 包成一条 user 消息，用 `surfaceOp: replace` 替换原范围；
  替换前验证 framed summary 的 token 严格小于被遮蔽范围的 route price。
- 事务化日志：`compaction/start` → `compaction/summary` → 替换事件 →
  `compaction/end`；未配对的 start 是压缩锁；失败写 end error。原事件留在
  追加日志里，回放可重建同样的压缩后对话。

### 8.4 工具结果修剪与图片省略

- 工具结果修剪默认 `thresholdChars = 8192`（Unicode 码点）、`headChars = 4096`、
  `tailChars = 1024`，标记 `\n\n[... tool result middle pruned ...]\n\n`；
  只在压缩已触发后运行（低于压力不动）；不调模型；修后压力缓解可跳过摘要；
  替换为新的 tool/result 事件并 `sourceEventSeqs` 引用原事件，前面挂一条
  `compaction/prune` 影子价格事件。
- 图片省略：路由上报 `IMAGE_OFFLOAD_REQUIRED` 时，按请求顺序永久给指定数量
  出现位置的图片打 `offloaded` 占位文本（含附件只读路径），不占 provider 重试
  预算；后续请求/恢复/回放保持该选择。

### 8.5 上下文注入（context/*）的持久化

- `time-context`：默认 10 分钟（`refreshIntervalMs 600000`；0 = 每步）向历史注入
  一条 user `<system-reminder>` 时间读数；`latest-reminder`：每轮一行日期/星期/
  平台/语言 reminder；`working-directory-context`：每次请求的必需运行时上下文
  行（不进系统提示词正文）；`agent-instructions`：AGENTS.md/CLAUDE.md 指令链，
  有字节预算（宽的省略、具体的截断）。
- 注入都是持久消息：进入会话历史，可回放、可压缩。

### 8.6 对景的启示（不是决定）

- **阈值扣输出预留/余量**：DSH 用 `min(W×0.8, W−O−B)` 而不是纯 80%。景目前是
  窗口 × 80%；若请求带大 `max_output_tokens`，可扣掉输出预留与 headroom 再算
  触发线。
- **摘要复用热前缀**（已落地 B-744）：DSH 把摘要做成「原对话消息 + 末尾一条
  指令」以命中前缀缓存；景的 `compact_context` 是「单独 system prompt +
  dump(earlier) 的 JSON」，每次都全价。改成重放原消息原文 + 短指令的方式，
  同时更利于模型理解。
- **压缩有效性校验**（已落地 B-744）：DSH 要求摘要严格小于被遮范围；景在
  compact 后比新旧字节数，不缩就放弃。
- **溢出路径专用**（已落地 B-744）：DSH 在 `CONTEXT_WINDOW_EXCEEDED` 时把保留
  量归零做最大缩减；景的 overflow 重试改走 `minimal_keep=true`，保留失败仍
  退回预算减半。
- **修剪先行**：DSH 的 pruner 在摘要前跑、可能直接省掉一次模型调用；景的
  `tool_result_preview`（头 1200 + 尾 800 + artifact）在入库时已做，压缩时还有
  旧结果瘦身（B-735），方向一致。
- **动态上下文的成本**：DSH 的时间注入是 10 分钟一条持久消息（占上下文）；
  景的 trailing live-state 不进 `history_`，每步可变也不破前缀缓存，更省。
- **计量口径**：DSH 是「每消息固定启发式 + 完全一致时才复用 provider usage」；
  景是「字节预算 + usage 校准 bytes/token」。同一思想的不同实现。
