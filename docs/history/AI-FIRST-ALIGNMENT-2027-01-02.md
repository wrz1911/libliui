> **归档说明（2027-01-02）**：本文是路线图全部批次（F1~P3-T 及追加的 R1、R2、M5）完成后的原《AI First 对齐改进工作》全文快照（含 §0~§2 差距盘点、分批施工图与各批实测记录）。
> 归档后正文保留历史原貌（内部相对链接已按新位置重算）；当前生效的 §3 总表、§4 决策与 §5 验收准则见原位 [`AI-FIRST-ALIGNMENT.md`](AI-FIRST-ROADMAP-FINAL.md)。

# AI First 与哲学落地改进工作（差距分析与下一步施工图）

> - 文档性质：**下一阶段（R1~R12 后端审计收官之后）的唯一改进工作总图**（状态：`canonical` 路线图，未开工项标 `⬜ 待实施`）。
> - 制定日期：2027-01-02。代码基线：commit `83fccdc`（文档大整理后）。
> - 制定依据：
>   1. 项目外开放探讨笔记（`/home/wrz/notes/景-哲学与实现-地天泰-开放探讨记录.md`，13 节）中作者的原话与已定调原则；
>   2. 已统一的现行原则与契约文档（[`PRINCIPLES.md`](../PRINCIPLES.md) §4/§9/§10、[`README.md`](../../README.md)、[`ABI-POLICY.md`](../ABI-POLICY.md)、[`AGENCY-PROTOCOL.md`](../AGENCY-PROTOCOL.md)）；
>   3. **对当前真实代码的四路专项只读审计**（多会话与侧门、转换层与能力门禁、Grant 接线与审批边界、虚拟时钟与测试/构建基建），全部差距均附 `文件:行号` 证据；
>   4. 作者 2027-01-02 明确拍板的优先次序：**「本项目自身就要先落实这个 Agent First 的原则，把一些对 Agent 不友好的先改进了。」**
> - 使用与维护规则：
>   - 按批次顺序逐批实施；每批做完跑增量定点验证后按纪律 commit & push，并把本文件对应行状态改为 `✅ 已完成`、填入 commit hash 与实测数字；
>   - 每批必须同步更新受影响模块的契约文档与 `AGENTS.md`（若改变了其中描述的现状事实）；**历史结论被新批次取代时直接改当前正文，不用「本条优先于下文」补丁句**；
>   - 全部批次完成后把本文件归档到 `docs/history/`，届时仍有效的原则留在 `PRINCIPLES.md` 与契约文档里。

---

## 0. 目标、「哲学和实际统一」的定义与不做护栏

### 0.1 什么叫「哲学和实际尽量统一」

不是给代码贴上「AI First」或「地天泰」的标签，而是**消除「文档/原则说一套、代码做另一套」的每一处断裂**：

| 哲学/原则（已写入总纲） | 它要求代码做到什么 | 本次审计发现的主要断裂（详见后文编号） |
|---|---|---|
| **AI First：LLM 怎么用 + LLM 怎么维护**（总纲 §9） | 维护本项目的 Agent 与使用本项目的 Agent 都不需要猜、不浪费算力、不被工具坑 | 官方 `scripts/lap` 客户端自己串台/丢错误详情；`lap run` 默认不带临时库；9 个景测试游离在 CTest 外；44 个测试各抄假模型；日志字段基本没接（AF 系列） |
| **转换层：让 Agent 觉得够直接，不绕有损翻译**（总纲 §9.2） | 动作直达状态机后当场可读结果；参数有 schema 预检；错误给出可执行的下一步指引 | `act` 只回 `{result,seq,time}` 无变更内容，契约还要求 Agent 再拉快照；`diff:true` 反而发完整节点+diff 两份；`-32001` 大杂烩；C ABI 错误被吞（CV 系列） |
| **地天泰：意图显式下达、实情如实上达、交接走唯一窄门、凡等待有泄压口**（总纲 §10.2） | 数据归属靠显式 `sid` 不靠全局 `current_id_`；跨会话交接按 id 分槽；锁/审批/挂起都有超时出口 | RPC 事件回调无视事件 `session_id` 写 `current_id_`；审批/提问进程级单槽且无超时；后台审批被秒拒；Grant 原语 pending 无 TTL（DT、GT 系列） |
| **多会话不打架：执行体各安其位，视图自由切换**（总纲 §10.3） | 切会话不搬动执行体、不抢占后台会话执行、UI 显示与后台账本各归其位 | GUI 用 detach/reattach 搬 `Agent`；RPC 单 worker + 全局 `running` 会话锁，切会话 `running` 时拒绝；RPC 协议 `prompt` 连 `session_id` 参数都没有（DT 系列） |
| **Grant 是「礼」：权利与义务讲清楚，边界公开，不提前做死防御**（总纲 §4/§4.1） | 三层原语可用且有泄压口；谁授的权、谁批的审批在世界里如实留痕（不假装是人批的） | 景未接 `AT_HELLO` 却静态给全 6 能力；外部 LAP/RPC 可无确认切 `full_access` 或代批别人审批且不留是谁批的；AT_HELLO 挂起无 TTL（GT 系列） |
| **Time 是「脉」：时间可暂停、步进、回放**（README/总纲） | `time.control` 文档承诺什么，代码就暂停/步进什么；回放能复现问题 | 契约写「暂停时所有计时器/动画/输入播放用虚拟时钟」，代码里真实定时器/HTTP/退避/shell 全用墙钟停不住；`replay` 只是只读结果快照重建（TM 系列） |
| **零兼容直接重构 + 删库是迭代脚手架**（总纲 §10.4） | 不为旧形式留双路径；同时死守住已提交数据的完整性与配对不变量 | 文档已统一且基本落地；剩余风险在多会话写入侧门导致的运行时错账，以及测试假安全感掩盖回归（ST、DT 系列） |

### 0.2 不做护栏（「不做什么」同样是落实哲学）

以下事项**明确不做**，后续任何批次不得以「顺便改进」为由越界：

1. **不把工程纪律前置成使用门槛**：不要求使用 libliui 的小白用户先写测试/契约；「动作留存为测试」只是顺手可叠加的选项（总纲 §9.2）。
2. **不替上层应用规定视觉风格、交互流程或产品体验**：不设计「标准授权弹窗长什么样」、不规定多会话面板必须长什么样（具体像素/卡片布局留给宿主应用层，框架只给正交原语与状态）。
3. **不给 Grant 套对抗 root 的安全围墙**：不把 Grant 写成防恶意对手的机密隔离机制；也不强制所有示例默认弹窗授权（开发期全开由开发者授权，运行期由使用者选择——先把选项与留痕做真）。
4. **不把 AT-SPI 当 Grant 漏洞去堵**：AT-SPI 走系统无障碍 D-Bus 总线、可见 `HOST_ONLY` 节点是 Linux 平台边界与设计使然（`src/agency/atspi.cpp` 与 `src/ui/detail/a11y/atspi_bridge.cpp` 已核实），只在文档写明这一边界，不额外加无意义拦截。
5. **不用 CRDT 或交错算法自动合并对话 `history_`**：分支汇合只走显式上下文注入（`merged_context` 参考消息追加尾部），数据库只保证 append-only 与 `tool_calls` 句法配对。
6. **不保留旧协议/旧 ABI 双栈、不写 SQL 迁移**：协议升级直接换版本串强校验，破坏性 C ABI 只升对应库 `SOVERSION`；但运行时 `tool_calls` 配对、事务原子性、崩溃恢复永远死守。

---

## 1. 差距总清单（按优先级排序，全部带代码证据）

### 1.1 第一梯队（P0 · 项目自身 Agent First）：先改对 Agent 最不友好的项目基建与工具

作者明确拍板：**项目自身先落实 Agent First，先把对 Agent 不友好的改进掉**。这一梯队的对象是**维护 libliui / 景的 Agent 每天直接打交道的东西**：契约的真假、测试是否真被跑到、自测与排障工具是否顺手、日志能否定位问题。

#### 差距 AF-01：`scripts/lap` 官方客户端自身违背协议纪律，Agent 用它必踩串台与丢信息坑
- **证据（已读码确认）**：
  - `LapClient.call` 单线程 `readline()` 后**不核对 `response["id"]` 也不跳过推送 notification**（`scripts/lap:66-104`）：一旦 `observe.subscribe` 后有 `observe.event` 到达，推送会被当成下一次 `call` 的响应（返回 `None` 或误报错），真实响应错位给后续请求；`session` 子命令无法消费订阅事件流。
  - `command_session` 遇到错误只打印 `code` 和 `str(error)`（重复拼出 `msg (code -32009)`），**丢弃 `error.data`**（`scripts/lap:50-56,893-905`）；`call` 等遇到 socket 超时/断连抛未捕获 Python traceback（`:1072-1086`）。
  - `session` JSONL 步骤只支持 `method/params` 和 `capture`（`:820-886`），**没有 `expect`/`assert` 断言、没有 `wait_for` 等待条件**（`:887-907`）。
  - `lap call` 每次新建 UDS 连接 + `hello` + 调用 + `close`（`:349-352,1072-1086`），不支持跨调用保持写租约或订阅游标；`session` 不支持 `--app` 拉起应用（`:1182-1192`）；无 `--include`/`--fields`/`--lease-token`/`--expected-seq` 便捷参数，全部要手写 JSON 字符串（`:319-330,1089-1104`）。
  - **`lap run` 自身不设 `JING_STATE_DIR` 也不起虚拟显示**：`launch_persistent_app` 直接 `subprocess.Popen(...)` 不传 `env`（`:562-579`）——只要 Agent 调用时忘了在外层 shell 设 `JING_STATE_DIR`，测试就会**直接读写用户正式状态库 `~/.local/state/libliui/jing`**；若桌面有 `WAYLAND_DISPLAY` 还直接开在用户桌面！
  - `capture` 只调一次 `render_snapshot`（仅 `"not ready"` 时重试）不等 `frame_generation` 增大（`:842-869`），动作后抓图常拿旧画面；BGRA→PNG 用纯 Python 逐像素循环慢（`:191-245`）。
  - `lap debug` 的 `ok = gdb_ok or lap_ok`（`:1066-1069`）——gdb 或 LAP **半边失败也返回 `rc=0`**（报喜不报忧）；`probe` 一次塞全量 `describe` + 无过滤 `snapshot`（`:999-1012`）。
- **对应哲学**：转换层「够直接」+ 实往上达（不丢错误详情、不谎报 rc=0）+ 工具自身先遵守自己定的规矩。

#### 差距 AF-02：测试假安全感——9 个景 Python 测试根本没进 CTest；GUI 测试要么全 SKIP 要么直连用户桌面
- **证据（已读码确认）**：
  - `tests/jing` 下 **9 个 `test_jing_*.py` 未注册进任何 CMakeLists、不在 CTest 里、无 CTest `TIMEOUT`**：`auth_401`、`contract`、`document_parsing`、`files_api`、`model_catalog`、`multimodal`、`observability`、`web_chat`、`web_tools`（如 `tests/jing/test_jing_contract.py`、`test_jing_observability.py:1-6`）。CTest 显示全绿时，这些核心契约测试**根本没被 CI 跑到**。
  - `tests/jing` 36 个 GUI Python 测试只检查 `os.environ.get("WAYLAND_DISPLAY")`（如 `tests/jing/test_jing_smoke.py:54-56`）：无则打印 `SKIP:` 退出 0（本地直接 `ctest` 全跳、CI 无 Wayland 也基本全跳，CI 实际只跑 Weston 3 项见 `.github/workflows/ci.yml:40` 与 `scripts/ci_headless_wayland.sh:51-86`）；**有就直接连当前桌面 socket**——在有显示的环境直接跑 `ctest` 会在用户真实桌面弹窗、读写会话状态！
  - `tests/integration/` 下 12 个 `.sh` 各自重复 `mktemp`+heredoc+`kwin_wayland --virtual` 模板（如 `tests/integration/drag_wayland.sh:19-52`，含固定 `sleep 2`），**未注册进 CTest 且 CI 不调用**。
  - `SKIP_REGULAR_EXPRESSION` 靠 17 个子目录 CMakeLists 手动调 helper（`CMakeLists.txt:3186-3197`），新目录漏调就丢；景 GUI 测试无 `virtual KWin` 包装（`tests/jing/CMakeLists.txt:3-12`）。
  - `jing` / `jing-release` preset **不开 `IMAGE`**（`CMakePresets.json:10-19,106-139`），景 `render.snapshot format=png` 默认不可用，`test_jing_agency.py:271-282` 只测了「不支持 PNG」负分支，正分支 PNG 编码链路日常增量测试覆盖不到。
  - `testPresets` 未配并行（`CMakePresets.json:411-416`），`scripts/ci.sh` 的 ctest 不带 `-j`（`scripts/ci.sh:8-15`），CI 矩阵无 `jing-release`。
- **对应哲学**：「约束的本质是维护 Agent 正确性、提供容易复现的环境」——测试门禁必须真测到、可复现、不给 Agent「绿了」的假象。

#### 差距 AF-03：测试 harness 碎片化——写一个新回归测试要先抄几百行脚手架并避开一堆坑
- **证据（已读码确认）**：
  - `tests/jing` 54 个 `.py` 中 **44 个各自实现 `BaseHTTPRequestHandler` + `HTTPServer`**、49 个各自设 `JING_ENDPOINT`（如 `test_jing_agency.py:61-72`、`test_jing_image_input.py:18`、`stress_backend_r12.py:260` 各自重复造 `Handler`/`ModelHandler`/`FakeModelServer`）；无共享 `util.py`/`conftest.py`/testkit。
  - 仅有 10 个文件借 `test_jing_agency.py` 的 `Agent`/`wait_for`（`test_jing_contract.py:24`），而这个被借用的 `Agent.call` 也**不查响应 `id`、不跳推送**（`tests/jing/test_jing_agency.py:39-51`），且子进程 `PIPE` 不并发读有堵管风险（`:372-378`）。
  - 各测试重复踩过的坑散落在文档里而没有在代码底座里封死：nonce 回声假阳性、假模型 `usage.prompt_tokens` 不随请求估算导致不触发压缩、BrokenPipe 未捕获刷屏、`ps` 探 shell 名不可靠等。
- **对应哲学**：「Agent 维护项目本身顺手好用」「把跨会话教训固化进代码结构，而不是要求每个 Agent 自觉不踩」。

