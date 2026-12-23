# libliui-unixd

`libliui-unixd` 是 libliui 的可选本地系统能力服务。它不是 Agent Host，不包含
UI、聊天、模型或 World 语义；提供 `libliui_unix` 的环境探测、shell 执行，
以及按连接隔离的远端文件/目录句柄。

它默认只监听当前用户的 Unix domain socket。本机认证使用 `SO_PEERCRED`，
远程认证交给系统 sshd/PAM；服务自身不保存密码，也不开放未加密的 TCP 端口。

## 构建

```sh
cmake -S . -B build -G Ninja \
  -DLIBLIUI_BUILD_UNIX=ON \
  -DLIBLIUI_BUILD_UNIXD=ON
cmake --build build --target libliui_unixd -j 4
./build/libliui_unixd --help
```

## 启动

```sh
./build/libliui_unixd --socket /run/user/$UID/libliui/unix.sock
```

也可以直接使用 systemd user unit：

```sh
mkdir -p ~/.config/systemd/user
cp contrib/systemd/libliui-unixd.service ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now libliui-unixd.service
loginctl enable-linger "$USER"   # 未登录时也保持可用
```

unit 文件见
[contrib/systemd/libliui-unixd.service](../contrib/systemd/libliui-unixd.service)。
服务以用户身份运行，不需要 root；`shell.run` 的子进程也使用同一个 uid。
单元不绑定 `graphical-session.target`（`WantedBy=default.target`）：没有
桌面会话（未登录图形、注销桌面后）也能运行，不会被图形会话结束带走。

## 协议

每个连接是双向的、逐行 JSON（NDJSON）：

```json
{"op":"hello","protocol":"libliui-unix/0.1"}
{"op":"environment"}
{"op":"shell.run","command":"printf hello","timeout_ms":30000}
{"op":"shell.run.stream","command":"printf hello","timeout_ms":30000}
{"op":"shell.start","command":"cat","timeout_ms":30000,"stdin":true}
{"op":"shell.poll","job_id":"session-0123456789abcdef0123456789abcdef","wait_ms":250}
{"op":"shell.input","job_id":"session-0123456789abcdef0123456789abcdef","data_base64":"aGkK","eof":true}
{"op":"shell.signal","job_id":"session-0123456789abcdef0123456789abcdef","signal":"TERM"}
{"op":"shell.stop","job_id":"session-0123456789abcdef0123456789abcdef"}
{"op":"file.open","path":"/home/user/project.txt","flags":15}
{"op":"file.read","handle":1,"offset":0,"capacity":65536}
{"op":"file.write","handle":1,"offset":0,"data_base64":"aGk="}
{"op":"file.truncate","handle":1,"length":3}
{"op":"file.stat","handle":1}
{"op":"file.sync","handle":1,"data_only":true}
{"op":"file.close","handle":1}
{"op":"file.canonical","path":"/home/user/../user/project.txt"}
{"op":"file.rename","from":"/home/user/project.txt.jing-tmp-1-0","to":"/home/user/project.txt","mode":420}
{"op":"file.remove","path":"/home/user/project.txt.jing-tmp-1-0"}
{"op":"file.lock","path":"/home/user/project.txt"}
{"op":"file.unlock","handle":3}
{"op":"directory.open","path":"/home/user"}
{"op":"directory.next","handle":2}
{"op":"directory.close","handle":2}
```

响应始终为一行 JSON。成功时：

```json
{"ok":true,"result":{"exit_code":0,"term_signal":0,"timed_out":false,"truncated":false,"stdout_base64":"...","stderr_base64":"..."}}
```

失败时：

```json
{"ok":false,"error":"...","code":5}
```

`hello` 返回 `protocol`、服务进程 `uid`/`pid`、当前能力，以及主机身份字段
`host_id`（`/etc/machine-id`，缺失时 `/var/lib/dbus/machine-id`，再退回
hostname）、`host_id_source`（`machine-id` / `hostname` / `unknown`）、
`hostname` 与 `boot_id`（去连字符小写）；能力列表含 `host.identity`。
这些字段是执行主机归因线索，不是认证机制（认证仍是 `SO_PEERCRED` /
sshd / PAM）。`environment` 返回
模型提示词用的环境文本；`shell.run` 直接调用 `libliui_unix_shell_run`，
`stdout`/`stderr` 用 base64 传回，避免 shell 输出中的任意字节破坏 JSON。
`timeout_ms` 为 0 时使用库默认值。

