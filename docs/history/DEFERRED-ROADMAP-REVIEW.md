# 路线图「保留与演进决策项」复盘与实施建议（供作者拍板）

> **实施状态更新（2027-01-02）**：经作者批准，本文建议 1（1a/1b/1c 显式归属三件套）与建议 2（非 git 写乐观末检）已在 **R1** 批次落地（协议升 `libliui-jing-rpc/2`，commit `53a8b03`）；建议 4（TM-step2「一禁两做」替代路线）已在 **R2** 批次落地（`AI-FIRST-ALIGNMENT.md` §4.6 已同步修订为长期红线）；建议 3 的 M5 薄 `git worktree` 可选原语（默认 `shared` 不强制、只交付状态/patch 不做自动合并、安全回收）已在 **M5** 批次落地（`jing.m5_worktree` 全过）；仅自动合并与环境编排策略明确留给上层应用而非框架职责。下文保留为决策论证与调研来源存档。
>
> **性质说明**：本文应作者要求，结合项目根本哲学（AI First、地天泰、转换层、Grant 是礼）与同类项目公开踩坑经验，
> 重新审视 `AI-FIRST-ALIGNMENT.md` 与 `AGENTS.md` 中标记为「按需保留 / 本阶段不做 / 尚未全面实施」的事项。
> **本文只提供分析与建议，不擅自改动 `AI-FIRST-ALIGNMENT.md` §4 已拍板决策正文**；作者审阅拍板后，再按仓库纪律修订 §4、对应批次与 `AGENTS.md`。
> 文中所有代码位置均已读源码核实（基线 commit `d6fb383`）；工作量与影响面估算为**预估（未实测）**，落地时以增量实测为准。

---

## 1. 哲学标尺（回到作者原话，而非二手转述）

以下五条直接作为判断「该不该保留、该先做哪块」的尺子（引文出自本地开放探讨笔记 `/home/wrz/notes/景-哲学与实现-地天泰-开放探讨记录.md`，正式口径以 `docs/PRINCIPLES.md` 与 `AGENTS.md` 为准）：

1. **AI First，围绕 LLM 怎么用、怎么维护**（§7.1 原话：「它首先并不是人需求开发，而是要围绕 LLM 怎么用 怎么维护 包括项目代码 包括景 是 AI First」）：
   今天景的典型运行形态已经是**人开 GUI + 多个外部 Agent/RPC 客户端 + 多个内部并行会话槽位同时连接同一个实例**。判断标准不是「单人会话顺不顺」，而是多主体并发时 Agent 还要不要猜全局状态。
2. **Agent 自己要用得顺手，不给它留隐式全局猜测**（§8.1：「Agent 自己要用得顺手……不要浪费算力」「架构遇到较大的问题……直接用最合适的方式重构，而不是去打兼容补丁」）与**地天泰判据①/③/④**：
   - 判据①：意往下达用显式参数（显式 `session_id`），执行路径不回读全局可变 `current_id_` 猜归属；
   - 判据③：交接只走唯一串行窄门；
   - 判据④：能划所有权就不合租加锁。
3. **实往上达，诚实不制造错觉**（`AGENTS.md` §1）：能推进多少就报多少、不能冻结的外部世界就明说不能冻结；「时间停了但外部没停」是制造假因果，不是复现环境。
4. **转换层像 Qt/GTK，不规定上层怎么用**（§10.1 原话：「我们做的其实就是转换层。本身做的功能就是让Agent觉得够直接……至于别人怎么去用？……那是QTGTK有各种各用法的人都有」）：
   框架提供**可选机制与显式参数**（隔离模式、视图目标、超时参数），而不是替上层把某种策略定死为唯一模式（不强制所有会话进 worktree，也不禁止显式共享视图）。
5. **Grant 是礼、实验期不提前造死工程边界、把不可知交给时间验证**（§11.1：「这个应该交给时间验证 而不是我们先去搞工程上的边界」）：
   不提前发明 CRDT 对话合并、自动三路冲突合并器、微虚拟机隔离平台；但**已经拍板的地天泰显式参数原则，应当收口干净，不该借「不造重边界」之名把基本归属欠账无限期搁置**。

---

## 2. 核心诊断：当前的「保留筐」混装了三类性质完全不同的工作