#### 差距 AF-04：排障可观测性「管道有了、水没接上」——日志字段基本未绑定，问题现场无法打包重放
- **证据（已读码确认）**：
  - R12 做好了异步日志与 `ContextScope`（`src/core/detail/core/log.cpp:411-435`），但景非测试代码中 `*_mod` 日志调用**只有 11 处 / 3 个文件**（`model_runner.cpp` 7 处、`session_store.cpp:3095,3141` 2 处、`agent.cpp:8316,12628` 2 处），`ContextScope` **只接了 2 处**（`agent.cpp:11864`、`model_runner.cpp:269`）；另有 `fprintf(stderr)` 绕过字段（如 `agent.cpp:8118`）。
  - 已接的 scope 值也不准：turn scope 的 sid 读成员 `current_session_id()` 而非显式入参（`agent.cpp:4738-4741,11864`）；`req` 是本地自增 `mr-N` 不是上游 `request_id`（`model_runner.cpp:266-269`）；`stream_broken` 在 scope 外打导致 `req` 为空（`agent.cpp:12628`）；RPC `compact` 独立线程无 scope（`main.cpp:2129-2134`）；台账写失败 warn 无 scope 且文本不含 sid（`session_store.cpp:3095`）；core 主循环错误三字段全空（`src/core/application.cpp:352`）。`journal_query` 工具只读 journald，非 systemd/stderr 模式下看不到这些日志（`journal_query.cpp:379-397`）。
  - **无最小故障复现包机制**：World 事件日志只在内存（8 MiB/32768 条裁剪，`world.cpp:20-21`），只记 `node`/`command` 结果变化，**不记录 `act`/`input.inject` 的原始调用参数与顺序**（`invoke_action`/`inject_input` 不发动作事件，`world.cpp:758-764,902-913`）；协议与 `scripts/lap` 均无 trace 导出/回放文件（只有手写的 `lap session` 输入 JSONL）。
- **对应哲学**：「提供容易复现问题的环境」「实往上达（缺口与现场可核验）」。

#### 差距 AF-05：超大单文件与残留事实错误增加维护 Agent 阅读成本
- **证据（已读码确认）**：
  - 景核心实现集中在三个巨型翻译单元：`examples/jing/agent.cpp` **12,657 行**、`session_store.cpp` **8,098 行**、`main.cpp` **4,483 行**——Agent 定位一个状态或方法要在上万行中多次 grep/read，极易漏读尾部代码。M1~M4 重构时顺势把新拆出的 `SessionRuntime`、审批分槽、收件箱放进独立 TU，不再往这三个文件继续堆行数。
  - 文档层面经本次审计又发现几处事实性偏差（部分在本文提交前顺手修正，其余纳入 F1）：`AGENCY-PROTOCOL.md` 标题仍写 `v0`（线协议已是 `libliui-agency/0.2`）、第 740 行写「暂停所有计时器用虚拟时钟」失实；`AGENTS.md` 曾残留「CMake C++ Modules（CXX_SCAN）」条目而全仓 CMake 实际并未开启 Modules（grep `CXX_MODULES`/`SCAN_FOR_MODULES` 为 0），以及把 RPC 也笼统写成用 detach（实际 detach 仅在 GUI）。
- **对应哲学**：「不让 Agent 费脑子猜、不浪费算力读无关代码」「文档单真源无歧义」。

### 1.2 第二梯队（P1 · 转换层「够直接」核心原语）：让 Agent 用 LAP 一次往返办成事、错了立刻知道怎么办

#### 差距 CV-01：`act`/`command` 响应不带变更结果，且 `seq` 可能不变却无任何提示
- **证据**：`act` 成功回 `{"result": action_result, "seq":..., "time":...}`，`command` 同构（`protocol.cpp:567-572,635-640`），**无受影响节点的最新字段/diff，也无 `ok`**。`seq` 只在 `World::emit_event`（`world.cpp:714-717`）由非 `host_only` 的 `set_node` 等变化触发；若 handler 只改内部状态、等下一帧才投影，返回 `seq` 与动作前相同且**没有任何字段说明变更尚未同步**。契约 `AGENCY-PROTOCOL.md` `act` 段明确要求「Agent 应再用 `observe.snapshot`/`render.snapshot` 校验效果」——把一次动作拆成两次往返，中间还有被他人改写的时序缝隙（TOCTOU）。
- 同时**成功返回键名各自为政**：`input.inject` 回 `accepted`，`input.desktop` 只回 `{"accepted":true}`（连 `seq` 都没有，`protocol.cpp:607-610`），`subscribe` 回 `subscribed`，`close` 回 `closed`——Agent 得为每个方法单独记成功字段名。
- **对应哲学**：「让 Agent 觉得够直接」「实往上达」。

#### 差距 CV-02：快照不支持增量且静默忽略未知参数；`include` 过滤破坏结构
- **证据**：`observe.snapshot` **只解析 `params.include`**（`protocol.cpp:433-458`）：传入 `since_seq`/`diff`/`limit` 等 key **完全不报错、静默返回全量快照**——Agent 以为自己写了增量读取，实际每次拉全量。
- `include` 只支持 `fields`/`node_ids`/`prefixes`/`commands:false`（`protocol.cpp:42-103`）：在全量快照拷贝上后过滤，`fields` 不含 `children`/`parent` 时父子结构丢失，`node_ids` 不自动补祖先；不支持按 `role` 过滤。

#### 差距 CV-03：订阅不能按节点过滤，且 `diff:true` 反而发更多字节
- **证据**：`observe.subscribe` 只解析 `diff`/`include`/`after_seq`（`protocol.cpp:463-473`），`peek_notifications` 遍历所有事件（`protocol.cpp:885-948`），**`include.node_ids`/`prefixes` 在推送路径完全没使用**（`:929-933`）。
- `diff:true` 时对 `node.changed` **同时发送完整 `changes.node` 全量 JSON 和额外的 `diff` 对象**（`:929-936`）——开启 diff 不仅没省流量反而**数据翻倍**；且 `diff` 只装新值、无 `id` 键（`build_diff_object` 在 `:116-139`）。非 `node.changed` 事件也全量推。
- 时钟变化（`time.control` `pause`/`resume`/`step`/`set_rate`）**不推 `seq`、不发事件**（`world.cpp:916-930`），订阅者完全感知不到时间被控制。

#### 差距 CV-04：`describe` 不描述 LAP 方法本身，`act` 不做参数 schema 预检
- **证据**：`describe` 的 `methods` 只是 **16 个方法名字符串数组**（`protocol.cpp:20-28,423-431`），没有各方法的参数 schema、所需能力位、是否需要租约、可能错误码与示例。节点的 `action_details` 只在 `observe.snapshot` 里逐个节点携带，大快照时 Agent 嫌 token 贵不去全读。
- `validate_schema` 不支持数组 `items`/`oneOf`（`world.cpp:55-178`），且**只对 `command` 调用**（`:778-781`），`act` 的 `invoke_action` 完全不调用（`:739-765`）——`action_details.arguments` 只是展示文本，Agent 参数拼错只能在副作用或 handler 内部撞出 `-32001`。

#### 差距 CV-05：错误码 `-32001` 语义超载；C ABI handler 具体失败原因被库吞掉；租约回显假 TTL
- **证据**：
  - **C ABI handler 错误被吞**：C 回调返回非 `OK` 时 `out_result_json` 被直接 `free` 丢弃，`error` 被覆写为固定模板 `"action handler failed: " + result_message(value)`，只能映射 `invalid argument`/`invalid state` 等 7 个粗词（`src/agency/agency.cpp:45-63,457-462,514-519`）——应用精心写的具体失败原因根本到不了 Agent！
  - **`-32001` 大杂烩**：权限不足（`"capability not granted"`，**无 `data` 说明缺哪个能力位**，`protocol.cpp:226-228`）、会话未初始化/已初始化/已关闭、Profile 未授权、动作不支持、节点不存在、handler 业务失败、`time.control` 未知 action（参数错却回 `-32001` 而非 `-32602`，`:665`）全挤在一个码里，且**没有任何错误带 `retryable` 标志**。此外写方法先查租约再查能力位（`:385-422` 在 `:540` 前），无权限客户端收到 `-32003` 而非权限错误。
  - **租约错误恢复信息残缺**：`-32003` 写门禁拦截 `data` 只有 `{"seq":...}`（键名不是 `current_seq`，且无持有者标识、无剩余 TTL、无建议等待时间，`protocol.cpp:397-400`）；`lease_acquire` 失败 `-32003` 无 `data`（`:360`）。
  - **`lease_acquire` 回显假 `ttl_ms`**：实际 `ttl_ms` 被钳到 `[1000,120000]`（`world.cpp:641-642`），但响应回显的 `ttl_ms`/`expires_in_ms` 是**未钳制的客户端原始输入**（`protocol.cpp:341-350,363-368`）——直接违反「实往上达」（告诉 Agent 租约 10 秒有效，实际 1 秒就被回收了！）。
  - `-32002` 单响应超限（`agency.cpp:206,1268-1280`）不报告实际字节数，也不提示用 `include` 缩减；异步响应超限时 `id` 写成 `null`（`agency.cpp:1191-1193`），多路客户端收到一个 `id:null` 的错误根本不知道对应哪条请求！

#### 差距 CV-06：无原生幂等键，超时/重发必重复执行副作用
- **证据**：LAP 无 `idempotency_key`、无去重表或响应缓存；JSON-RPC `id` 仅回显（`protocol.cpp:240`），重发同一 `act`/`command` 会执行两次副作用（除非 `expected_seq` 恰好变化拦住）。景 RPC `client_msg_id` 同样**无服务端幂等去重**，只在广播里回显供发起窗口跳过回声（`main.cpp:2029`、`app_window_core.cpp:2504,9926`），断线重发即二次提愿执行。
- **对应哲学**：Agent 输出概率性、网络超时常态，接口必须给「可恢复的安全重试」，不让 Agent 每次拿不准就只能不敢动。

#### 差距 CV-07：写租约协调与人类输入 `expected_seq` 存在盲区
- **证据**：
  - 租约为 World 单持有者，`lease_allows` 在无持有者时全放行、持有 Session 自己不传 token 也放行、只比 token 字符串**不校验 `lease_epoch` fencing**（`world.cpp:686-699`）；无排队机制（他人持锁只能立刻吃 `-32003` 盲目重试）也无 `lease.revoked` 易主通知。
  - **真实键盘输入不一定推进 `seq`**：`seq_` 只在投影节点变化时递增；景 `handle_key` 内无 `world_dirty_` 赋值（`app_window_core.cpp:6201`），若人的按键只改了尚未同步投影的内部状态，`expected_seq` 检查仍会通过——Agent 带着旧视野继续做下一步（TOCTOU 盲区）。

### 1.3 第三梯队（P2 · 地天泰多会话不打架）：当前代码与目标结构的精确差距

#### 差距 DT-01：写路径仍存在大量隐式 `current_id_` 侧门，已有实打实写串账代码
- **证据（已读码确认）**：
  - **RPC 事件回调无视事件自带归属写 `current_id_`**：`main.cpp` 的事件 lambda（`:973` 起）中，`assistant_message`（`:975-980`）、`tool_call`/`tool_result`/`server_tool`/`compaction` 等直接调 `store.append(...)` 和 `store.begin_operation(...)`（`session_store.cpp:3510` 内部写 `current_id_`），**不读 `value.session_id`**；只有 `tool_output`/`job_finished` 用 `append_to`（且 `job_finished` 的 `tsid` 为空时还 fallback `store.current_id()`，`main.cpp:1056`）。
  - **持久化与设置路径走隐式接口**：`persist_rpc_agent_history` 固定调 `save_agent_history()`（`main.cpp:311`，存共享 `history_` 到 `current_id_`）；GUI `persist_agent_history` fallback 用 `save_agent_history()`（`app_window_core.cpp:9433`），`launch_compaction_worker`（`:2644`）正依赖它；`set_prompt_tokens`/`set_model_settings`/`set_permission_mode`/`save_user_checkpoint`/`fork_*`/`truncate_*` 等 10+ 个公开方法仍写隐式 `current_id_`（`session_store.cpp:2303,2258,2556,2741,5662-5781`）。
  - **台账仍有 fallback**：`record_usage_ledger` 仍写 `r.session_id.empty() ? current_id_ : r.session_id`（`session_store.cpp:3112`）——空 sid 台账会悄悄记到当前查看会话头上。
  - **协议缺 `session_id` 参数**：RPC `prompt` 解码结构**没有 `session_id` 字段**（`rpc_messages.hpp:138`），`QueuedPrompt` 入队时记的是当时的 `store.current_id()`（`main.cpp:1957`）——外部客户端想给指定会话投递 prompt 都指定不了！

#### 差距 DT-02：审批与提问「进程单槽 + 无超时 + 跨客户端代批 + 后台秒拒」四病并发
- **证据（已读码确认）**：
  - **RPC 审批进程级单槽**：`approval_pending`/`decided`/`granted`/`command` 全进程各一份（`main.cpp:810`），lambda 覆盖单槽前不检查是否已被占用（`:848`），`approval_cv.wait` **无超时**（`:888`）；`approval` 命令载荷只有 `allow`/`command`、**无 `request_id`/`approval_id`/`session_id`**（`rpc_messages.hpp:160-168`）。提问 `ask_user_question` 同样单槽 `question_pending`（`main.cpp:814`）、无超时（`:956`）、应答无 id（`:2087`）。
  - **跨客户端代批不核身份**：会话锁门禁白名单 `answers_pending` 豁免审批/提问应答（`main.cpp:1850-1859`），`kCmdApproval` 分支不检查请求方是谁（`:2073-2085`）——客户端 B 可以直接批准客户端 A 回合挂起的命令！
  - **GUI 单槽且后台直接拒绝**：GUI `approval_command_`/`pending_question_` 为 App 单份（`app_window.hpp:1253-1262`）；`request_approval_for` 对**非前台 `tag` 直接返回 `false`**（`app_window_core.cpp:2114-2150`），后台 drain 也自动拒（`:10002`）——后台会话跑到需要审批的工具必然直接失败；本地另一来源请求则被挤掉；远端推送甚至直接覆盖 `approval_active_` 且 `sid` 取本地当前值（`:9639`）。

