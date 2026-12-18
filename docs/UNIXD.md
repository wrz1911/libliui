# libliui-unixd

`libliui-unixd` 是 libliui 的可选本地系统能力服务。它不是 Agent Host，不包含
UI、聊天、模型或 World 语义；只提供 `libliui_unix` 的环境探测和 shell 执行。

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

## 协议

每个连接是双向的、逐行 JSON（NDJSON）：

```json
{"op":"hello","protocol":"libliui-unix/0.1"}
{"op":"environment"}
{"op":"shell.run","command":"printf hello","timeout_ms":30000}
{"op":"shell.run.stream","command":"printf hello","timeout_ms":30000}
{"op":"shell.start","command":"cat","timeout_ms":30000,"stdin":true}
{"op":"shell.poll","job_id":"session-1","wait_ms":250}
{"op":"shell.input","job_id":"session-1","data_base64":"aGkK","eof":true}
{"op":"shell.signal","job_id":"session-1","signal":"TERM"}
{"op":"shell.stop","job_id":"session-1"}
```

响应始终为一行 JSON。成功时：

```json
{"ok":true,"result":{"exit_code":0,"term_signal":0,"timed_out":false,"truncated":false,"stdout_base64":"...","stderr_base64":"..."}}
```

失败时：

```json
{"ok":false,"error":"...","code":5}
```

`hello` 返回 `protocol`、服务进程 `uid`/`pid` 和当前能力；`environment` 返回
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
- 命令以服务用户的权限执行，不自动提权；
- PAM/系统账号认证由 sshd 负责，服务不保存密码、不支持明文密码协议；
- 服务不包含 Agent 的工具授权 UI；需要审批的调用仍由上层客户端处理；
- 远程网络暴露、多用户账号映射和特权 helper 属于后续独立网关工作。

## 当前验收

`unixd.protocol` 覆盖：

- socket 创建与 0600 权限；
- `hello`、`environment`、`shell.run`；
- `shell.run.stream` 的事件行与最终结果；
- `shell.start`/`shell.poll`/`shell.input`/`shell.signal` 的 stdin 与信号；
- 流式客户端取消与静默命令的进程组终止；
- shell 真实输出、退出码、超时与逐段 stdout/stderr；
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
路径；没有验证密码登录，也没有修改系统账号或 `/etc/ssh`。