代码与路线图核对后发现，挂在「保留 / 尚未全面实施」名下的其实有 **4 件事**（比常被提起的 M5 + TM-step2 两件多两件）：

1. **会话级 `workspace_root` 归属**：执行槽位已按 `session_id` 固定（M4），但工作目录仍读全局 `app_setting("workspace_root")`。
2. **显式源会话 fork / export**：写在 M5 要点与 M5 评估记录第 4 条里，随 M5 一起「按需保留」了。
3. **多客户端每客户端独立视图会话**：写在 `AGENTS.md` §1「尚未全面实施」里。
4. **M5 `git worktree` 物理隔离主体** 与 **TM-step2 时钟注入大工程**。

**前 3 件属于「地天泰判据①（显式参数）与 M1/M4 窄门」的直接欠账**，它们被误装进了「重物理隔离 / 全系统虚拟化」的保留筐里，导致两个后果：
- 小欠账被一起拖着，多客户端并发时继续踩共享 `current_id_`；
- M5 worktree 和 TM-step2 这两个真正重、容易做错方向的大工程，其风险判断反而被小欠账的紧迫性干扰。

**建议的总原则：先把归属与窄门欠账拆出来收干净（全是小切口、零或极小兼容成本），再把时间处理换成诚实的参数化路线，最后让 worktree 主体继续按需等待真正的物理并行写需求。**

---

## 3. 逐项实证、建议做法与验收指标

### 建议 1（第一优先级，建议立即排期）：拆出「显式归属三件套」，收口 M1/M4 窄门

这三项**不依赖任何外部使用频率触发**，本身就是已拍板的地天泰原则在多主体下的直接要求。

#### 1a. 会话级 `workspace_root` 显式归属

- **代码实证**：`resolve_workspace_root`（`examples/jing/app_ui_common.cpp:2373-2383`）只查进程环境变量 `JING_WORKSPACE` 和全局 KV `store.app_setting("workspace_root")`；`apply_workspace_root`（`main.cpp:405` 等）把同一个全局根应用到 settings。
  也就是说，M4 已经做到 **8 个会话槽位真并行执行**，但这 8 个 Agent 默认的 shell cwd 与相对文件路径解析仍**共用同一个全局目录**——执行体分开了，干活的地方还没分开。
- **哲学判断**：违背地天泰判据①（执行上下文的工作目录回读全局可变设置猜归属）。这也是未来任何 worktree 隔离绑定的前提——没有 per-session root，worktree 都不知道绑给哪个会话。
- **建议做法**：复用现有 KV 表 `app_settings` 的 `<key>:<sid>` 惯例（现成先例：`session_timers:<sid>`，`main.cpp:1085-1090`），新增键 `workspace_root:<sid>`：
  - `resolve_workspace_root(store, sid)` 显式传 `session_id`：优先读 `workspace_root:<sid>`，缺省回退全局 `workspace_root`，再回退默认目录；`JING_WORKSPACE` 仅作进程启动默认，不作运行时切会话覆盖依据；
  - 会话创建 / RPC `settings.set` / `session.open` 可显式携带 `workspace_root` 写入该会话自己的键；工具执行与 shell cwd 按槽位固定 `session_id` 解析，不回读全局。
- **影响面预估**：`session_schema_version` 保持 **5**（`app_settings` 本就是 KV 表）、零 C ABI 变更、协议仍为 `libliui-jing-rpc/1`（新增可选参数）。

#### 1b. 显式源会话 fork（`fork_session_at(sid, entry_seq)`），从 M5 拆出

- **代码实证**：
  - `SessionStore::fork_from_entry`（`session_store.cpp:2436-2444`）没有 `source_session_id` 参数，内部硬编码 `const std::string source_id = current_id_;`（`fork_current` 同理）；
  - RPC `session.fork` / `session.fork_from`（`main.cpp:2476-2538`）不接受源 `session_id`；运行中检查 `rt_manager->is_running(view_sid_now)` 查的是**当前共享视图会话**而非真正想 fork 的源；fork 成功后调用 `store.switch_to(...)`（`main.cpp:2527`）把进程内共享视图切走；
  - LAP `command` `session.fork` / `session.fork_from`（`app_world_projection.cpp:626-656`）同样只认 `entry_seq`、走 `fork_conversation()` 并改 `current_id_`。
  - 后果：客户端 A 想分叉自己的工作，若客户端 B（或人 GUI）刚把 `current_id_` 切到 C，A 会**分叉错会话并劫持所有人的视图**。这不是物理隔离问题，是 M1 剥离 `current_id_` 的漏网之鱼。