#### 差距 DT-03：双队列并存、`prompt` 无 sid、timer/job 归属只完成了一半
- **证据**：
  - 两套用户消息队列：RPC 层 `std::deque<QueuedPrompt> queued_prompts`（`main.cpp:1271`，跨 owner 排队回 `ok=false`，`:1918-1991`）与 `Agent` 内 `queued_messages_`（`agent.hpp:939`，`deque<string>` 仅纯文本、无 sid 无来源无显式意图；回合步前/收尾由 `take_queued_messages` 注入，`agent.cpp:10558,10575`）。另有 4 线程 `bg_pool` 跑只读任务（`main.cpp:1528`）。
  - 特殊侧门：`owner_gen==0`（timer 回合 `set_owner(0,"timer")`，`main.cpp:1639`）时非 owner 客户端可绕过排队直入 `enqueue_message`（`main.cpp:1984` 附近路径）。
  - **timer 与后台 job 完成都不会真正驱动归属会话干活**：非当前会话定时器到期只 `append_to` 写一条记录并发事件，**不跑模型回合**（`main.cpp:1619-1636`；GUI 同 `app_window_core.cpp:3098`）；shell 后台 job 完成也只写库发 `job_finished`（`agent.cpp:5347,5387`），模型不主动感知只能等下一轮自己 `shell_poll`。

#### 差距 DT-04：执行体随视图迁徙（GUI）或单槽互斥（RPC），多会话天然打架
- **证据**：
  - **GUI 用 detach/reattach 搬 `Agent`**：切会话把当前 `agent`/`worker_`/`tag` 搬进 `BackgroundTurn` 并置 `foreground=false`（`app_window.hpp:407`、`app_window_core.cpp:2772`），切回再 `reattach_background_turn` 搬回来或新建（`:1982,2817`）；**detach 时直接拒绝当前审批、取消提问，连正在跑的 compact worker 也会被 detach**（`:1966,1982`）。
  - **RPC 单 worker + 全局锁**：全局只有一个 `worker` 线程句柄、`running`、`compact_running`、`turn_owner_generation`（`main.cpp:782,807,837`）；`session.open/new/fork*` 在 `running || !queued_prompts.empty()` 时直接拒绝（`:2718`），通过后 `apply_session_settings()` 把同一个 `agent` 改绑到新 sid（`:1198`），与 `host.select` 后台重建 `agent` 存在交错窗（`:2692`）；`compact` 检查 `running` 但**不查 `host_select_in_progress`**（`:2106`）。

#### 差距 DT-05：多会话物理工作区冲突与分支显式接口
- 代码层：多会话若同一 git 工作目录并行改代码/git 写操作，会在文件系统与 index 层冲突（对话历史无此问题，不能靠锁解决磁盘共享）。
- 分支 fork：当前 `fork_current`/`fork_from_entry` 依赖隐式 `current_id_`（`session_store.cpp:2258`），未提供显式 `fork_at(sid, msg_seq)` 接口。

### 1.4 第四梯队（P3 · Grant 原语泄压与诚实接线、Time「脉」真实化、存储长期储备）

#### 差距 GT-01：Grant 原语自身的泄压与阻塞缺口（违背「凡等待有 TTL」）
- **证据（已读码确认）**：
  - **`AUTHORIZE_AT_HELLO` pending 无 TTL**：`client` 无 pending 时间戳（`src/agency/agency.cpp:634-660`），5s/15s 超时只作用于 `close_after_flush`（`:1562-1566`）；`next_authorization` 只标 `delivered=true` 不 erase（`:3282-3307`）。宿主若一直不 `decide_authorization`，pending 连接与 `authorizations`/`pending_hello` 永久驻留并**占满 `max_clients` 槽位**（容量受 `max_clients` 1~128 限制所以不会无限吃内存，但新连接会被直接 close 且无任何错误解释）；头文件注释写的 `expired`（`agency.h:485`）在代码里只代表「不存在或已有 decision」（`:3330-3334`），**没有时间过期实现**。
  - **挂起期间客户端完全盲等**：`handle_pending_hello` 不发「已受理/等待用户授权」的确认（`:1079-1085`），客户端等待期间若再发任何一行（哪怕 ping）会收到 `-32001 "authorization already pending"` 并被断开（`:1038-1043`）。
  - **`server_desc.authorize` 同步阻塞整个 server 驱动循环**：在 `server_poll_once` accept drain 内同步直调（`agency.cpp:1499`），虽不持 server 锁，但回调慢会卡住本轮所有客户端 IO/flush 与 accept；宿主在 UI 线程 `poll`（如 Notepad `main.cpp:2104`）时会直接卡死 UI（当前所有示例宿主均未接此回调，仅测试 fixture 用）。
  - `session_serve_unix` 的 `accept4` 为阻塞调用无超时（`agency.cpp:2826-2829`）。

#### 差距 GT-02：宿主接线语义断裂——「礼」与放权路径不互通、谁批的不留痕
- **证据（已读码确认）**：
  - **景想接「使用者授权」都还没接 UI**：景 `--agency` 固定静态 grant 给 `AGENT + 全 6 能力`、`max_clients=4`、`flags=0`（`app_world_projection.cpp:25-55`），`examples/jing` 对 `next_authorization`/`decide_authorization`/`set_authorize` **零调用**。同 UID 进程连上即拿全部 LAP 能力。按哲学「开发期全开、运行期使用者决定」，**静态直通本身在开发期合理，但缺少可选择的运行期授权入口与设置项**。socket `bind` 不建父目录、不检查父目录权限（`agency.cpp:3023-3033`）。
  - **外部通道可代批/放权且不留是谁批的**：景 LAP `permission.set {mode:"full_access"}` 与 `act jing.permission.full_access` 在空闲时无确认直接切 `full_access`（`:485-507,1416-1432`）；`approval.allow/allow_turn/remember` 与 `jing.approval.*` act 对外部 Agent 开放（未标 `HOST_ONLY`，`:3213,3235`），外部 Agent 可直接代批或设 `allow_turn`/`trusted` 让后续审批不再弹窗。内部工具审批与 Grant 能力位是两个正交平面，外部放权后**操作账本与事件流里不区分「是人点的允许」还是「外部 Agent 调的命令」**——这才是违背「礼」与「诚实」的核心（不是防 root，而是世界内部账本不诚实）。
  - **Notepad 审批驻留 bug**：关设置面板只置 `settings_panel_open=false` 不清 `state.agent_prompt`（`examples/notepad/main.cpp:1570-1576`），此后 `poll_agency` 的 `if (!state.agent_prompt.has_value())`（`:2128`）永久跳过拉取新 pending；重开面板也只处理旧的那张，其余连接因无 TTL 永远挂起占坑。此外 `--agency` 与 `--agent-protocol` 两个参数并存且互斥（`main.cpp:663-667`），语义重叠易让维护 Agent 混淆。

#### 差距 TM-01：`time.control` 名不副实——契约写「暂停所有计时器」，代码只控一个内存数字
- **证据（已读码确认）**：
  - `time.control` 只修改 `World` 内存的 `time_ms_`/`paused_`/`rate_`（`world.cpp:916-930`）。**真实执行全部用真实时钟停不住**：core `Loop` 用 `sd_event_add_time(CLOCK_MONOTONIC)`（`src/core/detail/core/loop.cpp:171-189`）与 `Clock::now`（`src/core/application.cpp:478-484`）、curl 超时（`src/net/http.cpp:363-375`）、模型首字节/流空闲超时（`agent.cpp:4151-4190`）、模型重试退避 CV（`model_runner.cpp:356-364`）、shell 超时（`src/unix/unix.cpp:1033-1062`）、Wayland `wl_surface_frame`（`src/core/detail/wl/surface.cpp:88`）全用真实时间。景里**只有滚动动画消费 World 时间**（`app_window_core.cpp:1377-1384`）。契约原描述严重失实（本文提交时已先行修正）。
  - 逻辑时钟自身 bug：
    - `step(ms)` 计算为 `ms * rate` 且不查 `rate==0`：`rate` 设为 0 后 `step` 永远步进 0（`world.cpp:376-380,916-930`）；`frames` 参数代码回 `-32001` 而旧契约写支持 `{"frames":1}`；
    - `pause`/`step` 不推 `seq`、不发 `time.changed` 事件；`step` 不触发应用重绘；
    - 景 `host_tick` 按真实 `steady_clock` 差值推进 `World`（`src/agency_host/host.cpp:105-121`），而无 AT-SPI 时景只在 Agency fd 可读时 post 驱动（`app_world_projection.cpp:2300-2357`）——`resume` 后空闲时逻辑钟不走，下次请求时一次性突跳；
    - 景滚动动画在 `pause` 时因 `dt=0` 返回 false 取消 16ms timer 却**不复位 `scroll_animation_active_`**（`app_composer.cpp:1263-1366`），之后 `step` 也重启不了滚动。

#### 差距 TM-02：`replay` 只是只读快照重建，不能重放输入与执行因果
- **证据**：`time.control` `action:"replay"` / `snapshot_at`（`world.cpp:320-371,1041-1094`、`protocol.cpp:733-771`）只是用折叠基线 + 保留 journal 事件重建「截至某个 seq 的节点长什么样」，**不回退应用内部状态、不重发 `act`/`input`、不重放外部模型/工具副作用**；journal 本身也不记输入动作（见 AF-04）。因此现有 `replay` 无法用于「把上次出 bug 的操作序列重新跑一遍看哪里偏离」。

#### 差距 ST-01：存储运行时底线已基本守住，剩余风险集中在「多会话错账」与「长期记忆可携带性」
- **已落实（不要重复做）**：R1~R12 已落地 `tool_calls` 配对修复（单 assistant 作用域 id 唯一）、`session_messages` append-only + `history_snapshots` + `repair_tool_pairing`、事务合批 ROLLBACK 恢复内存缓存、`jing-writer.lock` 单写者先于 SQLite 打开、`kill -9` 崩溃恢复 `integrity_check`、备份 manifest 实读 `user_version` 与自动对账。
- **剩余差距**：
  1. 运行时错账风险主要来自 DT-01 的 `current_id_` 隐式写侧门（多会话归属错即账本因果失真）；
  2. 长期「删库自由退出条件」未定：作者已定「存储足够稳定后自然不再删」。届时**脱离 SQLite schema 也能被人类直接读懂、且能重建记忆的开放纯文本/事件流导出包**值得作为储备底座（当前已有 `export_jsonl` 导出，但未作为覆盖完整历史/artifact 的可携带记忆契约定义——列为 P3 储备项，当前只导出、不写任何自动导入迁移代码）。

---

## 2. 下一步改进工作分批施工图

### 2.0 总排序原则与版本变更预算

1. **严格按作者拍板顺序**：先做 **第一梯队 P0（项目自身 Agent First：F1 → F2 → F3）**——先把维护这个项目与用本项目工具链的 Agent 天天被坑的地方改好；再做 **P1（转换层够直接：L1+L2）**、**P2（地天泰多会话：M1 → M2/M3 → M4，M5 按需）**、**P3（P3-G Grant 泄压/诚实接线、P3-T Time 真实化）**。P3-G 中不依赖 0.3 的部分（如 Notepad 驻留 bug、AT_HELLO 超时内部逻辑）若需要也可按真实痛点提前。后文单列 ST-01 的日志接线补齐并入 F3/M1 顺带完成（见下）。
2. **零兼容、集中升版，减少全仓反复折腾**：
   - **F1、F2、F3 全部零公共 C ABI 变更、零 LAP/unixd 线协议变更、零 SQLite schema 变更**（`session_schema_version` 保持 5）——立刻落地、快速见效；
   - **L1 + L2 合并为一次 `libliui-agency/0.3` 跃迁**：所有破坏性返回结构、错误码、`describe`、参数校验、快照增量、订阅 diff、幂等、租约结构在 0.3 一次改到位，一次全仓同步改协议串与重编，`libliui_agency` `SOVERSION` 1→2（`libliui_agency_host` 若改公共 ABI 同规则升）；**绝不连升两次协议版本串**；
   - **M1~M5 主要改景应用层与 RPC JSONL**（景 RPC 加显式 `protocol` 版本字段并在握手强校验，不符直接拒），**复用 `session_schema_version=5` 表结构**（`session_messages`/`events`/`usage_ledger` 均已有 `session_id` 列，无需改表！）；若确需新索引再按铁律递增 schema 删库重建。

### 批次 F1（P0 · 第 1 批）：消除测试假安全感与契约文档事实漂移（零 ABI / 零协议）

- **对应差距**：AF-02、AF-05（文档失实部分）。
- **状态**：✅ 已完成（主实现 commit `75bafb5`，2027-01-02）。
- **施工图**：
  1. **9 个游离测试全部注册进 CTest**：把 `auth_401`、`contract`、`document_parsing`、`files_api`、`model_catalog`、`multimodal`、`observability`、`web_chat`、`web_tools` 注册进 `tests/jing/CMakeLists.txt`，全部设置明确 `TIMEOUT` 与 `SKIP_REGULAR_EXPRESSION "SKIP:"`。同时核查 `tests/integration/` 12 个未注册的 `.sh` 是否有仍有效的覆盖价值，有价值的用安全虚拟 KWin 包装后注册，已过时无价值的明确记录淘汰理由，不留「看着有测试实际从不运行」的僵尸脚本。
  2. **统一 CMake 测试注册函数**：在顶层 `CMakeLists.txt` 提供 `libliui_add_test(...)` 封装函数，自动打 `TIMEOUT`、`SKIP_REGULAR_EXPRESSION`；替换现有 17 处分散手动 helper 调用，保证新增测试目录默认带超时与 SKIP 语义。
  3. **CTest 并行与 CI 矩阵核对**：`testPresets` 设置合理并行（GUI/互斥资源项保留或补 `RUN_SERIAL`），`scripts/ci.sh` 的 ctest 加 `-j`；评估 CI 增加覆盖 `jing-release` 或 `IMAGE=ON` 的矩阵项（CI 容器无 `/dev/dri`，GPU 必需项如实 Skipped）。
  4. **PNG 正向测试覆盖**：新增一个开启 image 模块/PNG 编码的 preset（如 `jing-image`），定点覆盖景 `render.snapshot format=png` 正分支，不改变 `jing-release` 默认开关以免影响日常构建习惯。
  5. **契约与记忆文档永久勘误**：核对 `AGENCY-PROTOCOL.md` 版本标题与线协议号、`time.control` 真实语义、`act` 当前需二次拉快照的现状；核对 `AGENTS.md` 所有机制描述与当前代码一致（无 C++ Modules、GUI detach vs RPC 单 worker、`queued_messages_` 命名、`lap run` 当前环境继承行为）。
