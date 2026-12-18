# 景记忆/备份闭环与同类实现对比

日期：2026-12-18
范围：对比公开的 Agent checkpoint、长期记忆、审计、系统快照和备份实现，
判断景这套“备份 + 操作账本 + 回溯 + AI 工具”的原生闭环是否有同类，以及
优势和下一步改进方向。

## 0. 结论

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

## 1. 景的系统到底是什么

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

## 2. 同类实现对照

### 2.1 Agent checkpoint / rewind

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

### 2.2 长期记忆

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

### 2.3 审计与可观测性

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

### 2.4 系统快照与备份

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

### 2.5 给 Agent 使用的快照插件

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

### 2.6 Shell 历史

Atuin 把 shell 历史存进 SQLite，支持搜索、同步和端到端加密。景的
`operations` 不只是命令文本，还带 workspace/cwd、开始/结束时间、
call_id、事件序号、boot_id、pid 和结果序号，能与会话和 journal 对齐；
但 Atuin 的端到端加密/同步/模糊搜索更成熟。

来源：<https://docs.atuin.sh/>

## 3. 景的相对优势

### 3.1 同一套来源链，而不是四个孤岛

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

### 3.2 AI 直接操作真实 OS 状态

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

### 3.3 安全模型不是“备份出来就完事”

- **不给 Agent 删除入口**；
- **状态备份白名单排除凭据**；
- **btrfs root helper 只白名单操作**，校验 UID、路径、快照名；
- **恢复前强制 pre-restore**；
- **恢复不删除新增文件**；
- **btrfs helper 的 root-owned / 不可被普通用户写入检查**；
- **恢复受 workspace-write 权限约束**。

和“把整个 home 直接 btrfs snapshot 或 Docker volume 挂载给 Agent”的
方案相比，这些边界更细。这个安全模型本身是景的自主设计和优势。

### 3.4 本地自主与可移植恢复物

- Git 外部裸仓不污染工作区，标准 Git 可读；
- btrfs 快照原生可检查/删除/发送；
- 离线导出是 `.bundle`/快照目录 + 可读脚本，不是私有格式；
- 状态备份是普通目录 + SQLite + blobs + tools；
- 不依赖云端记忆服务、MCP、向量数据库。

这使系统可审计、可离线恢复、可自行扩展，也避免了第三方 memory/agent
服务的协议、配额和数据边界。

### 3.5 互补而非重复的三种状态

- Git：文本/代码文件的版本历史与 diff；
- btrfs：接近 O(1) 的整个工作区时间点；
- 状态备份：应用自己的状态，显式排除凭据。

三者不是互相替代，而是按恢复粒度和数据类别分层。多数同类只做其中一种。

## 4. 明确短板与差距

### 4.1 检查点粒度

Claude Code/Cursor 在用户每次 prompt 或文件编辑时捕获；景目前主要靠：

- 每轮结束自动 Git/btrfs；
- 手动/手动工具触发；
- 恢复前 pre-restore。

因此，同一轮里连续多个工具修改，景通常只能回到轮开始/上一个备份，无法
精确回退到第 N 个文件编辑。Aider 的 per-edit commit 粒度更细。

**最重要的差距：没有“操作级 checkpoint”**。

### 4.2 Shell 副作用

操作账本记录了 shell 命令、cwd、pid 和结果，但如果 shell 修改了文件，
景不会在命令前自动为工作区创建恢复点。Claude Code 也明确不追踪
Bash-only 修改；景有机会用 btrfs snapshot/Git 做得更强。

### 4.3 审计与防篡改

`operations`/`backups` 是本地 SQLite，可被本地进程直接修改；当前没有
hash chain、签名或 periodic integrity proof。agent-ledger-guard 这类项目
已经用每行哈希链防“悄悄改历史”。景如果需要“可证明的历史”，要补这一层。

### 4.4 保留、冷归档与配额

Snapper/btrbk/restic/borg 在长期保留和空间治理上成熟得多。景目前：

- workspace 自动 btrfs 没有时间桶保留；
- 自动 Git 没有 maintenance 策略和去重/大文件策略；
- 状态备份是全量复制 blobs/tools；
- events/operations/FTS/exports 没有冷归档或配额；
- 没有磁盘水位、容量账单和自动降级。

### 4.5 备份完整性

景会记录备份，但尚未系统性地验证：

- Git 仓库 `git fsck`；
- btrfs 快照可读性/可恢复演练；
- 状态备份 SQLite 完整性；
- 定期恢复演练和验证时间。

