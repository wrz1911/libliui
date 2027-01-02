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

## 协议（libliui-unix/0.2 二进制多路复用帧）

自 R8 起协议为 `libliui-unix/0.2`，**不再使用 NDJSON、不再使用 base64 传二进制**，也不保留
`libliui-unix/0.1` 双协议栈或旧帧 shim。每帧由 **32 字节定长小端头** + JSON 控制体 + 裸二进制
payload 组成：

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0 | magic | u32 | `0x324E554A`（小端内存字节 `"JUN2"`） |
| 4 | version | u16 | `2` |
| 6 | type | u16 | `1`=request，`2`=response，`3`=event，`4`=cancel |
| 8 | flags | u32 | 保留（当前 0） |
| 12 | req_id | u64 | 非 0 请求关联键；response/event/cancel 回带同一 `req_id` |
| 20 | json_len | u32 | 紧随其后的 JSON 控制体字节数（上限 16 MiB） |
| 24 | body_len | u64 | JSON 之后的裸 payload 字节数（上限 16 MiB） |

- 首帧强制必须是 `type=1`（request）且 `op="hello"`，`protocol` 必须严格等于
  `"libliui-unix/0.2"`，`capabilities` 必须包含客户端必需能力位 `mux`、`raw_payload`、`resume`；
  服务端回包 `result.protocol` 与 `result.capabilities`（含 `mux`/`raw_payload`/`resume` 及全部
  支持的 op 名）也经客户端强校验。版本或能力不符：回明确错误帧后**关闭连接**。
- 若首字节是 `{`（旧 0.1 NDJSON 客户端）：服务端回一行明确的
  `{"ok":false,"error":"unsupported protocol: libliui-unix/0.1 is retired, ...","code":2}` 文本后
  立即关闭连接，绝不解析执行 0.1 业务。
- 认证：`SO_PEERCRED` 要求对端 uid 与服务端相同；若服务端配置了 `LIBLIUI_UNIXD_TOKEN` /
  `LIBLIUI_UNIXD_TOKENS`，`hello` 需携带有效 `token`（常数时间比较），token 错误或未认证调用
  返回 `token authorization required` 错误但保持连接，允许同连接重发 `hello` 携带正确 token。
- 二进制一律走 `body` 裸字节（零 33% base64 膨胀）：
  - `file.read`：请求 `{op:"file.read",handle,offset,capacity}` → 响应 JSON `{length,eof}` + 裸 body 数据；
  - `file.write`：请求 JSON `{op:"file.write",handle,offset}` + **裸 body 文件字节** → 响应 `{written}`；
  - `shell.run` / 流式 `shell.run.stream` 最终 response：JSON `{exit_code,term_signal,timed_out,truncated,stdout_length,stderr_length}` + 裸 body（前 `stdout_length` 字节为 stdout，余下为 stderr）；
  - `shell.run.stream` 的 `type=3` 中间事件帧：`req_id` 关联本次请求，JSON `{event:"shell.output",stream:"stdout"|"stderr"}` + **裸 body 输出字节**；多路复用下不同 `req_id` 的事件帧不会混淆；
  - `shell.input`：请求 JSON `{op:"shell.input",job_id,resume_token,eof}` + **裸 body stdin 字节** → `{written}`；
  - `shell.poll`：响应 JSON 含 `events`（每项 `{event,stream,seq,offset,length}`）、`next_offset`、`finished`、`pid` 等，所有本次事件字节依次拼接在裸 body，每项用 `offset`/`length` 切片；若 finished 且正常，最终汇总 stdout/stderr 拼在 body 尾部并由内层 `result.stdout_offset`/`stdout_length`/`stderr_offset`/`stderr_length` 定位。
- 多路复用与背压：
  - 同一连接允许最多 128 个 `req_id` 并发 in-flight，响应/事件按 `req_id` 乱序返回零错位；
  - 客户端超时只向服务端发送 `type=4`（CANCEL，`req_id`）并丢弃该 `req_id` 迟到响应，**连接保持健康继续复用**；`CANCEL` 帧同理取消单个请求；坏 JSON 只回该 `req_id` 错误不断连；只有 magic/version/帧方向错误、长度超上限才判定错帧 poisoned 断开整条连接（客户端自动重连）。
  - 读帧按 32B 定长头与精确长度一次读满，O(n) 无缓冲 `find`/`erase` 重扫，空闲等待不做 100ms 空醒。