- **验收判据**：
  - `ctest --preset jing-release -N` 包含上述 9 个原游离测试，且每个都有 `TIMEOUT` 和 `SKIP_REGULAR_EXPRESSION` 属性；
  - 无 Wayland 下定点跑这 9 个测试（纯无头可跑的 Passed，确需 GUI 的正确 Skipped）；在虚拟 KWin 环境跑核心项（如 `contract`/`observability`）`rc=0`；
  - `check_docs_links.py` `missing=0`，`check-world-coverage.py` 6 apps 全 `ok`。

  **实测记录（2027-01-02）**：
  - `ctest --preset jing-release -N` 总测试数 206 → **230**（新增 9 个 `jing.*` + 15 个 `integration.*`）；`--show-only=json-v1` 校验 230/230 全部具备 `TIMEOUT` 与 `SKIP_REGULAR_EXPRESSION=["SKIP:"]`，原 17 处手动 mark 全部移除。
  - 无外层 Wayland（清 `WAYLAND_DISPLAY`/`WAYLAND_SOCKET`/`DISPLAY`）+ preset 默认并行（jobs=4）跑 24 个新注册测试：耗时 **35.47s**，`rc=0`，**21 Passed + 3 Skipped**（`jing.contract` 无显示、ICC 合成器无 `icc_v2_v4`、orca 未安装），0 Failed；其中 8 个无头景测试全部真跑 Passed（0.8~2.5s/个）。
  - 独立虚拟 KWin 下通过 CTest 跑 `jing.contract` + `jing.observability`：2.42s **2/2 Passed，`rc=0`**。
  - `jing-image` preset（`LIBLIUI_BUILD_IMAGE=ON`）构建 `libliui_jing` 后在独立虚拟 KWin 下跑 `ctest --preset jing-image -R` 指定 `jing.agency`：自动带 `LIBLIUI_EXPECT_PNG=1`，**1/1 Passed（1.52s，`rc=0`）**，验证 `render.snapshot format=png` 正分支（对照 `jing-release` IMAGE=OFF 跑负分支）。
  - 并行实测曾暴露并当场修复三处问题：`runtime_scale.sh` 初版重写漏调 `kscreen-doctor`、`ssh_unixd_password.sh` 截头漏 `uid/gid/subuid` 变量（均已对照 HEAD 原版恢复并复测 Passed），两个 sshd/PAM 测试并发资源竞争加 `RESOURCE_LOCK libliui_sshd_test` 并将 `test_unix_client.cpp` 笼统报错拆细；复跑 24 个并行测试全绿。
  - `check_docs_links.py` `missing=0`、`check-world-coverage.py` 6 apps 全 `ok`、`git diff --check` 通过；用户桌面 KWin 未受影响、零残留测试进程。

### 批次 F2（P0 · 第 2 批）：`scripts/lap` 客户端 Agent First 重构（零 C ABI / 零线协议破坏）

- **对应差距**：AF-01。
- **状态**：✅ 已完成（主实现 commit `9fdeb4d`，2027-01-02）。
- **施工原则**：`scripts/lap` 只是 LAP 的本地客户端、不是第二套协议——只改它怎么收发与编排，不为迁就它而在协议里加旁路。保持对当前 `libliui-agency/0.2` 可用，L1/L2 升 0.3 时同步改它的 `PROTOCOL` 常量与新字段。
- **施工图**：
  1. **按 `id` 路由的单 reader 内核**：`LapClient` 改为后台守护 reader 线程 + `send_lock`（id 自增、组包、发送同锁原子完成）；响应按 `id` 投递到对应 `PendingCall`（`Event` + 结果槽），`observe.event` notification 进入独立有界事件队列（带 Condition）；提供 `next_event(timeout)`。断线/EOF 唤醒所有挂起请求并抛结构化异常。
  2. **结构化错误与退出码诚实**：所有失败输出结构化 JSON（含 `code`、`message`、**完整 `error.data`**、`method`）；`TimeoutError`/`ConnectionError`/`OSError` 捕获后同样输出结构化错误并返回非零退出码，不抛裸 traceback。修 `lap debug`：分别报告 `gdb_ok`/`lap_ok`，**任一失败整体 `ok=false` 且 `rc!=0`**；增加 `--no-gdb` 只走 LAP 快照（避免 gdb 暂停全线程扰动时序）。
  3. **`session` 支持断言、等待与租约托管**：JSONL 步骤支持 `"expect": {...}`（结果字段子集递归匹配）与 `"expect_error":{"code":...}`；支持 `"wait_for": {"node":"...","field":"...","equals":...,"timeout_ms":3000}`（基于订阅事件或小快照轮询，超时退出非零）；支持会话级 `"lease": true`（session 开始自动 `lease_acquire`，后续写步骤自动带 `lease_token` 并可链式带上一步 `seq` 作 `expected_seq`）与 `"save_as"`/`$name.field` 简单引用。
  4. **便捷参数与一键拉起**：`call`/`session`/`probe` 增加 `--include`/`--fields`、`--node-ids`、`--prefixes`、`--lease-token`、`--expected-seq`；`session` 支持 `--app` 直接拉起应用并结束时自动停、`--follow` 持续打印订阅事件。
  5. **安全状态默认与抓图代次**：`lap run`（及 `session --app`）**默认创建临时 `JING_STATE_DIR` 注入子进程 env**，只有显式 `--state-dir PATH` 或 `--allow-default-state` 才用外部环境状态；正常结束默认删除自动创建的临时目录（`--keep-state` 保留调试）。支持显式 `--virtual-display` 拉起独立虚拟 KWin（复用 F3 `kwin_sandbox`）。`capture` 先记 `frame_generation`、触发刷新后轮询到新代次再保存；BGRA→PNG 改为字节切片步进替代逐像素 Python 循环。
  6. **`probe` 轻量输出**：支持 `--fields`/`--prefixes` 过滤；不带参数时默认输出紧凑摘要（节点数、角色分布、命令名/示例）与 `--full` 全量选项，避免一次 `probe` 吃掉几万 token。
- **验收判据**（新增 `tests/core/test_lap_cli.py` 或 `tests/integration/` 测试并注册 CTest）：
  - 订阅后交错发 200 个 `call` 与推送洪峰，0 次响应错位、事件队列收全推送；
  - `expect`/`expect_error` 退出码正确，`error.data` 完整输出；`lease: true` 多步写自动带 token；
  - `capture` 抓到 `frame_generation` 严格递增的新帧；不带外层 `JING_STATE_DIR` 跑 `lap run --app libliui_jing` 时，正式 `~/.local/state/libliui/jing/jing.sqlite3` 的 mtime 保持不变（铁证未碰正式库）。

  **实测记录（2027-01-02）**：
  - 新增 `core.lap_cli_headless` / `core.lap_cli_display` 并注册进 CTest（`libliui_add_test` 自动带 TIMEOUT/SKIP）：10 线程并发共 **200 个乱序响应 call + 300 条推送洪峰**交错下 **0 次响应错位、`dropped_events=0`、300 条推送收全**；超时摘除后迟到响应正确归入 unmatched 不污染后续请求、断线立即唤醒挂起 call。
  - `session`：`expect` 成败退出码（0/1）正确、`expect_error` 匹配返回 `ok:true` 且 `error.data`（含嵌套对象/数组）与原始字节完全一致、超时输出 `timeout` 结构化错误无 traceback；`lease:true` + `chain_seq` 自动租约与上一步 `seq` 链式传递、`save_as`/`$name.field` 引用、`wait_for` 成功与超时、`--follow` 均实测通过。
  - 安全状态铁证：外层故意设 decoy `JING_STATE_DIR` 时 `lap run` 子进程收到的 `JING_STATE_DIR` 为自动临时目录且 decoy 零写入，`lap stop` 自动清理（`state_removed:true`）；**不带外层 `JING_STATE_DIR` 跑 `lap run --app libliui_jing`（无显示失败退出与 `--virtual-display` 真跑成功两种情形）正式 `jing.sqlite3` mtime_ns 前后严格不变**。
  - 抓图与 debug：`capture` 与 `session capture` 连续三次 `frame_generation` 严格递增（如 `1->2->3...`）；`lap debug` 在 gdb 失败/lap 成功与 gdb 成功/lap 失败时均 `ok=false` 且 `rc!=0`，`--no-gdb` 正常 `ok=true rc=0`。
  - 定点 CTest：独立虚拟 KWin 下 `core.lap_*` **8/8 Passed（12.10s）**（含全部既有 6 个测试原断言或合理同步更新后通过）；`agency.*` + `jing.contract/auth_401/observability` **16/16 Passed（8.64s）**，`agency.abi_symbols`/`abi_headers` 全过；无外层 Wayland 下 `core.lap_*` 3 Passed + 5 如实 Skipped。真实景 `observe.subscribe` 激活后连续 40 次 `call` **40/40 正确返回**并正常收到推送事件；`lap session --app libliui_jing --virtual-display`（首行 `lease:true`）端到端 `rc=0` 并产出有效 PNG。

### 批次 F3（P0 · 第 3 批）：统一 Python testkit、虚拟 KWin 安全沙箱、最小复现包 v1 与日志接线补齐（零 ABI / 零协议）

- **对应差距**：AF-02（GUI 桌面隔离）、AF-03、AF-04（复现包与日志接线）。
- **状态**：✅ 已完成（主实现 commit `6feb1e7`，2027-01-02）。
- **施工图**：
  1. **新建共享测试底座 `tests/testkit/`**：
     - `kwin_sandbox.py`：`VirtualKWinSandbox` context manager——精确临时目录、唯一 socket 名、可执行 wrapper、`Popen(kwin_wayland --virtual ..., stdin=DEVNULL, start_new_session=True)`、env 去掉 `WAYLAND_DISPLAY` 设 `XDG_RUNTIME_DIR`/`DBUS_SESSION_BUS_ADDRESS`、等 socket 就绪超时打印日志尾部、退出按进程组 SIGTERM→SIGKILL 并精确清理。输出干净 `wrapped_env()`。
     - `fake_model.py`：唯一标准可编程假 OpenAI HTTP 服务（`ThreadingHTTPServer`）——支持自定义回调、SSE 分片延迟、慢流、`length`/`content_filter`、429+`Retry-After`、503、中途断流；**自动按请求字节估算 `prompt_tokens`**；只有完整发出且未 BrokenPipe 才记 `completed_requests`（含 usage 与请求 id）供对账；写 socket 吞 BrokenPipe。
     - `lap_client.py`：直接复用 F2 重构后的 `scripts/lap` `LapClient`。
     - `repro_pack.py`：**最小故障复现包 v1（外部可落地，不等虚拟时钟）**——记录 ① 输入指令序列 `steps.jsonl`（`method`/`params`/`offset_ms`）② 订阅的 `observe.event` 流 ③ 假模型请求/响应回放脚本 `model_trace.jsonl` ④ 被测进程 stderr 全文 ⑤ 可选结束 `usage.export` 与 DB 副本，打成目录或 `.tar.zst`。`replay_repro()` 在干净沙箱里用原模型 trace 回放假服务 + 按原始间隔重发指令，对比关键 World 状态与台账。
  2. **景 GUI 测试默认桌面安全**：迁移景 GUI 测试公共基类/入口到 testkit：未显式设 `JING_TEST_USE_CURRENT_DISPLAY=1` 时，**绝不直连调用者的用户桌面 `WAYLAND_DISPLAY`**——自动在独立 `VirtualKWinSandbox` 中运行（环境不支持 KWin 时如实 `SKIP:`）。让维护 Agent 跑 `ctest -R "^jing\."` 既不假全跳也不污染桌面。
  3. **日志字段接线补齐（把 R12 管道接上水）**：在景 `Agent` 回合入口用显式回合 sid（非动态 `current_session_id()`）与 turn_id 建立 `ContextScope`；把模型链 `request_id` 用真实的上游/追踪请求 id 或稳定的 `turn_id+attempt` 关联（保留 `mr-N` 作为内部 id 另字段），把 `stream_broken` 等日志移入 scope 内；RPC `compact` worker、台账写失败 warn、core 事件循环错误处补上显式 `session_id`/`request_id`；关键状态迁移（回合开始/结束、审批挂起与结果、compact 提交/失败、租约变更）接入 `_mod` 结构化日志（遵守级别与脱敏铁律，token 永不入日志）；`journal_query` 工具在非 journald 模式下能回落读取当前 state 的 stderr 日志文件（若宿主将 stderr 重定向到 state 下日志文件）。
  4. **示范迁移与毫秒超时参数**：先把 `test_jing_smoke.py`、`test_jing_agency.py`、`test_jing_contract.py` 三个代表性脚本迁移到 testkit（保留断言强度）；利用景现有毫秒超时参数（`agent.hpp:345-352`）把慢超时缩到几十~几百毫秒测超时/退避分支（不依赖 `time.control`）。
