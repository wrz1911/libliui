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
- **R1 的唯一准备产物（未接入、未编译、未验证）**：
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

## 7. R1 批次（历史与工具配对保命批）详细施工指南

R1 目标：**杜绝会话 400 死锁与历史合并损坏**。纯内部 C++ 改动，不动公共 `include/` ABI、不改 SQLite schema。

### 7.1 草稿头文件 `/tmp/r1_message_invariants_draft.hpp` 说明

已写好的 header-only 文件（在 `namespace jing` 下，自包含只依赖 `<nlohmann/json.hpp>` 与标准头），审查后可直接 `cp /tmp/r1_message_invariants_draft.hpp examples/jing/message_invariants.hpp` 使用：
- `template <typename F> class ScopeGuard`：析构执行回调（不可拷贝），用于工具函数 RAII。
- `std::string tool_call_id_at(const nlohmann::json &call, std::size_t index_in_assistant)`：取非空 string `id`，否则返回 `"call_auto_<index>"`（保证宿主 assistant 与补写的 tool 消息 id 严格一致）。
- `std::size_t repair_tool_pairing(nlohmann::json &messages)`：幂等线性修复。剔除孤儿/重复/错位 `role="tool"`；规范化 `assistant.tool_calls` 中非法项（补非空 id、补 `type="function"`、补缺失 `function` 或 `arguments="{}"`、把非 string 的 `arguments` dump 成字符串）；在下一个非 tool 消息之前（或数组末尾）为未应答 id 插入中文「系统补齐配对：此前工具调用未返回结果…」占位 `tool` 消息。**合法消息的内容与相对顺序完全不变**（保护前缀缓存）。
- `bool has_valid_tool_pairing(const nlohmann::json &messages, std::string *reason=nullptr)`：只读校验（每个 tool 的 id 在 pending 集合内、下一个非 tool 消息前 pending 必为空、tool_call 有非空 id 与 object function 且 arguments 为 string）。可直接用于测试断言。
- `resolve_diverged_history(disk, local) -> DivergedHistoryResolution { chosen, discarded, discarded_label, had_true_fork }`：替代指纹合并——一方空取另一方；一方是另一方前缀（纯追加）取更长者（无丢弃）；真正分叉时取长度较大一方（相等取 local）作完整单时间线，另一方原样放 `discarded` 供落盘备份，并对 `chosen` 做 `repair_tool_pairing`。

注意：草稿未经编译器验证，cp 回去后先编译看类型推导（若 clang 报类型转换或 lambda 捕获问题按提示微调即可）。

### 7.2 四项生产代码改动（精确位置基于基线 3356918）

**改动 1：`agent.cpp` 的 `execute_tool_calls` 加 RAII 补齐守卫 + 包含头文件**
- 文件顶部 include 区加 `#include "message_invariants.hpp"`。
- `execute_tool_calls`（约 10195 行起）函数开头在 `bool skipped_length_tool = false;` 之后实例化一个 `ScopeGuard`（如 `const ScopeGuard tool_pairing_guard([this, &tool_calls]() { ... });`），析构 lambda 内执行：
  1. 若 `!tool_calls.is_array() || tool_calls.empty()` 直接 return；
  2. 按下标 `k` 用 `tool_call_id_at(tool_calls[k], k)` 收集 `expected` id 列表（建议把函数内现有的两处 `call.value("id", std::string{"call"})` / `item_call.value("id", std::string{"call"})` 也统一改为按各自下标 `i` 调 `tool_call_id_at(..., i)`，保证取值规则全局唯一）；
  3. 从后往前在 `history_` 找到最后一条含 `tool_calls` 的 `role=="assistant"` 位置 `host_pos`（刚写入的宿主 assistant），收集 `history_` 在 `host_pos` 之后所有 `role=="tool"` 的 `tool_call_id` 到 `answered`；
  4. 逐个消费 `expected`：在 `answered` 中找到一个就 erase 一个；找不到就 `append_history_message({{"role","tool"},{"tool_call_id",id},{"content","本次工具调用未执行：回合已取消、超出工具调用预算或执行中断。请勿假设该命令已运行，如需执行请重新确认。"}})`。
  - 为什么用 RAII：`execute_tool_calls` 有 9 处提前 `return false`（取消 `stop_requested`、预算 `budget_exceeded`、length 重试超限）以及无效 tool_call 直接 `++i; continue;` 不写结果的漏洞（约 10330 行），还有 `run_tool` 若抛异常栈展开——RAII 一次全部兜住，正常执行完时所有 id 已配对不会多补。
  - 守卫内只写模型历史，**不要 emit `tool_result` 事件**（避免给没 emit 过 `tool_call` 的项造出孤儿 UI 卡片）。