`shell.run.stream` 调用 `libliui_unix_shell_run_stream`：先返回若干事件行，
最后返回与 `shell.run` 相同的最终结果。事件行不是请求响应，读取方必须继续
读到最终 `ok` 行：

```json
{"event":"shell.output","stream":"stdout","data_base64":"..."}
{"ok":true,"result":{"exit_code":0,"term_signal":0,"timed_out":false,"truncated":false,"stdout_base64":"...","stderr_base64":"..."}}
```

事件块边界由底层 `read` 决定，可能拆分 UTF-8 或一行文本；客户端必须按字节
累积。`shell.run` 保持非流式兼容，`hello` 的 `capabilities` 同时列出两者。

`shell.start` 返回持久作业 id，后续操作不再阻塞整条连接：

- `shell.poll` 等待/收集 `shell.output` 事件，返回 `events`、`finished`、
  `pid`，结束后附最终结果；
- `shell.input` 向 stdin 管道写入 base64 数据，`eof` 关闭 stdin；
- `shell.signal` 向进程组发送信号；
- `shell.stop` 请求取消。

这条会话通道支持普通管道 stdin/信号，也支持 `tty: true` 的 POSIX PTY
（合并 stdout/stderr、Ctrl-D、窗口大小）；景的远端 `shell_tty` 已接到该
模式。

会话输出有内存上限：`shell.output` 事件队列最多保留 256 个事件（每个底层
read chunk 一个事件）。客户端长期不轮询导致队列满时，服务端设置
`session output queue exceeded` 错误并终止命令，而不是无限增长内存。PTY 的
最终 stdout 捕获另有 4 MiB 上限，超出时结果 `truncated: true`；普通管道
路径复用 `libliui_unix` 的 4 MiB 捕获上限。

session 属于发起 `shell.start` 的那条 UDS 连接：该连接断开时，服务端停止
并移除该连接创建的 session，避免留下无人能 poll 的孤儿进程。连接存活期间，
其他连接仍可按 `job_id` 使用 `shell.poll`/`shell.input`/`shell.signal`/
`shell.stop`；景用独立控制连接输入和发送信号依赖这一点。

unixd 收到 `SIGTERM`/`SIGINT` 退出时关闭 listener，停止所有 session 并等待
会话线程结束（最多 3 秒），然后 `shutdown` 全部活动客户端 socket 并显式
join 客户端线程；因此服务重启或 systemd 停止不会把运行中的 shell 命令组
留成孤儿，也不会在仍有连接线程时直接退出。

已结束但无人 `shell.poll` 的 session 默认保留 5 分钟；超过后主循环清理该
session，之后对旧 `job_id` 的 poll 返回 `unknown shell session`。可用环境
变量 `LIBLIUI_UNIXD_SESSION_TTL_MS` 覆盖（毫秒；0 禁用过期），运行中的
session 不受此 TTL 影响。

并发客户端连接默认最多 64 条；`LIBLIUI_UNIXD_MAX_CLIENTS` 可覆盖（1–4096）。
超限连接会先收到 `too many unixd clients` 错误响应，然后被关闭；连接正常
关闭后槽位立即回收。该上限只约束连接线程/连接数，不改变同 uid 的会话共享
语义。

并发 shell session 默认最多 256 个；`LIBLIUI_UNIXD_MAX_SESSIONS` 可覆盖
（1–4096）。`sessions` 表在 session 被 poll 到结束结果或 TTL 清理前都占位；
超限的 `shell.start` 返回 `too many unixd sessions`。创建 session 的连接断开
时，其 session 被停止并从表移除，槽位随之释放。

单连接同时打开的文件句柄默认最多 256 个；`LIBLIUI_UNIXD_MAX_OPEN_FILES`
可覆盖（1–4096）。超限的 `file.open` 返回 `too many open file handles`
（`INVALID_STATE`）；`file.close` 或连接断开后槽位立即释放。目录句柄每
连接上限 64 个（`too many open directory handles`），避免单个客户端耗尽
unixd 的 fd；文件锁每连接上限 64 个。

客户端连接有可选的读/写超时与重连：