- **验收判据**：
  - 外层故意设 `WAYLAND_DISPLAY=wayland-1` 跑示范脚本：断言被测景进程全部连到虚拟 socket，正式 state 库 mtime 不变、用户桌面 KWin 无新窗口，测试全 Passed；
  - 录制一个含模型调用与 `act` 的复现包，在全新临时目录重放后关键 World 状态与 token 台账对账误差为 0；
  - 一次故意断流测试中，journal/stderr 日志里同一 `turn_id`/`session_id` 能把模型请求、重试与断流串成一条链（不用肉眼猜时间戳）；
  - 三个示范脚本平均行数减少 40% 以上。

  **实测记录（2027-01-02）**：
  - **桌面隔离铁证**：外层故意设 `WAYLAND_DISPLAY=wayland-1` 与干扰环境变量跑迁移后的 `test_jing_smoke.py`/`test_jing_contract.py`/`test_jing_agency.py`，三者内部均通过 `sb.assert_process_on_sandbox(pid)` 验证被测景进程 `WAYLAND_DISPLAY` 等于私有沙箱 socket（绝非 `wayland-1`），正式 `jing.sqlite3` mtime_ns 前后严格不变、全部 `rc=0` Passed。全量回归：无外层 Wayland 下 61 个相关 CTest（全部景 Python 测试 + `jing.agent` + `core.log_r12` + `core`/`agency` ABI 快照检查）**60 Passed + 1 如实 Skipped（`jing.atspi` 沙箱内无无障碍总线）+ 0 Failed，`rc=0`（151.19s）**——以前无 Wayland 全 SKIP 的 GUI 测试现在全部真跑。
  - **复现包对账误差 0**：`test_jing_testkit_f3.py` 录制真实景含 `act`（composer 草稿）与 `wish.submit` 模型回合的复现包（`model_trace.jsonl`/`steps.jsonl`/`events.jsonl`/`stderr.log`/台账与摘要齐全），在全新临时沙箱回放后：`row_count` 1=1、`prompt_tokens` 13622=13622、`completion_tokens` 8=8、`total_tokens` 13630=13630，**各项差严格为 0** 且 `world_match=True`（业务消息文本与数量精确一致；含墙钟毫秒的「回合统计」卡计入节点数但不比毫秒文案）。
  - **断流日志链串联**：故意第 1 次回 503、第 2 次 SSE 中途 TCP RST 断流，stderr 日志中同一 `sid`/`turn`/`req`（如 `sid=17988...`、`turn=t-1`、`req=t-1-req`）完整串联 `model.request.start`（2 条）、`model.retry`（1 条）与 `model.stream_broken`（2 条），无需按时间戳肉眼猜；断流请求未被误记入假模型 `completed_requests`；`journal_query` stderr 文件回落在 `jing.agent` C++ 单测中断言通过。
  - **示范脚本行数**：`test_jing_smoke.py` 109→61、`test_jing_agency.py` 1675→452、`test_jing_contract.py` 266→164，平均行数 683.3→225.7，**减少 67.0%**（远超 40% 目标），全部场景断言保留。毫秒参数 `JING_MODEL_FIRST_BYTE_TIMEOUT_MS=80` 配 20ms 退避实测驱动 3 次模型尝试并在 **0.34s** 内恢复成功。
  - 增量重编全部 13 个直接编译受影响源文件的 target + `libliui_core`（含对应测试 target 防 B-746 假跑），触碰文件零新增警告；`abi_symbols`/`abi_headers` 检查确认零公共 ABI 变更。

### 批次 L1+L2（P1 · 转换层）：一次性升级到 LAP `libliui-agency/0.3`

- **对应差距**：CV-01~CV-07。
- **状态**：✅ 已完成（L1、L2 在同一工作周期内完成并一次性切到 `libliui-agency/0.3` 与 `libliui_agency` `SOVERSION 2` 提交推送）。
- **协议与 ABI 规则**：
  - 线协议串 `libliui-agency/0.2` → **`libliui-agency/0.3`**：`hello` 只接受 `0.3`，0.2/0.1 一律 `-32602`；`scripts/lap`、全部 C++/Python 测试 fixture 同步一次改齐（`grep -rn "libliui-agency/0\.2"` 确认零残留）。
  - `libliui_agency` `SOVERSION` 1 → **`2`**（`libliui_agency_host` 若公共 ABI 变更也按其自身规则升）；**不改 `project(VERSION)`**；同步头快照、符号快照、`check_llm_api_index.py --write` 与全部 ABI 检查测试。
- **L1 施工图（错误真值、参数预检、自描述、C ABI 透传与租约诚实）**：
  1. **C ABI handler 错误透传**：直接重构 `libliui_agency_action_result_fn` 签名（如增加 `char **out_error_message` 出参或约定非 OK 时错误文本出参），非 OK 时**把 handler 写的具体原因传给 Protocol 错误 `message`/`data`**，不再 free 丢弃只留 7 个粗词；C++ wrapper 同步改。
  2. **错误码与 `error.data` 标准化（写入 `AGENCY-PROTOCOL.md` §8 错误码表）**：
     - 参数错误统一 `-32602`（含 `time.control` 未知 action、快照未知 key、`act` schema 预检失败），`data:{field, expected, ...}`；
     - 能力位不足单独码（建议 `-32010` capability denied），`data:{required_capability, session_capabilities}`，并**先查能力位再查租约**（调整 `protocol.cpp` 检查顺序）；
     - 会话生命周期状态错误（未初始化/已初始化/已关闭）独立码（建议 `-32011`）；
     - 租约冲突 `-32003`：`data` 统一 `{reason, current_seq, holder_session_id(可匿名标识), remaining_ttl_ms, retryable:true}`（键名统一 `current_seq` 不留双键）；`lease_acquire` 失败同样带 `data`；
     - `-32009` 加 `retryable:true`；动作/命令失败 `-32001` 的 `data` 带 `{reason: node_not_found|action_unsupported|handler_error|..., node/command, message, retryable}`；
     - 所有错误 `data` 统一带 `retryable` 布尔与简短恢复提示 `hint`；
     - `-32002` 超限 `data` 带 `{actual_bytes, limit_bytes, hint}`；**修异步响应超限时 `id:null`**（异步任务上下文存原请求 id，错误响应带原 id，`agency.cpp:1191-1193`）。
  3. **`act` 参数 schema 预检**：`validate_schema` 补 `items` 数组元素校验；`invoke_action` 在调 handler 前若 action 声明了 object 形式的参数 schema 则先校验，不合法回 `-32602` 且**handler 调用次数为 0**；规范 `action_details.arguments` 的 schema 格式。
  4. **`describe` 完整自描述**：`methods`（或替换为结构数组 `methods`，按零兼容直接替换并写契约）每项含 `{name, description, params_schema, required_capability, lease_required, errors, example}`；支持可选 `include` 过滤；景与参考应用常用动作的参数 schema 补全（不再只是自由展示字符串）。
  5. **租约诚实与返回键规范**：`lease_acquire` 返回**实际钳制后的 `ttl_ms`**；写方法统一顶层带 `seq`、`time` 与明确结果字段（不混用 `accepted`/`closed` 充当唯一成功信号）。
- **L2 施工图（一次往返闭环、真增量与订阅降噪、幂等、租约协调与人类输入无盲区）**：
  1. **`act`/`command` 响应内嵌本次语义变更**：handler 调用前后截取本次产生的新 World 事件区间，整理受影响节点变化字段（可用 `params.include` 过滤，默认精简变化字段），响应统一含：`result`（handler 自定义）、`seq`、`time`、`semantic_changed`（布尔）、`changes`（`[{target, type, fields}]`）、`visual_pending`（布尔，提示视觉帧尚未重绘）。若未产生新事件则 `semantic_changed:false` 如实说明；契约改为「语义确认当场从响应读，视觉确认按需 `render.snapshot`」，删去强制再拉 snapshot 的旧要求。
  2. **`observe.snapshot` 严格参数与 `since_seq` 增量**：未知 params 键回 `-32602` 附支持键列表；支持 `since_seq`：未跨越 `oldest_seq` 时返回 `{mode:"diff", base_seq, seq, changes, removed_ids}`（受 `include.fields` 约束），跨越时明确返回需全量重同步标记（写死一种契约）；`include` 补 `roles` 过滤并保持 `parent` 引用可用。
  3. **订阅过滤与真精简 diff**：推送路径按 `include.node_ids`/`prefixes` 过滤 `target`；`diff:true` 默认只发精简 `{target, type, diff:{field:new_val,...}}`（含 target id，**不再附完整 `changes.node`**；显式 `full_node:true` 才附全量）；时钟动作发 `time.changed` 并推 `seq`。
  4. **原生幂等键 `idempotency_key`**：`act`/`command`/`input.inject` 支持可选 `params.idempotency_key`（≤128 字符）：按 Session 维护有界 LRU（默认 1024 条、TTL 默认 60s），同 Session 同 key 重发直接返回首次响应并加 `deduplicated:true`，**绝不重复执行 handler 副作用**。
  5. **租约协调与输入无盲区**：`lease_acquire` 支持可选 `wait_ms`（非阻塞挂起排队，租约释放时按序授予，超时回 `-32003` `reason:"lease_wait_timeout"`）；租约易主/过期向旧持有者推送 `lease.revoked` notification；修景 `handle_key` 等人真实输入不触发同步的问题（人源输入保证推进 `seq` 或引入 `expected_human_seq` 纳入校验，契约写明一种）；**租约 fencing 规则（已定）**：写请求只要显式携带了 `lease_token`/`token` 或 `lease_epoch` 中任意一个，就必须同时匹配当前有效租约的 `token` 与 `lease_epoch`（任一不符或当前无有效租约均回 `-32003` `reason:"stale_lease"` 并附最新 `current_seq` 提示重 acquire，即使此刻无其他持有者也不放行过期凭证）；完全不带租约凭证的普通单客户端请求仍享受默认自由写（见 §4.7）。
- **验收判据**：
  - 错参数在 handler 执行次数为 0 时回 `-32602`；C ABI 自定义错误原文到达客户端；`lease_acquire` 传超大 TTL 返回实际钳制值且过期时间吻合；
  - `act` 改文本响应 `changes` 直接含新值、`semantic_changed:true`（不拉第二次快照即可断言）；`diff:true` 推送字节数显著缩小且含 id；
  - 同 `idempotency_key` 并发/重发 10 次 handler 只执行 1 次且响应一致；`id:null` 异步错误不再出现；
  - **Fresh-Agent 盲测对比**：让未读源码的新 Agent 只凭 `describe` + LAP 完成一组组合操作，对比 0.2 基线的平均错误码试错次数与额外快照拉取次数（实测数字写回本表）。

#### L1+L2 实测记录（2027-01-02 已实测通过）

- **一次跃迁确认**：线协议一次切到 `libliui-agency/0.3`（`hello` 只收 `0.3`，`0.2`/`0.1` 回 `-32602`），`scripts/lap` `PROTOCOL` 与自动租约同步注入 `lease_epoch` 已同步；`libliui_agency` `SOVERSION` **1→2**（SONAME `liblibliui_agency.so.2`，64 个导出符号），`libliui_agency_host` 头快照与符号均未变（`SOVERSION` 保持 1），`project(VERSION)` 仍为 `0.1.0`，景存储 schema 保持 `5`。ABI 定点检查 `abi_symbols|abi_headers|abi_inventory|llm_api_index` 共 **23/23 全 Passed**。
- **C ABI 变更调用方说明**：`libliui_agency_action_result_fn` / `libliui_agency_command_result_fn` 尾部新增 `char **out_error_message`（非 `OK` 非 `UNSUPPORTED` 时传 `malloc` 错误原因，Agency 负责 `free` 并原文放进 `error.message`），另可用新函数 `libliui_agency_world_set_error_message` 设置；全仓 5 处回调实现（`test_agency_c_abi.c`、`qimen`、`notepad`、景 `App::command_result` 等）已全部重编适配。
- **定点验证**：新增 C++ 全契约测试 `tests/core/agency_03_test.cpp`（CTest `agency.v03`，进程内 C ABI 与多 Session `Protocol` 双覆盖，1.2s Passed）与新增沙箱人源输入测试 `tests/jing/test_jing_human_input_seq.py`（CTest `jing.human_input_seq`，带 `RESOURCE_LOCK libliui_gui_display`，2.7s Passed）。`agency.*` + `core.lap_*` 22 项运行测试全 Passed；景 `jing.*`（排除 `stress`）70 项中 68 Passed、1 如实 Skipped（`jing.atspi` 沙箱内无无障碍总线）、首轮 2 个失败项已闭环（`core.agency_world` 的 AT 输入拒绝断言码改 `-32010`；`test_jing_remote_hosts.py` `prompt` 后等 `get_state.busy==false` 消除 `turn_finished` 早于 `running=false` 的已知竞争），`jing.agency_r11` 恢复字段精确过滤契约后 Passed。
- **L2-5 人源输入同步选型与验证**：采用「人源键盘/指针/粘贴/`request_frame` 改变公共状态时，经 `App::schedule_agency_world_sync()` 合并 post 到 `sd_event` 主循环立即 `sync_world()` + `libliui_agency_host_tick` 推进并推送 `seq`」方案（不引入 `expected_human_seq` 第二计数器）。沙箱测试通过 KWin 官方 `org_kde_kwin_fake_input` 协议（先发 `authenticate` opcode 0）发送真实点击激活与键盘按键，订阅端**从订阅后零 Agency 请求**纯被动收到 `seq > sub_seq` 的目标节点 `node.changed` 推送，且最终文本值精确匹配。
- **盲测中发现并闭环的真实缺陷（`act` 内嵌 `semantic_changed` 假阴性）**：首轮 0.3 盲测（`03a`/`03b`）虽已达 0 错误 RPC，但两个 Agent 均指出 `act` 返回 `semantic_changed:false`、`changes:[]`，被迫再拉快照确认。根因是通用 UI 的 `Ui::request_text`/`request_value`/`request_activate` 是「排到下一帧控件绘制才消费」的队列，preview 的 action handler 直接返回未消费队列，而 `AutoProjection` 挂在 `ui.end()` 上。已在 `preview_world_action` 返回前同步执行纯 CPU 的 UI 状态帧（消费请求队列 + `ui.end()` 自动投影，不嵌套 Vulkan present）修复；景的 handler 原本已在返回前调 `app->sync_world()`。
- **Fresh-Agent 盲测对比（两次独立沙箱实例、两名未读源码的新子代理、完全相同 prompt，只准通过 wrapper 调 `scripts/lap`，严禁读源码/自建 socket）**：

  | 协议版本 | 样本 | 平均错误 RPC 次数 | 平均 `observe.snapshot` 次数 | 平均总 RPC 次数 | 盲测结果 |
  |---|---|---|---|---|---|
  | `libliui-agency/0.2` 基线 | `base1` (11/6/2)、`base2` (10/5/2) | **5.5** | **2.0** | **10.5** | 均完成，但反复踩 `node_id` 参数名与 `args.text` 容器错误并额外拉快照确认 |
  | `libliui-agency/0.3`（最终修复后） | `f03a` (6/0/2)、`f03b` (6/0/2) | **0.0**（↓ 100%） | **2.0**（持平，均为必要确认） | **6.0**（↓ 42.9%） | 两名 Agent 均报告「全程 0 报错、零参数试错、`semantic_changed` 均为 `true`」，一次 `set_text(args.text="fresh-ok")` 与一次 `toggle` 即成功 |

  （中间态 `03a`/`03b` 在修 `semantic_changed` 前为错误 RPC 0.0、快照 2.5、总 RPC 6.5，亦印证修复内嵌变更真实性对消除多余快照的直接作用。）

