# 景的记忆、备份、回溯系统研究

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

## 0. 结论摘要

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

## 1. 现状审计

### 1.1 AI 当前能用的能力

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

### 1.2 数据模型现状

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

### 1.3 本机实测规模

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

### 1.4 现有执行路径的瓶颈

### Git 备份

- 每次备份都执行一次 `git init --bare`，即使外部裸仓已经存在；
- `git add -A` 需要遍历工作树并对变更文件 lstat；大型工作树会受到
  filesystem scan 成本影响；
- 每轮结束自动备份，线程忙时直接跳过，可能丢掉一次应记录的备份；
- 没有 Git maintenance/commit-graph/对象打包策略；
- 没有自动备份的时间桶/保留策略，也没有对超大 blob 的策略；
- Git 仓库对象增长主要是数据本身；真正容易失控的是每轮扫描与
  commit 数量，以及状态备份的全量复制。

### btrfs 快照

- 快照本身是 CoW、创建成本低，但每个快照都有元数据成本；
- 自动快照按 turn 触发会无限积累，当前没有 workspace 快照保留策略；
- 每次创建/删除都重新经 `pkexec`，对自动循环和 AI 工具都不可用；
- btrfs 快照不包含嵌套子卷，`~/jing` 是子卷后仍要显式避免把
  `.cache`/构建产物当普通目录/子卷混用；
- btrfs qgroup 会引入额外元数据开销，不能为了统计就无条件启用；
- 本地快照不是异地备份；要跨磁盘/离线恢复需要 `btrfs send` 或目录导出。

### 状态备份

- 当前每次全量复制 `blobs/` 与 `tools/`；长期会产生重复数据；
- 数据库用 SQLite online backup，正确；但 blobs/tools 没有增量或去重；
- 状态备份的保留、验证和配额尚未定义；
- 状态备份的恢复目前是离线复制，不能由 AI 在应用中直接替换当前数据库。

### 会话库与操作库

- 会话事件已有 FTS5，但 `events_fts_content` 与正文重复，索引随正文增长；
- `events`、`user_checkpoints`、`session_state`、`blobs` 没有热度/冷归档；
- `operations` 没有 FTS、没有归档、没有按行数/时间分页的稳定 cursor；
- `history`/exports 可重建，但没有单独的保留策略。

### 日志

- `journal_query` 默认 24 小时窗口和 limit 是正确方向；
- 不能把 journal 复制进 SQLite，否则会复制系统已有的轮转/压缩；
- 但没有“给我某次操作的上下文”的组合工具，AI 需要手动关联
  boot_id、pid 和时间。

## 2. 外部经验

### Git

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

### btrfs / Snapper

- Snapper 用时间线/编号快照和数量/年龄限制控制快照空间；长期运行的快照
  必须有清理算法，否则快照会持续占用空间。
  <https://documentation.suse.com/zh-cn/sles/15-SP7/html/SLES-all/cha-snapper.html>
- ArchWiki 明确警告：qgroup 在大量快照/频繁删除场景会增加元数据开销和
  性能影响，不能默认开启。
  <https://wiki.archlinux.org/title/Btrfs#Quota_groups_(qgroups)>
- btrfs 快照只复制子卷，不包含嵌套子卷；“快照能回滚”不等于“异地备份”。

### SQLite / FTS

- FTS5 是独立全文索引；对长期日志应优先把索引和正文分离/外部内容化，
  只索引需要检索的字段，控制索引增长。
  <https://www.sqlite.org/fts5.html>
- 有项目把热任务索引和冷归档索引拆成两个 SQLite 数据库，并对 FTS 大小
  设定重建阈值；这支持“热库 + 冷归档 + 统一读模型”的方向。
  <https://github.com/Runfusion/Fusion/blob/6a019f60148575f682691908848b52db37609917/docs/storage.md>
- SQLite 官方论坛也提醒 FTS5 查询计划和选择率需要用真实数据验证，不能
  只凭“建了索引”推断性能。
  <https://www2.sqlite.org/forum/info/ccbfae0399dd3235?t=c>

### Agent memory

- 近期 Agent 记忆研究强调 provenance-aware 和结构化事件帧，而不是只靠
  一个扁平向量库；稳定引用、来源链和可回溯展开是长期记忆的关键。
  <https://browse-export.arxiv.org/abs/2608.29606?context=cs>
  <https://aclanthology.org/2026.acl-long.277/>
- 对景的启发：先建立“事件 / 操作 / 备份 / 恢复”的结构化来源图，再用
  FTS 做检索；向量索引以后可以附加在这个来源图上，不替代它。

## 3. 目标：AI 优先的记忆核心

### 3.1 Memory Kernel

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

### 3.2 数据模型建议

### 关联表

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

### backups 增量字段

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

### operations 增量字段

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

### 自动备份与 turn 的关联

每轮结束的自动备份不应只有 `session_id`。增加 `turn_anchor_seq`（或
等价 turn id），使 AI 可以从“某条用户消息/最后事件”精确找到那一轮产生
的备份，也可以从备份反查对话。

### 3.3 Agent 工具面

工具数量要克制。建议把读和写分开，并用一个小的动作工具面暴露执行能力。

### 只读工具（建议优先级 P0）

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

### 写入/动作工具（建议优先级 P1）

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

### 系统提示