```c
libliui_unix_client_set_timeout_ms(client, 15000);  /* 0 = 无超时 */
libliui_unix_client_reconnect(client);              /* 重新连接 + hello */
```

超时作用于 `request_json`/`environment`/文件目录句柄/`shell_run*` 的请求
发送与响应读取等待；发送大请求遇到服务端不读时用 `poll(POLLOUT)` 与
`send(MSG_DONTWAIT)` 守住同一个 deadline（超时返回
`LIBLIUI_RESULT_PLATFORM` 且 `errno == ETIMEDOUT`）；流式命令仍由服务端的
`timeout_ms` 约束。`reconnect` 关闭旧连接并按客户端记录的 socket 路径重连、
重做 `hello`；旧连接上的文件/目录句柄与 shell session 随连接断开失效。

服务端响应发送也受总超时约束：`send_line` 使用单一 deadline，以
`poll(POLLOUT)`（100ms 切片，期间检查 `shutting_down`）配合
`send(MSG_DONTWAIT)` 分块写；客户端停止读取或写满缓冲区时在超时后关闭该
连接，而不是让连接线程无限阻塞。默认 5000ms，可用
`LIBLIUI_UNIXD_SEND_TIMEOUT_MS` 覆盖（1–60000ms）。这里不用
`SO_SNDTIMEO`：POSIX/Linux 的该选项只限制单次阻塞写，不是整条响应的总
超时。

`file.open` 的 `flags` 与 `libliui_unix_file_open_flags` 相同（READ=1、
WRITE=2、CREATE=4、TRUNCATE=8、EXCLUSIVE=16、NOFOLLOW=32、NO_SYMLINKS=64、
PRIVATE=128）；`flags=0`、未知位（`flags & ~255`）、只设 CREATE/TRUNCATE 而无写权限、
EXCLUSIVE 未与 CREATE 同时设置都返回 `INVALID_ARGUMENT`，不再静默忽略脏位。
NO_SYMLINKS 在 Linux 上用 `openat2(RESOLVE_NO_SYMLINKS)` 拒绝路径中的任意
符号链接；PRIVATE 让新建文件使用 0600，而不是 0666 & ~umask。请求带可选
`root`（绝对目录）时，`path` 按 `openat2(RESOLVE_BENEATH)` 相对该目录解析，
不能用 `..` 或符号链接逃出根目录；`file.open` 响应仍只返回句柄。
成功返回连接内唯一的 `handle`。`file.read`
按 `offset`、`capacity` 读取，返回 base64 数据和 `eof`；`file.write` 接收 base64
数据并返回 `written`。单次读写的载荷上限为 8 MiB，超过上限返回
`INVALID_ARGUMENT`。`file.stat` 返回 kind/mode/uid/gid/size/mtime_ms，并追加
inode/device/ctime_ms/mtime_ns 供编辑并发检查；旧 `libliui_unix_file_stat`
调用方按 `struct_size` 只读取原有字段。
`file.rename` 接收 `from`、`to` 和可选 `mode`（0–07777）：给了 `mode` 先
以 `O_NOFOLLOW` 打开 `from`、确认是普通文件并 `fchmod`，再 `rename(2)` 覆盖
目标并对目标父目录 `fsync`（失败会报告错误），供
`FileProvider::replace` 做原子替换（临时文件写在目标同目录，因此仍在同一
文件系统）；`file.remove` 删除路径，`ENOENT` 视为成功（清理临时文件幂等）。
`file.stage` 接收 `root`、`path`：服务端在目标父目录内用
随机名创建 `O_EXCL|O_NOFOLLOW|NO_SYMLINKS` 的临时文件并返回连接内句柄；
客户端通过普通 `file.write`/`file.sync` 写入后调用 `file.commit`。`commit`
先（可选）校验 `expected_inode`/`expected_device`/`expected_size`/
`expected_ctime_ms`/`expected_mtime_ns`/`expected_hash`，再 `fchmod`、目录 `fsync` 和
`renameat` 提交；失败或 `file.close` 会清理临时文件。客户端不再提供临时
文件名，这是景远端 `fs_edit` 的协议级原子替换路径。
`file.lock` 对 canonical 路径的哈希锁文件加 `flock(LOCK_EX)` 并返回连接内
`handle`，`file.unlock` 释放；锁目录与本地 `FileProvider::lock_path` 相同
（`$XDG_RUNTIME_DIR/libliui-jing-locks`，无则
`/tmp/libliui-jing-locks-<uid>`，0700 且校验属主），用于 `fs_edit` 的跨进程
串行化；每连接最多 64 个锁（`too many open file locks`），连接关闭时释放。
目录使用 `directory.open`/`directory.next`/`directory.close`，`next` 返回
base64 名称和 kind，`done: true` 表示结束。文件与目录句柄都按连接隔离；
连接关闭时服务端释放该连接的全部句柄。文件/目录操作的系统错误响应还会
携带数值 `errno`，客户端用它设置 `errno`。`file.canonical` 不接受句柄，
按服务端进程 cwd 解析相对路径并做 `weakly_canonical`，返回绝对 `path`；
景的远端文件 provider 用它比较工作区根与目标路径。