`hello` 除 `protocol` 与 `capabilities` 外返回 `uid`/`pid` 及主机身份 `host_id`、
`host_id_source`、`hostname`、`boot_id`（进程内缓存只读一次，供账本执行主机归因；归因不是认证）。
轻量查询可发 `host.info` 返回同样的主机身份字段（无需在已握手连接上重复发 0.1 hello）。

持久会话 `shell.start` 返回 `{job_id, resume_token}`：

- `shell.poll` 必须带 `job_id` + `resume_token`（严格属主校验，常数时间比较；错误或缺失 token
  返回 `shell session owner mismatch` 拒绝且不弹出任何输出）以及 `offset`（首次传 1）。
  服务端做**非破坏游标读取**：只有客户端下次请求把 `offset` 推进到上次返回的 `next_offset`，
  服务端才释放游标之前的缓冲（ack-and-release），因此断线重试同一 `offset` 幂等不丢不重；
  finished 后的最终结果在 TTL 内仍可查询，不会在首次取空时立即销毁；
- `shell.input` / `shell.signal` / `shell.stop` / `shell.resize`（新增，参数 `rows`/`cols`）同样必须携带
  匹配的 `resume_token`，可从任意连接凭 token 发送而不互偷其它客户端的数据。

会话与 socket 解耦（断连 grace 保活）：拥有 session 的连接断开时**不会立即杀任务**，而是把
session 标记为孤儿进入 grace（默认 **60000ms**，`LIBLIUI_UNIXD_SESSION_GRACE_MS` 可配）；期间远端
进程持续运行，输出写入服务端三级缓冲。客户端在 grace 内重新连接并凭 `job_id` + `resume_token` +
`offset` 发起 `shell.poll` 即重新 attach 并恢复游标续拉。超过 grace 仍无任何活跃连接 attach 时，
服务端才把 `stop` 置位终止并回收该孤儿 session。

输出三级无损缓冲（绝不因队列满杀任务）：

1. **L1 内存环**（默认上限 4 MiB，`LIBLIUI_UNIXD_SESSION_MEM_BUFFER_BYTES` 可配）；
2. **L2 磁盘分段溢写**（内存环超水位把最老 chunk 溢写到 `$XDG_RUNTIME_DIR/libliui-session-spill/` 下
   按 1 MiB 滚动的分段文件，总溢写限额默认 128 MiB，`LIBLIUI_UNIXD_SESSION_SPILL_MAX_BYTES`；
   客户端确认游标推进后已消费分段立即 `unlink` 释放磁盘）；
3. **L3 停读子进程 fd 内核背压**（当溢写达限额或磁盘溢写失败时置 `read_paused`，shell 执行引擎的
   `read_gate` 暂停 `read` 子进程 stdout/stderr 管道，内核管道写满后自然阻塞子进程 `write`，
   **一字节不丢、不杀任务**；恢复消费降低水位后自动恢复读取；10 秒完全无消费兜底触发取消防永久悬挂）。

PTY 的最终 stdout 汇总捕获保留 4 MiB 上限（超出 `truncated: true`），但事件流仍推送完整输出字节。

unixd 收到 `SIGTERM`/`SIGINT` 退出时关闭 listener，停止所有 session 并等待
会话线程结束（最多 3 秒），然后 `shutdown` 全部活动客户端 socket 并显式
join 客户端线程；因此服务重启或 systemd 停止不会把运行中的 shell 命令组
留成孤儿，也不会在仍有连接线程时直接退出。

已结束的 session 在 TTL 内保留最终结果供断连续传重查（不再首次 poll 取空即删），默认保留 5 分钟；超过后主循环清理该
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

客户端 `libliui_unix_client` 支持**多线程并发调用**（内部多路复用 reader 线程按 `req_id` 分发响应）。
`timeout_ms` 默认 15000ms（`set_timeout_ms(0)` 显式禁用超时）。超时作用于 `request_json`/
`request_binary`/`environment`/文件目录句柄/`shell_run*` 的请求发送与响应读取等待；发送大请求遇到
服务端不读时用 `poll(POLLOUT)` 与 `send(MSG_DONTWAIT)` 守住同一个 deadline。单请求超时只发 `CANCEL`
帧取消对应 `req_id` 并丢弃迟到响应（返回 `LIBLIUI_RESULT_PLATFORM` 且 `errno == ETIMEDOUT`），
**不毒化连接**，后续请求在同一连接上继续正常工作；错帧或断连标 poisoned 后下一次请求前自动重连。
`reconnect` 显式关闭旧连接重连并重做 0.2 `hello`；旧连接上的文件/目录句柄失效（句柄编码连接标签不会
撞号），远端 shell session 在服务端 grace 内继续存活，可凭 `resume_token`+`offset` 续拉。

