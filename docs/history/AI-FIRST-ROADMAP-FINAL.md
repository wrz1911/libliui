# AI First 改进路线图与拍板决策归档（收官快照）

> 归档说明（2027-01-02）：本文是原 AI-FIRST-ALIGNMENT 文档的收官快照。全部路线批次（F1 至 P3-T 以及 R1、R2、M5）已完成并推送 origin/main；原生效策略已并入各现行契约。仅作历史追溯，不作当前待办。

---
# AI First 对齐改进：已完成批次总表与当前生效决策

> **状态（2027-01-02 更新）**：路线图全部批次（F1~P3-T 及后续追加的 **R1、R2、M5 薄 worktree 原语**）已全部完成并推送到 `origin/main`。
> 本文件现只保留**当前仍需查阅的内容**：批次完成总表（§3，保留原编号）、当前生效决策（§4，代码注释与文档按 `§4.1`~`§4.7` 引用）与通用验收准则（§5）。
> 原 §0~§2 的审计差距盘点、分批施工图与各批次实测流水已原貌归档至 [`history/AI-FIRST-ALIGNMENT-2027-01-02.md`](AI-FIRST-ALIGNMENT-2027-01-02.md)（非当前契约权威来源）。
> 归档的保留项复盘原件见 [`history/DEFERRED-ROADMAP-REVIEW.md`](DEFERRED-ROADMAP-REVIEW.md)。各模块现行契约以 [`AGENCY-PROTOCOL.md`](../AGENCY-PROTOCOL.md)、[`JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)、[`PRINCIPLES.md`](../PRINCIPLES.md) 与根目录 [`AGENTS.md`](../../AGENTS.md) 为准。

---
## 3. 总进度与版本变更预算表

| 批次 | 名称（优先级） | 对应哲学与差距 | 协议 / 公共 ABI / Schema 影响 | 规模 | 状态 | Commit |
|---|---|---|---|---|---|---|
| **F1** | 测试假安全感与契约勘误（P0，第 1 批） | 约束维护 Agent 正确性；AF-02、AF-05 | 零协议 / 零 ABI / 零 schema | M | ✅ 已完成 | `75bafb5` |
| **F2** | `scripts/lap` Agent First 重构（P0，第 2 批） | 工具顺手、实往上达；AF-01 | 零协议变更（客户端按 LAP 0.2，L 批同步升 0.3）/ 零 ABI / 零 schema | M | ✅ 已完成 | `9fdeb4d` |
| **F3** | 统一 testkit、KWin 沙箱、复现包与日志接线（P0，第 3 批） | 易复现、写测试不踩坑；AF-02/03/04 | 零协议 / 零 ABI / 零 schema | M~L | ✅ 已完成 | `6feb1e7` |
| **L1+L2** | LAP `0.3` 直接度跃迁（P1） | 转换层够直接、少猜少 token；CV-01~07 | **协议 `libliui-agency/0.3`**（拒绝 0.2）；`libliui_agency` **`SOVERSION` 1→2**（`agency_host` 保持 1）；schema 保持 5 | L | ✅ 已完成 | `176d759`（Fresh-Agent 盲测错误 RPC 5.5→0.0，总 RPC 10.5→6.0） |
| **M1** | 剥离 `current_id_` 执行侧门（P2） | 地天泰判据①、显式 sid；DT-01 | 景 RPC 加显式 `session_id` 与版本校验；零表结构改动（schema 保持 5） | M | ✅ 已完成 | `930a248`（门面无隐式接口、视图在 B 注 A 零串账、台账空 sid=0、schema=5） |
| **M2** | 审批/提问按 id 分槽 + TTL + 留痕（P2） | 不串批、凡等待有泄压；DT-02 | 景 RPC `approval`/`question` 加 `request_id`（破坏性同步改）；零表结构改动 | M~L | ✅ 已完成 | `33fe54d`（500 并发交叉应答 0 错配、非 owner 无 id 拒绝、answered_by 留痕、TTL 准时拒绝、后台入队徽标切回可批） |
| **M3** | 统一每会话单一收件箱（P2） | 窄门唯一、不开侧门；DT-03、CV-06 | 景 RPC `prompt` 意图参数；零表结构改动 | M | ✅ 已完成 | `eaa5b5c`（三路并发 0 丢失 0 重复、client_msg_id 重发 10 次仅 1 次入队、双队列成员物理删除、timer 统一信封投递） |
| **M4** | `SessionRuntime` 槽位与视图解耦（P2） | 执行体各安其位、多会话不打架；DT-04 | 复用现有表（schema 保持 5）；RPC 按 sid 并行路由；GUI 废除 detach/reattach | L | ✅ 已完成 | `d56fb70`（8 会话 10s 回合 10.03s 全完成且峰值并发=8、500 次切视图全成功、bad_pairing/cross_nonce/台账误差全 0、GUI 切会话 0.7ms 且 B 视图 0 串流式、ASan/LSan 与 TSan 独立目录 0 报告） |
| **P3-G** | Grant 泄压与宿主诚实接线（P3） | 礼与诚实、泄压口；GT-01/02 | `libliui_agency` `SOVERSION` 2→3（`server_desc.pending_auth_timeout_ms`）；景 RPC `answered_by` 统一 `rpc_client:` 前缀（schema 保持 5） | M | ✅ 已完成 | `2eee1de`（TTL 超时释放槽位新客户端可连、挂起回执不盲断、慢 authorize WARN、actor 非 human_ui 且 UI 显示外部代批、Notepad 关再开 4/4 真跑全过） |
| **P3-T** | Time 逻辑钟修复与复现深化（P3） | Time 名实相符；TM-01/02、ST-01 | TM-step1 零 ABI；TM-step2 可选另议 | S / L（可选） | ✅ 已完成（TM-step1 + ST-01；TM-step2 本阶段不启动） | `f5f18fc`（`jing.p3t_time_pack` 5 连过：rate=0 `step(100)` 精确 +100ms、pause 1.2s 后 resume 首跳 ≤250ms 不突跳、非轮询 pause→step 滚动推进、无 SQLite 纯导出包自包含重建且 bad_pairing=0） |
| **R1** | 显式归属与冲突窄门收口（M1/视图归属欠账） | 地天泰判据①③、显式参数不猜全局视图 | **景 RPC 协议 `libliui-jing-rpc/1`→`/2`**（强校验拒 `/1`）；零公共 C ABI（SOVERSION 保持 3）；schema 保持 5（走 `app_settings` KV） | S~M | ✅ 已完成 | `53a8b03`（`jing.r1_explicit_scope` 10 连过：100 次跨连接 TOCTOU 在 host_ui 切视图干扰下 0 串读、显式源 fork 不劫持视图、`settings.set` 零串写、shell cwd 按会话隔离且重启恢复、fs CAS 防覆盖与重试成功；另 28 项定点回归全过） |
| **R2** | 诚实超时与确定性参数面（替代 TM-step2） | 实往上达诚实不造假象、少猜少跑；修订 §4.6 | 零公共 C ABI（SOVERSION 保持 3）；景 RPC 保持 `libliui-jing-rpc/2`（仅加可选参数）；schema 保持 5（走 `app_settings` KV） | S~M | ✅ 已完成 | `d833012`（`jing.r2_timeouts_repro` 3 连过：假模型 `first_byte_delay_ms`/`drop_after_chunks` TCP RST/429+Retry-After 原语全过；200ms 会话首字节超时对 1.2s 慢模型实测 0.68s 真超时；全局 KV 250ms 自动生效；复现包超时快照注入与 2x 缩放台账 0 误差；11 项相关回归全过） |
| **M5** | 薄 git worktree 可选原语（默认 shared 不变） | 物理工作区不打架（可选机制不强加策略）；DT-05 | 零公共 C ABI（SOVERSION 保持 3）；景 RPC 保持 `libliui-jing-rpc/2`（加 `session.workspace` 命令与可选参数）；schema 保持 5 | S~M | ✅ 已完成（薄 worktree 原语，不做自动合并器） | `310ce52`（`jing.m5_worktree` 3 连过：临时仓并行改同文件/切分支零覆盖、槽位 cwd 与 `within_workspace`/Landlock 对齐、`base_dirty` 与 `include_uncommitted`、patch `git apply --check` 通过、保护拒绝明细完整且 force 清理恢复 cwd；9 项相关回归全过） |

---

## 4. 当前生效决策与租约围栏规则（2027-01-02 拍板及后续修订）

作者明确指示：「刚才说的那 6 项，你应该按照合理的那个，最合理的，决定。」以下 6 项连同审计中需要闭环的租约 fencing 规则
**全部定为当前生效决策，不再列为待拍板项**，所有批次按此直接实施。

### 4.1 回合中「人插话」默认策略（对应笔记 §6.4 留白 → 已定）
- **决定**：人在回合中途发来新消息，默认 **`SteerNextStep`**——不打断正在执行的工具调用，在该回合下一 step 请求模型前注入到上下文中让模型立即看到并自我纠偏；需要紧急停止时由人或客户端显式调用 `stop`/取消接口。**定时器与外部 RPC/其他 Agent 发来的消息默认 `NextTurn` 排队**等本回合结束后处理；所有来源的请求都可在信封显式传 `intent` 参数覆盖默认值。
- **为什么最合理**：正在跑一半的工具（写文件、改代码、执行命令）被强杀最容易留下半截物理副作用，破坏运行时完整性守恒；而 LLM 在下一 step 看到新指令只需一次模型往返即可自然调整方向——「不打架」优先于「立刻掉头」。

### 4.2 定时器与后台 job 完成策略 → 已定
- **决定**：① **定时器到期默认在归属会话（该定时器的 `session_id`）排队起模型回合**（提供单会话开关可关闭）；② **后台 shell job 完成默认不自动起新一轮模型**——完成事件与结果摘要写入该会话事件/上下文备好供下次回合看到，并触发 UI 左栏「任务已完成」提示；提供会话级 `auto_resume_on_job_done` 布尔配置（**默认 `false`**），由需要无人值守串联任务的使用者显式打开。
- **为什么最合理**：定时器是人显式设定的「到点触发」语义，到期不执行等于失灵；而后台 job 常常同时跑几十个，若每个完成都自动唤起模型会制造无人值守的 token 连环燃烧（违背少费算力），备好摘要供下次看到既不失联又不浪费。

### 4.3 最大并行执行槽位与回收 → 已定
- **决定**：默认最大活跃并行会话执行槽位数为 **`8`**（环境变量/设置项 `JING_MAX_PARALLEL_SESSIONS` 可调，范围 `1~32`）。超出上限的新回合进入有界 FIFO 队列（上限如 64，满则明确拒绝并告知），受理时如实返回排队位置。空闲槽位超过 **`30` 分钟**（且 inbox 为空、无运行中后台 job/子任务）自动落盘历史快照并释放 `Agent` 内存，后续消息到达时从存储透明恢复。
- **为什么最合理**：8 个并行会话足以覆盖「人许愿后几个 Agent 同时干活」的主场景，又不打爆本机 CPU 与模型 API 并发限流；30 分钟空闲回收防止多会话把内存只攒不释放。

### 4.4 审批卡与放权对外部 LAP 的开放与留痕 → 已定
- **决定**：**保留开放协作，默认不把审批卡设为 `HOST_ONLY`**（默认开关 `false`），但**强制全链路 `actor` 留痕与界面标识**：所有 `permission.set`、`model.set`、`allow_turn`/`remember`、`approval.*` 执行时把操作来源（`human_ui` / `lap_client:<session_id>` / `rpc_client:<client_id>`）与权限模式前后变化写入事件流、操作账本与 UI 卡片（外部代批明确显示「由外部连接代批」而非显示成人点的）；`allow_turn`/`remember` 返回值显式列出放权覆盖的命令范围。宿主设置中提供「仅人和 AT 可审批」开关（对应 `HOST_ONLY`），需要更严的人机分工时由使用者自己开启。
- **为什么最合理**：完全契合「Grant 是礼、不提前做死对抗防御」的立场，同时用「账本与界面如实标明谁做的」守住了「实往上达」的诚实底线——开放但不撒谎。

### 4.5 `current_id_` 侧门消除颗粒度（对应笔记 §5 问题 4 留白 → 已定）
- **决定**：采用**编译期接口门面隔离**（`SessionExecutionStore` 纯显式 `sid` 接口供 RPC 执行、后台回调、`StorageActor` 使用；`SessionViewStore` 视图接口供 UI 使用；底层共享同一 `SessionStore` 与 `store_lock`，不改表结构）。
- **为什么最合理**：纯靠代码纪律约束在多人/多代 Agent 接力维护时迟早会被顺手调用隐式接口打破；把窄接口做成编译期类型边界，让错误在编译期直接报错，是一次投入、永久生效的「地天泰窄门」。

### 4.6 是否做中期 `TimeSource` 时钟注入大工程（TM-step2） → 已升级为「长期禁止半虚拟时钟」（2027-01-02 作者批准修订并由 R2 落地）
- **原决定（历史记录）**：本阶段不做，未来若仍无法复现再评审立项。
- **修订后当前生效决定**：**永久不做 `TimeSource` 换心工程，且长期禁止给真实 I/O 与安全 TTL 注入半虚拟时钟**；同时以「一禁、两做」落地诚实的确定性路线（R2 已完成）：
  1. **一禁（红线）**：禁止把 socket/HTTP 连接与流空闲超时、`shell` 子进程超时、租约安全 TTL、`sd_event` 主循环定时器源改接 `World` 逻辑时间或虚拟时钟；禁止引入「I/O 等待空闲自动快进时钟」机制（Tokio `paused` clock 在等真实 socket 进入 idle 时 auto-advance，导致虚拟 timer 抢在真实 loopback 回包前触发——见 [复盘论证与外部实证链接](DEFERRED-ROADMAP-REVIEW.md)中的 moq/Tokio 实证记录）。关闭「未来评审给 core 注入 TimeSource」的口子。
  2. **两做之一（纯内存显式 `now` 参数）**：零 socket/零子进程的纯内存逻辑以显式 `now` 参数注入时间点做确定性单测（已落地 `SessionInbox::try_push(..., now)` 幂等 TTL 零 sleep 测试；`model_retry_delay_ms` 本就为显式参数纯函数），不碰系统时钟。
  3. **两做之二（真实墙钟毫秒参数面 + 故障注入 + 复现包快照）**：4 个超时参数 `model_first_byte_timeout_ms`、`model_stream_idle_timeout_ms`、`model_retry_backoff_ms`、`model_retry_max_backoff_ms` 支持会话级覆盖（存 `app_settings` KV `<key>:<sid>` 优先、全局 `<key>` 次之，schema 保持 5），RPC `settings.set` 可热改且响应返回生效值，槽位每回合前唯一刷新点 `SessionRuntime::refresh_timeout_overrides_now()` 同步刷新 `SessionRuntime::settings_` 与 `Agent.settings_`；`testkit` 假模型标准支持 `first_byte_delay_ms`、`drop_after_chunks`（TCP RST 且无 finish/usage）与 429 `Retry-After`；复现包 `meta.json` 记录 `session_timeouts` 与 `timeout_clock_mode="real_wall_clock_ms"`，`replay_repro` 自动注入并支持 `timeout_scale` 与 `set_timeout_settings` 步骤。让超时在真实墙钟下几十~几百毫秒真跑真触发。
- **为什么最合理**：外部 Tokio/moq 实证「虚拟定时器 + 真实 socket」机制上必然赛跑；内部租约 TTL 本就用真实 `steady_clock`（`pause` 绝不能冻结租约安全超时导致死租约永不释放）。把时间输入变成显式参数与显式超时配置，比假装冻结外部世界更诚实、更接近生产、更容易稳定复现。

### 4.7 附带闭环：租约 fencing 强校验规则 → 已定
- **决定**：在 L2 落地「**出示租约凭证即严格校验**」硬规则：写请求的 params 中**只要出现了** `lease_token`/`token` 或 `lease_epoch` 中任意一个键，就**必须同时提供两者**，且 `lease_token` 等于当前有效租约的 token、`lease_epoch` 等于当前有效 `lease_epoch_`；少带一个、值不符、或当前已无有效租约（如 TTL 已过期清空）却出示旧凭证的，**一律回 `-32003`（`data.reason="stale_lease"`，附最新 `current_seq` 提示重新 `lease_acquire`）**。**完全不带这两个键**的请求走原有默认规则（当前有有效租约持有者时非持有者拒 `-32003`；当前无有效租约持有者时自由写）。
- **为什么最合理**：源码核实当前 `lease_allows` 在租约 TTL 过期清空后会对「不带 token 的迟到写」直接放行（`world.cpp:686-692`），这正是「超时≠对方已死」的漏洞；而「不带凭证的普通客户端永远零摩擦，带了凭证就必须是真的、没过期的」既不伤害单客户端简单用法，又堵死了旧凭证被当成通行证重用的路径。


## 5. 全路线图统一验证与完成定义（Definition of Done）

任何一批标 `✅ 已完成` 必须同时满足：
1. **增量纪律验证**：只增量构建受影响 target 与对应测试 target，跑 `ctest -R` 定点全过（Skipped 如实报告）；涉及公共 ABI/协议的批额外跑全部 ABI 快照/`core.llm_api_index` 检查；Wayland 测试一律独立虚拟 KWin + 独立临时 `JING_STATE_DIR`（绝不触碰用户桌面 KWin 与正式状态库）。
2. **运行时不变量未破**：`tool_calls` 配对、事务原子性、崩溃恢复、`usage` 台账对账保持 0 误差；schema 若变按零兼容递增删库重建、不留迁移代码。
3. **LAP 实测冒烟**：用 F2 之后重构的 `scripts/lap` 在独立临时 state 下跑真实应用场景（多会话批做并行与交叉审批测试；按需少量串行真实 DeepSeek 验证）。
4. **文档同步**：同步更新 `AGENCY-PROTOCOL.md`、`JING.md`、`AGENTS.md` 中被本批改变的事实描述；`check_docs_links.py` `missing=0` 与 `git diff --check` 通过。
5. **哲学闭环自检**：回答一次「维护/使用这个改动的 Agent 现在还会在哪里猜、在哪里多跑一次、在哪里读第二份真源」——还有具体坐标就继续修或列入下一批，**不为了贴哲学标签而宣布完成**。
