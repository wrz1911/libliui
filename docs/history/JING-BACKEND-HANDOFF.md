> **归档说明（2027-01-02，状态：history）**：景与 Libliui 后端审计跨会话交接报告（服务 R1 开工至 R12 收官，使命已完成）。
> R1~R12 全部批次进度均为 ✅ 已完成（提交 hash 与实测数字见本文第 6 节）。本文与正文中的阶段性「下一批」「待开工」
> 表述均保留历史原貌，不再代表当前待办。当前生效的工程原则、零兼容/ABI/测试纪律与 AI First 口径已提炼至
> [AGENTS.md](../../AGENTS.md)、[PRINCIPLES.md](../PRINCIPLES.md)、[ABI-POLICY.md](../ABI-POLICY.md)；
> 当前景规范见 [JING.md](https://github.com/wrz1911/jing/blob/main/docs/JING.md)，可观测性与压测指南见 [JING-OBSERVABILITY.md](https://github.com/wrz1911/jing/blob/main/docs/JING-OBSERVABILITY.md)。

# 景与 Libliui 后端审计改进 · 新会话交接报告

> 交接时间：2027-01-01 18:15（Asia/Shanghai）
> 交接原因：上一轮会话上下文过长，用户决定开新会话继续。
> 当前代码基线：分支 `main`，HEAD = `3356918`，已推送至 `origin/main`（`git@github.com:wrz1911/libliui.git`），**工作区完全干净（`git status` 无任何改动）**。这份交接报告提交后最新 HEAD 见文末 Git 日志，以远端最新为准。
> 配套主文档：**`docs/JING-BACKEND-AUDIT.md`**（63 个编号问题 + R1~R12 分批施工路线图与验收判据，已提交在仓库中）。

---

## 1. 给新会话的一句话定位

用户要求**只做后端稳定性与效率**（前端美化暂停），总目标是 **「舍得投入本地 CPU/内存/磁盘算力，用来换更高的效率和更强的稳定性」**，并明确授权 **「可以大改，无论是 ABI 什么都可以改」**。上一轮已完成全量后端审计并落盘路线图，用户随后指示：**「写一个详细的交接报告……按照这个报告逐步去完善、改进」**。交接时用户明确：**这一轮先不要继续具体实现，写好交接报告供新会话执行**。

所以新会话的任务非常明确：**从 R1 批次开始，严格按 `docs/JING-BACKEND-AUDIT.md` 的批次顺序逐批实现、测试、提交推送，并在报告里勾选进度**。每个批次做完验证通过后直接 commit & push（用户已长期授权，不必每批再问）。

新会话开场请先读这两份文档（按此顺序）：
1. `/home/wrz/jing/libliui/docs/JING-BACKEND-HANDOFF.md`（本文件，环境与踩坑速查 + R1 详细施工图）；
2. `/home/wrz/jing/libliui/docs/JING-BACKEND-AUDIT.md`（问题证据全集与 R1~R12 路线图、验收标准、进度总表）。

---

## 2. 当前现场精确快照（交接时已逐项核实）

- **Git**：`/home/wrz/jing/libliui`，`main` 追踪 `origin/main`。审计路线图在 `3356918` 提交推送；前序提交：
  - `3356918`：`docs/JING-BACKEND-AUDIT.md` 落盘，`docs/JING.md` 头部加了入口链接；
  - `ccde672`（第 63 批）：压缩 65%→25% 调优与 5 个环境变量、裁剪游标持久化、二次压缩修复、**RPC 空历史覆盖修复**；
  - `8b6f051`（第 62 批）：回合统计未命中/缓存互斥口径、原生标题绑定固定会话 ID、bash 文案统一。
- **R1~R12 十二批路线图已全部实施完成并推送（2027-01-01 至 2027-01-02，全路线收官）**：R1=`7a73858`、R2=`6b72f34`、R3=`6c8fa57`、R4=`9f4cff9`、R5=`02ae865`、R6=`020ad62`、R7=`560b3ed`、R8=`5fbc061`、R9=`168aac6`、R10=`354179c`、R11=`ac9516a`、R12=3414a14。审计第 4 节 R1→R12 路线图全部落地，每批实测数字与边界记录于 `docs/JING-BACKEND-AUDIT.md` 第 6 节。详细已完成要点见第 8 节各批段落（下方历史快照说明仅存档）。（以下为交接当时的历史快照说明，仅存档：）
- **原交接时的 R1 草稿快照（已过时，仅存档）**：
  - 已写好一个 header-only 不变式模块草稿，原本计划建为 `examples/jing/message_invariants.hpp`，**为了交接干净已移出仓库到 `/tmp/r1_message_invariants_draft.hpp`**。
  - 仓库工作区在写本报告前**没有任何代码改动**（`agent.cpp`、`session_store.cpp` 等自 `3356918` 后未再改动）。本报告提交后仓库除文档外同样干净。
  - 草稿包含完整实现：`ScopeGuard<F>`、`tool_call_id_at`、`repair_tool_pairing`、`has_valid_tool_pairing`、`DivergedHistoryResolution` / `resolve_diverged_history`（规格见第 7 节）。你可以**审查后直接复制回 `examples/jing/message_invariants.hpp` 接着写 R1 补丁**，也可以自行重写。若 `/tmp` 被系统清理，按第 7 节规格重写即可。
- **默认数据库与凭证**：
  - `~/.local/state/libliui/jing/jing.sqlite3` 是第 63 批真实 API 测试留下的**全新干净小库**（约 208 KB，1 个标题为 `景自我介绍` 的会话、2 轮干净对话、`session_state.history` 完整 6 条消息已核实）。
  - 更早的用户老测试库和全部 `/tmp/jing_p63_db_archive_*` 归档备份**已按用户授权彻底删除**。
  - 登录凭证 `~/.local/state/libliui/jing/deepseek-account.json` **完好保留**（166 字节，0600 权限，字段 `contact/issuer/name/token`）。
- **进程与桌面**：无残留 `libliui_jing` 进程；5 个审计 subagent 均已完成退出；无运行中的后台 job；用户桌面 KWin 为 **PID 1216**（`--socket wayland-1`），全程未动。

---

## 3. 用户硬约束、授权与偏好（必须严格遵守）

1. **后端优先，不做前端视觉**：用户明确「前端做的再美，后端也要稳定……接下来先不管前端了」。所有工作聚焦后端稳定性、效率与可观测性。
1a. **实验期「零兼容包袱」铁律（2027-01-01 用户当面拍板，最高优先级）**：项目纯实验、只有作者本人一个用户，SQLite 里所有数据一文不值可随时直接删除；**改 schema 一律直接递增 `session_schema_version`/`PRAGMA user_version` 走 `open` 删库重建，严禁写迁移 SQL/ALTER 补列/旧表回退/迁移备份**。公共 C ABI 与 IPC 协议同样允许直接破坏性改、仓库内一起重编：**不留 0.1 双协议栈、不留旧符号 shim、不留旧 NDJSON shim**，协议换版本串握手强校验、破坏性 C ABI 升 `SOVERSION` 并在 commit 说明（详见审计报告第 0 节第 5 条与 2.3 节）。
1b. **善用 LAP 调试与验证（用户明确要求）**：除 CTest 与虚拟 KWin Python 基线外，主动用 `scripts/lap` 在**独立虚拟 KWin + 独立临时 `JING_STATE_DIR`** 下驱动景 GUI 做增量调试与冒烟（配本地假 OpenAI 服务测确定性时序，或复制 `deepseek-account.json` 到临时目录测真实 API），先 `describe`/`observe.snapshot` 查 `action_details` 再操作节点；严禁触碰用户桌面 KWin 与默认正式库。
2. **本地算力换效率与稳定**：不要为「省内存/省 CPU」而做同步阻塞或牺牲一致性；应主动用线程池、异步 IO、缓存预计算、内存池、预校验与冗余校验换可靠与速度。
3. **直接 commit & push**：每批完成验证后直接提交推送（中文标题 + 要点 + 验证段），**只 `git add` 本批改过的具体文件（严禁 `git add .`）**，推送前 `git fetch origin main` 确认 `BEHIND=0`。
4. **绝不动用户桌面 KWin**：用户桌面 KWin 是 PID 1216（如重启过以当时为准）。所有需要 Wayland 的 Python 测试一律在**独立虚拟 KWin** 下跑（命令见第 4 节）。纯后端测试优先用 `--mode rpc` 无头模式（不需要 KWin）。
5. **进程查找红线**：清理测试进程只用 `pgrep -x libliui_jing` 配 `kill`（先 SIGTERM 再 SIGKILL）。**绝对禁止 `pgrep -f libliui` 或 `pkill -f`**（会匹配到执行命令自身的 bash 行导致自杀，历史踩坑）。
6. **数据库授权**：用户已明确授权可以删除测试数据库、调用真实 DeepSeek API 测试且不在乎 token 消耗。清理时保留 `deepseek-account.json`；如需重置默认库，删除（或先移到 `/tmp` 备份后清理）`jing.sqlite3` / `-wal` / `-shm` 即可。
7. **凭证保密**：绝不打印 `token` 明文或把 token 写进代码/测试断言/日志。
8. **已知无需改的点**：景右上角「作业」按钮在无任务时变灰禁用，用户明确说过「不用，这样就可以」，**不要改**。
9. **沟通风格**：默认简体中文回复与思考；技术结论严格区分「已验证 / 推测 / 未验证」；用户喜欢对照 `/home/wrz/Src/dsh-zhcn/`（DSH 参考源码，本机可读）核对口径与实现。

---

## 4. 构建、测试与真实 API 速查（已验证可用的命令）

### 4.1 编译与 CTest

工作目录均为 `/home/wrz/jing/libliui`（bash 调用显式传 `workdir`）：

```bash
cmake --build --preset jing-release --target libliui_jing -j "$(nproc)"
cmake --build --preset jing-release --target libliui_jing_agent_test libliui_jing_markdown_test -j "$(nproc)"
ctest --preset jing-release -R '^(jing\.agent|jing\.markdown)$' --output-on-failure
```

- 构建 preset 名：`jing-release`，产物目录 `build-jing-release/`，主二进制 `build-jing-release/libliui_jing`。
- 编译器 clang++、C++26；原有编译警告只有 sd-bus `compound literals` 和 `backup_agent.cpp` 的 `unused parameter config`（指参数名 config 未使用），新增代码要求零新增警告。
- C++ 单测集中在 `examples/jing/agent_test.cpp`（CTest 名 `jing.agent`，超时 30s）。它**同时链接了** `agent.cpp`、`session_store.cpp`、`tool_store.cpp`、`model_runner.cpp`、`file_provider.cpp` 等，可以直接测这些类。

### 4.2 Python 定点回归（9 项，必须在独立虚拟 KWin 下跑）

推荐封装方式（已多次验证全绿）：
1. 写一个 wrapper 脚本 `/tmp/jing_wrap.sh`（chmod +x），内容 export `XDG_RUNTIME_DIR=/run/user/1000`、`DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus`，然后依次运行下面 9 个命令，把每条命令的 rc 打印到 stdout 并写到日志文件：

```bash
BIN=./build-jing-release/libliui_jing
python3 tests/jing/test_jing_render.py $BIN
python3 tests/jing/test_jing_observability.py $BIN
python3 tests/jing/test_jing_contract.py $BIN
python3 tests/jing/test_jing_smoke.py $BIN
python3 tests/jing/test_jing_jobs.py $BIN
python3 tests/jing/test_jing_process_fold.py $BIN
LIBLIUI_EXPECT_PNG=1 python3 tests/jing/test_jing_agency.py $BIN
python3 tests/jing/test_jing_atspi.py $BIN
python3 tests/jing/test_jing_rpc_headless.py $BIN
```

2. 外层 Python 启动独立 KWin 跑 wrapper（不占用户桌面）：
   `kwin_wayland --virtual --width 1920 --height 1080 -s <唯一socket名如 jingvkr1> --no-lockscreen --no-kactivities --no-global-shortcuts --exit-with-session /tmp/jing_wrap.sh`
   子进程 env 传 `XDG_RUNTIME_DIR=/run/user/1000`、`DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus`。跑完后清理 `/run/user/1000/jingvk*` socket。
3. 全部应输出 rc=0 且无 SKIP。
   - **踩坑提醒 1**：`test_jing_agency.py` 期待 PNG 的环境变量是 **`LIBLIUI_EXPECT_PNG=1`**（不是 `JING_TEST_AGENCY_PNG`）；它的第 2 个命令行参数是可选 `libliui_unixd` 二进制路径（`build-jing-release/libliui_unixd`，下划线），不传就走单进程模式。
   - **踩坑提醒 2**：`test_jing_rpc_headless.py` 自己无头运行（内部 unset `WAYLAND_DISPLAY`），直接裸跑即可；其中已有「RPC 持久化 history 非空且含 assistant」断言。

### 4.3 静态检查（文档/批次提交前跑）

```bash
python3 scripts/check_docs_links.py
python3 scripts/check-world-coverage.py
git diff --check
```

### 4.4 真实 DeepSeek API 直连与无头景驱动

**A. 直接 HTTP 探测 DeepSeek（做协议/缓存对照实验最快）**
- 端点：`https://api.deepseek.com/chat/completions`（POST JSON）。
- 请求头（token 从文件内存读取，绝不 print）：
  - `Content-Type: application/json`、`Accept: application/json`（或 `text/event-stream`）
  - `x-dsh-auth-token: <deepseek-account.json 里的 token>`
  - `x-client-platform: desktop-linux`、`x-client-version: 0.3.0-rc.2`、`x-client-locale: zh_CN`

**B. 用无头景进程跑完整后端链路（推荐用 `--mode rpc`，无需 KWin）**
- 启动：`subprocess.Popen([BIN, "--mode", "rpc"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=..., text=True, bufsize=1, env=env)`。
- env 关键项：
  - 指定 `JING_STATE_DIR`（优先级最高：`JING_STATE_DIR` > `XDG_STATE_HOME/libliui/jing` > `~/.local/state/libliui/jing`），并把 `deepseek-account.json` 复制进该目录；
  - `JING_DESKTOP_NOTIFY=0`、`SHELL=/usr/bin/bash`；
  - **删除** `JING_ENDPOINT` 和 `JING_API_KEY`（否则会打到假服务器或走 API key 模式）；
  - 可用 env 传第 63 批新增旋钮测试压缩/裁剪：`JING_COMPACTION_ENABLED`（`0`/`1`）、`JING_CONTEXT_BYTE_BUDGET`（如 `8000` 字节强制低预算触发）、`JING_COMPACTION_KEEP_RECENT_BYTES`、`JING_COMPACTION_THRESHOLD_PERCENT`（5-95，默认 65）、`JING_COMPACTION_TARGET_PERCENT`（1-90 且须小于阈值，违反时进程退出码为 2）。
- stdin 发送换行 JSON 命令：
  - 发消息：`{"id": 1, "type": "prompt", "text": "..."}`（异步执行，worker 线程跑）；
  - 新建/打开会话：`{"id": 2, "type": "session.new"}`、`{"id": 3, "type": "session.open", "session_id": "<id>"}`；
  - 手动压缩：`{"id": 4, "type": "compact"}`；
  - 优雅退出：`{"type": "shutdown", "id": 99}`（会保存并 join worker，随后进程退出）。
- stdout 事件格式：
  - `{"type":"event", "event":"usage", "text":"<JSON字符串>"}` —— **完整 usage JSON 在 `ev["text"]` 里需 `json.loads` 二次解析**（含 `prompt_tokens`、`prompt_cache_hit_tokens`、`prompt_cache_miss_tokens`、`completion_tokens` 等）。回合统计 UI meta 不在 RPC 模式生成，直接读这些原始 usage 最精确；
  - 结束标记：`{"event":"turn_finished"}`（或 `turn_cancelled`）；压缩事件为 `event == "compaction"`，`text` 为摘要正文。
  - **踩坑提醒**：不要指望 stdout 里 `event=="assistant"` 的 `text` 一定有正文（实测可能取到空串）。验证模型回复内容请直接只读打开 `<JING_STATE_DIR>/jing.sqlite3`，按本轮发送前的 `MAX(seq)` 查 `SELECT text FROM events WHERE seq > ? AND kind='assistant' ORDER BY seq DESC LIMIT 1`（注意 SQL 字符串引号转义或用双引号 Python 串）。
  - 若收到审批请求（type 含 `approval` 和 `request`），可回发 `{"type":"approval","id":<新id>,"allow":true}` 兜底；测试 prompt 里写明「不要调用任何工具」可避免工具审批干扰。

---

## 5. DeepSeek API 已实测确认的底层事实（改历史/缓存/工具前必读）

1. `prompt_tokens = prompt_cache_hit_tokens + prompt_cache_miss_tokens`（`prompt_tokens` 已含缓存命中）；`total_tokens = prompt_tokens + completion_tokens`；`completion_tokens` 已包含 `reasoning_tokens`（不要重复相加）。流式（带 `stream_options.include_usage=true`）与非流式 usage 结构一致。
2. **前缀缓存按 64-token 块存取**：实测命中数恒为 64 的倍数（如 25,344 = 64×396）。前缀只认**从头连续一致**的 token 序列：头部不变，只要把窗口起点或中间某条消息改了/插了 system 提示，断点之后全部 0 命中（实测 hit 从 25,344 掉到 0）。
3. **历史 `reasoning_content` 服务端不计 token、不影响缓存**（实测把全部历史 `reasoning_content` 删掉后 `prompt_tokens` 一个字不变，hit 也不变）。因此本地预算可以剔除它，发送时仍保留。长上下文滚动时「命中率 98%」不等于便宜——折全价未命中等价成本公式：`成本 ∝ 0.1×P(总prompt) + 0.9×M(未命中)`。
4. `title: {"enabled": true}` 不改变 `prompt_tokens` 也不影响缓存命中（`deepseek-flash` 支持；`deepseek-v4-pro` 不支持，代码 `model_supports_native_title` 已限定）。`Agent` 里 `want_native_title` 只要 `history_` 中没有 `role=="assistant"` 就为 true——所以**一旦持久化 history 丢失/为空，下一轮就会重新触发原生标题并把老标题覆盖掉**（这是之前标题被刷成短消息的根本原因链条，ccde672 已修 RPC 空 history 覆盖）。
5. `latest_reminder`：只有 `deepseek-flash`（及 `deepseek-flash-*` 快照）接受，`deepseek-v4-pro` 返回 400；`content` 是 5 段格式（`YYYY-MM-DD,星期X,,App,中文`，天级精度），且**后面必须紧跟 `user` 消息**。
6. 上下文窗口：`deepseek-flash` 官方 `context_window = 1048576`（1 MiB，景配置正确不要改成 100 万）；模型目录返回 `system_prompt_update: "in-history"`、`tool_update: "addition-only"`。

---

## 6. 审计报告结构与进度维护规则（`docs/JING-BACKEND-AUDIT.md`）

- 第 1 节：五个跨子系统根病（G1 多副本/多进程共享库与指纹合并、G2 会话归属与异步执行解绑、G3 三轨状态与无锁 Agent、G4 同步 IO/fsync 在 UI 与读管线程、G5 协议无多路复用与无损背压）。
- 第 3 节：63 个编号问题表（DB-01~11、CC-01~08、NT-01~09、TL-01~10、UX-01~11、AG-01~08），每条含级别、证据行号、后果、状态列。
- 第 4 节：R1~R12 分批路线图表（每批覆盖的问题编号、改动内容、ABI/Schema 影响、验收标准）与 4.1 依赖说明。
- 第 6 节：批次执行进度总表。

**维护纪律**：每完成一个批次（或批次内已声明的明确子项）：
1. 更新第 3 节对应编号的状态列为 `✅`（或「部分完成（说明剩余点）」，附 commit hash）；只修了一部分时不要假装全修完，写清剩余什么。
2. 更新第 6 节该批次的「状态 / 完成 Commit / 验证摘要与日期」。
3. 文档更新随该批代码一起 commit 推送。

---

## 7. R1 批次（历史与工具配对保命批）定稿方案与实施说明（已实施，详见审计第 6 节进度）

> 本节已由开工前讨论与实施定稿更新（取代原 7.1~7.4 草稿中「取更长者裁决真分叉、写 `history_conflicts` 备份文件」的旧设想）。R1 纯内部 C++ 改动，不动公共 `include/` ABI、不改 SQLite schema。

### 7.1 消息不变量模块 `examples/jing/message_invariants.hpp`（已落地）
- `ScopeGuard<F>`：析构执行回调（禁拷贝/移动，`noexcept` 内部 `try/catch(...)` 兜底，栈展开绝不二次抛异常）。
- `tool_call_id_at(call, index)` / `normalize_tool_calls(tool_calls)`：取非空 string `id`，缺失/空/非 string 时生成确定下标 id；规范化 `type="function"`、非空 `function.name`（缺失填 `"unknown_tool"`）、`arguments` 统一为 string（非 string 对象 `.dump()`）。
- `repair_tool_pairing(messages) -> fixed`：幂等、均摊 O(N)。
  - **按块重组**：对每个含非空 `tool_calls` 的 `assistant`，只扫描**紧邻其后的连续 `tool` 消息段**，剔除孤儿/重复 tool，再**严格按 `tool_calls` 声明顺序**输出对应已有 tool（缺失的补中文「系统补齐配对…未执行」占位），保证 tool 块连续紧跟宿主、绝不被拆成交错的 call/output（吸收 Codex #67880 教训）。
  - **id 唯一性只在单个 `tool_calls` 数组作用域内保证**：绝不跨 assistant 全局改名 id——实测发现测试/模型在多轮复用同一个 `tool_call_id` 时，跨块改名会让后续 `tool` 消息 id 对不上号而被误删真实结果！此教训已固化为回归测试。
  - 对完全合法的 `history`（含 `latest_reminder`、多模态 `content` 数组）`fixed == 0` 且内容逐字节不变，保护 DeepSeek 前缀缓存。
- `has_valid_tool_pairing(messages, reason)`：只读校验（object/非空 role、tool id 匹配当前 pending 且无残留、同组 `tool_calls` id 唯一、`type=="function"`、`function.name` 非空 string、`arguments` 为 string）。
- `resolve_diverged_history(disk, local) -> {chosen, had_true_fork, discarded_origin}`：一方空取另一方；一方为另一方前缀（纯追加）取更长者（`had_true_fork=false`）；**真分叉一律取 `disk` 已提交时间线**（`had_true_fork=true`, `discarded_origin="local"`），绝不因 local 更长而抵消 disk 的 compact/truncate 或复活已删历史；**不写备份文件**（实验期数据可丢弃原则），返回前对 `chosen` 做 `repair_tool_pairing`。

### 7.2 已落地的生产改动
1. `Agent::execute_tool_calls`：函数开头实例化 `ScopeGuard` 配对守卫——从后往前找最后一条含非空 `tool_calls` 的宿主 assistant，收集其后紧邻连续 `tool` 段已应答 id，为未应答 id 直接 `append_history_message` 补「未执行」占位（不 emit `tool_result`，避免孤儿 UI 卡片）。同时 `run_turn_impl` 在写宿主 assistant 进 `history_` 前先 `normalize_tool_calls` 并把同一份传给 `execute_tool_calls`，两处 `call_id` 取值统一走 `tool_call_id_at`。
2. 三个修复关口：`set_history`（`sanitize_json_strings` 后）、`compact_context`（写回 `compacted` 前及发给摘要模型的 `earlier` 副本）、`rebuild_messages` lambda（组装完 `rebuilt` 后、算 `last_request_bytes_` 前）。
3. `session_store.cpp` 彻底删除 `merge_diverged_histories`：`save_history_cas_merge` 用 `read_history_version_only` 在 `BEGIN IMMEDIATE` 内只 `SELECT history_version` 比对 `cur_version`（缓存 miss 预查也不读 blob）；版本一致直接写 `incoming`（不读旧 blob，做 `repair_tool_pairing` 兜底，DB-05 局部改善）；版本冲突才 `read_session_state_row` 读 disk 走 `resolve_diverged_history`，真分叉打一行 stderr 诊断日志（不落备份文件）。
4. **全路径内存回灌收敛**：GUI `App::persist_agent_history` 原有回灌保留；RPC `main.cpp` 新增 `persist_rpc_agent_history` 收口原 4 处保存（覆盖 `turn_cancelled`、`turn_finished`、worker 收尾、手动 `compact`），只要保存成功且落盘历史与本地不同就 `agent->set_history(effective)`，防止下轮用旧内存覆盖已提交的 disk 时间线。
5. TL-02 自建工具三层防线：
   - `tool_store.cpp` `valid_tool_name` 扩充保留前缀与精确名黑名单；`validate_tool_parameters_schema` 递归元校验（depth ≤32、type 合法、properties object、`required` 必须存在于 `properties`、`items`/`additionalProperties`/`enum` 非空/`anyOf`/`oneOf`/`allOf` 非空，根 type 须为 object）；`validate_tool_arguments` 校验 object/`required`/声明字段 `type` 与 `enum`。
   - `create`/`update`/`read_manifest` 入库与加载双拦；`Agent::tool_create`/`tool_update` 额外通过 `is_builtin_tool_name`（内置工具全名集）拦截内置重名，作为普通工具结果文本返回模型换名，不抛异常。
   - `Agent::dynamic_tools()` 拆为 `builtin_dynamic_tools()` + 出口过滤后的自建工具：发往模型的工具表组装前对存量自建工具再查 schema 元校验与内置/已占用名重名，不合格跳过并限流打 stderr 诊断，绝不让坏 schema 把所有后续模型请求打成 400。
   - `Agent::run_tool_script`（`tool_test` 与 `run_self_tool` 汇入口）在写 args_file 前调 `validate_tool_arguments`，失败返回具体中文原因给模型自我修正；`tool_test` 指定归档版本时改用归档 `manifest.json` 的 `parameters` 校验。

### 7.3 R1 前人经验调研记录（2027-01-01，开工前检索）
- **OpenAI Codex PR #7276**（<https://github.com/openai/codex/pull/7276>）：一句话结论「严格 Chat Completions 实现要求所有 assistant `tool_calls` 都有配对 `tool` 响应且 `tool` 响应必须**紧邻** assistant 中间不能插入其它消息，流式中断会留下不完整 tool_calls」→ 对应本项目 NT-01 取消/超预算/length 截断留孤儿 `tool_calls` 导致后续每轮 400。
- **OpenAI Codex Issue #67880**（<https://github.com/openai/codex/issues/67880>）：一句话结论「history normalization 若在每个孤儿 call 后就地插入 synthetic output，会把原本连续的并行 tool-call 批次拆散成交错的 call/output，在严格适配器下反复报错」→ 对应本项目 `repair_tool_pairing` 必须「先收齐紧随的连续 tool 块，再按声明顺序整块对齐输出」，绝不就地穿插补齐。
- **OpenAI Codex Issue #16255**（<https://github.com/openai/codex/issues/16255>）：一句话结论「流提前报错/关闭时 early return 绕过共享收尾路径，会把无输出的 tool_call 持久化进线程历史；修复方向是把 early return 汇到共享 cleanup/drain」→ 对应本项目用 RAII `ScopeGuard` 把 `execute_tool_calls` 全部提前 return false 与异常栈展开统一兜到析构收尾。
- **`llm-history-repair` / `tool-call-repair`**（<https://pypi.org/project/llm-history-repair/0.1.0/>、<https://pypi.org/project/tool-call-repair/>）：一句话结论「崩溃/裁剪/恢复旧会话后孤儿 call 与孤儿 result 会让后续所有请求 HTTP 400；修复原则是对 unanswered call 补 aborted 占位、剔除错位孤儿 result，且窗口裁剪（trim）绝不能切在 call 与其 result 中间」→ 对应本项目三关口 `repair_tool_pairing` + 现有 `context_history` 起点跳过孤儿 `tool` 的对齐逻辑。

---

## 8. 后续批次（R2~R12）衔接时的关键提醒

严格按 `JING-BACKEND-AUDIT.md` 第 4 节顺序推进。每批开工前注意以下提醒：

- **R2（已完成的定稿实现要点与边界，供 R3+ 查阅）**：
  - `QueuedPrompt` 带创建时 `session_id`；放行处若与 `store.current_id()` 不同则 `store.switch_to(sid)` + `apply_session_settings()` + 广播后执行；`turn_finished` 回调不再提前 `running.store(false)`（只在 worker 线程体尾部 `wake` 入队前清 false）；`session.new/open/fork` 遇队列非空拒绝切换；`!running` 但队列非空时新入队会补投 `wake`。
  - `Agent` 有 `set_session_id`/`current_session_id()`（`session_mutex_` 纯叶子锁）；`AgentEvent` 与 `Timer` 增加 `session_id` 字段（`emit` 第 6 默认参数为空时填当前绑定 sid）；`ShellJob` 有不可变 `owner_session_id`（创建时快照），job 的 `tool_output`/`job_finished` 事件显式携带它；`shell_jobs` 按当前会话过滤，4 处 job 操作（poll/stop/input/signal）统一校验属主。
  - 定时器 `timer_load(sid)`/`timer_save(sid,val)` 显式带 sid（RPC 与 GUI 工厂 lambda 均只用参数 sid 拼键）；`timers_` 多会话混合驻留但增删改查限当前 sid，`persist_timers_for(sid)` 只写被改动的那个 sid 桶（避免 N 倍写库放大，空桶写空列表防复活，空 sid 桶仅在非空时写兼容纯内存测试）。非当前会话定时器到期用 `append_to` 写入归属会话 `events`（不偷切前台跑模型；若未来要求非当前会话自动跑完整模型回合需等 SessionActor 多实例）。
  - 落库定向复用现有 `SessionStore::append_to(sid, …)`（未另加 `append_for` 别名；`tool_output`/`job_finished` 本就不进模型 `history_`，只写 events 表零历史冲突）。GUI `handle_background_event` 补了 `tool_output` 分支，`App::apply_session_settings` 补了 `set_session_id` + `reload_timers(cur_sid)`。
  - `files_` 为 `map<string, shared_ptr<FileHandle>>` + `files_mutex_` 叶子锁（锁内只拷 `shared_ptr`/增删，锁外 IO）。CC-08 剩余的 `RemoteSessionLink::stop` 超时回收与 `read_fd_` 唤醒问题尚未修。
- **R3（已完成的定稿实现要点与边界，供 R4+ 查阅）**：
  - **Agent 历史锁**：`history_mutex_`（mutable recursive_mutex）保护 `history_`/窗口游标/`last_prompt_tokens_`；`history()` 返回加锁 json 快照拷贝（已去 noexcept），相关内联 getter/setter、`set_history`/`restore_context_window_cursor`/`append_history_message`/`context_history` 已加锁；`compact_context` 入口锁内取快照 `hist_local`/`hist_bytes_local` 用于计算（不持锁做网络/emit），写回段原子加锁、`emit(compaction)` 在锁外。**禁忌：绝不持 `history_mutex_` 调 `emit`、模型网络或工具执行**。
  - **running 与 turn_loop_active 分离**：`running` 表示 worker 线程尚未完全退出（只在 worker 尾部 wake 入队前清 false）；`turn_loop_active_`（mutable atomic_bool）在 `run_turn_with_media` 开头置 true、`Agent::emit` 第一行收到 `turn_finished` 时置 false（早于广播发出，保证客户端收到 turn_finished 时必为 false）。RPC 的 `reap_if_turn_loop_finished()` 在 prompt/compact/settings.set 查 running 前调用：只在循环已结束仅差 ~0.14ms 线程收尾时先 join 再清 running，防止收尾窗口新 prompt 被 enqueue 进已结束回合被静默吞掉；正常回合运行中 turn_loop_active 为 true，原有回合内 enqueue 追加完全保留。这是实测连跑 10/10 过 test_jing_rpc.py 的关键。
  - **持久化时机**：RPC 的 `persist_rpc_agent_history` 保留在 worker 自身线程的 turn_finished/turn_cancelled 事件回调内执行（同线程无跨线程竞争，且使客户端收到 turn_finished 广播时历史已落盘）；GUI 则相反——turn_finished 分支只置 turn_finish_pending_，统一在 drain 尾部确认 worker_state_->finished.load() 后先 join、再调抽出的 `App::finish_foreground_turn_after_join()`（原展示/快照/归档/退回输入框逻辑原样保留，其中 compaction 分支提前 break 已改为 return）或兜底 persist 并清 busy_，最后再调 maybe_fire_timer/maybe_continue_goal。后台 turn_finished 也由 drain 尾部收集 finished 列表统一调 finish_background_turn。
  - **取消标志复位**：`cancelled_.store(false)` 已在 `run_turn_with_media` 末尾与 `abort_requested_` 一起复位，根治 stop_worker cancel() 后永久取消锁死。
  - **RPC 非阻塞化**：compact 改 worker 跑 compact_now + persist，完成后 post_to_main_loop（lambda 首行处理 shutting_down、join compact worker、running=false、用 `respond_to(captured_client, reply_id, ...)` 发回原客户端——切勿在 post lambda 里用依赖可变 current_client 的 `response()`）并广播状态与 wake 放行；artifact.read 用 spawn_background 池线程异步读、post 主循环 respond_to 指定客户端。compact 期间 prompt 强制走 queued_prompts（compact_running 标志）不进 enqueue_message。
  - **定时器泵**：App::agent 与 BackgroundTurn::agent 均为 shared_ptr；泵线程锁 timer_pump_mutex_ 拷副本放锁再调 next_timer_due_unix_ms；UI 改 agent 指针的 4 处加同锁；timer_generation_ 代际先快照再算 due，GUI timer_save 成功调 app.notify_timer_changed()（fetch_add + notify_all）立即唤醒。
  - **有界池与连接上限**：RPC spawn_background 为固定 4 线程 + 64 容量队列（返回 bool，满则三处调用方回繁忙错误），退出在 stop_worker 前统一 stopping/join；JingRpcHub accept_loop 用 hub->clients.size() 锁内判上限（env JING_RPC_MAX_CLIENTS 默认 64）超限关 fd 不启线程，名额由 retire_client 自动回收。剩余多客户端共享单 Agent 的彻底隔离待 SessionActor 多实例。
- **R4（已完成的定稿实现要点与给 R5 的交接）**：
  - **schema v2 与旧迁移清理（R5 直接受益与遗留坑）**：`session_schema_version = 2`（`session_store.cpp` 顶部常量，`PRAGMA user_version` 按常量拼 SQL 写入，注意 `exec_sql` 收 `const char*` 需 `.c_str()`），版本不符删 `jing.sqlite3*` 重建。`ensure_schema` 里所有历史 `ALTER TABLE` 补列死块、`migrate_legacy`、`compress_legacy_histories`、`sessions_dir_` 及专用 helper `view_string`/`read_file` 已全部删除（旧磁盘 `sessions/*.json` 不再导入）。**给 R5 的重要遗留坑**：独立归档库 `archive/jing-archive.sqlite3` 的 `ensure_archive()`（约 1684 行起，历史 `ALTER` 在约 1783~1813 行）**尚未清理且没有 `user_version` 版本管理**——主库升版删库不会删归档库！R5 动归档表结构（`archived_*` 清理、`archive_idle_sessions` 状态机或归档库开 WAL）时必须给归档库也加独立 `user_version` 检查并版本不符直接删除重建（零兼容铁律同样适用），否则旧归档库会缺新列。
  - **`usage_ledger` 台账**：表在 `ensure_schema` CREATE 段，列为 `id, session_id, created_at, kind, provider, model, prompt_tokens, completion_tokens, cached_tokens, total_tokens, elapsed_ms, http_status, ok, request_id`，索引 `idx_usage_ledger_session(session_id)`；`SessionStore::record_usage_ledger(const std::vector<UsageLedgerRecord>&)` 用 `BEGIN IMMEDIATE`…`COMMIT` 单事务批量 INSERT 且显式写记录内 `session_id`（绝不读 `current_id_`）。`AgentSettings.record_usage` 回调在 RPC（`main.cpp` run_rpc_mode）与 GUI 工厂（`configure_agent_factory`，捕获固定 `tag->id`）均已接线。`Agent` 用 `pending_ledger_`（`ledger_mutex_`）累积 `record_usage_attempt`（挂在 `ModelRunner::Hooks.on_attempt_result` 及摘要 lambda），由 RAII `ScopeGuard` 在 `run_turn_with_media` 全路径末尾及 `compact_now` 末尾调 `flush_usage_ledger()` 落盘（回调不在 `history_mutex_` 内执行）。R5 做 `StorageActor` 单写者时 `record_usage_ledger` 需一并走写队列/barrier。
  - **摘要 usage 不污染上下文口径**：摘要 `include_usage` 恒 true；摘要 token 累计在 `sum_prompt_inc_`/`sum_completion_inc_`/`sum_cached_inc_`（`sum_usage_mutex_` 保护），主 usage JSON 附 `summary_prompt_tokens`/`summary_completion_tokens`/`summary_cached_tokens` **距上次 usage 事件的增量**（emit 后清零）并计入 `turn_tokens`，同时加进 `record_usage_attempt` 累加台账。**禁忌：不要把摘要 token 加进 `prompt_tokens` 或 `last_prompt_tokens_`**（会污染 GUI 上下文占用条与窗口校准）；GUI `case usage` 已把摘要增量加进回合 `turn_prompt/completion/cached/miss` 但不改 `context_tokens_`。
  - **流式与 http.cpp 语义（R10 改网络层时保持）**：`Capture` 加了 `easy`/`non_ok`，`write_body` 查 `CURLINFO_RESPONSE_CODE` 非 2xx 时不喂 `on_chunk` 只收完整 body；`write_body` 首块与 `write_headers` 空行均判状态码。主动短路（`on_chunk` 返回 false 置 `chunk_failed` 导致 `CURLE_WRITE_ERROR`）在 `perform` 结果里按正常完成返回（不要把它当错误！）。`SSE` 用 `line_pos_` + `memchr` 切行，`finalize` 处理尾部残余。**断流保全严格排除 `cancelled` 与 `idle_timed_out`**（空闲超时必须保留原超时失败契约，否则 `stalled SSE stream fails instead of hanging` 失败），保全时剥掉未完成 `tool_calls`、置 `finish_reason="length"` 与 `partial_stream_preserved: true`，`run_turn_impl` length 分支据此发流式中断提示不盲重试。
  - **CV 退避与候选门控教训**：`condition_variable::wait_until(lock, deadline, pred)` 的谓词**只有收到 `notify` 或到 deadline 才会重新评估**，光改外部 `atomic<bool>` 不会唤醒（实测卡满 5s 才醒）！正确做法：`ModelRunner::cancel_backoff()` 在 `backoff_mutex_` 锁内把 `backoff_cancelled_` 置 true 后 `backoff_cv_.notify_all()`（三个退避成员 `backoff_mutex_`/`backoff_cv_`/`backoff_cancelled_` 都必须 `mutable` 因为 `run_with_retries` 是 const），`Agent` 用 `active_runner_` 原子指针在 `cancel()`/`request_abort()` 里调它。门控 `same_provider_route`（`a.starts_with("kimi") == b.starts_with("kimi")`）只拦同 provider **400/401/402** 切候选；**503 无论同 provider 还是跨 provider 都必须允许切候选**（`test_jing_fallback.py` 503 主切备用与「切换到备用模型」文案有明确断言）。摘要走 `ModelRunner` 单候选 `ModelRunner` 实例（设 `apply_candidate_route` 更新 request model 与路由；默认 `invoke` 为空时直接走 `perform_openai_stream` HTTP，所以单测数摘要调用次数要用本地 HTTP 服务接摘要而不是 `model_` lambda——摘要本来就是绕过 `model_` 直走 HTTP 的设计）。
  - **NT-08 队列合并测试方法论**：合并只在 `write_queue.size() >= 4096`（行数上限）或字节 >8MiB 时触发。测合并**绝不能让慢端完全不读**——writer 会卡在 `write_line` 里不 pop 队列使行数恒为 4096，随后非 droppable 的 `assistant_message` 入队触发 overflow 把慢端判死踢掉（这是正确的防 OOM 设计），慢端只能读到 EOF 前内核残留的一小段数据。正确测法（`test_jing_rpc_stress.py` S4）：假服务分 150 批×200 段持续 `write+flush+sleep(0.01)` 发流，慢端从 t=0 起每 25ms `recv(32768)` 慢速持续读（慢于生产故队列堆满 4096 行触发合并，合并后行数只减不增，writer 持续 pop 使 `assistant_message` 入队时不再 overflow），断言**实收 `assistant_delta` 帧数 < 总段数**（证明合并分支确实执行过，本次实测 17656 < 30000）且拼接文本与期望逐字节相等。
- **R5/R9（存储异步与增量历史）**：
  - 防 AB-BA 死锁铁律：业务 worker 等写线程 barrier 提交时，写线程内部绝不反向调用业务层或抢 Agent 锁。
  - FTS 改 external-content 时 trigram 删除语法先在小表验证增删改搜一致；**按零兼容铁律直接递增 `PRAGMA user_version` 删旧库重建全新表，不保留旧 `session_state` 回退、不写迁移/备份逻辑**。主库 `ensure_schema` 历史 `ALTER` 与 `migrate_legacy` 已在 R4 删净；**R5 动归档时务必给归档库 `ensure_archive` 补独立 `user_version` 检查并删除其历史 `ALTER` 补列代码**（归档库不受主库版本检查管辖）。
- **R5（已完成的定稿实现要点与踩坑，供 R6+ 查阅）**：
  - **schema v3 与双库版本**：主库 `session_schema_version=3`（`PRAGMA user_version=3`），归档库独立 `archive_schema_version=3`（`PRAGMA user_version=3`）。归档库版本不符时 `ensure_archive()` 直接删 `archive/jing-archive.sqlite3*` 重建（不再写任何 `ALTER`），主库删库重建时也同步删归档库文件防孤儿映射撞键。归档业务 SQL 全部显式写 `archive.` 前缀（主库写 `main.`），但 **FTS5 的 `MATCH`/`bm25`/`snippet` 操作数不能带 `archive.` 或表别名**（实测报 `no such column`）——正确写法是 `FROM (SELECT rowid, ... FROM archive.archived_events_fts WHERE archived_events_fts MATCH ?) f JOIN archive.archived_events e ...`（`FROM` 带显式前缀，FTS5 操作数写裸表名）。另外 `UNION ALL` 各分支若要 `ORDER BY ... LIMIT`，必须用 `SELECT * FROM (SELECT ... ORDER BY ... LIMIT ?)` 派生表包裹再 UNION，否则报 `ORDER BY clause should come after UNION ALL not before`。
  - **external-content FTS 与 preview/text 分离（改查询前必读）**：`events`/`archived_events` 的 `text` 列现在存**完整全文**，新增 `preview` 列存展示预览（>16KiB 时的 `artifact_preview`）。展示读取（`load_current`/`read_entries`/`load_previous_entries` 3 处）已用 `COALESCE(NULLIF(preview, ''), text) AS text` 保持返回 `Entry.text` 为 preview 不变；新增读取展示 `events` 的 SQL 也要用这个表达式。4 张 FTS 全是 external-content 表由触发器自动维护（含 `WHEN old.col IS NOT new.col`），**严禁业务代码手动 `INSERT INTO *_fts` 或对 `*_fts` 执行普通 `DELETE FROM`**（external-content 普通 DELETE 会报错；整表重建用 `'rebuild'` 命令、优化用 `'optimize'`、一致性验证用 `'integrity-check'`）。`operations_fts` 只在 6 个索引列真变时才重建，`finish_operation` 更新 `finished_at` 不动 FTS。
  - **StorageActor 生命周期与锁纪律**：`StorageActor`（`session_store.hpp/.cpp`）是单后台线程执行器，`post(dedupe_key, fn)` 同 key 去重、`run_barrier(fn)` 同步屏障、`~StorageActor()` 自动 `stop()` join。**必须先析构/stop StorageActor 再销毁它任务引用的 `SessionStore`**：GUI `App` 在 `~App()` 首行 `stop()` 且 `storage_actor_` 声明在 `session_store` 之后（`app_window.hpp`），RPC `rpc_storage_actor` 声明紧跟 `store` 之后（`main.cpp`），均利用逆序析构保证安全。任务里捕获 `SessionStore*` 裸指针可以，但**绝不捕获 `App` 裸指针在后台调 UI 函数（如 `append_entry`）**。后台维护失败只打 stderr，UI 状态更新必须回主线程。
  - **历史落盘性能三原则（DB-03 实测教训）**：① `save_history_cas_merge` 和 `save_history_snapshot_for` 都已改成**单次 `dump()`**（`write_session_state_row` 第 5 参 `pre_dumped` 复用已序列化字符串）+ `last_saved_hist_fp_` FNV 指纹缓存同内容跳过重写；② **`save_history_snapshot_for(sid, hist, &needs_resync)` 把 dump/配对修复/ZSTD 压缩放在 `store_lock` 外做、锁内只写已压缩 blob 短事务，且不修改 store 全局 `history_`**（不串会话）——实测锁内只占 0.5~1.6ms；③ GUI 回合 worker 在 `state->finished.store(true)` 前调 `save_history_snapshot_for` 并置 `state->history_persisted=true`，UI `persist_agent_history()` 看到该标志直接 return（因此 UI 空闲时历史已落盘，同时 UI 主线程存储阻塞 P95 实测 **0.0513ms**）。若后台 `StorageActor` 跑大量全表 `sum(length(text))` 统计（`storage_stats()`）也会持锁卡人并引发非公平 mutex barging，**别把 `storage_stats()` 放进高频后台轮询**。
  - **写合批 `run_write_batch`**：`store.run_write_batch([&]() -> bool { ... })` 在最外层开 `BEGIN IMMEDIATE`/`COMMIT`，内部 `append`/`append_to`/`set_app_setting`/`begin_operation`/`finish_operation` 自动并入同一事务（`write_batch_depth_` 守卫），任一步返回 false 整体 ROLLBACK 并自动 `reload_sessions()`+`load_current()` 刷新内存缓存防脏 `entries_`。配合 `synchronous=NORMAL` 实测 100 轮工具往返 fsync 由 401 降到 27（14.9 倍）。
  - **归档两阶段与合并语义**：冷归档先写归档库（`INSERT OR IGNORE`+COUNT 校验）提交，再主库单事务插映射+`sessions.archived=1`+删源；thaw 先写回主库（`INSERT OR IGNORE`、保留原 `history_version`）删映射置 `archived=0` 提交，再删归档副本；`reconcile_archive_state()` 在 `open` 时清理与主库 seq 重复的归档行和孤儿映射。`delete_session_tree` 现在会清光归档 4 表+映射+FTS（`test_jing_session_delete.py` 已改为验证归档清零且 `backups` 保留）。`session_merge_json` 走 `merge_events_atomic`（单事务写 `events`+幂等键 `app_settings` 键前缀 `session_merge_done:`+追加一条带 `merged_context:true` 的 user 参考消息进目标模型 `history_`），模型也能看到合并内容且不会重试重复插入。
  - **前人经验来源（调研入库）**：SQLite FTS5 官方文档（<https://www.sqlite.org/fts5.html>）确认 external-content 同步靠触发器、trigram tokenizer 少于 3 字符的子串查询不匹配（本地 Python sqlite3 实测 `MATCH '"后端"'` 返回空，故 1~2 字走索引 `instr` 而 ≥3 字走 trigram FTS）；SQLite WAL 并发与 `synchronous=NORMAL` 经验（<https://www.sqlite.org/forum/info/ae41cf11fa83ce80?t=h#1> 与 <https://mefmobile.org/5000-inserts-sec-in-sqlite-thread-safe-connection-pooling-and-wal-mode/>）确认 WAL 单写者、读者不阻塞写者、`synchronous=NORMAL` 只降低掉电最后事务持久性而绝不损库，对应本项目 R5 从 `synchronous=FULL` 降 fsync 的设计依据。
- **R6（已完成的定稿实现要点与给 R7/R8 的交接）**：
  - **进程回收（TL-01）**：`src/unix/unix.cpp` `run_shell` 现在设置 `PR_SET_CHILD_SUBREAPER`（`ensure_child_subreaper`），并维护本 shell 的 `tracked`（pid+start_time）后代列表（BFS 沿 `/proc` ppid 收集，已在 tracked 中的 pid 即使被 reparent 给景也继续跟踪）。发信号前核对 `/proc/<pid>/stat` 第 20 字段 `start_time` 防 PID 复用误杀；`reap_tracked_pids` **只对 tracked 内具体 pid 调 `waitpid`**，绝不 `waitpid(-1)` 以免抢走其它并发 ShellJob 的子进程状态。循环条件为 `while (out_open || err_open)`（管道 EOF 才结束），超时/取消即使 `reaped` 也会 SIGTERM→200ms→SIGKILL 升级。`Capture.truncated` 只由字节超上限置位，强关读端不再误标。管道全为 `pipe2(O_CLOEXEC)`。**给 R7/R8 提示**：unixd 远端 shell 执行（`src/unixd/main.cpp`）有自己的运行循环和 cgroup 处理（含无条件 `cgroup.kill` 会杀故意留的守护问题），R7/R8 改 unixd 时可复用这里的 `/proc` 树追踪与 start_time 校验思路；TL-03（unixd 队列满杀任务和 `shell.poll` 属主）按计划属于 **R8**。
  - **自建工具前缀稳定（TL-04）**：没采用硬回合冻结（会撞 `agent_test.cpp` 同回合下一 step 新建工具可见的测试），而是 `ToolStore::reload` **保留已有 `tools_` 原顺序、新增追加末尾**（mtime/size 签名未变直接微秒短路）+ 描述去 `(vN)` + `Agent::dynamic_tools` 按 `tool_store_->revision()` 缓存自建段。只改脚本时 `tool_update` 不改 schema，工具表字节完全不变；新建工具只往末尾追加。真实 API 实测两种情况下轮前缀命中率 97.71% / 97.40%。
  - **审批 label 与超时（TL-05）**：`approval_` 回调参数只供展示与信任匹配（GUI `request_approval_for` 只画出来和存 `trusted_approval_commands_`，不执行它），实际执行的是 `run_shell` 自己的 `command`。因此 `run_tool_script` 用 `pending_tool_approval_label_`（RAII guard 清除）让 `approval_` 收到「工具名+脚本哈希+入参+脚本正文」固定串（不含自增 args 路径）：同脚本信任一次即命中，改脚本自动失效。只读模式禁用自建工具与 `/bin/bash script` 调用保留。
  - **统一 24K 预算与两层格式桥（TL-06，改这里前必读）**：`max_tool_output_chars = 24000` 与 `memory_service.cpp` `preview_threshold = 24000` 对齐。`shell_result_text` 输出**纯文本** `exit_code:...\nartifact_id: <id>...\nstdout:\n...stderr:\n...`（超预算时按两流比例分配头尾截断预算，只存 1 份原文 blob），这保留了 `agent_test.cpp` 对 `artifact_id:`、`字节已省略`、`artifact_read` 文本断言。入 `history_` 前 `tool_result_preview` **先做已定型检查再做 size<=24000 判断**（顺序不能反，否则 ~23.6KB 的定型文本会被 `size<=24000` 提前放行）：已含 `\nartifact_id: ` 的纯文本只**提取 id 封装 JSON**（`artifact_id`/`preview_head`/`preview_tail`）**绝不重新 `put_artifact`**，从而满足 `test_jing_rpc.py` 大结果必须收到 `"artifact_id"`+`"preview_head"` JSON 的断言。`inline_text_limit` 现为 32KiB。
  - **后台 job 持久化与锁禁忌（TL-07）**：后台 ShellJob 通过 `settings_.job_store_create/finish/recent` 三个可选回调写入 `jobs` 表（`kind="shell"`、`call_id=内存 job.id`），`shell_jobs` 工具返回额外带 `persisted_jobs` 字段。`App::refresh_jobs_snapshot`（`app_panels.cpp`）在合并 `recent_jobs(40)` 时已加过滤跳过 `call_id` 匹配内存 `jobs_snapshot_` 的 `kind=="shell"` 行（防止同一 job 显示两行破坏 `1/1` 计数，重启后内存空时 DB 历史 shell 记录正常显示）。**铁律：`Agent::reap_idle_jobs()` 内部自己加 `jobs_mutex_`（非递归 std::mutex），绝不能把它放在已持有 `jobs_mutex_` 的 `{}` 锁块内调用**（曾因放在 `jobs_[id]=job` 锁块内导致自死锁卡死 `jing.agent`）。
  - **fs 与备份队列（TL-08 部分、TL-09、TL-10）**：本地 `replace_in_directory` 有 `expected` 参数在 `renameat` 紧贴前做 `fstatat` 末检（错误文案含「被其他写入修改」），`FileProvider` 基类新增虚方法 `replace_checked`（默认退普通 replace，本地 override）；`fs_write` 非空文件无 `offset` 键拒绝。剩余 **TL-08 的远端 socket 复用与远端 `unixd` stage rename 窗口、TL-03 unixd 队列/属主问题全部留 R8**（远端 unixd 在 R7/R8 处理，R7 先按原计划做 UX-01/02/03/05/06/10）。`scan_recent_processes(limit)` 在 `src/unix/process.hpp`（内部头非 ABI）供 Jing 和 unixd `process.list` 共用。
- **R7（已完成的定稿实现要点与给 R8 的交接）**：
  - **监听 socket 非阻塞是内层 drain 的前提（踩坑）**：unixd 监听 socket（`create_listener` 里的 `const int fd = ::socket(...)`，当前约 3471 行）已改 `SOCK_NONBLOCK`、`backlog=128`；`accept` 改成内层 `for(;;)` drain 到 `EAGAIN` 后回外层 `poll(listen_fd,200ms)` 并每轮跑 `reap_finished_clients`/`sweep_finished_sessions`。**禁忌：千万别把内层 drain 用在阻塞监听 socket 上**（`create_listener` 里前面那个 `SOCK_STREAM | SOCK_CLOEXEC` 是 probe 客户端 socket 不能动！曾因把 probe 改成 NONBLOCK 而监听 socket 仍阻塞，导致 drain 卡在第二次 accept4 使 sweep/TTL 不执行）。运行期 accept/poll/EMFILE 错误一律退避 continue，只有信号置 `stop_requested` 才退出 main 返回 0。
  - **锁与文件结构（改 R8 协议时保持兼容）**：`RemoteFileSet` 文件锁现在是 `locks`（handle→canonical key 字符串）+ `locks_by_key`（key→`LockSlot{fd,count}` 可重入计数），析构按 `locks_by_key` 每 fd 关一次；`file.lock` 支持可选 `timeout_ms`（默认 5000ms），超时返回 `send_file_error(..., EBUSY)`，等待中 `peer_closed(fd)` 返回 true 时 handler 返回 `false` 断开该连接。R8 多路复用 `req_id` 并发时**同一连接请求不再单线程串行处理**，届时 `RemoteFileSet`（`files`/`directories`/`stages`/`locks` 这些 `unordered_map` 非线程安全）**必须加自己的互斥锁保护**，不能依赖现在的「每连接单线程串行」假设！
  - **`fs_open` NONBLOCK 与 procfs EOF**：`src/unix/file.cpp` `open_file` 内部用 `O_CLOEXEC|O_NONBLOCK` 打开后立即 `fstat` 只放行 `S_ISREG`/`S_ISDIR`（FIFO/设备直接 EINVAL 拒绝），随后 `fcntl` 清 `O_NONBLOCK`（公共 flags 枚举与 ABI 不变，现有 `libliui_unix_file_open` 调用方自动受益）。`libliui_unix_file_read` 对 `st_size==0` 的虚拟文件按 `received==0` 判 EOF。
  - **会话与 shell.input（UX-06）**：`handle_session_input` 在 `session->mutex` 内只校验 + `fcntl(F_DUPFD_CLOEXEC)` dup 写 fd 后立即放锁在锁外写（RAII `FdGuard` close），`eof` 非 PTY 关闭主 fd 回短锁内。`sweep_finished_sessions` 用快照 + `try_lock`，`sessions_mutex` 锁内绝不用阻塞 `lock_guard` 拿 `session->mutex`（其它 `sessions_mutex` 持锁点本来就不嵌套 session 锁，保持这一纪律）。
  - **cgroup release 与 unit 实测结论（UX-03/UX-10）**：`release_shell_cgroup(path, kill_remaining)` 只有 `kill_remaining=true`（超时/取消/stop）才写 `cgroup.kill=1`；正常完成传 false 时把残留 pid 尝试写回父 `cgroup.procs` 再 `rmdir` 保后台守护不死。**unit 实测铁律**：`ProtectSystem=strict` 下 `/home` 可写（未设 ProtectHome），但**当 `PrivateTmp=no` 时 `/tmp` 在 strict 下默认只读**——必须配 `ReadWritePaths=/tmp` 才能让 `/tmp` 既非私有隔离又可写（已实测）；`Delegate=yes` 必须配**去掉 `ProtectControlGroups=yes`** 才生效。unit 测试用 `systemd-run --user --collect` 或测试脚本内 `stop` 清理，绝不碰用户正式 unit。
  - **R8 重点预告与测试预期**：R8 范围 UX-04（断连保活进 grace）、UX-07（stat 路径/`directory.next`/fs_watch 轮询 RPC 放大）、UX-08（NDJSON `read_line` O(n²) erase 与 100ms 空醒、流式 timeout_ms=0）、UX-09（pipe CLOEXEC/spawn/cgroup attach/machine-id/hello/commit 重读 ≤64MiB）、UX-11（本地 cgroup/客户端超时重连）、TL-03（unixd 队列满杀任务与 `shell.poll` 属主共享队列互偷）。**注意现有测试冲突**：`tests/unixd/test_unixd.py` 和 `test_unixd_multiclient.py` 目前明确断言「owner 断开立即杀子进程/移除 session」（UX-04 现状）——R8 按零兼容铁律改 `libliui-unix/0.2` 断连保活 grace 协议时，**同步更新这两个测试为「断连进 grace 不杀任务、resume_token+offset 续拉成功；超时 grace 后才回收」的新契约，并新增旧 0.1 版本握手明确报错拒绝测试**（R8 计划明写不留 0.1 shim，破坏性改 `libliui_unix` 时升 `SOVERSION` 并同步重编所有调用点）。
- **R8（已完成要点与给后续批次的交接）**：
  - **0.2 二进制帧格式（R11 Agency 0.2 可参照思路）**：32 字节定长小端头 `magic('JUN2') u32 | version u16=2 | type u16(1 req/2 resp/3 event/4 cancel) | flags u32 | req_id u64 | json_len u32 | body_len u64`，定义在 `src/unix/wire_protocol.hpp`（header-only inline，纯内部）。首帧必须 `hello` 且 `protocol="libliui-unix/0.2"`、`capabilities` 含 `mux/raw_payload/resume`；服务端返回 capabilities 也含这三项。0.1 NDJSON 连入回首行错误 JSON 后断开（不是 0.1 栈）。
  - **C ABI 与 SOVERSION 现状**：`libliui_unix` 单独 `SOVERSION 1`（产物 SONAME `liblibliui_unix.so.1`，注意双 lib 前缀 `liblibliui_unix`；只改了这一库没改 `project(VERSION)`，其它库 SOVERSION 仍是 0）。`include/libliui/unix/unix.h` 新增 `libliui_unix_client_request_binary`（裸 payload 收发，`out_payload` 也用 `libliui_unix_text_destroy` 释放）。`request_json` 只返回内层 `result` JSON，若响应有非空裸 body 会在 JSON 里附 `payload_base64` 兜底；要高效裸字节请用 `request_binary` 或专用 `file_*`/`shell_run*`。内部导出的 3 个 `libliui_unix_internal_*` 声明在 `src/unix/shell_internal.hpp`（带 `__attribute__((visibility("default")))`——hidden visibility 下只写进 `.map` 不会导出！），`tests/unix/expected_unix_abi.txt`（52 个）含它们。
  - **unixd 内部线程模型**：`serve_client` 单 reader 线程读帧（thread_local `t_req`/`t_reply_payload`/`t_reply_sent` 让原有 30 个 handler 的 `send_error`/`send_result` 调用原样工作）。快 op 走每连接 4 个 worker 线程，`file.*/directory.*` 在 `handle_request` 里持 `files_mutex`（recursive_mutex）串行保护 `RemoteFileSet`；`file.lock`/`shell.poll`/`shell.run`/`shell.input`/`journal.query`/`fs.watch_poll` 在独立慢线程跑并检查 `cancelled`。**断连清理顺序：先 close_now → 置 queue_stop → detach_connection_sessions → join 全部快/慢 worker → 再析构 files（RemoteFileSet），切勿在 worker 未退出时析构 `RemoteFileSet`！**
  - **session 游标与三级缓冲**：`offset` 就是事件序号 `seq`（从 1 起）。客户端每次 `shell.poll` 传当前 `offset`，服务端在锁内先 `ack_and_gc_session_locked(offset)`（释放 `<offset` 的 L1/L2 数据并低水位解除 `read_paused`）再非破坏读取 `>=offset` 的数据返回 `next_offset`。新写的 `shell.poll` 客户端必须保存并推进自己的游标（不要用破坏性 pop 思维改回弹队列）。`resume_token` 是属主唯一凭证，绝不能去掉。
  - **景侧注意**：`RemoteFileProvider` 持 `pool_`（默认 4 条池连接，env `JING_REMOTE_UNIXD_POOL_SIZE` 4~8）；句柄/锁/stage 绑定某条池连接（持 `shared_ptr<ServiceClient>` 保活）。景远端 `fs_edit` 的 `root` 是 `file_workspace_root`（远端 unixd `environment` 的 cwd），测试里起 unixd 要把 cwd 设为远端 workspace，否则报 `beneath 路径要求绝对 root 和 path`。景 `shell` 工具默认 `observe_ms=2000`（2s 前台窗口超时转后台 job），测试跑超 2s 命令需显式传 `observe_ms` 或接受转后台（`test_jing_remote_resume.py` 传了 `observe_ms:20000`）。
  - **测试工具 `tests/unixd/wire02.py`**：提供 `WireClient`（后台 reader 按 req_id 分发、自动管理 shell token/offset、自动填 `*_bytes` 便利字段、`rpc_count`/`tx_bytes`/`rx_bytes` 计数）。注意它有后台 reader 会自动消费 socket——测服务端 send 超时时必须用原生 `socket.socket`（参照 `test_unixd.py` `check_send_timeout`）。另外 0.2 首帧强制 hello，`WireClient(hello=False)` 后第一帧发非 hello 会被拒绝并关闭连接。
  - **R9 范围提醒**：R9 为存储事件溯源与增量历史批（DB-02、DB-07、DB-10、G1），动 SQLite schema 时按零兼容铁律递增 `session_schema_version`（当前 3，归档 `archive_schema_version=3`）删旧库重建，禁止迁移补列 SQL；R5 已建 StorageActor/external-content FTS/`run_write_batch`/`usage_ledger`，改动前先读 HANDOFF R5 段与 `AGENTS.md` R5 条目。
- **R9（已完成的定稿实现要点与给 R10~R12 的交接）**：
  - **schema v4 与三新表**：`session_schema_version=4`、`archive_schema_version=4`（旧库直接删重建并同步 `remove_all` 主库 `blobs/` 与 `archive/blobs/`；归档库版本不符删除时也清 `archive/blobs`）。主库新增 `session_messages(session_id, msg_seq, msg_id, role, content_json, is_barrier, barrier_kind, created_at, PK(session_id,msg_seq))`（FK 级联删会话）、`history_snapshots(snapshot_id PK, session_id, msg_seq, kind, base_history BLOB, history_version, created_at)`、`artifact_refs(artifact_id, ref_kind, session_id, item_key, created_at, PK(artifact_id,ref_kind,item_key))`；归档库新增 `archived_session_messages`、`archived_history_snapshots` 与 `archived_session_state` 同两列。`session_state.history` 只写字面量 `"[]"` 占位，不再存全量历史 blob（测试直读模型历史请用 `tests/jing/history_replay.py` 的 `read_session_history(conn, sid)`，它支持用本机 Python 已装的 `zstandard` 模块解 JZ2 快照）。
  - **增量落盘 `append_or_barrier_tx` 口径**：纯追加（公共前缀 == 磁盘条数）只 INSERT 新增行并同事务 `register_artifact_refs_tx`；前缀被改（compact/截断/重写）写一行 `is_barrier=1` 标记行并向 `history_snapshots` 写入**压缩后的完整目标历史**（ZSTD JZ2 `compress_history`）并切换 `base_snapshot_id`（注意：compact 会原地瘦身保留尾部 tool content，因此屏障基线必须存压缩后的完整目标历史，不能只存前缀！）。重放 = 当前 `base_snapshot_id` 的完整 `base_history` + `session_messages WHERE msg_seq > snapshot.msg_seq AND is_barrier=0 ORDER BY msg_seq`，最后跑 `repair_tool_pairing`。**指纹缓存 `persisted_msg_hashes_` 必须绑 `persisted_hash_version_ == cur_version`**，不匹配先从 DB 重放磁盘历史算 prev_hashes（否则跨实例分叉 diff 出错）；hash 向量在拿 `store_lock` 前预计算传入（10MB 历史 P95 0.0478ms，锁内算曾高达 81ms）。冲突保留 disk 时 `force_version_bump=true` 只 UPDATE `history_version+1` 不插新行。内容完全没变（hash 向量相等且不 force bump）零写入不升版本。
  - **写者 flock 与单写者路由边界（改动 main.cpp 启动流程前必读）**：`SessionStore::open` 在任何 `sqlite3_open_v2` 前抢 `<root>/jing-writer.lock`（`writer_flock_` 为 `shared_ptr<FlockGuard>`，析构与移动赋值**必须先 `close_session_db(db_)` 再 `writer_flock_.reset()`**，顺序颠倒会放锁后仍在关库）。`FlockGuard`（`examples/jing/file_locks.hpp`）进程内按 canonical 路径共享 `FlockState`，**registry 命中条件必须带 `existing->owner_pid == ::getpid()`**（否则 fork 子进程继承缓存误判已持锁绕过跨进程 flock！），fd 带 `O_CLOEXEC` 防子进程继承。抢锁前的探测**只能用 `SQLITE_OPEN_READONLY` + `PRAGMA query_only=ON`**（见 `read_setting_readonly`），绝不能再写 `SessionStore::open` probe（曾因 probe 撞写者锁导致走不到原 `jing.lock` 分支使 `jing.instance` 失败）。当前单写者路由：`--serve` owner 监听 `rpc-server.sock`，后来 `--mode rpc` 撞锁后自动 relay（`jing.shared_state` 已断言 local 进程无 `jing.sqlite3*` fd）；GUI 本地 client 通过 `local_daemon_client` 接 daemon；**若普通 GUI 先直写打开（无 rpc-server.sock），后来的无 socket 可接进程会明确报错退出而非双写**——这是单写者硬约束的预期边界。R11/R12 若要多 GUI 实例共享 owner，应让 GUI 统一连本地 daemon RPC 而非直开 `SessionStore`。
  - **artifact_refs 与 GC**：登记入口在 `append_or_barrier_tx` 同事务（收集 32hex id 需先查 `artifacts` 存在才插入）；`delete_artifact`、`gc_unreferenced_artifacts(grace_ms)`、冷归档 `hot_refs` 均查 `artifact_refs` + 主/归档 `events.artifact_id`（GC 还查 `jobs.result`）。后台 GC 挂在 `archive_idle_sessions` 入口（10min 节流、env `JING_ARTIFACT_GC_GRACE_MS` 默认 3600000ms），物理 unlink 在 `store_lock` 释放后执行。配额满时 text 全文保留在 events.text（FTS 可搜），preview 列才放提示；text 去重先于配额检查。
  - **DB-10 备份与合并队列**：`FlockGuard` 锁文件用固定同级路径 `git_repo_flock_path(repo)=<repo>.lock`（bare 库轮转 rename 不影响锁 inode）；state 备份用独立 `<source>/.state-backup.lock`（与 git 锁分离，勿合并——`job_service_test` 有并行断言），`create_state_backup(state_root, dest_root, store_guard)` 传 store 指针时在锁内用 `sqlite3_backup_init` 导出同连接 main+archive 并立即克隆 blobs（reflink），调用点已传 store。回合 `before_tool` 走 `examples/jing/tool_checkpoint_merger.hpp`（回合线程只 submit 不跑 git，后台 jthread 合并提交，析构排空）。`tool_requires_checkpoint` 在匿名 namespace，外部判断变更类工具用公开包装 `jing::is_mutating_tool_for_checkpoint`。
  - **R10 指引（模型网络常驻连接池与高速流解析批：NT-05、NT-06、NT-07）**：范围见审计第 4/6 节 R10 行——① `src/net/http.cpp` 常驻 `CURLM` + reactor 线程、按 origin/凭据池化 keep-alive/easy、`curl_share` 共享 DNS、H2/TLS 复用、禁 `Expect: 100-continue`；② `include/libliui/net/http.h` 直接加 `connect_timeout_ms`/`idle_timeout_ms`/`capture_body`/`on_headers` 与 eventfd 异步流句柄 C API（取消 <10ms），**只升 `libliui_net` 自身 `SOVERSION`（当前是 0 升 1，切勿改 `project(VERSION)` major 以免把 32 个库 SOVERSION 全升）**，不写旧符号 shim，同步 ABI 快照/expected abi/LLM-API-INDEX；③ SSE 轻量字段提取减少全量 DOM 与 tool dump；④ 按 16ms 或 4KB 合批 delta 且 `tool_call_delta` 纳入 `delta_only_batch`；⑤ 采集 DNS/TCP/TLS/TTFB 指标入台账。**保持 R4 已验证契约不变**：非 2xx 只收完整错误 body 绝不喂 `on_chunk`；`on_chunk` 主动返 false 导致的 `CURLE_WRITE_ERROR` 归正常短路完成；空闲超时 `idle_timed_out` 不触发断流保全（必须保留超时失败契约，`stalled SSE stream fails instead of hanging`）；真断流保全剥未完成 tool_calls 置 `finish_reason=length`；CV 退避取消必须锁内置 flag 后 `notify_all`；同 provider 门控只拦 400/401/402 绝不拦 503（`test_jing_fallback.py` 依赖 503 切备用）。验收目标：同 origin 连续 20 请求新建 TCP/TLS ≤2、空闲取消到回调退出 <30ms、capture_body=false 生效、SSE 大流量 CPU 下降且逐字节无损。
- **R10（已完成的定稿实现要点与给 R11/R12 的交接）**：
  - **常驻 CURLM reactor 铁律（改 `src/net/http.cpp` 前必读）**：进程级单例 `Reactor`（函数内 static 懒初始化），**所有 `curl_multi_*` 调用只允许在 reactor 线程执行**，跨线程通信只有两条路：① `inbox_` 队列（mutex 保护）投递新 `shared_ptr<Job>`；② 往 `wake_efd_`（`eventfd(EFD_NONBLOCK|EFD_CLOEXEC)`，作为 `extra_fds` 传给 `curl_multi_poll`）写 8 字节计数立即唤醒 poll。不要用 `curl_multi_wakeup`（受 libcurl 编译宏 `ENABLE_WAKEUP` 约束），**也绝不要给 `curl_multi_poll` 传负数 timeout（返回 `CURLM_BAD_FUNCTION_ARGUMENT`，曾因此空闲时掉进 2ms sleep 忙转）**——现在空闲 poll 超时设 10000ms、有活跃任务设 5ms。所有 `curl_multi_remove_handle` 都只能在 reactor 主循环（脱离 libcurl 回调栈后）调用，**绝不可在 `write_body/write_headers` 回调内调用**；`curl_multi_info_read` 返回的 `CURLMsg*` 在 remove 后失效，必须**先拷出 `msg->data.result` 再 getinfo/remove**。连接缓存与 DNS 由同一 CURLM 跨 easy handle 共享，另配带锁回调的 `CURLSH` 共享 DNS 与 SSL_SESSION；easy handle `curl_easy_reset` 归还池（≤32）。
  - **用户回调线程模型与结果语义**：同步 `perform`/`http_stream` 的用户 `on_chunk`、`on_headers` 和 `cancel` 谓词**全部在调用者线程执行**（reactor 只 push 字节进 `job->items` 队列并 notify CV，调用线程 swap 出 batch 后按序回调）——上层 `perform_openai_stream` 状态机无需改线程模型。结果码区分：`aborted_by_cancel`（cancel 命中/async_cancel）返回 `LIBLIUI_RESULT_PLATFORM` 非 OK；纯 `caller_stop`（`on_chunk` 返 false 短路）返回 `LIBLIUI_RESULT_OK` 带已收内容。`capture_body=false` 只跳过 2xx SSE 的 body 缓存，非 2xx 错误体与非 SSE JSON 仍写入 `out_response->body`（非流式 `perform` 永远捕获 body）。
  - **R4 契约严禁改动（R10 实测踩坑）**：`perform_openai_stream` 的 `on_chunk` **必须保留收到 `[DONE]` 或流内错误立即 `return false` 短路**——R4 专门测试 `R4 [DONE] short-circuits stream immediately without hanging for server close` 硬要求立即返回不等 close（曾因试图为 H1.1 复用改为读完 EOF 撞挂这条测试）。H2 下 remove 单流本就不关 TCP（线上实测 3/3 模型请求 `new_connects=0` 复用 H2 连接），非 2xx 绝不喂 `on_chunk`、`idle_timed_out` 不触发断流保全。
  - **http.h ABI 与异步 eventfd 句柄**：`libliui_net` 已升 `SOVERSION 1`（SONAME `liblibliui_net.so.1`）。`libliui_net_request` 尾部新增 `connect_timeout_ms/idle_timeout_ms/capture_body/on_headers/header_userdata`，`libliui_net_response` 尾部新增 6 个计时/连接字段；旧 `struct_size`（≥offset(cancel)）仍可读且不读新字段。异步 API：`libliui_net_async_start/event_fd/read_event/cancel/destroy`，事件类型 1=chunk、2=done、3=header；队列与 eventfd 计数在 `AsyncState` 锁内严格配对（push 一次 write(1)，read_event pop 一次 read 一次）；fd 只在 `~AsyncState()` 里 close 防早关。R10 顺便加了 `usage_ledger` 6 计时列使 `session_schema_version=5`（主库版本变化时 `SessionStore::open` 会自动同步删归档库重建，无遗留问题）。
  - **SSE 词法快路径与合批**：`ChatCompletionStream::process_event_fast` 必须先收齐到局部临时缓冲、词法全过且未遇白名单外键才提交（遇 `usage/error/title/server_tool_*` 返回 false 走原 DOM 解析）；`make_tool_delta_json` 键序严格字典序与 `nlohmann::json::dump()` 字节一致。合批器在 `examples/jing/delta_coalescer.hpp`（throttle 非 debounce），只接在 `run_bridge_model`（`run_once` 后立即 `flush_now()`）——**不要放进 `perform_openai_stream`**（`agent_test` 有 `content_deltas == 2` 直连次数断言）。GUI `delta_only_batch` 已含 `tool_call_delta`。`web_search` 多 query 已改 `std::async` 并发按原顺序汇总。
  - **R11 指引（Agency/LAP 0.2 真推送、背压、租约与虚拟化批：AG-01~AG-08）**：范围见审计第 4/6 节 R11 行（① server fd 入 sd_event 或独立 IO 线程 epoll 去 16ms pump/sleep、`wake_ui` 原子合并；② `observe.desktop` 长等待移出 UI 异步回响应；③ 协议切 `libliui-agency/0.2` 握手强校验版本与能力位不留 0.1 双栈，订阅主动推送、通知队列与响应队列分离、游标入出站队列后推进、溢出必发 `events.dropped` 或强制快照重同步；④ 4MiB 单响应上限+暂停 fd recv 内核背压、断开前 `close_after_flush` 写完响应、写缓冲去 O(n²) erase；⑤ include 过滤与字段 diff、大 blob 二进制帧/零拷贝块；⑥ 写租约 `session.lease_acquire/release`（token+可选 expected_seq）、`serve_unix` 非阻塞写超时；⑦ World 批量增删一次重建索引、`action_details` 预解析缓存、先判 dirty 再 layout、消息节点视口虚拟化；⑧ 远端 `RemoteSessionLink` writer 队列异步化、stop 先 shutdown 限时 join 后 SIGKILL、fork 改 posix_spawn）。**两个特别预警**：① **切 `libliui-agency/0.2` 必须同步改客户端与全部测试里的协议串**——`scripts/lap` 第 38 行写死了 PROTOCOL 版本常量，测试脚本与文档示例里原先也写了 0.1（R11 已全仓 61 处统一替换为 libliui-agency/0.2 并强校验拒绝 0.1，实测全绿）；② 若改 `include/` 下 agency C ABI（如加租约/订阅接口），按零兼容铁律升对应库（`libliui_agency` 等）自身 `SOVERSION`（当前为 0 升 1，**勿改 `project(VERSION)` major**），同步对应 expected_abi/abi_headers 快照与 `docs/LLM-API-INDEX.md`，并跑对应 C ABI 测试。验收硬指标：纯订阅不发请求 50ms 内收主动推送；慢客户端积压与批量 pipeline 不丢响应不静默漂移；大 after_seq 桌面观察期间 UI 不冻结；无租约第二客户端写被拒；切会话投影节点 O(可见数)。
- **R11（已完成的定稿实现要点与给 R12 的交接）**：
  - **协议与 ABI 基线**：线协议 `libliui-agency/0.2`（hello 强校验版本与可选 features 数组 [push/lease/diff/blob_chunk]，0.1 或未知 feature 返回 -32602，全仓 61 处含 `scripts/lap` 第 38 行 `PROTOCOL` 已切 0.2）。`libliui_agency` 与 `libliui_agency_host` 各自 `SOVERSION` 0→1（根 CMakeLists 写死 SOVERSION 1，未动 `project(VERSION)`，其余库 SOVERSION 不变）。新增 C API：`libliui_agency_server_set_fd_listener`（与 `server_serve` 互斥）、`libliui_agency_server_flush_notifications`、`libliui_agency_world_remove_nodes_batch`、`libliui_agency_world_set_desktop_observe_async_handler`，`include/libliui/agency_host/host.h` 加 `libliui_agency_host_server` getter；4 份 expected_abi/abi_headers 与 `docs/LLM-API-INDEX.md` 已同步。C 头文件若用 `bool` 必须补 `#include <stdbool.h>`（C 编译单元否则报错）。`session_schema_version` 仍为 **5**、归档仍为 **4**。
  - **server 双队列、游标提交与背压（改 `src/agency/agency.cpp` 前必读）**：每客户端拆 `resp_q`/`note_q` + 偏移 `resp_pos`/`note_pos`（写侧按偏移发送后定期 compact，别回退到 `erase(0,n)`）。响应单条上限 4MiB（超限把该条响应换成 -32002 小错误行进 `resp_q`，不关闭连接；通知不走单条 4MiB 上限）。总积压 16MiB 高水位置 `read_paused` 去掉该 fd 的 POLLIN/recv 内核背压，4MiB 低水位恢复（迟滞防抖动）。`close_after_flush` 粘滞置位后停收新请求、丢弃尚未开始写的通知但保留半写帧写完、写完 `shutdown(SHUT_WR)` 半关写并等读到 EOF 或超时（5s 无进展 / 15s 绝对）。`handle_client` 直接 `protocol.handle` + `peek_notifications`→入 `note_q`→`commit_notifications`（**先成功入出站队列再推进游标**），绕开 `handle_json` 的三次 parse/dump。溢出用既有格式：外层 method=`observe.event`、params.type=`events.dropped`、changes 含 from_seq/to_seq/`snapshot_required:true`（**不要改成顶层 method=`events.dropped`**，会撞 `core.agency_world` 原断言）。
  - **ServerWake fd 生命周期与锁纪律**：`World` 持 `weak_ptr<ServerWake>`（内含 mu 与 fd），节点增删或 `emit_event` 在锁外末尾调 notify_world_changed 在 ws->mu 锁内写 wake_fd；`server_destroy` 在**同一把 mu 锁内**先置 ws->fd=-1 再 close——这样避免 server 析构后 fd 号被内核复用给无关文件被误写（切勿去掉 mu 直接 close）。fd_listener 差异同步顺序：**先报消失的 active=false 再报新增/变化的 active=true**（防同号 fd 重 accept 后误删新 watch）。
  - **租约语义**：租约存共享 `World`（token 32hex getrandom + steady_clock TTL + lease_epoch）；`lease_acquire`/`lease_release` result 同时含 `token` 与 `lease_token`（同值，方便不同客户端习惯）。写门禁查 `params` **顶层**的 lease_token/token 与 expected_seq（不在 params.args 里）；**默认无人持租约时不限制写**（否则几十个旧单客户端测试会被自己挡死）；`~Protocol()` 自动释放本 session 租约。
  - **景侧异步观察、主循环挂载与踩坑**：① 景不再起 16ms `agency_pump_`/`scroll_pump_` 线程；server fd 经 `libliui_agency_server_set_fd_listener` 用 `application->watch_fd` 挂进主循环 sd_event，**fd 回调里绝不在 EventSource 回调栈内 cancel/重建自身 source（自析构 UB），只做原子合并 post `agency_poll_task`**；`agency_poll_task` 必须**先 if(world_dirty_) sync_world() 再 libliui_agency_host_tick**（否则 observe.snapshot 拿到旧 World）。② `add_timer` 周期重排相位锚定 `next_due`：`source` 已 `emplace(..., std::move(source))` 移空，之后**必须用裸指针 `raw->next_due` 而非 source->next_due`**（曾因解引用移空的 shared_ptr 触发滚轮 SIGSEGV si_addr=0x38）。③ `observe.desktop` 后台线程只做等帧（持 lifetime_token_ 弱引用 + 锁内拷 session 指针），拿到帧 `application->post` 回 UI 线程用 `thread_local t_prefetched_frame`（RAII 复位 guard）走原编码/OCR/存库后经 `AsyncMailbox` 投递已序列化响应（后台线程**绝不触碰已析构 Protocol**，AsyncMailbox 由 server 持有并在 server 循环取出放 resp_q）。④ `libliui_desktop_session_close` 先置 closing + notify_all 再等 `active_waits==0`（上限 2s）才 delete，防后台并发 wait_frame UAF。⑤ Event.changed_fields 只存字段名用于 diff，**不要把 diff 塞进 changes JSON**（会改变 8MiB journal 裁剪边界字节数）。
  - **RemoteSessionLink 与测试坑**：writer 线程从 `write_queue_` 取行写 pipe；stop 顺序是置 stopping_→关写 CV→write_fd_.exchange(-1) close 发 EOF→join writer→SIGTERM 500ms 轮询 waitpid(WNOHANG)→SIGKILL+waitpid→join reader→close read_fd_；reader 用 poll(100ms)+非阻塞 read 不用阻塞 getline（防孙进程持 stdout 写端卡死 join）。**纯推送客户端测试必须用后台 reader 按 response.id 路由响应、method 通知独立入队**（旧 test_jing_agency.Agent.call 读首行当响应会被推送帧插队打乱）；LAP `command` 返回值在 `response["result"]["result"]`（外层 result 是协议结果含 seq，内层 result 才是命令返回）。虚拟 KWin wrapper **不要手动 export LIBLIUI_EXPECT_PNG=1**（会污染期望 PPM 的测试）；`acceptance.canvas_agency` 的 demo 离屏 capture 固定 900x520（原测试写死 1350x780 是旧 1.5x 缩放残留，已改为按 900x520 比例校验）；`ui_agency.preview` 的 quit-after-ms 为 8000，原 wait(timeout=7) 在 LAP 提速后会在 1.09+7=8.09s 早于清理完成，已放宽到 10s。
  - **R12 交接（最后一批：可观测性、异步日志与全量压测基线批：NT-09、DB-10（对账）、全局）**：审计第 4/6 节 R12 硬指标——① 有界 MPSC 环形日志队列 + 后台写 `sd_journal_sendv`（带 session_id/turn_id/request_id 字段、MESSAGE_ID/SYSLOG_IDENTIFIER，非 systemd 或 socket 不可写时退化批量 stderr；队列满保 WARN/ERROR 弃 DEBUG、未达级别零格式化、按模块令牌桶限流）；② 模型链关键状态（请求发起、TTFT、重试、fallback、断流、取消、压缩前后 token）结构化日志（**绝不记 API token/key 明文**）；③ `usage_ledger` 汇总查询与导出命令（景 RPC/LAP command + CLI 可选）；④ 可重复后端压测套件（多客户端、慢消费者、ENOSPC 注入、进程泄漏、kill -9 崩溃恢复、随机历史 fuzz）在 **独立构建目录**（如 build-asan-ubsan / build-tsan，CMake 独立 -B 目录切勿覆盖 build-jing-release）跑 ASan/UBSan 与 TSan 各一轮 0 报告；连续 1h 模拟负载（多会话/job/timer/压缩/断网）零 400 卡死、零串会话、RSS 内存无持续泄漏；台账与 HTTP usage 总量误差为 0。DB-10 的对账维度：主库+归档库与备份快照 manifest 的会话/事件/blob 引用一致性与启动 `reconcile_archive_state` 对账核验。前人参考已备好：sd_journal_sendv man <https://man7.org/linux/man-pages/man3/sd_journal_print.3.html> 与源码 man/sd_journal_print.xml <https://chromium.googlesource.com/chromiumos/third_party/systemd/+/refs/heads/stabilize-14029.B/man/sd_journal_print.xml>、journald.conf RateLimitIntervalSec/RateLimitBurst <https://manpages.debian.org/unstable/systemd/journald.conf.5.en.html>、Clang TSan 官方文档 <https://clang.llvm.org/docs/ThreadSanitizer.html>、ASan <https://github.com/google/sanitizers/wiki/AddressSanitizer>、UBSan <https://clang.llvm.org/docs/UndefinedBehaviorSanitizer.html>、libfiu 故障注入 <https://blitiri.com.ar/p/libfiu/>、SQLite 磁盘满与事务回滚语义 <https://www.sqlite.org/atomiccommit.html> 与 <https://www.sqlite.org/howtocorrupt.html>。
- **R12（已完成的定稿实现要点与全路线收官交接）**：
  - **范围与验证基线**：NT-09（异步日志）+ DB-10（对账）+ 全局可重复压测与 sanitizer/1h 基线。零公共 ABI 变更（core.abi_inventory/core.llm_api_index 通过），session_schema_version 仍为 5。详见 `docs/JING-OBSERVABILITY.md`（已挂 docs/JING.md 入口）。
  - **异步日志使用要点（改 log 前必读）**：`src/core/detail/core/log.{hpp,cpp}` 为 Vyukov 8192 槽有界 MPMC 环 + 后台单消费者（sd_journal_sendv 或批量 stderr）。模板入口已先查原子 min_level 零格式化；队列满只丢 DEBUG，INFO/WARN/ERROR 短等后同步兜底直写零丢失；模块令牌桶 ERROR 豁免。默认写 journal 必须同时满足 `JOURNAL_STREAM` 存在且 `fstat(2)` 为 `S_ISSOCK`（或 `LIBLIUI_LOG_JOURNAL=1`），防继承环境变量误灌系统 journal。C++ 单测/目标若直接用 `libliui::log` 须链 `libliui_log_internal`（把 log.cpp 编进目标自身）。
  - **台账对账铁律**：`compact_now` 用 RAII `ScopeGuard` 全出口 `flush_usage_ledger`（摘要 token 已消耗但 compact_context 返回 false 时也必须落账）；`flush_usage_ledger` 写失败放回队首重试（上限 8192）。对账判据：服务端仅完整送达 usage 才记 completed_usage，与 usage_ledger 正 token 行按 `request_id` 双向匹配（别用 COUNT(DISTINCT) 把空串算进去当差集）。
  - **五个压测暴露的生产级修复位置**：① `main.cpp` `spawn_turn_worker` 前 `agent->mark_turn_loop_starting()` + `reap_if_turn_loop_finished` join 前 `release_pending_modals_for_join`；② `SessionStore::create_new` 先 INSERT 成功再改内存成员（失败保留原 current_id_）；③ `Agent::run_shell` 的 `control->started` 改 weak_ptr 捕获并在线程末置空；④ `session_store.cpp` ZSTD cctx/dctx 改 RAII holder（thread_local 析构自动 free）；⑤ `compact_now` RAII flush 与 `ModelRunner::run_once` 的 `ModelLogScopeGuard` 日志去重。
  - **R1→R12 全路线收官状态**：12 批全部落地推送，各批 hash 见审计第 6 节；session_schema_version=5、archive_schema_version=4，Unix 线协议 `libliui-unix/0.2`，Agency/LAP 线协议 `libliui-agency/0.2`（libliui_net/libliui_unix/libliui_agency/libliui_agency_host SOVERSION 各自为 1，其余按各自原值）。后续开发新阶段应从作者新需求/新目标出发，不再沿用「等待下一批 R13」的说法。
- **原 R6 备忘（已被上方 R6 实测记录取代的部分请以上方为准）**：工具表「回合开始冻结快照」后，回合中途新建工具是否本回合可见要定清楚，并同步修改工具描述里「下一次模型请求可见」的承诺文案。
- **R7（unixd）**：UX-10 的 `ProtectSystem=strict` 让 `/home` 只读属于 **[推] 未实测**——改 unit 前先在本机用 `systemd-run --user` 套相同沙箱属性实测写 `/home` 与 cgroup 写入。测试 unixd 用临时 socket 路径手动启动测试实例，不要擅自动用户系统服务。
- **R8/R10/R11（协议与 ABI）**：按 2027-01-01 零兼容铁律**不保留 0.1 双栈/旧符号 shim**，版本握手双向强校验并写「版本不符明确报错拒绝」测试，破坏性 C ABI 升 `SOVERSION`，commit 写清 ABI 变更点。
- **R12（日志与压测）**：ASan/TSan 用独立构建目录（不要覆盖 `build-jing-release`）。

---

## 9. run_code 工具与 JS/Python 踩坑备忘

1. 调用 shell 用 `await tools.bash({ command, description, workdir, timeoutMs })`，检查 `r.exitCode`（非 0 必须排查），stdout 在 `r.stdout.text`。
2. **JS 字符串转义连环坑（上一轮踩了多次，务必记牢）**：
   - 在 `run_code` 的 JS 代码里用反引号模板字符串装大段文本时，文本里**不能出现裸反引号或 `${...}` 美元符花括号序列**（前者截断模板导致 SyntaxError，后者被 JS 当变量求值报错）。
   - **最稳做法（本报告就是这样写成的）**：把文本按行放进 JS **单引号字符串数组** `lines.join("\n")`（双引号字符串数组亦可），单引号/双引号普通字符串里反引号和 `${...}` 都只是普通字符，完全不触发解析！只需保证字符串内自身包裹用的引号转义好、正斜杠反斜杠按 JS 规则双写即可。
   - Python 里要 zstd magic 字节时写 `bytes([0x28, 0xb5, 0x2f, 0xfd])`，不要写反斜杠 x 转义（若外层用 JS 字符串会先被 JS 解析掉一层转义）。
   - 用 Python 改源码时用「全文读取 → 所有替换先断言 `count==1` 预检 → 全部通过后统一替换一次写盘」，避免半途失败部分写入。
3. **C++ 编译坑**：匿名 namespace 函数/常量删调用点要一并删定义；新增成员 getter 名不要与 `.cpp` 匿名 namespace 常量同名（类作用域优先遮蔽常量导致编译报错，踩过 `context_bytes_per_token`）；局部循环变量与阈值常量名先查附近是否重名。
4. **给用户的汇报**：每批完成后简洁中文汇报「改了什么（对应报告编号）、实测数字/测试结果、commit 号」，不贴长篇代码。

---

## 10. 第 62、63 批已验证的真实 API 基准数字（供后续防退化对比）

- 全新库正常对话（`deepseek-flash`）：首轮 prompt 约 13.3K（固定头部 system+tools 占约 13K），重启后下一轮命中率 **98.14%**（hit 13,184 / miss 250），标题「景自我介绍」不被下一句短输入覆盖。
- 裁剪态（`JING_COMPACTION_ENABLED=0`、`JING_CONTEXT_BYTE_BUDGET=8000`）游标持久化后：进程重启后第 1 次请求命中率 **97.72%**；`session.new` 切走再 `session.open` 切回后第 1 次请求命中率 **97.51%**。
- 真实摘要压缩（预算 10000、保留 2500）：单次生成摘要 646 字符，3/3 关键字段保留，压后两轮命中率 **98.97% / 98.72%** 且 0 次二次压缩。