### 批次 M1（P2 · 多会话第 1 步）：剥离执行路径 `current_id_` 侧门（不改表结构）

- **对应差距**：DT-01、ST-01（错账）。对应开放笔记 §3.3 第 1 步。
- **状态**：✅ 已完成。
- **施工图**：
  1. **台账强制显式 sid**：删 `record_usage_ledger` 的 `current_id_` fallback（`session_store.cpp:3112`）——空 `session_id` 拒绝写入并打 WARN，绝不写入当前查看会话。
  2. **事件与历史落盘全按显式 sid 定向写**：`Agent` 在回合入口捕获不可变 `origin_session_id` 存进本轮上下文，所有 `AgentEvent` 显式带 `session_id`；`main.cpp` `event` lambda（`:973` 起）所有 `store.append` 改 `append_to(sid, ...)`，`begin_operation`/`finish_operation`/`set_prompt_tokens` 等改用显式 sid 接口；`job_finished` 的 `tsid` 空则告警不写；`persist_rpc_agent_history`（`main.cpp:311`）改 `save_agent_history_for(sid, ...)`；GUI `persist_agent_history` fallback（`app_window_core.cpp:9433`）与 `launch_compaction_worker`（`:2644`）同样改显式 sid。
  3. **RPC `prompt` 等支持显式 `session_id`**（`rpc_messages.hpp`）：显式传 sid 时按该 sid 归属路由（当前仍是单 worker 则记入该 sid 的待执行项并显式返回目标 sid，不再偷用 `store.current_id()`）。
  4. **编译期接口门面隔离（已定决策，见 §4.5）**：拆出窄接口 `SessionExecutionStore`（供 RPC 执行、后台事件回调、`StorageActor` 使用——**只有显式 sid 必传的读写方法，没有 `current_id()` 也没有无 sid 写重载**）与 `SessionViewStore`（UI 视图层专用）；底层仍共用同一个 `SessionStore` 实例与 `store_lock`，但执行代码在编译期就调不到隐式 `current_id_` 接口。
- **验收判据**：`SessionExecutionStore` 头文件无隐式接口；测试中把 `store` 视图切到 B 后注入 A 的事件/历史/台账，SQL 断言全部落 A（误差 0，`usage_ledger` 空 sid 行数为 0）；schema 仍为 5。

#### M1 实测记录（2027-01-02 已实测通过）

- **门面隔离（`examples/jing/session_store_facades.hpp`）**：`SessionExecutionStore` 只暴露显式 sid 必传的读写与事务/只读查询接口（编译期 SFINAE traits 测试断言其无 `current_id`/`switch_to`/无 sid `append`/无 sid `save_agent_history`/`set_prompt_tokens`，且头文本类块内无 `current_id` 字样）；`SessionViewStore` 供 UI 视图使用；两者共享同一 `SessionStore` 与内部 `store_lock`（`mutex_`）。RPC `main.cpp` 的事件回调、回合历史保存与后台维护任务全部改持 `exec_store` 门面编译通过。
- **台账与事件显式 sid**：`record_usage_ledger` 删除 `current_id_` fallback（过滤空 sid 记录并打 WARN，剩余空集 ROLLBACK 后返回 false）；`SessionStore` 新增 `append_to_seq` 与 `begin_operation_for`/`finish_operation_for`/`set_prompt_tokens_for`/`set_context_window_cursor_for`/`save_user_checkpoint_for`（仅 `sid == current_id_` 时更新内存缓存，不改其它视图内存）；`Agent` 新增 `active_turn_sid_`（`run_turn_with_media` 与 `compact_now` 入口 RAII 绑定），`emit` 与全部台账记录统一走 `effective_session_id()`；RPC `spawn_turn_worker` 起跑前同步 `set_session_id(turn_sid)`；`job_finished`/`tool_output` 空 sid 只告警不写；GUI `persist_agent_history`/`launch_compaction_worker`/`record_operation_*` 全部改显式 sid 落盘。
- **景 RPC 显式 sid 与版本强校验**：新增协议常量 `kRpcProtocol = "libliui-jing-rpc/1"` 与 `hello` 命令；`make_command`/`encode_prompt` 自动带 `protocol`；显式携带错版本 `protocol` 的任意命令在执行前拒绝（`code:"protocol_mismatch"`、顶层 `expected_protocol`）；`prompt` 新增可选 `session_id`（目标不存在拒绝；显式指定非当前视图 sid 且服务端空闲时记入该 sid 待执行队列并回 `{accepted:true, queued:true, session_id, position}`；直接执行回执带 `session_id`）。
- **测试结果（schema 全程保持 5）**：
  - 新增 C++ 测试 `tests/jing/session_execution_facade_test.cpp`（CTest `jing.execution_store_facade`）：视图停在 B 时用 `exec_store` 向 A 注入事件、operation（含 pid）、checkpoint、history、prompt_tokens、cursor 与 3 条有效台账 + 2 条空 sid 台账，直连 SQLite 断言 A 全中、B 全部 0 泄漏、`usage_ledger` 空 sid 行数为 0、被拒的 `req-empty-*` 为 0 行、schema `user_version=5`——Passed（0.03s）。
  - 新增端到端 RPC 测试 `tests/jing/test_jing_m1_explicit_sid.py`（CTest `jing.m1_explicit_sid`，假模型 + 临时 state）：错版本/缺版本 `hello` 拒绝、错版本命令拒绝执行、视图在 B 时给 A 显式 `prompt` 后 A 的 events/history/usage_ledger 全落 A，B 的 events/history/台账 0 串账，不存在 sid 拒绝执行——Passed（0.85s）。
  - 回归：`jing.sessions`、`jing.agent`（其中 R10 两处裸 Agent 台账单测显式补绑 `set_session_id` 以符合非空 sid 新契约）以及 23 项 RPC/多客户端/远端会话/并行/定时器/恢复/备份定点测试 **全部 Passed（23/23）**。

### 批次 M2（P2 · 多会话第 2 步）：审批/提问按 `request_id` 分槽 + 超时泄压 + 审批者留痕

- **对应差距**：DT-02、GT-02（审批归属部分）。
- **状态**：✅ 已完成。
- **施工图**：
  1. **协议载荷加 `request_id` 与 `session_id`**（`rpc_messages.hpp` 审批/提问事件与应答命令同步改，景 RPC 加 `protocol` 版本强校验）。
  2. **RPC `map<request_id, PendingModal>` 替换单槽**（`main.cpp:810-814`）：每项含 `{request_id, session_id, turn_id, kind, payload, decided, allow, answer, answered_by_client_id}`，各回合只等待自己 `request_id` 的谓词。
  3. **收紧 `answers_pending` 盲目豁免 + 强制 `answered_by` 留痕**：非 owner 应答必须提供真实存在的 `request_id`；把应答者 client id 记入 `answered_by` 并随审批结果事件、账本与 UI 广播（允许协作代答，但绝不把代答伪装成人点的）。
  4. **审批/提问全部加 TTL 超时**（默认可配如 120s）：超时自动按拒绝完成并落 `approval_timeout` 事件，worker join 前精确清理所有 pending。
  5. **GUI 改 `request_id` 分槽队列、取消后台秒拒**：`ApprovalRequestState` 加 `request_id`/`session_id`，App 按 id 队列管理；后台会话审批不再直接 false（改 `app_window_core.cpp:2114,2208` 与 `:10002`），左栏对应会话显示待审批徽标，卡片标明来源会话与命令；`resolve_approval(request_id, ...)` 精确完成单条；修远端推送覆盖 `approval_active_` 问题。
- **验收判据**：两会话同时挂起多个审批/提问乱序交叉应答 500 次 0 错配；代批 `answered_by` 准确记录；超时准时拒绝不挂死；虚拟 KWin 下后台审批从「秒拒」变为「入队可见、切过去可批、只批对应命令」。

#### M2 实测记录（2027-01-02 已实测通过）