协议面向本机 UDS；它不是直接暴露到局域网的认证协议。

### 能力描述

环境响应中的 `detected capabilities` 来自声明式能力文件：

```text
capabilities/unix/documents-libreoffice.json
capabilities/unix/documents-pandoc.json
capabilities/unix/media-ffmpeg.json
capabilities/unix/search-ripgrep.json
capabilities/unix/data-jq.json
```

每个描述只包含能力 ID、标题、说明、可执行文件名和提示词；是否存在由
`PATH` 探测决定。模型看到的是真实存在的系统能力，而不是一组固定工具类。
安装后文件位于 `$prefix/share/libliui/unix/capabilities`；开发和用户配置
可用 `LIBLIUI_UNIX_CAPABILITY_DIR`（冒号分隔目录）追加描述。

## 认证与远程访问

本机：

```text
客户端 UDS → getsockopt(SO_PEERCRED) → uid == 服务 euid
```

因此 socket 权限和 Unix 用户身份是第一道边界；服务端不读取或比较密码。

远程建议通过 SSH 的 stdio 或 streamlocal 转发访问同一个 UDS：

```sh
ssh -L /tmp/libliui-unix.sock:/run/user/1000/libliui/unix.sock user@host
```

登录由 OpenSSH/sshd 使用系统账号和 PAM 完成；转发连接在主机侧仍由用户的
sshd 进程发起，因此 `libliui-unixd` 看到的是该用户的本地 UDS 连接。
不要在 Ubuntu/Linux 上实现一个自建密码协议和明文 TCP 端口。

以后如果需要 Android 原生客户端直接访问局域网，应在独立网关中实现
TLS + PAM 认证 helper + 短期 token；网关转发到本机 UDS，不应修改
`libliui-unixd` 的本机信任模型。

## 客户端

`libliui_unix` 同时提供客户端 C ABI 与 C++ 封装：

```c
libliui_unix_client *client = NULL;
libliui_unix_client_connect("/run/user/1000/libliui/unix.sock", &client);
libliui_unix_client_environment(client, &text, &text_length);
libliui_unix_client_shell_run(client, command, command_length, timeout_ms,
                              &result);
```

C++ 使用 `libliui::native::ServiceClient::connect(path)`，随后调用
`environment()`、`shell_run()` 或 `shell_run_stream()`。景的
`--unix-socket PATH` 正是使用这个客户端；没有该参数时仍走进程内
`libliui_unix` 的本地 provider。

远端文件句柄 C ABI：

```c
libliui_unix_client_file_open(client, path, path_length, flags, &handle);
libliui_unix_client_file_read(client, handle, offset, data, capacity,
                              &length, &eof);
libliui_unix_client_file_write(client, handle, offset, data, length,
                               &written);
libliui_unix_client_file_truncate(client, handle, length);
libliui_unix_client_file_get_stat(client, handle, &stat);
libliui_unix_client_file_sync(client, handle, data_only);
libliui_unix_client_file_close(client, handle);
libliui_unix_client_directory_open(client, path, path_length, &handle);
libliui_unix_client_directory_next(client, handle, name, capacity,
                                   &length, &kind);
libliui_unix_client_directory_close(client, handle);
```