启动时只放“如何使用工具”和通用约定，不把路径当成长期事实。当前
system prompt 里的 Git 路径是启动时快照；设置运行期修改后，Agent
应通过 `backup_status` 获取最新状态。类似地，btrfs/helper 状态、状态
备份目录和保留策略都应由工具返回。

### 3.4 典型回溯闭环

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

## 4. 性能与效率

### 4.1 优先级矩阵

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

### 4.2 Git 性能建议

- 外部裸仓只在不存在 `HEAD` 时初始化；已存在则跳过 `git init --bare`；
- 保持同一个 Git index；大工作树用 `git status`/`git add` 的缓存机制；
  对巨大的生成目录配置明确排除（`.gitignore`/应用默认 ignore）；
- 在备份完成后按阈值运行 `git --git-dir=... maintenance run --auto`，
  长期定时执行 `commit-graph`、`incremental-repack` 等任务；避免每次
  commit 都触发完整 `gc`；
- 自动备份可以按时间窗口去抖：短窗口内多次回合的变更合并为一次
  commit，或至少保证上一次备份未完成时排队而不是丢弃；
- 对 `git add -A` 的耗时记录到 backup record，超过阈值时提示/降低频率。

### 4.3 btrfs 与状态备份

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

### 4.4 Agent 调用效率

- 工具返回稳定 ID，不返回无界文本；限制单次 result 大小，详情二次取；
- 备份/恢复/导出使用 job，返回进度/阶段，不占用模型回合；
- `journal_query` 保持默认 24h 窗口和合理 limit；操作上下文组合查询
  由服务端完成，减少模型多次调用的 token/延迟；
- 在 DB 层预编译/缓存常用查询；对 `operations`/`backups` 增加必要索引；
- 自动维护任务（FTS optimize、WAL checkpoint、Git maintenance、保留
  清理）放进后台，不阻塞聊天回合。

## 5. 长期数据增长

### 5.1 数据分类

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

### 5.2 冷归档与统一检索

推荐“热库 + 月度冷归档库”两段结构：

- 热库保留最近会话/操作和当前 FTS；
- 超阈值后把完整事件、操作移动到冷归档 SQLite（保留原 id/ref）；
- 冷归档同样带 FTS，`memory_search` 通过 ATTACH/路由并行查热与冷；
- 归档只移动可重建/过期数据，不改变来源链；源引用仍可解析；
- 归档操作本身进入 operations，支持“归档发生在什么时候、影响了哪些
  会话”。
- 不把长期数据全部载入内存或模型上下文；AI 只看命中和摘要。

### 5.3 汇总与来源链

- 保留原始事件/操作作为不可变来源；派生摘要（turn/session digest）
  只作为附加索引，不替换原始记录；
- 每条摘要带 `source_refs`，可以下钻回原始事件、操作和备份；
- 这符合近期 Agent memory 研究中 provenance-aware/structured episodic
  memory 的方向；后续若加 embedding，只对摘要/事件建增量索引，来源链
  仍以 SQLite 结构化记录为准。

### 5.4 容量与背压

需要 `backup_status`/`memory_status` 暴露：

- 热库/冷库大小、各表行数、blobs/tools 大小；
- 最近备份耗时、失败、跳过原因；
- btrfs 快照数量和估计占用；Git 对象库大小/last maintenance；
- 当前保留策略和下一次清理；
- 磁盘剩余空间/配额阈值。

达到阈值时应停止/降级自动动作并返回明确错误，不静默失败；例如暂停
自动 btrfs 快照、只保留手动备份，或跳过新的状态备份。

## 6. 建议落地顺序

### Phase 0：让 AI 能看到（只读、低风险）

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

### Phase 1：让 AI 能做（动作、异步、保留）

1. `backup_run` / `snapshot_run` / `backup_verify` / `snapshot_delete`；
2. `recovery_preview` / `recovery_apply`（复用当前预恢复安全备份）；
3. job 表和 `job_poll`，长任务不阻塞模型回合；
4. Git maintenance、自动 backup coalescing、btrfs 时间桶保留、状态备份
   去重；
5. 操作/backups 的索引、FTS 和基本配额。

验收：AI 可以在一次聊天回合中触发备份并拿到 job_id，稍后查询结果；
自动流程不因线程忙静默丢备份；长期运行不会无限保留快照/副本。

### Phase 2：长期记忆与冷数据

1. 热库/冷归档库、ATTACH 路由、FTS 重建阈值；
2. blobs/tools 引用 GC、容量/磁盘阈值、`memory_status`；
3. session/turn 汇总表（带 source_refs）与长期摘要；
4. btrfs send 增量异地备份；
5. 最后再评估向量索引，作为摘要/事件的附加索引。

验收：数据超过热库阈值后仍能查到历史；归档/清理不影响恢复与审计；
数据库/备份大小在长期使用下有界或按策略受控。

## 7. 非目标与注意事项

- 不把 systemd journal 复制进 SQLite；
- 不先引入向量数据库；先解决结构化来源链和 FTS；
- 不因为“保存状态”而把账号 token、设备凭据、私钥带入备份；
- 不自动挂载/覆盖用户根文件系统；离线恢复脚本由用户主动执行；
- 不依赖启动时写死的路径；AI 通过状态工具读取当前配置；
- 远端 unixd 的 boot_id/PID 目前是景宿主的值/可能缺失，关联 journal
  时要标明 remote，避免错误归因；
- 长期历史不要全部塞进模型上下文：工具返回摘要和引用，按需展开。

## 8. 参考资料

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
