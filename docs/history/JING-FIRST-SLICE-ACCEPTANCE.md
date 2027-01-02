# 景首版垂直切片验收流水（历史归档）

> 归档说明：本文件收录自 [`../JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md) §4 原“当前首版状态”与“后续阶段”段落
> 的全部早期里程碑验收记录（含 `jing.*` 各轮验证范围与 B-xxx 过程编号），于 2027-01-01
> 按 `ARCH-9` 第 2 点从规范正文迁出归档。
>
> **注意**：本文档是**历史里程碑流水账**，不是当前对外契约，也不代表全部能力的最新形态。
> 当前契约与运行配置请参考 [`../JING.md`](https://github.com/wrz1911/jing/blob/main/docs/JING.md)，当前交付与边界说明请参考
> [`../IMPLEMENTATION-STATUS.md`](../IMPLEMENTATION-STATUS.md)。

---

当前首版状态（首版里程碑记录；后续能力见上面的模块表与 §10）：

- `libliui_unix` 环境探测、shell 执行与 PTY 命令执行已有 C ABI、C++ 封装、
  ABI 与测试；
- `libliui_unix` 已提供逐段 stdout/stderr 流，`libliui-unixd` 通过
  `shell.run.stream` 事件转发，景的右侧系统窗口实时显示；流式执行可接收
  取消回调，终止整个进程组；
- `libliui_unix` 支持声明式能力描述：`capabilities/unix/*.json` 中的
  `LibreOffice`、`pandoc`、`ffmpeg`、`ripgrep`、`jq` 等按命令探测后写入
  环境提示词，也可通过 `LIBLIUI_UNIX_CAPABILITY_DIR` 添加额外描述；
- `libliui_unix` 已提供原生文件句柄 C ABI/C++ 封装：`openat`/`pread`/
  `pwrite`/`ftruncate`/`fstat`/`close`/`fsync`，以及目录句柄
  `opendir`/`readdir`，不做整文件缓存；
- `libliui_jing` 已能打开原生窗口，接收愿望文本，调用 OpenAI-compatible
  `/chat/completions`，并通过用户确认后调用 shell；
- 景可用 `--agency SOCKET` 向外部 Agent 投影 World：观察窗口/愿望/状态/
  审批/会话列表/设置/对话，调用按钮与菜单 action，以及 `wish.submit`、
  `approval.allow`、`approval.deny`、`permission.set`、`model.set` 等
  命令；`--atspi` 可选择注册 AT-SPI 投影；
- `jing.agent` 使用 fake model 和真实 `libliui_unix` shell 验证工具闭环；
- `jing.agent` 还验证长命令返回 `running`、模型用 `shell_poll` 继续观察、
  用 `shell_stop` 提前终止以及停止后快速返回；并覆盖 `shell`/`shell_tty`
  的 `timeout_ms` 上限（到期 `timed_out: true`）、回合结束后仍在运行的作业
  转为后台继续运行并在下一回合经 `shell_jobs` + `shell_poll` 收取结果、
  后台完成发 `job_finished` 事件，以及 `request_abort` 只中止当前回合作业、
  不杀早前后台作业；并检查所有 offered tools 都有顶层 `function.name`，
  `shell_jobs` 没有二次包装；
- `jing.instance` 验证同一状态目录的第二个景实例被拒绝（退出码 3 +
  “已在运行”），首实例退出后锁释放可再次启动；`jing.icon` 验证 Canvas
  生成的图标 PNG；`jing.agent` 检查所有 offered tools 都有顶层
  `function.name`；
- `jing.agent` 还验证 `fs_open`/`fs_read`/`fs_write`/`fs_stat`/`fs_sync`/
  `fs_close` 直接操作原生文件句柄，以及 `fs_list` 使用原生目录遍历；
- `jing.agent` 验证 Agent 创建自定义工具、自动出现在下一轮工具列表、
  执行、更新脚本并递增版本、再次执行；
- `jing.agent` 验证 `session_search`/`session_read`/`artifact_read` 的参数
  转发与结果消费；`jing.agency` 验证 World 的 `session.search` 和
  `session.read`；
- `jing.agent` 验证 `fs_watch` 创建后新文件产生的事件、`fs_watch_poll`
  返回路径/事件名和 `fs_watch_close` 释放；
- `jing.agent` 验证 `shell_job_snapshot()` 返回运行中作业的 id/命令/启动
  时间、未知 id 的 `request_stop_job` 返回 false、`request_stop_job` 让作业
  结束并在快照里变成 finished；`jing.jobs_view` 验证作业视图 World 节点与
  面板交互；
- `jing.agent` 验证 `fs_watch` 跨回合存活：第一回合建立的 watch 在第二回合
  仍出现在 `fs_watch_list` 并继续报告新事件，`fs_watch_close` 才释放；
- `jing.agent` 验证定时器：`schedule_timer` 返回 `timer-1`/`timer-2`、
  `cancel_timer` 取消第二个、`list_timers` 只列出剩余的那个，
  `take_due_timer()` 取走到期定时器并带出 prompt，`timer_tool=false` 时
  工具被拒绝；`jing.timer` 用假模型在真实窗口里验证 700ms 定时器在回合
  结束后自动触发新回合（请求里带“定时触发”与 prompt）并在事件日志里记录
  “定时 · 触发”；
- 定时器持久化（B-761）：待触发定时器写入 SessionStore 的
  `session_timers:<session_id>`（JSON 含 next_id、timer_id、prompt、
  due_unix_ms、every_ms、remaining_runs、paused、status=pending）；GUI 与
  RPC 在创建/切换会话时恢复，
  `schedule_timer`/`cancel_timer`/`take_due_timer` 后写回。已过期项在启动
  后由宿主循环立即触发；RPC 也会按最近到期时间进入等待并在触发时发出
  `{"type":"event","event":"timer_fired",...}`，与 GUI 的“定时 · 触发”
  回合一致；`jing.timer_persist` 覆盖进程重启恢复，`jing.agent` 覆盖
  取消后不恢复与过期取回；
- 周期定时器：`schedule_timer(every_ms, runs)` 设置周期与总触发次数
  (`runs=0`/省略为无限；一次性默认 1)，`update_timer` 可暂停/恢复、改
  delay/every/runs/prompt；暂停项不触发且不参与下次到期计算，触发后按
  `now + every_ms` 重排（不补发停机期间错过的次数）；
- `jing.agent` 的 inotify 测试还使用 `recursive: true` 覆盖已有子目录，并在
  内核队列上限允许时填满队列，验证 `fs_watch_poll` 返回 `overflow: true`；
- `jing.agent` 验证 `process_inspect`、`process_list`、`process_tree` 的
  本机进程观测；
- `jing.agent` 验证 `shell_tty` 的 PTY 输入/echo、Ctrl-D EOF 和任务结束；
- `jing.ui_smoke` 在 Wayland 会话中用本地 OpenAI-compatible 假服务验证窗口、
  模型 HTTP 与退出路径；
- `jing.agency` 使用外部 Agent、本地假模型和 `--agency` 验证双平面闭环：
  `wish.submit` → 模型 tool call → `jing.approval` → `approval.allow` →
  真实 shell 执行 → 流式输出与结果回显 → 会话新建/恢复；
- `jing.icon` 在 Wayland 会话中用 `libliui_jing_icon` 画 64 px 图标并校验
  PNG 尺寸、圆角透明、离卦金色与“离中虚”缺口、底部坎水线颜色，覆盖公开
  Canvas 绘图 → 窗口捕获 → PNG 导出链路；
- `jing.scroll` 在 Wayland 会话中用本地流式假模型验证：思考流式期间
  点击滚动条轨道预读后，回答完成与条目重排不会把会话滚动拉回顶部；重新
  打开同一状态时窗口默认滚到会话底部；
- `jing.agency_remote` 在同样的闭环中额外启动 `libliui-unixd`，让景通过
  `--unix-socket` 在真实服务中执行 shell，并验证 `fs_open`/`fs_write`/
  `fs_read`/`fs_list` 经远端文件 provider 读写服务端工作区；
- `jing.atspi` 在 Wayland 与无障碍总线可用时启动 `--atspi`，经真实
  AT-SPI 客户端触发“设置”按钮并切换“工作区”页签，验证 World 到 AT-SPI
  的节点/动作闭环；不可用时打印 SKIP；
- `unixd.protocol` 包含服务协议、`SO_PEERCRED` 认证、超时与客户端
  `libliui_unix_client_*`、`shell.run.stream` 验证；
- `jing.sessions` 验证会话元数据、追加日志、Agent 历史与重新打开；
- `jing.sessions` 还验证 SQLite WAL 持久化、FTS5 中文检索、检索范围过滤和
  旧 JSONL/Agent 历史迁移；`jing.storage` 验证文件系统类型探测、reflink
  探测与快照能力判断；
- `jing.sessions` 验证 `switch_to(id, window)` 只加载最近窗口、
  `load_previous_entries` 分页前插，以及 `read_entries` 仍可读取完整历史；
- `jing.storage_snapshot` 在 HOME 为 btrfs 时使用 fake `btrfs` 验证
  `automatic_snapshot` 的路径与保留逻辑；非 btrfs 自动跳过；
- 已使用真实 DeepSeek 账号 token 在独立临时 RPC 实例中验证模型调用、
  备份/恢复/演练工具和 `operation_context`；`JING_API_KEY` /
  `DEEPSEEK_API_KEY` 仍可作为替代认证；
- `libliui-unixd` 首版 UDS 服务已完成，协议和 `SO_PEERCRED` 认证有测试；
  `libliui_unix` 已提供服务客户端 C ABI/C++ 封装，景可用 `--unix-socket`
  把环境和 shell 切换到该服务；SSH/PAM 接入边界见
  [`UNIXD.md`](../UNIXD.md)；临时 sshd + `UsePAM=yes` + SSH streamlocal 转发
  路径已用密钥登录验证；密码认证 + PAM 会话路径已用私有 user namespace +
  `pam_permit` 测试夹具验证，真实系统账号密码与宿主 PAM 策略仍未验证。

后续阶段：

1. 验证真实系统账号密码/PAM 策略与更多远程部署场景；
2. `libliui_unix_plugins`、桌面前台输入/屏幕捕获等后续能力；
3. 记忆/备份的长期保留、冷归档与容量降级已实现（B-443/B-444）；定时验证
   与恢复演练继续由用户显式触发，btrfs 操作级 checkpoint 不单独实现
   （B-440）。