这些句柄属于传入的客户端连接，`client` 销毁时连接上的句柄随之失效；
操作失败时，远端提供系统错误的情况下 `errno` 携带该错误。C++26 对应
`libliui::native::RemoteFile` 与 `RemoteDirectory`，用法与本地
`File`/`Directory` 一致，但创建时必须传入 `ServiceClient`，且该客户端必须
比远端句柄活得更久。`ServiceClient::native_handle()` 只提供非拥有句柄，
便于 C++ 与 C ABI 混用。单次远程读写载荷上限为 8 MiB。

景在未指定 `--unix-socket` 时使用本地 `fs_*` 句柄；指定后 `fs_*` 改用
上述远端 provider，远端文件工作区根取 unixd 进程 cwd（环境文本的
`cwd:`）。远端 `fs_watch` 使用同一 Provider 的持久化快照轮询，返回
`polling=true`，不冒充内核 inotify；`process_*` 通过 unixd 的
`process.list`/`process.inspect`/`process.tree` 读取执行主机 `/proc`；
`journal.query` 复用同一 sd-journal 查询器并返回 host_id/hostname/boot_id，
远端 `operation_context` 也沿该通道查询执行主机。服务不可用或 provider 未实现时仍 fail-closed，不回退到本机进程。本机工作区
继续用于本地备份和状态。窗口模式与 `--mode rpc` 都按这条路径接线。

景会把执行主机写进操作账本：`--unix-socket` 时用 `hello` 的
`host_id`/`hostname`/`boot_id` 填 `operations.exec_host_*`（kind 为
`remote`），并把 `shell.poll` 的远端 `pid` 写回 Agent job 与账本的 `pid`；
远端/未知归因的操作在 `operation_context` 里不查本机 journal。

有状态 session 的原始操作通过：

```c
libliui_unix_client_request_json(client, request_json, request_length,
                                 &result_json, &result_length);
```

发送和接收 JSON result；C++ ServiceClient 对应 `request_json()`。它让
`shell.start/poll/input/signal/stop` 等新操作无需继续扩展大量专用 C ABI。
景的远端 `ShellRunner` 已使用这条 session 路径支持 stdin、信号和
`tty: true` 的 PTY。

流式入口：

```c
libliui_unix_shell_run_stream(command, command_length, timeout_ms,
                              callback, userdata, &result);
libliui_unix_client_shell_run_stream(client, command, command_length,
                                     timeout_ms, callback, userdata,
                                     &result);
```

回调中的 `data` 只在调用期间有效，可能不是合法 UTF-8。C++ 封装为
`libliui::native::StreamCallback`，景的 Agent 把每个 chunk 作为系统面板
事件送到 UI 线程。

流回调返回 `false` 可以请求终止；静默命令另有
`libliui_unix_shell_run_stream_ex` 的轮询回调（`ContinueCallback`），运行
循环会周期性检查它并终止进程组。这个能力用于 Agent 的 `shell_stop` 和
界面停止按钮；`shell.run.stream` 协议本身仍是只读输出流。远端停止由客户端
的 continue 回调触发：客户端关闭该流连接，服务端检测到对端关闭后终止进程组。

## 安全边界

- 只监听 UDS；默认 socket 模式 0600；
- 只接受与服务进程相同有效 uid 的对端；
- 命令和文件/目录操作以服务用户的权限执行，不自动提权；服务端不额外施加
  路径沙箱，路径审批由上层客户端负责；
- unixd 为 `shell.run`、`shell.run.stream` 和 `shell.start` 尝试创建 cgroup
  v2 子域并设置 memory.max/pids.max（默认 4 GiB/512 个任务；可用
  `LIBLIUI_UNIXD_SHELL_MEMORY_MAX` / `LIBLIUI_UNIXD_SHELL_PIDS_MAX` 覆盖，
  0 表示关闭）；可选 `LIBLIUI_UNIXD_SHELL_CPU_MAX` 写入 cpu.max。当前用户的
  cgroup 树不可写时 best-effort 跳过；若设置
  `LIBLIUI_UNIXD_REQUIRE_SHELL_CGROUP=1`，创建失败则 shell 请求直接失败。
  服务退出或会话结束时清理并终止残留进程；
- 可选用 `LIBLIUI_UNIXD_TOKEN`（或逗号分隔的
  `LIBLIUI_UNIXD_TOKENS`）开启 token gate：客户端必须在 `hello` 携带
  `LIBLIUI_UNIX_TOKEN` 对应 token，认证前除 `hello` 外的操作都返回失败。
  默认不启用；服务端启动后从环境中清除 token，普通 shell 子进程也不继承
  token。token 通过环境变量传递，不能替代不同 UID/网关的隔离，服务仍只接受
  同 UID 对端；