**改动 2：在三个关口调用 `repair_tool_pairing`**
1. `Agent::set_history`（约 4090 行）：`sanitize_json_strings(sanitized);` 之后加 `repair_tool_pairing(sanitized);`（老库被污染的 history 加载即自动痊愈）。
2. `Agent::compact_context`（找到 `history_ = std::move(compacted);` 前）：加 `repair_tool_pairing(compacted);`。
3. `Agent::run_turn_impl` 内的 `rebuild_messages` lambda（在 `last_request_bytes_ = fixed_bytes + context_bytes + ...` 之前）：加 `repair_tool_pairing(rebuilt);`。放在算 `last_request_bytes_` 之前可让字节估算与最终发送序列一致。

**改动 3：`session_store.cpp` 废除指纹合并 + 无冲突不读旧 blob**
1. 顶部加 `#include "message_invariants.hpp"` 和 `#include <fstream>`（若未含）。
2. **整个删除匿名 namespace 里的旧函数 `merge_diverged_histories`**（约 6331~6412 行）。**必须删定义而不只是删调用**，否则匿名 namespace 未引用函数触发 clang `-Wunused-function` 警告。
3. 改造 `save_history_cas_merge`（约 6468 行）：
   - `BEGIN IMMEDIATE;` 成功后，**先用轻量查询只读整数版本**：执行 `SELECT history_version FROM session_state WHERE session_id = ?`（无行则 cur_version=0），不要一上来就调 `read_session_state_row`（它会解压+zstd+json::parse 整份旧 blob）。
   - 若 `cur_version == expected`：`to_write = incoming;`，**完全不读旧 blob**，随后对 `to_write` 调一次 `repair_tool_pairing(to_write)` 兜底再 `write_session_state_row`（顺带完成 DB-05 局部优化，报告里 DB-05 标「部分完成」）。
   - 若 `cur_version != expected`：此时才调 `read_session_state_row(db_, session_id, disk_hist, disk_ver)` 拿磁盘旧历史；若 `disk_hist` 非空，调 `auto res = resolve_diverged_history(disk_hist, incoming);`，令 `to_write = res.chosen;`；若 `res.had_true_fork` 且 `!res.discarded.empty()`，把 `res.discarded` 与 `res.discarded_label` 暂存下来，**在 `COMMIT` 成功之后**写备份文件（**绝不在持有 BEGIN IMMEDIATE 事务时写大量文件或调 `store.append`**）：
     - 目录：`root_ / "history_conflicts"`（`root_` 是 `SessionStore` 的 `std::filesystem::path` 状态目录成员）；
     - 文件名：清洗后的 session_id + 版本号 + 时间戳 + `.json`；
     - 内容：含 `session_id`、`reason: "history_version_divergence"`、`discarded_origin`（`"disk"`/`"local"`）与 `discarded_messages`（原始被舍弃分支 JSON）的对象；
     - 同时 `std::fprintf(stderr, ...)` 打一条诊断日志。
   - 保持原有 `history_versions_[session_id]` 更新与 `if (update_current_memory && session_id == current_id_) history_ = to_write;` 行为不变。