服务端响应发送也受总超时约束：帧发送使用单一 deadline，以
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
成功返回连接内唯一的 `handle`（高 24 位编码连接标签，跨连接句柄绝不会撞号误用）。`file.read`
按 `offset`、`capacity` 读取，裸 payload 返回文件字节、JSON 返回 `length` 和 `eof`；`file.write` 接收
裸 payload 字节并返回 `written`（协议路径完全不经 base64）。单次读写的载荷上限为 8 MiB，超过上限返回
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
先（可选）校验 `expected_inode`/`expected_device`/`expected_size`/`expected_ctime_ms`/`expected_mtime_ns`（五项元数据全中即确认版本未变，不再白读最多 64 MiB 全文算 hash，支持任意大小文件；元数据不符立即拒绝），再 `fchmod`、文件 `fsync` 和
`renameat` 提交；失败或 `file.close` 会清理临时文件。客户端不再提供临时
文件名，这是景远端 `fs_edit` 的协议级原子替换路径。
`file.lock` 对 canonical 路径的哈希锁文件加非阻塞 `flock(LOCK_EX|LOCK_NB)` 带超时（默认 5000ms）并支持同连接可重入计数，返回连接内
`handle`，`file.unlock` 释放；锁目录与本地 `FileProvider::lock_path` 相同
（`$XDG_RUNTIME_DIR/libliui-jing-locks`，无则
`/tmp/libliui-jing-locks-<uid>`，0700 且校验属主），用于 `fs_edit` 的跨进程
串行化；每连接最多 64 个锁（`too many open file locks`），连接关闭时释放。
目录使用 `directory.open`/`directory.next`/`directory.close`，`next` 把名称裸字节放在响应
payload、JSON 返回 `kind` 与 `done`（`done: true` 表示结束）。批量接口：
`fs.stat_path` 支持一次传 `paths`（1–256 个路径）直接 `stat`/`lstat` 返回各项 `stat`（无需 open+stat+close）；
`fs.list_batch` 传 `path` 与 `limit` 单次 RPC 批量返回整个目录 `entries`（名称字节在裸 payload 中按 `offset`/`length`
切分，`truncated` 标记超限）。原生 watch 接口：`fs.watch`（`path`、`recursive`，非阻塞 inotify 单次订阅）、
`fs.watch_poll`（`watch_id`、`wait_ms`、`max_events`，去抖合并事件，溢出返回 `overflow:true, resync:true`
并自动重建订阅，剩余未返回事件保存在服务端 backlog 供下轮继续拉取不丢弃）、`fs.watch_close`。文件与目录句柄都按连接隔离；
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
`cwd:`）。远端 `fs_watch` 使用 unixd 原生非阻塞 inotify `fs.watch`（单次订阅 + `fs.watch_poll` 长轮询），返回
`polling=false`；千文件目录建订阅加读取变更只需数次 RPC，不再每次全树 open/stat/list 上万次 RPC；`process_*` 通过 unixd 的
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

发送和接收 JSON result（若响应带非空裸 body，会附 `payload_base64` 字段兜底供纯 JSON 调用方读取）；
C++ ServiceClient 对应 `request_json()`。携带裸二进制请求/响应字节请使用新增 C ABI（SOVERSION 1）：

```c
libliui_unix_client_request_binary(client, request_json, request_length,
                                   payload, payload_length,
                                   &out_result, &out_length,
                                   &out_payload, &out_payload_length);
```

它直接收发裸字节（零 base64），`out_result` 与 `out_payload` 均用 `libliui_unix_text_destroy` 释放。
景的远端 `ShellRunner` 通过它收发 `shell.poll` 事件裸字节与 `shell.input` 裸 stdin，
结合 `resume_token` 与 `offset` 实现断线重连续传。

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

同步约定与异常处理（R8 `libliui-unix/0.2` 更新）：

- 输出队列改为 L1 内存环 → L2 分段磁盘溢写 → L3 停读子进程 fd 内核背压三级缓冲，不再因队列满
  杀任务；仅在客户端主动 `shell.stop`/取消、命令自身超时或孤儿 session 超 grace 时终止进程；