- PAM/系统账号认证由 sshd 负责，服务不保存密码、不支持明文密码协议；
- 服务不包含 Agent 的工具授权 UI；需要审批的调用仍由上层客户端处理；
- 客户端、监听端和 accepted socket 都在创建/接受时设置 `SOCK_CLOEXEC`；
  shell 子进程在 `dup2` 后关闭调用方传入的 stdin 原 fd，并在 exec 前清空
  信号屏蔽、把 `SIGPIPE` 恢复为默认；PTY 子进程也清空信号屏蔽。因此命令
  子进程不应继承监听 socket、连接 socket、额外 fd 或父进程的 blocked/ignored
  SIGPIPE；
- 已有 socket 路径时先 connect 探测：能连上视为 live 并拒绝启动；只有
  `ECONNREFUSED`/`ENOENT` 的 stale socket 才 unlink，不再抢占正在运行的
  `libliui-unixd`；
- `shell.run`/`shell_run_pty` 必须能回收自己的子进程；如果宿主把
  `SIGCHLD` 设为忽略，或另有信号处理器抢先回收，`waitpid` 无法取得退出
  状态时返回 `LIBLIUI_RESULT_PLATFORM`，不把未知状态伪造成退出码 0；
- unixd 的持久 PTY 会话也遵循同样的等待语义：`waitpid` 失败（例如服务从
  已忽略 `SIGCHLD` 的父进程继承）时，会话以 `shell wait failed` 结束，
  不无限等待或伪造退出码；
- PTY master 在创建时就设为非阻塞，避免输入线程在 worker 设置 flag 前阻塞；
  slave 名称使用线程安全的 `ptsname_r`，避免多个并发 PTY 竞争静态缓冲；
  unixd PTY 子进程也清空信号屏蔽；`shell.start` 的 `timeout_ms: 0` 统一按
  默认值处理，行为与 `shell.run` 一致；
- 本地 UDS 的阻塞 `connect` 在 `EINTR` 时重试；服务端阻塞 `accept4` 也在
  `EINTR` 时继续等待，不被普通信号打断成服务错误；
- 远程网络暴露、多用户账号映射和特权 helper 属于后续独立网关工作。