**改动 4：自建工具 Schema 元校验、入参校验与内置重名拦截（TL-02）**
- 现状：`tool_store.cpp` 的 `valid_tool_name` 只禁了 `shell`/`shell_poll`/`shell_stop`/`shell_*`/`fs_*`/`tool_*`；`create`/`update` 只查 `parameters.is_object()`；`Agent::run_tool_script` 只查参数是合法 JSON object，不校验 schema。
- 改法：
  1. `valid_tool_name` 追加拒绝内置保留前缀 `process_`、`desktop_`、`session_`、`artifact_`、`web_`、`goal_`、`todo_`、`memory_`、`job_`、`backup_`、`journal_`、`document_`、`kimi_`、`operation_`、`recovery_`，及精确内置名 `schedule_timer`、`cancel_timer`、`list_timers`、`update_timer`、`create_goal`、`update_goal`、`get_goal`、`ask_user_question`。同步更新报错文案前缀说明（测试用名 `hello_tool` 不受影响）。
  2. `tool_store.cpp` 匿名 namespace 写递归 schema 元校验 `validate_schema_node(node, depth, err)`（depth ≤ 32）：
     - node 必须是 object；`type` 若存在须为合法类型字符串（`object/array/string/number/integer/boolean/null`）或这些字符串的非空数组；
     - `properties` 若存在须为 object 且每个 value 递归通过；
     - `required` 若存在须为字符串 array，每个名字必须出现在 `properties` 键中（**required 指向不存在属性是模型 400 的常见来源**）；
     - `items` 递归校验；`additionalProperties` 须为 bool 或合法 schema object；`enum` 非空 array；`anyOf/oneOf/allOf` 非空数组且元素均通过。
     - 顶层校验要求根是 object 且若声明 `type` 必须为 `"object"`。在 `ToolStore::create` 和 `ToolStore::update`（`parameters.has_value()` 时）替换原 `is_object()` 检查并返回具体中文错误。
  3. 在 `tool_store.hpp` 的 `namespace jing` 中、`class ToolStore` 前声明 `std::string validate_tool_arguments(const nlohmann::json &parameters_schema, const nlohmann::json &arguments);`，在 `tool_store.cpp` 实现（返回空串=通过，非空=错误原因）：arguments 必须是 object；`required` 每项都存在；已声明字段若指定 `type` 做类型匹配（string/boolean/integer/number/object/array/null）。
  4. `agent.cpp` 的 `Agent::run_tool_script`（`tool_test` 和 `run_self_tool` 都汇到这里）解析出 `parsed` 后、写 args_file 前调用它：非空 err 则 `return "自定义工具入参未通过 schema 校验（未执行脚本）：" + err;`，**作为正常工具结果文本返回给模型自我修正，不抛异常**。
  5. `agent.cpp` 的 `Agent::tool_create` 和 `Agent::tool_update`（约 7257、7300 行）拿到目标 name 后，遍历 `tools_description()`（自由函数，`agent.cpp:2455`）与 `this->dynamic_tools()` 提取每项 `function.name`，若与 name 相等返回中文错误字符串（如「工具名称与内置工具冲突」）——正常 tool 结果返回给模型换名，不触发 400。

### 7.3 R1 测试编写指南（加进 `examples/jing/agent_test.cpp`）

头部 include 加 `"message_invariants.hpp"`、`"session_store.hpp"`、`"tool_store.hpp"`、`<random>`。用现成 `check(cond, "msg")` 和假模型辅助函数（`assistant_text_response`、`assistant_shell_response`、`assistant_tool_response`）。