- 所有 session 操作（`shell.poll`/`input`/`signal`/`stop`/`resize`）严格校验不可伪造的
  `resume_token`（常数时间比较），其它连接仅凭知道 `job_id` 不能读取输出或控制任务；持正确
  `resume_token` 的不同连接可按各自游标读取而不互偷输出；
- 文件句柄、目录句柄、stage、watch 与文件锁按连接私有（`RemoteFileSet` 加互斥锁保护多 worker
  并发），句柄编号编码连接标签，跨连接使用旧句柄一律报 `unknown handle`；
- 会话状态（`ShellSession`）独立于连接存在，连接断开仅 detach `conn_id` 进入 grace；
- 每连接一个 reader 线程解析定长帧，快请求由每连接 4 个 worker 线程处理，长阻塞请求（`shell.run`、
  `shell.poll`、`file.lock`、`shell.input`、`journal.query`、`fs.watch_poll` 等）在独立工作线程执行并
  响应 `CANCEL` 帧；socket 写统一由写锁保护整帧原子写出。

## 当前验收

`unixd.protocol`、`unixd.multiclient`、`unixd.r7_stability`、`unixd.r8_mux` 覆盖：

- socket 创建 0600 权限、`SO_PEERCRED` 与 `hello` 版本/能力位强校验（含 0.1 NDJSON、错误 protocol、
  缺 capabilities、客户端连旧 0.1 服务端双向明确拒绝测试）；
- `environment`、`host.info`、`shell.run`、`shell.run.stream`（EVENT 帧 + 裸 payload）；
- 文件 `open/read/write/truncate/stat/sync/close/canonical/rename/remove/stage/commit`（裸 payload 读写，
  commit 元数据全中快速路径与真实并发修改冲突拒绝）、`file.lock`/`unlock`（可重入、超时、断连释放）；
  文件/目录句柄按连接隔离；
- `shell.start`/`poll`/`input`/`signal`/`stop`/`resize` 的 `resume_token` 属主隔离（无 token/错 token 拒绝）、
  `shell.poll` 按 `offset` 非破坏游标读取与 ack 释放、finished 结果 TTL 内保留；
- 三级缓冲背压不杀任务不丢字节（`unixd.r8_mux` 专项测 L1 32KB / L2 128KB 限额下 0.5s 零消费积压后
  2 MiB 输出逐字节完整收齐）；
- 断连 grace 保活与断线续传（协议层断连 5s 后续传字节精确相等；`unixd.multiclient` 超 grace 孤儿回收；
  `jing.remote_resume` 经 UDS 代理子进程 SIGKILL 断开约 3 秒后重启，景自动重连且 30 个输出块各恰好一次）；
- 单连接 32 并发乱序请求零错位、CANCEL 与客户端超时不毒化连接（迟到响应丢弃后同连接继续服务）；
- 原生 inotify `fs.watch`（`unixd.r8_mux` 千文件 watch 总 RPC ≤8 次实测仅 3 次，create/modify/delete 齐全）、
  `fs.stat_path` / `fs.list_batch`；
- 二进制传输无 33% base64 膨胀（4 MiB 随机字节实测写/读传输比均 1.00002）；
- `SIGCHLD` ignored、服务 `SIGTERM` 退出清理所有 session 与子进程、同步 `shell.run` 取消、fd 耗尽
  EMFILE 注入存活恢复（`unixd.r7_stability`）、慢 `shell.input` 不阻塞其它请求、FIFO `O_NONBLOCK` 拒绝、
  systemd user unit `Delegate=yes` 沙箱实测等；
- `unix.abi_symbols`、`unix.abi_headers`、`core.abi_inventory`、`core.llm_api_index` 校验 `libliui_unix`
  0.2 C ABI（SOVERSION 1，新增 `libliui_unix_client_request_binary`）一致性。

## 公共进程、日志查询与日志总线接口（SOVERSION 2）

为支撑上层应用与 `libliui-unixd` 共用同一份系统能力实现而不复制私有源码，`libliui_unix` 新增以下公开 C ABI（配 header-only `.hpp` 内联包装），原内部符号 `libliui_unix_internal_set_builtin_cgroup_enabled` 移除并正式更名为公开符号（故 `libliui_unix` SOVERSION 1 → 2）：