- **建议做法（零兼容直接重构）**：
  - `SessionStore` 新增显式接口 `fork_session_at(std::string_view source_sid, std::optional<std::uint64_t> entry_seq, ForkOptions opts)`，显式读该源 `sid` 的 `user_checkpoint(entry_seq)` / `session_messages`，`parent_id` 写真实 `source_sid`，**内部不修改 `current_id_`**；
  - RPC `session.fork` / `session.fork_from`：支持显式 `source_session_id`；同时把「新会话是否切到当前视图」拆成显式参数（如 `open`，默认对非宿主来源不劫持共享视图）；运行中检查改为检查**真实源 `source_sid`**（或明确允许按已落盘的 `user_checkpoint` 边界随时分叉，因为 checkpoint 本来就是原子快照，比「整会话不许忙」更合理且更顺 LLM 使用）；
  - LAP `session.fork` / `session.fork_from`：`args` 支持显式 `session_id`（源）与 `open`（默认 `false` 只返回新 `id`，人点 GUI 按钮的分支 UI 传 `open:true`）。
- **影响面预估**：schema 保持 **5**（`sessions.parent_id` 列已存在）；`libliui_agency` C 头不改，SOVERSION 保持 **3**；`libliui-jing-rpc/1` 新增可选参数无需升主版本（见 1c 的版本策略）。

#### 1c. 客户端视图归属窄门：每连接独立 `viewing_sid`（替代笼统的「独立视图会话」大筐）

- **代码实证**：
  - 执行层 M4 已固定槽位，但视图层仍是单进程全局 `store.current_id_`（`AGENTS.md` §1 也如实承认这一点）；RPC `session.open` 调 `store.switch_to`（`main.cpp:2527`）改全局值——外部 Agent 调一次 `session.open` 就会把**人 GUI 正在看的屏幕切走**；
  - RPC `session.entries`（`main.cpp:2128-2155`）虽然支持显式 `session_id`，但对省略 `session_id` 的请求写成了在后台线程 lambda 内计算 `const std::string target = wanted.empty() ? store.current_id() : wanted;`（`main.cpp:2145`）——**在后台线程执行时刻才去读全局可变 `current_id_`**。这不仅存在「A 先 `open` 再 `entries`、中间 B 插入 `open` 导致 A 读错」的跨客户端 TOCTOU 竞态，而且直接违背仓库 `AGENTS.md` §6.1「跨线程 lambda 里不要读可变的全局/current 状态，要捕获固定目标」的自定铁律；
  - **正面先例**：LAP `session.read`（`app_world_projection.cpp:788-793`）**强制要求显式 `session_id`**，不传直接返回 `INVALID_ARGUMENT`，绝不猜全局视图——证明这套原语在仓内已经成立。
- **建议做法（Qt/GTK 式：给机制，不替上层定策略）**：
  - 每个 RPC socket 连接 / LAP Session 在服务端持有自己的 `viewing_sid`（连接建立时初始化为当时的默认会话一次）；`session.open` 默认只改**本连接**的 `viewing_sid`，**不改 `store.current_id_`**；
  - `store.current_id_` 收缩为单一职责：**GUI 宿主当前显示视图**。外部连接若想让人屏幕跳转，必须显式传 `target: "host_ui"`（默认 `target: "self"`）——想切自己还是切人的屏幕，显式说清，这就是转换层「够直接」；
  - 所有读接口（`session.entries` 等）在进入后台线程**之前**于主线程计算并捕获固定 `target_sid`（显式 `session_id` 永远最优先；省略时用本连接 `viewing_sid`），后台 lambda 只捕获 `target_sid` 常量；
  - 协议兼容策略：`libliui-jing-rpc/1` 加可选字段可保持版本串不变，但「省略 `session_id` 时的语义从读全局 `current_id_` 变为读本连接 `viewing_sid`」属于默认行为修正——按项目「零兼容、诚实优先」原则，建议**顺手升 `libliui-jing-rpc/2` 并在 `hello` 强校验**，把所有自研客户端与测试一次性改干净，不留「以为切了全局其实只切了自己」的认知包袱；若作者更看重外部旧脚本免改，也可保持 `/1` 并在契约文档显著标注行为变更点，二者请作者拍板。