1. **超工具预算不产孤儿且下一轮恢复成功**：
   - 参照现有 `budget_agent`（约 4535 行，`max_tool_calls_per_turn = 1`）：假模型第 1 步返回 `assistant_shell_response("call-b1", "printf b1")`；第 2 步返回带 2 个 tool_calls 的 assistant（在 assistant json 的 `tool_calls` 数组塞 2 项 id 为 `call-b2a`、`call-b2b`）。
   - 第 1 次 `run_turn` 预期返回 false（预算触顶），断言 `agent.history()` 满足 `has_valid_tool_pairing(...) == true`（修复前必为 false），两个 call id 都有配对 tool；
   - 切假模型返回普通文本 `assistant_text_response("恢复成功")`，断言第二次 `run_turn` 返回 **true** 且发出的 `request["messages"]` 满足配对合法。
2. **畸形 tool_call 与 set_history 脏数据幂等修复**：构造含缺 `function` 的 tool_call、孤儿 `role="tool"`、重复 tool、多模态 content 数组、空 id 的历史喂 `set_history`，断言修复后 `has_valid_tool_pairing` 为 true，再跑一次 `repair_tool_pairing` 返回 fixed==0。
3. **resolve_diverged_history 500 组随机 fuzz**：`std::mt19937 rng(20270101);` 生成带随机公共前缀 + 随机分叉尾部的 disk/local（混多模态 content 数组、compact 摘要、随机截断）；断言所有 `chosen` 都满足 `has_valid_tool_pairing`；非真分叉时 `discarded` 为空且消息不丢；真分叉时 `discarded` 完整等于被舍弃一方输入快照。
4. **真实 SessionStore 双实例 CAS 冲突集成测试**：临时目录用 `jing::SessionStore::open(tmp)` 开两个实例 s1、s2（把 expected 移到局部变量），`s1.create_new()` 后 `s2.switch_to(sid)`；s1 保存 `histA` 推进版本；s2 保存分叉的 `histB`（更长且含 tool_calls+tool）触发冲突；开第三个实例 s3 读取持久化 `agent_history()`，断言 `has_valid_tool_pairing` 为 true，且 `tmp/history_conflicts/` 下生成了备份 json。先析构 store 再 `remove_all` 清理临时目录。
5. **ToolStore schema 与入参校验单测**：合法 object schema（`properties.path.type=string`，`required=["path"]`）通过；分别断言拒绝：required 指向不存在属性、根 type 为 array、properties 值非 object、名称 `process_list`；被拒后 `find` 不存在无残留目录；`validate_tool_arguments` 对缺 required/错类型报非空串、合法入参返回空串。
6. **Agent::tool_create 内置名拦截 + run_tool_script 入参拦截**：参照 `agent_test.cpp:1695` 的 `hello_tool` 测试夹具（设 `settings.tools_dir`），尝试 `tool_create` 名为 `process_list` 断言返回冲突文案且不创建；对合法自建工具传错类型参数调 `tool_test`，断言返回 schema 校验错误且脚本未执行。

### 7.4 R1 真实 DeepSeek API 验证（建议跑，很快）

用第 4.4 节 `--mode rpc` 方法（临时 `JING_STATE_DIR` + 复制 `deepseek-account.json`）：
1. 正常跑一轮对话确认基线可用；
2. 诱导多工具调用（如「依次运行 3 条 shell 命令 echo 1/2/3」），在工具执行中发送 `{"type":"abort"}` 取消（abort 类型名见 `examples/jing/rpc_messages.hpp` 的 `kCmdAbort`，用前 grep 确认）；或设环境变量限制工具预算（先 grep 确认 `JING_MAX_TOOL_CALLS` 在 `main.cpp` 是否有 env 解析，没有就用 abort 方式）强制触发预算截断；
3. 随后同进程发简短追问，确认真实 API 正常回复（未持续 400），并从 SQLite `session_state.history` 或模型行为确认配对完整。

R1 全过后：更新 `JING-BACKEND-AUDIT.md` 中 DB-01、NT-01、TL-02 的状态（DB-05 标部分改善），填第 6 节 R1 行的 commit 与验证摘要，连同代码一起 commit & push。