- `include/libliui/unix/process.h` / `process.hpp`：`libliui_unix_process_read` / `libliui_unix_process_list` / `libliui_unix_process_info_destroy` / `libliui_unix_process_list_destroy` / `libliui_unix_process_info_json` / `libliui_unix_process_tree_json`，C++ 侧 `libliui::unix::process_read` / `libliui::unix::process_list`。
- `include/libliui/unix/journal.h` / `journal.hpp`：本地 `systemd-journal` 与 stderr 文件回退查询 `libliui_unix_journal_query_run` / `libliui_unix_journal_result_destroy` / `libliui_unix_journal_result_json`，C++ 侧 `libliui::unix::query_journal` / `journal_result_json`（返回 `std::expected`，错误语义与原契约一致）。
- `include/libliui/unix/unix.h`：`libliui_unix_shell_set_builtin_cgroup_enabled(int enabled)`。
- 异步结构化日志独立为公共共享库 `libliui_log`（`liblibliui_log.so`）：公开 `libliui/core/log.h` 纯 C ABI 与 `libliui/core/log.hpp` 内联 C++ 格式化模板，全进程共享单一异步日志队列、最低级别与线程局部关联上下文，不再由各目标各自编译 `log.cpp`。
- 另公开 header-only 工具头 `libliui/core/base64.hpp` 与 `libliui/agency/action_details.hpp`，并在 `libliui_agency_host` 提供 `libliui_agency_host_frame_snapshot_*` 窗口 `render.snapshot` 组件 C API（宿主回传 BGRA 帧，PNG 编码、blob 存储与 JSON 封装由公库完成）。

## 工程易错点：连接多路复用、fd 与子进程回收（自原 AGENTS 迁入）

- **客户端连接管理**：单后台 reader 按 `req_id` 路由响应（`shared_ptr` 保活 pending + 各自 CV），`write_mutex` 原子写整帧；
  **超时/取消不是连接毒化**：只取消对应 `req_id` 并发 `CANCEL` 帧，迟到响应无 pending 直接丢弃；只有坏 magic/版本/EOF/写失败才 `mark_client_broken` 重连。
  测试模拟服务端 send 阻塞要用纯原生 socket（带后台 reader 的 `WireClient` 会自己读走数据）；0.2 首帧必须 `hello`。
- **服务端 accept 与 fd 安全**：监听 socket 本身设 `SOCK_NONBLOCK`（别误设在 probe socket 上）后 `accept4` drain 到 `EAGAIN`；EMFILE/ENFILE 指数退避（10~1000ms）不退出进程，
  仅信号退出；`LimitNOFILE=65536`；文件 `open` 先 `O_NONBLOCK` + `fstat` 只放行 `S_ISREG`/`S_ISDIR` 后 `fcntl` 清 NONBLOCK（防 FIFO 打开永久阻塞）；
  `shell.input` 用 `F_DUPFD_CLOEXEC` dup fd 后在锁外写；扫描会话清理用 `try_lock`（持 `sessions_mutex` 时绝不阻塞等会话锁）；
  跨连接句柄高 24 位编码连接号防旧句柄撞新连接同号句柄；`resume_token` 128-bit 随机常量时间比较，断连进 grace（默认 60s）内可续传，`shell.poll` 按 `offset` ack-and-release。
- **子进程树与 cgroup**：`PR_SET_CHILD_SUBREAPER` 收养 setsid 逃逸孙进程；维护 tracked `(pid, start_time)` 集合（发信号前核对 `start_time` 防 PID 复用误杀），
  只 `waitpid` tracked pid 绝不 `waitpid(-1)` 误收其它并发 job；管道 EOF 为准，超时/取消升级 SIGTERM→SIGKILL；
  `Capture.truncated` 只表示字节超上限，强关管道写端不能标 truncated；
  cgroup 正常完成不写 `cgroup.kill`（把残留守护 pid 迁回父 `cgroup.procs` 再 rmdir），只在超时/取消/stop 时 kill；迁移用 BFS 读 `/proc/<pid>/task/<tid>/children`；
  systemd unit 用 `Delegate=yes` 且**不能同时配 `ProtectControlGroups=yes`**（后者使 cgroupfs 只读）；共享宿主 `/tmp` 需 `PrivateTmp=no` + `ReadWritePaths=/tmp`；
  本地景自管 cgroup 时调 `libliui_unix_shell_set_builtin_cgroup_enabled(0)` 防双套限制。
