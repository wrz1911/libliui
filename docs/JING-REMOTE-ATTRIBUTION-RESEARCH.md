# 远端 unixd 的操作归因研究：boot_id / PID / journal

日期：2026-12-18
范围：景通过 `--unix-socket` 连接远端 `libliui-unixd` 时，操作账本和
journal 关联如何区分本机与远端；本轮只研究，不改变行为。

## 结论摘要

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

## 代码现状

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
- 远端文件句柄 provider 尚未实现（`JING.md` 已说明），因此 fs_* /
  process_* 是本地；只有 shell 可能由 unixd 执行。

## 外部约束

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

## 建议的归因模型

### unixd 身份字段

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

### Shell pid

- 在景的远端 ShellRunner 中保留 `shell.poll` 返回的 `pid`；
- 给 `ShellControl` 或 `ShellRequest` 增加 started/pid 回调，Agent 的
  本地和远端 shell 共用它，让 `job->pid` 在首次收到 pid 后设置；
- 本地 API 现有 `libliui_unix_shell_run_stream_io` 的 started 回调继续使用；
- 远端 `shell.run`/`shell.run.stream` 若要返回 pid，需要在服务端新增
  result 字段或让调用方走 session；首版可只覆盖景实际使用的
  `shell.start/poll` 路径。

### Operation schema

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

### journal 关闭误归因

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

### 测试切面

1. unixd 协议测试：`hello` 返回 host_id/boot_id/hostname；
2. 远端 agency/stream 测试：`shell.poll` 的 pid 进入 Agent job/操作；
3. `operation_context`：远端 operation 不再用本机 journal 结果；
4. schema 迁移：旧 operation 为 unknown，新本地/远端 operation 字段正确；
5. 本机到本机（localhost）unixd：host_id 相同，允许（但仍按本地
   boot id/journal 规则）；
6. journal 合并测试（如引入远端日志）：machine id 不同时不能用同一
   boot id 过滤误命中的记录。

## 推荐实施顺序

1. unixd `hello` 增加 host 字段，更新协议文档和测试；
2. 远端 ShellRunner 保留 `pid`，补 started 回调；
3. operations 增加执行 host 字段和旧数据 unknown 迁移；
4. `operation_context`/`memory_search` fail-closed；启动/前端展示 host；
5. 之后如确实需要，再做远端 journal provider 或日志导入检索。

本轮没有改动上述运行时代码；第 1–4 步留待实现。