- **验收硬指标（三条合并为一个测试目标建议）**：
  1. N 个 RPC 客户端并发各自 `session.open(sid_i)` 后**不带 `session_id`** 调 `session.entries` 交叉 500 次，读回 100% 属于本客户端 `sid_i`（0 串读）；
  2. 全程 GUI `current_id_` 不被 RPC/LAP 的 `open`/`fork`（默认参数）改变；显式 `target="host_ui"` 才改变；
  3. 客户端 A 指定 `source_session_id=X` 执行 fork 时，B 连续切视图 100 次，新会话 `parent_id` 恒等于 `X`、消息前缀与指定 checkpoint 一致。

---

### 建议 2（第一优先级顺带做）：把「非 git 文件写末检」也从 M5 拆出来

- **现状**：M5 要点写了「非 git 文件写保留 `mtime/hash` 末检」，但它跟 worktree 毫无绑定关系。
- **为什么值得独立先做**：
  - 地天泰判据④「能划所有权就不合租加锁」在非 git 场景下的最低成本实现就是**乐观并发控制（读时记 hash/mtime、写时比对）**，不需要建目录、不需要 git 仓库、不需要加跨会话大锁；
  - 并行会话改同一个配置/脚本/文本文件时，现在会静默后写覆盖先写（lost update）；加末检后第二个写者收到明确错误，模型自然会重读再改——**LLM 完全有能力处理这种冲突，不需要框架替它合并文件**。
- **做法**：文件写入工具参数增加可选 `expected_hash`（或 `expected_mtime_ms`）；若提供且与当前磁盘内容 SHA/hash 不符，拒绝写入并返回结构化错误 `{code: "file_changed_since_read", current_hash, current_mtime_ms}`（先读工具响应里如实返回 hash，方便下一次写回传）。
- **影响面预估**：纯工具参数增量，零 schema、零 ABI、零协议变更。

---

### 建议 3：M5 `git worktree` 主体——维持「按需保留、默认不开启」，但补齐前置条件与最小契约

**结论：原「按需保留、不默认强加 worktree」的决策方向是对的，应当坚持**；只是应把上面 1a/1b/1c 和乐观末检从它身上解绑，并把触发条件与实施边界写清楚，免得真到触发那天又走弯路。