- **分槽内核 `RpcModalRegistry`（`examples/jing/rpc_modal_registry.hpp`）**：统一 `map<request_id, shared_ptr<Slot>>` 管理审批与提问（互不覆盖），每回合只等待自己 Slot 的 `decided`；TTL（默认 120s，`JING_MODAL_TTL_MS` 可配）超时标记 `timed_out=true` 并从 map 摘除（迟到 `resolve` 返回失败）；非 owner 或存在多条 pending 时无 `request_id` 应答一律拒绝；强制记录 `answered_by_client_id`；`cancel_matching`/`cancel_all` 精确按会话或全局唤醒取消。
- **RPC 集成**：`main.cpp` 原 `approval_mutex`/`question_mutex` 两套进程单槽全部删除（脚本断言零残留引用）；审批/提问请求广播携带 `request_id`/`session_id`，新连接与锁转交时重放 `active_items()`；`get_state` 新增 `pending_modals`；`answers_pending` 豁免收紧为「非 owner 必须带真实存在、类型匹配的 `request_id`」；每次应答写入归属会话 SQL `events` 留痕行（含 `answered_by` 与是否协作代答）并广播 `approval_resolved` 事件，超时写 `approval_timeout` 事件与账本；stop_worker/join 前/abort/shutdown 全部走 `modal_registry.cancel_all` 清理唤醒。
- **GUI 集成**：`ApprovalRequestState`/`QuestionRequestState` 增加 `request_id` 等字段，App 用 `approval_queue_`/`question_queue_` 分槽队列 + `resolve_approval_by_id` 精确完成单条；去掉 `request_approval_for`/`request_question_for` 的后台 `!tag->foreground` 秒拒与占用拒绝、去掉 `drain_events` 后台自动拒绝/跳过逻辑；左栏会话行与 `jing.session.<id>` World 节点 `description` 显示「待审批(n)」；审批卡标题旁标明来源会话与总待批数；远端推送按 `request_id` 入队去重不再覆盖，回包带精确 `request_id`。
- **验收实测（全部 Passed）**：
  - C++ 内核测试 `jing.modal_registry`（`tests/jing/rpc_modal_registry_test.cpp`）：**8 个会话混合审批/提问 500 条同时挂起、16 线程乱序并发交叉应答 500 次，错配 0 次、错类型预试拒绝且不消费、`answered_by` 100% 对应**；非 owner 无 id 拒绝、owner 唯一 pending 兼容、多 pending 无 id 拒绝；120~150ms TTL 实测准时超时拒绝且迟到应答失败；`cancel_matching` 只取消目标会话——**0.32s Passed**。
  - 端到端 RPC 测试 `jing.m2_approval_protocol`（双 Unix socket 客户端 A/B + 假模型）：非 owner B 无 `request_id` 及错 `request_id` 均被拒且不消费审批；B 带真实 `request_id` 代批/代答提问成功，`answered_by` 在响应、`approval_resolved` 广播（`delegated:true`）与 SQL `events` 账本一致留痕；`JING_MODAL_TTL_MS=300` 下审批超时准时触发（允许窗口 150~3000ms 实测通过）、`answered_by="system:timeout"`、**超时命令未执行、迟到应答拒绝、回合正常收尾不 busy 挂死**，提问超时同样按跳过落账完成——**1.83s Passed**。
  - GUI 虚拟 KWin 沙箱测试 `jing.background_modal`（已按 M2 契约升级）：A 审批中切到 B → A 后台入队未秒拒、未执行 `a1.txt`、左栏 A 节点出现「待审批(」徽标且不弹到 B；B 挂起自己的 `b1.txt` 审批后双卡并存 1.5s 互不干扰；批准 B 只生成 `b1.txt`、A 的 `a1.txt` 仍未执行；切回 A 弹出 A 的 `a1.txt` 卡，批准后 A 两条命令依次获批执行并拿到「甲的回答。」——**4.49s Passed**。
  - 回归：19 项 M2 相关 CTest（`agent`/`sessions`/`ask`/`agency`/`agency_r11`/`contract`/`rpc*`/`remote*`/`parallel`/`jobs_view` 及全部新增测试）**19/19 全 Passed**，schema 保持 5。

### 批次 M3（P2 · 多会话第 3 步）：统一每会话单一收件箱（合并双队列）

- **对应差距**：DT-03（队列部分）、CV-06（RPC 幂等部分）。
- **状态**：✅ 已完成。
- **施工图**：
  1. **唯一信封 `PromptEnvelope`**：`{msg_id, session_id, text, media, intent(NextTurn|SteerNextStep), source, reply_target}`；每会话一个 `SessionInbox`（有界队列 + 背压拒绝/提示）。
  2. **合并双队列**：废除 RPC `queued_prompts` 与 `Agent::queued_messages_` 两套独立存储——人输入、RPC `prompt`、LAP `wish.submit`、定时器全投递到同一 `SessionInbox`：空闲时消费 `NextTurn` 起新回合；忙时 `NextTurn` 排队本回合结束后消费，`SteerNextStep` 在本回合下一 step 前注入（只有一个取件点与存储真源）。
  3. **RPC `client_msg_id` 服务端幂等**：基于 `SessionInbox` 已处理 `msg_id` 有界 LRU（+TTL）去重，重发返回首次受理回执不重复入队。
  4. **消除 `owner_gen==0` timer 偷跑侧门**：定时器以自身 `session_id` 封装 Envelope 投递归属会话 inbox。
- **已定仲裁策略（见 §4.1）**：人回合中插话默认 `SteerNextStep`（不打断工具原子副作用，紧急停止走显式 `stop`/取消接口）；定时器与外部 RPC 消息默认 `NextTurn` 排队等本回合结束，请求方可用显式 `intent` 参数覆盖为 steer。
- **验收判据**：三路并发灌入 200 条消息 0 丢失 0 重复；同 `client_msg_id` 重发 10 次只入队 1 次。

#### M3 实测记录（2027-01-02 已实测通过）

- **内核 `examples/jing/session_inbox.hpp`**：`PromptEnvelope{msg_id, session_id, text, media, intent, source, reply_target}` + 扩展路由/幂等字段；`SessionInbox` 提供有界容量 `try_push`（同一把锁内原子完成过期清理、LRU+TTL 幂等查重、容量背压检查、入队与幂等回执缓存，背压拒绝时不写幂等表允许重试）、`pop_next_turn`/`drain_steer` 双意图分流；`SessionInboxRegistry` 每会话唯一实例（`shared_ptr` 共享，跨主循环与 Agent 指针永不悬垂），支持跨 inbox 全局 `serial` FIFO 取件并跳过非当前视图的 `background_only` 信封。
- **双队列物理废除**：`Agent::queued_messages_`（`deque<string>`）与 `queue_mutex_` 已从类成员中删除；`Agent` 改为持有 `owned_inbox_`/`shared_inbox_`（`SessionInbox`），`enqueue_message` 投递 `SteerNextStep`、`take_queued_messages` 从同一收件箱 `drain_steer_texts` 取件。RPC `main.cpp` 的 `QueuedPrompt` 结构体与 `queued_prompts` deque 已**零残留删除**（脚本断言全文无 `queued_prompts`），所有 RPC `prompt`（空闲/忙时/跨会话/steer）统一只投递 `inbox_registry` 并由主循环唯一 `pump_inbox_once` 取件器消费，物理消除了 `owner_gen==0` 旁路 `enqueue_message` 的偷跑侧门。
- **定时器与 GUI 接入**：定时器到期封装 `source="timer"`、归属 `session_id` 的 `NextTurn` 信封投递归属收件箱（当前会话经统一取件器起回合；非当前会话置 `background_only=true` 留在归属收件箱不偷切视图，切到该会话再消费）。GUI `apply_session_settings` 为前台 Agent 绑定 `gui_inbox_registry_` 对应会话收件箱；人输入与 LAP `wish.submit` 共用的 `send_wish` 空闲路径与 GUI 当前会话定时器均封装 Envelope 投入收件箱再取件执行，busy 插话经 `enqueue_message` 进同一收件箱 Steer 通道。
- **测试结果（全部 Passed，schema 保持 5）**：
  - C++ 内核测试 `jing.session_inbox`（`tests/jing/session_inbox_test.cpp`）：**三路并发各灌 200 条（共 600 条，混合 Steer/NextTurn）0 丢失 0 重复**；`client_msg_id` **重发 10 次只入队 1 次**且返回首次回执载荷、TTL 过期后可重新入队；有界容量并发压测背压精确拒绝且拒绝键可重试入队；跨收件箱 FIFO 与 `background_only` 隔离正确——**0.26s Passed**。
  - 端到端 RPC 测试 `jing.m3_inbox_rpc`（`tests/jing/test_jing_m3_inbox_rpc.py`，三 socket 客户端并发）：首条执行完成后**重发同 `client_msg_id` 10 次全部返回首次回执 `deduplicated:true`，SQL `events` 仍只 1 行 user 消息、假模型只完成 1 次请求**；3 客户端并发各投 25 条（共 75 条）并在收到背压「排队已满」后携同 `client_msg_id` 退避重试（叠加首次重复投递）→ **SQL 最终精确 75 条不同文本行，0 丢失 0 重复**——**2.46s Passed**。
  - 回归：12 项核心回归（`agent`/`sessions`/`rpc`/`rpc_clients`/`rpc_headless`/`parallel`/`timer`/`timer_persist` 及 M1/M2 测试）与 16 项 GUI/LAP/远端/恢复补充回归**全部 Passed**。

### 批次 M4（P2 · 多会话第 4 步）：`SessionRuntime` 固定执行槽位与视图订阅解耦

- **对应差距**：DT-04、DT-03（timer/job 驱动）。对应开放笔记 §3.2/§3.3 第 2~3 步。
- **状态**：✅ 已完成
- **施工图**：
  1. **独立 TU 实现 `SessionRuntime`**：固定不可变 `session_id`、独占 `Agent`、自己的 `SessionInbox` 与工作循环、独立 `ModelRunner` 取消域与台账上下文；**切 UI 视图绝不触碰它**（独立文件也缓解 `main.cpp` 巨型文件压力）。
  2. **`SessionRuntimeManager`**：按 sid 惰性创建或从 `session_messages` 恢复；默认最大活跃并行槽位 `8`（可配 `JING_MAX_PARALLEL_SESSIONS`），超上限新回合在有界队列排队并如实返回排位；空闲超时（建议 30 分钟）无 pending 时落盘快照释放内存。
  3. **RPC 按 sid 真并行路由**：`session.open/new` 只确保槽位存在（与切视图分离），不再因其他会话 `running` 拒绝；不再对同一 `Agent` 改绑 sid。
  4. **GUI 废除 detach/reattach 迁徙**：删除 `BackgroundTurn` 搬运 `agent` 逻辑（`app_window_core.cpp:1966,1982,2772,2817`），UI 只维护 `viewing_sid` 纯视图订阅；后台事件统一 post 到主循环 `sd_event` 窄门，只更新对应 sid 的缓存与左栏徽标，绝不写当前窗口 `live_assistant_`；左栏实时显示各会话 `运行中 / 待审批(n) / 空闲`。切会话立即完成、不要求后台 `running=false`。
  5. **timer 与后台 job 闭环**：非当前会话定时器到期投递归属 `SessionInbox`（默认可在归属会话排队起模型回合，可按会话关闭，见 §4.2）；后台 shell job 完成向 `owner_session_id` 投递 job 完成事件信封并备好摘要（已定策略：默认不自动起模型回合，只备好摘要与完成提示，会话级 `auto_resume_on_job_done` 开关默认 `false`，见 §4.2）。跨进程非 owner 继续走 RPC relay 到 owner 的槽位。
- **验收判据（硬指标）**：8 个会话同时跑 10 秒假模型回合，在 1.5 倍窗口内 **8 个全部完成**（真并行非排队），期间视图切换 500 次 **0 次**打扰后台回合、**0 次**串显；SQL 重放 `bad_pairing=0`、`cross_nonce=0`、按 sid 台账误差 0；ASan/LSan 与 TSan 独立构建目录 0 报告。

#### M4 实测记录（2027-01-02 已实测通过）

- **独立 TU `examples/jing/session_runtime.hpp/.cpp`**（落实不往巨型 `main.cpp`/`agent.cpp` 堆新实现）：
  - `SessionRuntime`：固定不可变 `session_id_`、独占 `Agent`、独占 `SessionInbox`、常驻循环线程、独立设置副本与 `owner_mu_` 保护的 owner 信息；事件包装强制归属固定 sid；拦截 `job_finished` 把摘要缓存进 `pending_job_digests_`（下次回合自动附带给模型）并触发 `on_job_done` 完成提示，仅当会话级 `auto_resume_on_job_done=true` 时才投递自动唤醒信封（默认 false 只备好摘要，符合 §4.2）。
  - `SessionRuntimeManager`：`SlotPermits` 计数信号量严格限制同时运行回合数 `<= max_parallel`（默认 8，`JING_MAX_PARALLEL_SESSIONS` 1~32 可配）；维护线程每 200ms 触发到期定时器（投递归属会话 `NextTurn` 信封起模型回合并广播 `timer_fired`，会话级 `timer_auto_run=false` 可关；支持惰性为带持久化定时器的已知会话建槽加载）并执行空闲回收（默认 30 分钟 `JING_SESSION_IDLE_TTL_MS`，排除 running/compact/有队列/有后台 shell job 的槽位）。
  - **本轮实测修出的 3 个真并发/生命周期缺陷**（均修复并回归验证）：
    ① 槽位 loop 从 inbox 弹出信封到置 `running_` 之间存在「已取出未标记运行」窗口会被空闲回收器误收丢消息 → 弹出立即置 `running_=true` 并用 RAII `TurnPermitGuard` 覆盖等 permit 与执行全程；
    ② 回收器在锁外 `stop_and_join` 写旧槽位快照时，新线程已为同 sid 建新槽位并跑完新回合导致旧快照覆盖新历史（lost update） → 增加 `reaping_sids_` 集合与 `slots_cv_`，`ensure_slot` 等待同 sid 旧槽位回收落盘完全结束后才允许创建新槽位；
    ③ **TSan 在独立目录抓到 `Agent` 既有栈指针 TOCTOU 竞态**：`active_runner_` 指向 `run_turn_impl` 栈上的 `ModelRunner`，仅靠 `ScopeGuard` 置 nullptr 未与另一线程 `cancel()/request_abort()` 的 `load() + r->cancel_backoff()` 互斥，导致 `pthread_cond_destroy` 与 `notify_all` 并发 → 新增 `active_runner_mu_` 互斥保护读指针调用区间与置空析构区间（修复同步惠及 RPC 与 GUI 所有取消路径）。
- **RPC 按 sid 真并行路由（`main.cpp`）**：废除单一主回合 worker 执行与改绑共享 `agent`，由 `SessionRuntimeManager` 管理槽位；`session.open` 只切视图不改后台执行；`get_state`/`abort`/`compact`/`settings.set` 支持可选 `session_id`；`compact` 经归属槽位串行执行完成后回响应；同会话 owner 默认插话 steer、他人非 steer 入队返回排队位次回执与提示事件；事件广播与持久化统一走 `SessionExecutionStore` 显式 sid 与槽位 sid，`turn_finished` 前先落盘历史，用户消息写入时保存 `user_checkpoint`（保证 `session.fork_from` 可用）；锁 owner 按 generation 存于槽位，客户端断开支持锁移交 `transfer_owner`；`--headless` 守护进程在最后客户端离开/其 `shutdown` 时保持后台槽位回合与定时器继续运行。
- **GUI 废除 detach/reattach（`app_window_*` / `app_world_projection.cpp`）**：物理删除 `detach_current_turn()`、`reattach_background_turn()` 与 `App::worker_`；每个会话在槽位池拥有终身固定槽位（固定 `Agent` 实例、固定 `SessionTag::id`、槽位自己的 `std::thread`），`App::agent` 仅为当前视图槽位的 `shared_ptr` 别名；`open_conversation()`/`new_chat()` 只调 `store.switch_to/create_new` + `bind_view_to_session()` 立即完成，绝不 join 后台 worker；视图绑定由 `ensure_view_slot_binding()` 保证一致；后台事件经 `enqueue_agent_for` 进主循环窄门，只更新对应 sid 槽位缓存与显式 sid 日志，不写当前窗口 `live_assistant_`、不往当前视图对话流注入 meta；左栏 detail 与 World `jing.session.<id>` description 实时显示「运行中 / 待审批(n) / 空闲」（非当前视图后台运行会话额外保留「后台运行」字样）。
- **测试结果（全部通过，schema 保持 5）**：
  - C++ 内核测试 `jing.session_runtime`（`tests/jing/session_runtime_test.cpp`）：8 会话 10s 假模型回合 **10.06s 全完成**、峰值并发模型数 **8**、500 次视图切换 **0 串显**、固定槽位 `Agent*` 指针不变；permit 上限（≤2）与 `inbox_full` 背压与幂等去重、空闲回收落盘与透明恢复进模型上下文全过——**11.5s Passed**。
  - RPC 端到端 `jing.m4_parallel_runtime`（`tests/jing/test_jing_m4_parallel_runtime.py`，无头 --serve --headless + Unix socket 客户端 + 本地假模型）：8 会话并发 10s 回合在假模型 server 端全部完成墙钟 **10034ms**（客户端观测 **10087ms**，远低于 15000ms 上限），假模型 server **峰值并发慢请求 = 8**；回合进行期间 **500 次 `session.open` 视图切换全部成功**（耗时约 265ms，全在 10s 回合窗口内）；随后 8 会话工具配对回合也全部完成；SQL 只读重放 **`bad_pairing=0`**、**`cross_nonce=0`**（覆盖 `session_messages`/`session_state.history`/`events`/广播事件，完成标记仅在模型回复中出现的随机串防回显假命中）、`usage_ledger` 按非空 `request_id` 双向精确对账 **24 行全匹配、误差 0**、空 sid 台账 0 行、广播跨会话标记 0 次、**`user_version=5`**——**约 11.9s Passed**。
  - GUI 端到端 `jing.m4_gui_parallel`（`tests/jing/test_jing_m4_gui_parallel.py`，testkit 私有虚拟 KWin 沙箱 + LAP 驱动）：A 跑 5s 慢流式模型时切到新会话 B **0.7ms 立即返回**，B 回合 **52.6ms 完成**；随后做 **100 次 A↔B 视图切换**并停在 B，A 在后台以 **5045.9ms** 完整完成；期间与完成后 B 的 `live_assistant_`（经 `session.read.live_assistant_preview` 直读核验）与 B/A 双向 `events` 串显全为 **0**；左栏 description 精确由「会话 · 运行中 · 后台运行」转为「会话 · 空闲」——**6.7s Passed**。
  - 定点回归：`jing.agent`、`jing.sessions`、15 项 RPC/M1~M3 回归与 6 项 GUI/LAP 回归（`parallel`/`background_modal`/`agency`/`agency_r11`/`ask`/`session_affinity`）以及 M4 新增测试全部 **Passed**。
  - **ASan+UBSan+LSan 独立构建目录**（`/tmp/libliui-build-asan-m4`，clang 23，`-fsanitize=address,undefined`、LSan `detect_leaks=1`）：C++ `session_runtime_test`（正常退出跑 LSan）与 RPC `m4_parallel_runtime` 双双 rc=0，sanitizer 报告计数 **0**。
  - **TSan 独立构建目录**（`/tmp/libliui-build-tsan-m4`，clang 23，`-fsanitize=thread`、TSAN_OPTIONS `halt_on_error=1:history_size=7:symbolize=1`）：修出并修复上述 `active_runner_` TOCTOU 后，C++ `session_runtime_test` 与 RPC `m4_parallel_runtime` 双双 rc=0，ThreadSanitizer 报告计数 **0**。

### 批次 M5（P2 · 按需触发）：工作区隔离与显式 fork

- **对应差距**：DT-05。状态：⏸ 按需保留（M4 完成后已做触发评估：当前不提前实施主体，触发条件满足时再启动；评估记录见下）。
- **要点**：提供 `git worktree` 隔离选项（不强制改默认工作区契约）；非 git 文件写保留 `mtime/hash` 末检；显式 `fork_session_at(sid, msg_seq)` 替代隐式 `fork_current`；分支汇合继续走 `merged_context` 注入，不用 CRDT 合对话。
- **验收**：两 worktree 并行改同文件互不覆盖，`merged_context` 汇合后历史前缀不变且配对完好。

#### M5 触发评估记录（2027-01-02，M4 完成后按「按需触发」规则评估）

- **评估结论**：**当前不触发 M5 主体提前实施**（不预先强加 worktree 隔离或改变默认工作区契约），将其标记为「按需保留」并继续推进作者指定必做的 P3-G / P3-T 批次。
- **不提前的具体理由**（逐条对应 M5 要点）：
  1. **尚无真实物理工作区并行写冲突场景**：M4 刚解决「多会话执行回合并行与视图解耦」，本轮全部压测（8 会话并行 10s、SQL 对账、GUI 并行）验证的是对话历史、台账、收件箱与事件归属不打架；DT-05 所述「多个会话同时用写文件/git 工具改同一个仓库工作树并发生覆盖」的真实使用场景尚未出现，属按需项而非当前已发生故障。
  2. **`git worktree` 隔离若强推会改变默认工作区契约（违背施工图自己的约束）**：一旦默认把会话工作目录切到独立 worktree，相对路径、`cwd` 工具、Landlock 工作区沙箱根、`JING_WORKSPACE` 与 GUI 文件预览路径全部随之改变；施工图明确写「提供 `git worktree` 隔离选项（**不强制改默认工作区契约**）」，在没有真实并行写仓库需求时预建一套隔离生命周期管理属过度工程（§0.2 不提前做护栏）。
  3. **非 git 文件 mtime/hash 末检与 `merged_context` 自动汇合依赖真实冲突样本定义语义**：非 git 文件的并发覆盖检测（哈希冲突时是拒绝、合并还是提示人）和分支汇合语义必须在真实使用反馈中定规则，提前闭门造车容易写出与宿主工具链不合的规则。
  5. **薄 worktree 原语已于 M5 落地（2027-01-02，作者批准复盘建议）**：R1 完成前置归属后，M5 以薄可选原语落地（独立模块 `session_workspace.cpp`、RPC `session.workspace`/`session.new workspace_mode` 与 LAP `session.workspace`），默认 `shared` 不改默认契约，交付只给状态与 patch 不做自动合并器，安全回收保护未保存工作；前文「暂不提前」评估保留为当时历史记录。
  4. **显式分叉接口欠账已于 R1 收口（2027-01-02）**：原 `session.fork`/`fork_from_entry` 隐式取 `store.current_id()` 的问题已在 R1 修复——新增纯显式 `SessionStore::fork_session_at`/`create_new_for`（支持显式源 `source_sid` 与 `switch_view=false` 不动视图），RPC 升 `libliui-jing-rpc/2` 并支持 `source_session_id` 与 `open`，LAP `session.fork*` 支持 `session_id` 与 `open`；M5 剩余范围收窄为纯 `git worktree` 物理隔离主体。
- **明确触发条件（满足任一即把 M5 重新置为「待实施」并按本节要点与验收实施）**：
  1. 真实使用中出现 ≥2 个并行活跃会话在同一 git 仓库工作树内并发执行写文件/shell/git 写操作，并造成文件互相覆盖、git index 冲突或工作区脏状态不可预期（可附事件日志/操作台账证据）；
  2. 人或外部 Agent 明确提出需要多个会话在相互隔离的工作副本（worktree）中并行修改同一仓库、或在指定源会话 `session_id`（非当前视图会话）的指定历史位置显式分叉的需求。

### 批次 P3-G（第四梯队）：Grant 原语泄压与宿主诚实接线（守住「礼」，不加对抗围墙）

- **对应差距**：GT-01、GT-02。
- **状态**：✅ 已完成（`libliui_agency` `SOVERSION` 2→3；Notepad 修复与参数收敛已独立提前于 `b2716e0` 落地）
- **施工图**：
  1. **`AT_HELLO` pending TTL**：`server_desc` `struct_size` 尾部追加 `pending_auth_timeout_ms`（默认 60s）；`client` 记 pending 起始时间，超时清理 `authorizations`/`pending_hello`/`delivered` 残留、回 `authorization_expired` 错误并 `close_after_flush` 释放槽位；`agency.h` 的 `expired` 注释与代码一致。
  2. **挂起期明确回执**：pending hello 受理后给客户端发一条 notification（如 `session.authorization_pending` 带 `timeout_ms`）告知已受理；等待期收到非 `hello` 请求回明确「等待授权中」提示而非无理由盲断（重复 `hello` 仍拒绝）；满槽拒绝尽量回明确 busy 错误再关。
  3. **`authorize` 同步回调契约明示**：文档写明在驱动线程同步执行、禁止阻塞 IO/弹窗（仅做毫秒级判断）；代码测耗时超阈值（如 20ms）打 WARN 提醒改用 `AT_HELLO`；`session_serve_unix` 阻塞 accept 加超时或限制为内部用途。
  4. **景可选 `AT_HELLO` 入口（不强制默认弹窗）**：景增加 `--agency-ask` / 设置开关，接上 `next_authorization`/`decide_authorization` 宿主审批 UI（默认静态 grant 直通保留给开发期）；`bind` 前父目录不存在则创建 `0700` 并校验属主为当前 euid。
  5. **放权与审批留痕（核心：诚实而非设防）**：所有 `permission.set`、`model.set`、`allow_turn`/`remember`、`approval.*` 在事件流/账本/UI 记录并显示 `actor`（`human_ui` / `lap_client:<sid>` / `rpc_client:<id>`）与权限模式前后变化；`allow_turn`/`remember` 返回明确列出放权覆盖范围；提供设置项让宿主可选「审批卡 `HOST_ONLY`」（已定默认 `false`，即开放协作 + 强制透明留痕，见 §4.4）。
  6. **Notepad 修复与参数收敛**：修关设置面板不清 `state.agent_prompt` 导致后续 pending 卡死（关面板时保留可恢复显示或退回队列，重开能继续拉后续）；把 `--agency` 与 `--agent-protocol` 合并/统一语义（直接重构参数解析并同步测试），消除重叠双参数。
- **验收**：AT_HELLO 超时自动释放槽位并让新客户端能连入；慢 `authorize` 触发 WARN；外部代批在账本与 UI 准确标 `actor` 非 `human_ui`；Notepad 关再开设置面板后续授权请求正常流转。

#### P3-G 实测记录（2027-01-02 已实测通过）

- **拆分为三个独立 commit 落地**：G-a Notepad 修复与参数收敛 `b2716e0`、G-b1 框架 AT_HELLO TTL 泄压与 SOVERSION 3 `eb9ba9e`（含补充修复 `8f62d92`）、G-b2 景放权 `actor` 留痕与 `--agency-ask` 本批 commit `2eee1de`。

- **G-a Notepad 队列与参数收敛（commit `b2716e0` + `8f62d92`）**：Notepad 授权 pending 改宿主 `agent_prompt_queue` 队列管理，关闭设置面板摘下展示卡保留队列并抑制自动重弹，重开恢复队首，允许/拒绝逐张推进，切关闭/自动允许档清空已拉出队列并决定；参数收敛为唯一 `--agency SOCKET` + `--agency-auth off|auto|ask`（物理删除重叠互斥的 `--agent-protocol` 与 `--agent-protocol-ask`）；`testkit` 新增 `ensure_isolated_atspi_display()`（私有 KWin + `dbus-run-session` 私有 AT-SPI，不碰用户桌面与 session bus），使原 3 个恒 Skipped 的 Notepad UI 测试在 CTest 中**真实运行全 Passed**，新增 `ui_agency.notepad_agent_close_reopen` 验证关再开 3 客户端连续批准与第 4 个后续流转——**4/4 全 Passed（0 Skip）**。

- **G-b1 框架 AT_HELLO 泄压（commit `eb9ba9e`，`libliui_agency` `SOVERSION` 2→3）**：`server_desc` 尾部 `uint32_t pending_auth_timeout_ms`（offset 52，默认 60s）；超时清理 `authorizations`/`decisions`/`delivered`/`pending_hello`，回 `reason=authorization_expired` 并 `close_after_flush` 半关释放槽位，`poll` 唤醒超时并入最近 TTL 到期点；挂起受理即推 `session.authorization_pending` notification，非 hello 请求回 `authorization_pending` 提示不断连，重复 `hello` 拒绝并关，满槽发 `server_busy` 错误再半关；慢 `authorize` >20ms stderr WARN，契约注释写明禁止阻塞 IO；`session_serve_unix` accept 加 15s 超时；`bind` 前自动创建父目录（0700）并校验属主。新增 CTest `agency.at_hello_ttl`（serve/poll 双驱动全过，2.8s）；顺手修复 L1 基线失败 `agency.v03`（带 `node_ids` 过滤且启用 `fields` 时补回 `parent` 保持引用可解析，与 `jing.agency_r11` 纯 `fields` 过滤兼容）。全仓重编，ABI 头快照与符号快照同步（SOVERSION 3 符号快照含内部桥接查询符号，公共头无额外导出声明），`agency.*` 15/15 与 `agency_host.*` 全 Passed。

- **G-b2 放权 actor 留痕与 `--agency-ask`**：新增内部桥接查询 `libliui_agency_world_active_caller_session_id`（非公共头声明，`.map` 通配导出并更新符号快照），景 `current_lap_actor()` 精确得到 `lap_client:<session_id>`；`permission.set`/`model.set`（command 与节点 act）与 `approval.*` 全链路写 `events` 与当前会话 UI 流留痕（含前后模式/模型变化和「由外部连接代批」标识），`approval.*` 的 command 与 `act` 返回值带 `actor`/`delegated`/`scope`/`scope_description`/`coverage`；审批按钮支持宿主可选 `HOST_ONLY` 开关（`app_settings.approval_host_only`，默认 false 开放并留痕，`sync_world` 自动感知开关变化重投影）；新增 `--agency-ask`（或设置项）开启景 AT_HELLO 连接准入授权卡（`HOST_ONLY` 的 `jing.agency_auth.*` 按钮由人/AT 决定）；RPC 审批 `actor`/`answered_by` 统一为 `rpc_client:<client_key>`，`settings.set` 写 `设置 · 变更留痕` 并回 `actor`。

- **端到端硬指标测试 `jing.p3g_actor_ask`**（`tests/jing/test_jing_p3g_actor_ask.py`，4.69s Passed）：① 外部 LAP 的 `remember`（act）与 `allow_turn`（command）返回正确 `actor=lap_client:server-1` 与对应覆盖范围 JSON，`SQL events` 与当前会话 UI 流均含「由外部连接代批」留痕；`permission.set`/`model.set` 记录 `actor` 与前后变化；默认 `HOST_ONLY=false` 审批节点对 LAP 可见，开 `approval_host_only=1` 后按钮对 Agent 隐藏且外部 `approval.allow` 被拒、恢复 `0` 后重新可见可拒绝；② `--agency-ask` 下外部 `hello` 先收 `session.authorization_pending`（`timeout_ms=60000`）且 0.4s 内不自动放行，AT-SPI 点「允许接入」后客户端 A 拿到 Session，客户端 B 经 AT-SPI 点「拒绝接入」收到 `-32001`；③ RPC `settings.set` 返回与 `events` 留痕含 `rpc_client:` 前缀 `actor`。

- **回归**：`agency.*`（15/15）、`agency_host.*`（3/3）、4 项 Notepad 沙箱测试、`jing.agency`/`agency_r11`/`agency_remote`、`jing.ask`、`jing.background_modal`、`jing.parallel`、`jing.rpc`/`rpc_clients`、`jing.m1`/`m2`/`m3`/`m4_parallel_runtime` 全部 Passed，schema 保持 5。

### 批次 P3-T（第四梯队）：Time 逻辑钟修复与确定性复现深化

- **对应差距**：TM-01、TM-02、ST-01（长期导出储备）。契约文字勘误已在 F1 完成。
- **状态**：✅ TM-step1 与 ST-01 开放导出储备已完成（TM-step2 按决策本阶段不启动，见 §4.6）。
- **施工图**：
  1. **TM-step1（小改，立即修准）**：`step(ms)` 不受 `rate==0` 归零影响（`step` 固定步进指定毫秒，`rate` 只影响连续推进，`frames` 与文档统一实现或移除）；时钟动作发 `time.changed` 并推 `seq`（与 L2 一致）；`step` 后触发宿主 tick 与请求重绘；修景滚动暂停卡死 `scroll_animation_active_`（`app_composer.cpp:1263-1366`）；让 `host_tick`/逻辑钟在无 AT-SPI 时也能按真实流逝平滑推进、不依赖 socket 请求触发（暂停时零唤醒）。
  2. **TM-step2（已决定本阶段不启动，见 §4.6）**：不启动 `TimeSource` 注入 `core`/退避层的大工程。仅当未来出现「F3 复现包 + 假模型回放 + 毫秒超时参数」三者合力仍无法稳定复现的具体生产 bug 时，才单独评审立项。原备选方案的技术边界备忘：**内核 socket 超时、子进程真实运行时间不可被虚拟时钟冻结**，强行半虚拟化会制造「时间停了但外部没停」的更隐蔽假象。
  3. **长期记忆开放导出储备（ST-01）**：在 `export_jsonl` 基础上定义人类可读的事件溯源导出包格式（`manifest.json` + 每会话完整模型消息 `history.jsonl` + `events.jsonl` + `artifacts/` 目录），**只导出、不写任何自动导入迁移代码**，为未来存储稳定后「不再依赖删库」储备可携带记忆格式。
- **验收**：`rate=0` 后 `step(100)` 逻辑时间精确增加 100ms 且发事件；`pause` 后滚动 `step` 能继续推进；无 AT-SPI 环境 `resume` 后逻辑钟平滑推进不突跳。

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

## 4. 已拍板的六项决策与租约围栏规则（2027-01-02 作者授权按最合理方案拍板，直接执行）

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
  1. **一禁（红线）**：禁止把 socket/HTTP 连接与流空闲超时、`shell` 子进程超时、租约安全 TTL、`sd_event` 主循环定时器源改接 `World` 逻辑时间或虚拟时钟；禁止引入「I/O 等待空闲自动快进时钟」机制（Tokio `paused` clock 在等真实 socket 进入 idle 时 auto-advance，导致虚拟 timer 抢在真实 loopback 回包前触发——见 `docs/DEFERRED-ROADMAP-REVIEW.md` 记录的 moq/Tokio 实证链接）。关闭「未来评审给 core 注入 TimeSource」的口子。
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