`backup_status` 目前只是展示存在/路径，不等于验证过。

### 4.6 语义记忆与统一检索

Mem0/Zep/Letta 提供更强的语义召回/图/记忆块。景目前：

- 会话有 FTS5；
- 操作只有全表扫描；
- 没有 `memory_search` 统一搜索；
- 没有摘要/图/向量；
- 没有 `operation_context` 跨操作、备份、journal 的组合视图。

景有意优先 provenance，但“能查”与“容易查”之间仍有距离。

### 4.7 状态恢复与跨机

- 状态备份只支持检查，不能在线恢复；
- btrfs 本地快照不能当异地备份；
- 远端 unixd 的 boot_id/PID 不一定是被连主机上的值，journal 关联可能
  误归因；
- 没有多主机备份/恢复目录。

## 5. 下一步改进建议

### P0：把“时间线”真正打通

1. `operation_context(operation_id)`：一次返回操作、对应事件、关联备份、
   pre-restore 和 journal 窗口；
2. `memory_search`：统一搜索 events/operations/backups；
3. `backup_links`：operation ↔ backup（created/restored/pre_restore/source）；
4. 自动 Git/btrfs/状态备份记录 `origin=auto`、`turn_anchor_seq`；
5. operations FTS5（至少 command/tool/workspace/cwd/call_id）。

这是把现有“能查”变成“AI 自然会用”的最低成本路径。

### P0/P1：操作级 checkpoint —— 最有差异化的一步

为可能修改工作区的操作在前后创建轻量恢复点：

- 优先用 btrfs 快照（CoW，成本低）；
- 非 btrfs 环境退回 Git；
- 记录为 `backup kind=btrfs/git`，`operation_id` 直连；
- 只对“修改类操作”创建；写操作、shell 写、恢复前；
- 配合保留策略，避免每个命令一个永久快照。

这能覆盖 Claude Code/Cursor 明确不追踪的 Bash 副作用，是景相对同类最
自然的超越点。

### P1：保留、去重、异地与校验

- workspace btrfs：时间桶保留（例如 hourly/daily/weekly/monthly）；
- Git：`git maintenance`/commit-graph/repack，避免每次完整 GC；
- 状态备份：reflink/hardlink/内容寻址增量；
- 异地：btrfs `send --parent` 或受控的 restic/borg 后端；
- 校验：定期 `git fsck`、快照恢复演练、SQLite integrity_check，并写入
  `verified_at`/`last_restore_test_at`；
- `backup_status` 增加容量、龄期、失败、下一次清理/校验。

### P1：长期数据治理

- events/operations 月度冷归档 SQLite，热/冷统一搜索；
- artifacts/blobs 引用计数与 GC；
- 自动备份时间桶 + `backup_links` 保留；
- 磁盘水位、库大小、备份总数阈值和背压；
- 避免把全部历史塞入模型上下文，继续“摘要+引用+按需展开”。

### P1：减少 Polkit 干扰

btrfs 自动快照/操作级 checkpoint 不应每轮都弹一次认证。可考虑：

- systemd root helper 服务 + 受限 Unix socket/D-Bus；
- Polkit action `auth_admin_keep` 或会话内授权；
- 只允许白名单 snapshot/delete 操作，继续做 UID/路径/名称校验；
- Agent 仍无删除入口。

这比每轮 `pkexec` 更适合真正自主运行的 AI；但需要重新做安全评审。

### P2：语义记忆

在 provenance 之上派生：

- turn/session 摘要；
- 操作结果的短摘要；
- 备份/恢复摘要；
- 摘要记录带 `source_refs`，可下钻回原始事件/操作/备份；
- 需要时再接 embedding；向量只作为附加索引，不作为来源。

### P2：统一回放/时间旅行

提供类似 `recall_at(time)`/`replay_turn`：

- 当时的对话/操作；
- 工作区在 Git/btrfs 的最近恢复点；
- 日志窗口；
- 哪个备份/恢复点能回到那一刻；
- 是否需要恢复演练。

这会是景独有的“Agent 时间机器”，而不是普通备份工具。

### 其他值得补

- 对操作/备份记录加哈希链或周期性签名；
- 把 operation/backup 事件导出为 OpenTelemetry/JSON trace，保留本地账本；
- 记录 `remote_host`，区分本地 boot_id/PID 与远端 unixd；
- 给状态备份增加离线恢复脚本/校验，AI 可以生成计划但不自动替换运行中 DB；
- btrfs send/异地目标、加密和大文件策略。

## 6. “完全自主开发”意味着什么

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

## 7. 参考资料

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