- **外部经验调研（同类项目并行 Agent 实践）**：
  - 来源：[几个 AI 一起写代码？先给它们分好房间（华为云开发者社区）](https://bbs.huaweicloud.com/blogs/533348)、[Codacy: Parallelization Strategy for AI Coding Agents](https://blog.codacy.com/does-your-engineering-team-have-a-parallelization-strategy-for-ai-coding-agents-2026)、[Paradev parallel coding agents guide](https://github.com/ParadevAI/Paradev)、[virastack parallel-agents](https://github.com/virastack/academy/blob/4e06ca19c061fe7ceb7fd1e93ae7e872f2a2098d/content/en/ai/parallel-agents.md)。
  - 一句话结论：**git worktree 只隔离了源码目录与分支，不隔离未跟踪依赖/构建目录（`node_modules`、`.venv`、`build/` 在新 worktree 里缺失，各装一遍慢且占盘，软链共享又会互相污染）；并行吞吐上去后，瓶颈会转移到「合并冲突与人工/主 Agent 验证注意力」。**
  - 对应本项目现象：景大量会话是聊天问答、查资料、跑 shell 检查、桌面操作，只有一部分是「改 git 代码」；如果默认把会话都扔进 worktree，非编码会话背上无谓成本，编码会话遇到依赖目录缺失照样跑不动测试。所以 worktree 必须**显式可选（`workspace_mode` 参数）**，不能默认开启。
- **必须向使用者说清的边界（防误认已完成）**：景已有的 **Landlock `ReadWritePaths` 沙箱只限制「能不能写某个路径」，不能阻止两个都有写权限的进程互相覆盖同一文件**。Grant/Landlock 是权限「礼」的边界，不是并行工作区隔离，二者不可替代。
- **建议收紧后的触发条件（满足任一即把 M5 主体改回「待实施」）**：
  1. 第 0 层前置已完成（至少 1a 会话级 `workspace_root` 与 1b 显式 fork 已落地）；且
  2. 真实出现「同一 git 仓库内 ≥2 个并行写会话需要各自保留未提交改动/独立分支，共享目录已发生实际互踩（如分支被切走、编译目录互相覆盖、半成品改动混入他人 diff）」的案例，或用户显式要求「分支式并行许愿交付」。
- **届时按此最小契约实施（防返工）**：
  1. 会话级显式 `workspace_mode: "shared" | "worktree"`（默认 `shared`，不改变现有默认契约）；worktree 模式创建时绑定到固定 `session_id` 和 base commit；
  2. **环境依赖策略显式**：`build/` 等编译目录默认每 worktree 独立（防并行编译互踩）；`node_modules`/包缓存等可选共享走显式白名单（如共享只读包缓存、软链 `node_modules` 需用户显式开），不静默软链编译输出目录；
  3. **如实返回交付物四件套**：`{worktree_path, branch, base_commit, patch_path}`，`patch` 落盘到该会话 artifact/文件路径；`merged_context` 注入「对方分支改了哪些文件、diff 摘要、git 冲突文件清单」，**由模型负责解冲突**，框架不做 CRDT 对话合并、不做自动代码三路合并器（兑现「许愿即编程」，也符合 Qt/GTK 机制边界）；
  4. **生命周期与清理窄门**：worktree 目录名与注册记录绑定 `session_id`，回收/删除会话前必须检查 `git status --porcelain` 与未推送 commit，存在未保存工作时拒绝静默删除，提供显式 `force_cleanup` 参数并留痕。

---

### 建议 4：TM-step2——建议从「本阶段不做」升格为「长期禁止半虚拟时钟」，用两条窄路替代

这是对原 §4.6 决策**最强烈建议调整表述**的一项：原决策的理由方向完全正确，但「本阶段不做、未来出现 bug 再评审立项」留了含糊的口子；结合外部铁证，建议把其中危险的一半**永久禁掉写进 AGENTS.md 红线**，把有价值的一半**拆成两个小而确定的工程**落地。

- **外部硬实证（读原文核实）**：
  1. **Tokio `paused` 时钟 + 真实 socket 的结构性竞态**：
     - 来源 1：[moq 项目复盘任务书 `auth-outage-clock.md`](https://github.com/moq-dev/moq/blob/3b0a768d240f8717f1a721a3abe24b381575851b/quest/m1/auth-outage-clock.md)（关联 PR [#4244](https://github.com/moq-dev/moq/pull/4244)、[#4291](https://github.com/moq-dev/moq/pull/4291)）——原话结论：*"a paused clock auto-advances while the runtime waits on a real socket, so a virtual timer fired before macOS delivered loopback"*，测试因此被迫放弃虚拟时钟退回真实时钟；任务书明确总结规则：**"The race is real sockets under virtual time"**，正确解法只有两种——① 把测试换成**进程内内存模拟传输 seam**（in-memory session pair / embedded auth），② 必须过真实 socket 的测试**留在真实时钟**；并列出 `moq-shaper`、`moq-archive` 等多个模块都踩过同一个坑。
     - 来源 2：[Yututui PR #132](https://github.com/Ochichan/Yututui/pull/132)——同样指出 Tokio 在 runtime 空闲时会 auto-advance 到最近 timer，而**等待真实 socket 恰恰是 runtime 进入 idle 的时刻**，导致 2s 虚拟超时在代理真实响应前就跑完了。
     - 一句话结论：**「虚拟定时器 + 真实 socket」不是实现不够努力，而是机制上必然竞争**；只要 I/O 走真实内核网络，等 socket 时虚拟时钟一旦推进（或快进），虚拟 deadline 就会和真实 loopback 投递赛跑，制造生产环境里根本不存在的假超时 flake。
     - 对应本项目现象：景的模型请求走 libcurl reactor 线程与真实 TCP，shell 工具走真实子进程，如果给 `Agent` 退避/超时或 `sd_event` 注入半虚拟时钟，就会重演 moq/Tokio 的假超时竞态。
  2. **FoundationDB DST 为什么能成，景为什么不能照搬**：
     - 来源：[FoundationDB DST 技术说明参考](https://github.com/Lucent-Financial-Group/Zeta/blob/refs/heads/heartbeat/otto/docs/FOUNDATIONDB-DST.md) 与 DST 共识（Will Wilson, Strange Loop 2014）——DST 的确定性来自**把 disk I/O、network、timers、locks、random 全部放进同一个离散事件模拟器的抽象事件层里闭环运行**（全系统只有一个模拟宇宙，没有任何外部内核 socket/真实子进程旁路）。
     - 一句话结论：**虚拟时钟成立的前提是全闭环模拟，而不是给生产代码里的某几个时钟换个接口。** 景是真实多线程（curl reactor、timer_pump）+ 多进程（shell 子进程、unixd）+ 内核 TCP + Wayland/systemd 环境，永远不可能靠一个 `TimeSource` 接口把整个宇宙闭环——这从根本上证明了半虚拟时钟这条路对景不可行。
  3. **本项目内部已有正确的时间分层证据**：
     - `src/core/detail/agency/world.cpp` 中，**租约 TTL / 租约过期判定全部用 `std::chrono::steady_clock`（真实墙钟，见 696、706、723 等行）**，而 `World::time_ms_` 只作逻辑事件时间标注与 `advance`/`step` 推进（`world.cpp:1257-1267`）；
     - 这个分层是对的：`time.control pause` 冻结逻辑事件时间时，租约安全 TTL 仍在真实世界里倒计时释放——这正守住了 Grant「凡等待必有超时/TTL/泄压口」的底线。**若把安全 TTL 接入可暂停的逻辑钟，`pause` 会让死客户端租约永不超时，人为制造系统死锁。**

- **建议把 TM-step2 拆成「一禁、两做」**：
  - **一禁（写进 `AGENTS.md` 长期架构红线）**：
    禁止将 `libcurl` 连接/流空闲超时、socket 收发超时、`shell` 子进程超时、租约安全 TTL、`sd_event` 主循环定时器源改接 `World` 逻辑时间或虚拟时钟；禁止引入「I/O 等待空闲时自动快进时钟」机制（Tokio 陷阱）。废除「未来评审是否给 core 注入 TimeSource」的模糊口子，避免未来某代维护 Agent 又去碰这颗雷。
  - **两做之一：纯内存逻辑显式传时间参数（参数化纯函数，不换系统时钟）**：
    - 只针对**零 socket、零子进程、单线程/纯内存**的计算函数，把 `now` 作为普通函数参数传入（默认值为 `steady_clock::now()`，生产调用方不传参行为完全不变，测试显式传时间点）。
    - 现成例子：`SessionInbox`（`examples/jing/session_inbox.hpp:144,269`）幂等 TTL 目前在函数内部硬编码 `std::chrono::steady_clock::now()`，单测要测 TTL 过期只能改短 TTL 真等；给 `try_push` 增加可选 `now` 参数后，TTL 过期与并发幂等测试**零 sleep、100% 确定**。同理适用于 `delta_coalescer` 窗口合批判定与退避延迟纯函数计算。
    - 影响面预估：纯内部 C++ 签名带默认参数，零 C ABI、零协议、零 schema 变更，每个组件几十行以内。
  - **两做之二：时间敏感参数的会话级显式配置面 + 复现包参数快照 + 标准故障注入（替代「冻结时钟复现超时」的正主）**：
    - 现状基础其实很好：`model_stream_idle_timeout_ms`（`agent.hpp:353`，测试里已直接设 400~500ms 真跑超时分支）、`shell` 的 `observe_ms`（`agent.cpp:5063` 起支持调用参数覆盖）已经可用；但 `JING_MODEL_FIRST_BYTE_TIMEOUT_MS` 等只能在启动时读 env（`main.cpp:3164` 起），复现/回放要改它必须重启进程改环境变量——对 Agent 来说就是「多猜一步、多跑一次」。
    - 建议做法：
      1. **会话级超时/退避参数显式面**：把 `model_first_byte_timeout_ms`、`model_stream_idle_timeout_ms`、`model_retry_max_backoff_ms` 等统一支持存进 `app_settings` KV 的 `<key>:<sid>` 键（schema **保持 5**，沿用 `session_timers:<sid>` 先例），RPC `settings.set` 显式带 `session_id` 即可热改该会话槽位的超时参数，不必重启进程；
      2. **F3 复现包记录并回放超时 settings 快照**：复现包 `manifest.json` 里记录录制时的超时/退避参数快照与墙钟超时间隔，回放时用同一假模型脚本注入相同参数，让超时在毫秒级真实墙钟下**真实发生**（可以叠加显式 `timeout_scale` 参数加速，不靠冻结时钟）；
      3. **假模型故障注入原语标准化**：把 `testkit` 已踩坑总结的断流规则沉淀为声明式参数（`first_byte_delay_ms`、`chunk_interval_ms`、`drop_after_chunks` + TCP RST `SO_LINGER`、`status_code` + `Retry-After`），让超时/退避/重试测试以真实 TCP + 真实内核 socket 超时在几十毫秒内稳定复现。

---

## 4. 建议的总优先级顺序与成本预估汇总

排序原则：**已拍板哲学的显式归属欠账 > 通用原子冲突保护原语 > 诚实的毫秒超时参数面 > 重物理工作区隔离 > 已证明不可行的半虚拟系统时钟（直接划红线）**。

| 顺序 | 建议事项 | 拆自哪里 | 预估规模 | 预估 ABI / 协议 / Schema 影响 | 建议时机 |
|---|---|---|---|---|---|
| 1 | 1c 每连接 `viewing_sid` + 主线程捕获 `target_sid`（消灭 `open`→`read` TOCTOU 与后台 lambda 读全局） | `AGENTS.md`「独立视图会话」 | S~M | 0 C ABI；`libliui-jing-rpc/1` 可选参数或升 `/2`（请作者定）；schema=5 | **立即做**（多 Agent 与人共用实例的主场景安全） |
| 2 | 1b 显式源 fork `fork_session_at(sid, seq)` + 不默认劫持视图 | M5 要点/评估第 4 条 | S | 0 C ABI（SOVERSION 保持 3）；schema=5 | **立即做** |
| 3 | 1a 会话级 `workspace_root`（`app_settings` 的 `workspace_root:<sid>`） | M5 隐含前置 | S | 0 ABI；schema=5（纯 KV 键） | **立即做**（M5 前提，也直接减少多会话 cwd 互踩） |
| 4 | 非 git 写乐观末检 `expected_hash` / `expected_mtime_ms` | M5 要点「非 git 末检」 | S | 0 ABI / 0 协议版本 / schema=5 | **立即顺带做** |
| 5 | TM-step2 红线化 + 纯内存 `now` 参数化 + 会话级超时 settings + 复现包超时快照与假模型故障原语 | TM-step2 / §4.6 | S~M | 0 公共 C ABI；schema=5（走 `app_settings` KV）；复现包 manifest 增字段 | **近期做**（替代原 TM-step2 立项评估） |
| 6 | M5 `git worktree` 主体（`workspace_mode` 可选 + 四件套交付 + `merged_context` 冲突注入 + 安全回收） | M5 剩余主体 | M~L | 应用层接口；若需存 worktree 路径可用 `app_settings` KV 避免改表，确需新列才升 schema | **继续按需保留**，满足第 3 节收紧触发条件再启动 |

> 注：上表「0 ABI / schema=5」均为基于当前代码结构的**预估**；实施时若实际触碰任何 `.h` C 结构体布局或既有 RPC 必填参数语义，须严格按 `AGENTS.md` §4 铁律升对应库 `SOVERSION` 或协议版本串，并同步 ABI/索引快照与契约文档。

---

## 5. 一句话总结

- **被捆在保留筐里的归属欠账（fork、工作目录、客户端视图）应当立即拆出来做**——它们不是新功能，而是 M1/M4 已经拍板的地天泰在多主体实例里的收尾，全都能做到不动表结构、不动公共 C ABI。
- **M5 `worktree` 主体继续按需、默认不开启是对的**，未来真做时按「显式可选、交付 patch/diff 让模型解冲突、不造自动合并器」的转换层方式做。
- **TM-step2 不应再做「本阶段/未来给 core 换时钟」的保留**：外部 Tokio/moq 实证与内部租约墙钟分层都证明「半虚拟时钟」机制上不可行；把危险的一半永久划红线，把有用的一半变成「纯内存 `now` 参数 + 会话级毫秒超时 settings + 假模型故障注入脚本」，让超时测试在真实世界里几十毫秒真跑真过。