---

## 8. 后续批次（R2~R12）衔接时的关键提醒

严格按 `JING-BACKEND-AUDIT.md` 第 4 节顺序推进。每批开工前注意以下提醒：

- **R2（会话隔离与异步归属）**：
  - `QueuedPrompt`（`main.cpp:1154`）加 `session_id` 后，放行处（`item.wake` 与 `prompt` 分支）都要带上；若放行时当前会话不等，切回目标会话必须走完整 `switch_to` + `apply_session_settings`。
  - 后台 job 事件定向写回会话时，**不要通过切换全局 `current_id_` 来写库**（会把用户正在看的会话顶掉）。建议给 `SessionStore` 加定向写指定 `session_id` 事件的接口（如 `append_for_session`），或存入 job 结果表/事件待用户切回投递。定时器 `timer_save`/`timer_load` lambda 也是动态读 `store.current_id()`（RPC 与 GUI 两处），若改 `Agent` 回调签名带 `session_id` 参数，需同步改 `agent_test.cpp` 中 timer 测试的 lambda。
- **R3（回合状态机与并发安全）**：
  - `Agent::history()` 改线程安全快照前，全局 grep `history()` 在 `examples/jing/` 的所有调用点，不要留一半直接访问无锁引用。
  - RPC `running.store(false)` 原本有两处（worker 线程体末尾和 `turn_finished` 事件回调）——删掉回调里的提前置位，保留 worker 完全收尾后的置位，并确认排队放行（`item.wake` 和 `hub->cv.notify_all`）发生在它之后。
  - RPC `compact` 改异步 worker 时，对成员 `worker`（`std::thread`）重新赋值前必须先检查 `worker.joinable()` 并 `join()`，否则触发 `std::terminate`。
- **R4（网络流式与用量台账）**：
  - SSE 写回调里收到 `[DONE]` 短路时，libcurl 写回调返回小于输入长度的值会返回 `CURLE_WRITE_ERROR`——必须识别该特定情形当作正常 `[DONE]` 结束，不要误报断流；流内 error 解析完整后同样处理。
  - 非 2xx 不进 `on_delta`：在 `src/net/http.cpp` 加 `CURLOPT_HEADERFUNCTION` 或首块 body 到达时查 `CURLINFO_RESPONSE_CODE`（首块 body 到达时响应头已收完），非 2xx 直接走错误 body 收集不喂给 SSE 解析器。
  - 摘要 usage 计入回合统计时同步检查 UI 累加（`app_window_core.cpp`）与 `agent.cpp` usage JSON 汇总，保持未命中/缓存命中互斥自洽。
- **R5/R9（存储异步与增量历史）**：
  - 防 AB-BA 死锁铁律：业务 worker 等写线程 barrier 提交时，写线程内部绝不反向调用业务层或抢 Agent 锁。
  - FTS 改 external-content 时 trigram 删除语法先在小表验证增删改搜一致再迁大表；保留旧 `session_state` 只读回退，迁移走 `PRAGMA user_version` 事务并先备份。
- **R6（工具前缀）**：工具表「回合开始冻结快照」后，回合中途新建工具是否本回合可见要定清楚，并同步修改工具描述里「下一次模型请求可见」的承诺文案。
- **R7（unixd）**：UX-10 的 `ProtectSystem=strict` 让 `/home` 只读属于 **[推] 未实测**——改 unit 前先在本机用 `systemd-run --user` 套相同沙箱属性实测写 `/home` 与 cgroup 写入。测试 unixd 用临时 socket 路径手动启动测试实例，不要擅自动用户系统服务。
- **R8/R10/R11（协议与 ABI）**：改 `include/` 前必读 `docs/ABI-POLICY.md`，版本握手双向强校验并保留旧版本兼容测试，commit 写清 ABI 策略。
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