这些约定来自公开的 fd/信号继承语义：
[POSIX posix_spawn](https://pubs.opengroup.org/onlinepubs/9699919799/functions/posix_spawn.html)
要求调用方用 `FD_CLOEXEC` 防止描述符进入子进程；
[accept4/SOCK_CLOEXEC 检查](https://llvm.googlesource.com/clang-tools-extra/+/5265b7e551361f030561e57ffd0344db3a199241/docs/clang-tidy/checks/android-cloexec-accept4.rst)
指出 accept 出的敏感 fd 会跨 fork+exec 泄漏；
[SIGPIPE 继承案例](https://github.com/libcna/cna/commit/b4b1c3ced04a94724dff13089a1c06d991b92edc)
说明父进程忽略 SIGPIPE 会让子进程继续运行。对应本项目的现象是 unixd 与
客户端 socket 会进入 shell 子进程，而 fish 等 shell 对 SIGPIPE 自身也有
不同处置，因此必须在 spawn 边界清理，不能依赖 shell 代劳。
PTY master 的创建即非阻塞和 `ptsname_r` 的可重入选择依据
[ptsname(3)](https://man7.org/linux/man-pages/man3/ptsname.3.html)：
`ptsname` 返回静态缓冲，不适合并发 PTY 创建。

## 多客户端并发与同步

unixd 用主线程 `poll`/`accept4` 接连接，每个连接一个受跟踪线程串行处理
该连接上的 JSONL 请求（同一连接按请求顺序逐个响应，响应只由该连接线程写，
不会交叉）。共享状态只有：`sessions` map（`sessions_mutex` 保护）、每个
`ShellSession` 的 `mutex`/条件变量/事件队列、`live_sessions` 原子计数和
`shutting_down`；客户端线程列表由主线程维护，文件/目录句柄表
（`RemoteFileSet`）按连接私有。session 由 `shell.start` 创建，`owner_fd`
记录创建连接；session 对象由 `shared_ptr` 保活，map 删除后 worker/正在 poll
的连接仍能安全访问。

同步约定与异常处理（2026-12-20 复查并修复了几处旧行为）：

- 会话事件队列上限 256 个 chunk；队列满时记录 `session output queue
  exceeded`、置 `stop` 并终止命令，避免不轮询的客户端拖爆内存；
- 同一 uid 的其它连接可以按 `job_id` 访问 session（设计允许：景的
  `shell.input`/`shell.signal` 用独立的惰性重连控制连接，`shell.start`/
  `shell.poll`/`shell.stop` 用主连接）；job_id 是随机 128-bit token
  （`session-` + 32 位小写十六进制），不可从序号枚举；知道 id 的同 uid
  进程仍可访问，没有额外的 ACL/认证；
- 多个连接同时 `shell.poll` 同一个 session 时，事件从共享队列 `pop`，
  每个事件只会被一个 poller 取走；首次看到 `finished` 且队列已空的 poll
  负责从 map 删除 session，之后的 poll 返回 `unknown shell session`；
  并发 poller 可能各拿到一次最终结果；
- **发送失败不丢事件**：poll 先把事件从队列取出并构造响应，`send_line`
  成功后才删除 session；发送失败时把取出的事件按原顺序放回队首并唤醒
  等待者（旧实现先弹出、发送失败即丢）；
- **过期 job 号不再拆连接**：`find_session` 失败（未知/已回收 session）
  只返回错误响应并保持该连接上的其它 session/文件句柄；旧实现从
  `handle_session_poll/input/signal/stop` 返回 false，会让 `serve_client`
  结束循环并关闭整条连接；
- **owner 断开**：`stop_sessions_owned_by(fd)` 停止并移除该连接创建的
  session；其它连接对旧 `job_id` 的 poll 得到 `unknown shell session`
  而不是阻塞；owner_fd 在 `close(fd)` 之前处理，所以 fd 号被新连接复用
  时 map 里已无旧 session；
- **已结束 session 的 input/signal** 返回 `INVALID_STATE`
  （`shell session already finished`），不写已关闭 fd、不向可能已回收的
  pid/pgid 发信号；
- **shell.input 部分写**：stdin 管道/PTY master 非阻塞，遇 `EAGAIN` 时用
  `poll(POLLOUT)` 等最多 5 秒继续写完整数据并报告实际 `written`，不再把
  部分写入当成功（调用方一次请求不会重试，旧实现会静默截断输入）；
- 锁顺序：`sessions_mutex` 与 `session->mutex` 不嵌套反向获取（`stop`/
  `shutdown` 先在 `sessions_mutex` 下收集再释放后锁 session）；条件变量等待
  都带谓词并释放锁；
- 客户端线程生命周期：主循环定期 join 已结束连接；服务退出时先对活动客户端
  fd 做 `shutdown`，再 join 全部连接线程。读循环每 100ms poll 检查
  `shutting_down`；同步 `shell.run` 在服务退出或 peer 断开时通过
  `continue_fn` 终止进程组；
- 已知限制：每连接一个线程，默认并发连接上限 64、session 上限 256（分别
  可用 `LIBLIUI_UNIXD_MAX_CLIENTS` / `LIBLIUI_UNIXD_MAX_SESSIONS` 调整）；
  同 uid 若获得或泄露了随机 job_id 仍可控制对应 session，没有独立 ACL/
  认证（跨用户隔离需要独立网关/session token，属于后续工作）。

## 当前验收

`unixd.protocol` 覆盖：

- socket 创建与 0600 权限；
- `hello`、`environment`、`shell.run`；
- 文件 open/read/write/truncate/stat/sync/close 与目录 open/next/close；
- `file.canonical` 的 cwd 相对解析与 `weakly_canonical`；
- 文件/目录句柄按连接隔离，另一连接不能使用已打开的句柄；
- `shell.run.stream` 的事件行与最终结果；
- `shell.start`/`shell.poll`/`shell.input`/`shell.signal` 的 stdin 与信号；
- `shell.start` 的 PTY `timeout_ms: 0` 使用默认超时，而不是立即超时；
- 普通与 PTY session 在客户端不轮询、输出量超过 256 个 chunk 时终止并返回
  `session output queue exceeded`；
- 以 `SIGCHLD` ignored 启动的 unixd 中，PTY `shell.start` 终止并返回
  `shell wait failed`；
- 发起 session 的连接断开后，该 session 的进程被停止且无法再被 poll；
- SIGTERM 停止 unixd 时，运行中的 session 子进程必须随服务一起退出；
- SIGTERM 期间仍有空闲客户端和同步 `shell.run sleep 60` 时，服务必须快速
  退出并取消该命令的子进程，而不是等待 60 秒超时；
- 已完成但不再被 poll 的 session 在 TTL 后被清理，运行中 session 仍可被
  poll/input/signal；
- `unixd.multiclient`：另一连接可向 owner 的 session 输入；已结束未回收
  session 的 input/signal 返回 `already finished`；陈旧 job 号只返回错误
  不关闭连接；owner 断开后 session 停止并移除、其它连接继续可用；
- 流式客户端取消与静默命令的进程组终止；
- shell 真实输出、退出码、超时与逐段 stdout/stderr；
- `SIGCHLD` 被忽略时 shell/PTY 返回等待失败，而不是假成功；
- shell 子进程的 `/proc/<pid>/fd` 不含继承的 socket；客户端本地 shell
  子进程同样不留服务连接；
- 在 live socket 上启动第二个 `libliui-unixd` 被拒绝，原服务继续可用；
- `LIBLIUI_UNIXD_MAX_CLIENTS=2` 时第三个连接收到 `too many unixd clients`，
  关闭一个已有连接后新连接可重新通过 `hello`；
- `LIBLIUI_UNIXD_MAX_SESSIONS=2` 时第三次 `shell.start` 收到
  `too many unixd sessions`，owner 连接断开后新连接可重新创建 session；
- 连续两个 `shell.start` 返回的 job_id 都是 `session-` 加 32 位小写
  十六进制随机 token，且互不相同，不再从 `session-N` 序号推断；
- 假 unixd 只完成 hello 后不读后续请求时，客户端发送 2 MiB
  `request_json`（200ms 超时）必须在 deadline 附近返回
  `PLATFORM`/`ETIMEDOUT`，不能等服务端 1.5 秒后关闭连接；
- 客户端发送大 `shell.run` 后停止读取时，服务端在
  `LIBLIUI_UNIXD_SEND_TIMEOUT_MS=100` 下退出该连接线程，不留下无限阻塞的
  send；同 uid 的其它连接仍可正常 `hello`；
- 非法 JSON、缺少 `op`、字段错误；
- 同一用户第二个连接；
- 服务停止和 socket 清理。

该测试不模拟跨 uid 拒绝，也不启动真实 sshd；SSH/PAM 路径是系统账号层面的
部署约定，而不是本服务内的密码实现。

`jing.agency_remote` 另行验证景从 `--unix-socket` 调用服务端、服务端再调用
真实 shell 的完整路径，并检查右侧系统流节点；它仍使用本地 UDS 和假模型，
不是对真实 SSH 登录的替代品。

SSH/PAM 路径的真实传输验收（不改系统 sshd 配置）：

```sh
tests/integration/ssh_unixd.sh build
```

该脚本生成临时 host/client key，在当前用户下启动临时 sshd（`UsePAM yes`），
通过 SSH streamlocal forwarding 连接 `libliui-unixd`，再运行
`libliui_unix_client_test`。它验证的是 SSH 密钥登录下的 SSH/PAM 账号会话
路径；没有修改系统账号或 `/etc/ssh`。

SSH 密码/PAM 代码路径的自动验收（同样不修改宿主 sshd/PAM/账号）：

```sh
tests/integration/ssh_unixd_password.sh build
```

脚本在私有 user+mount namespace 中把当前用户映射为 namespace root，临时
bind mount 一个使用 `pam_permit` 的 PAM 服务并启动 `sshd`（`UsePAM yes`、
`PasswordAuthentication yes`、`PermitRootLogin yes`），再用 `sshpass` 通过
密码认证建立 streamlocal forwarding，最后运行同一个
`libliui_unix_client_test`。它验证 OpenSSH 密码认证 + PAM 会话 + 转发的
代码路径和临时命名空间测试夹具，不验证真实系统账号密码、宿主 PAM 策略或
密码变更流程；bind mount 只存在于子命名空间。
