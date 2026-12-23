# 景工具操作与 unix 子模块安全调研（2026-12-23）

> 状态：调研记录，不是修复承诺。范围是景的 `fs_*`、`shell*`、备份/恢复工具
> 路径，以及 `libliui_unix` / `libliui-unixd` 的认证、文件、shell/PTY 和
> 并发边界。结论区分“已验证”“代码审查”“部署边界”，不把设计边界直接当成
> 漏洞。
>
> 2026-12-23 后续修复：第 2–8 节保留审计时的发现；已修复项与仍有边界的
> 项目见第 11 节。

## 1. 结论摘要

| 级别 | 发现 | 状态 |
|---|---|---|
| 高 | 只读 shell 自动审批允许 `git`、`git` 会读取仓库本地配置；恶意仓库可通过 `core.fsmonitor` / `diff.external` 等触发任意命令 | **已验证** |
| 高（部署边界） | `libliui-unixd` 只校验同 UID；任何同 UID 进程都能获得该账号的 shell 和任意文件读写，没有 per-app 认证或路径沙箱 | 代码审查 + 文档已声明 |
| 中 | 远端原子替换使用可预测 sibling 临时名，`file.open` 没有 `O_EXCL`/`O_NOFOLLOW`，`file.rename` 对 `from` 调 `chmod`；工作区可写目录中可被符号链接/竞态利用 | 代码审查；需要本地攻击者或可预测临时路径 |
| 中 | `within_workspace`、受保护路径检查和后续 `open`/`rename` 之间是路径检查再按路径使用，存在 TOCTOU；建议改为 fd 锚定的 `openat2(RESOLVE_BENEATH)` | 代码审查 |
| 中 | `fs_edit` 的并发保护只比较 `size` 和 `mtime_ms`，并只与其他 Jing 进程 flock；外部编辑器可同大小/同毫秒写入或保留 mtime，产生丢更新 | 代码审查 |
| 中（资源） | unixd 限连接/句柄/输出，但远端 shell 没有本地 cgroup 的 memory/pids 限制；批准后的远端 shell 可 fork bomb、占满内存或磁盘 | 代码审查；本地 shell 有 best-effort cgroup |
| 低 | 本地/远端替换的目录 `fsync` 错误被忽略；`fs_edit` 的 `atomic=true` 只保证正常路径的可见性，不保证掉电持久性 | 代码审查 |
| 低 | 锁目录只校验属主不校验 mode；锁文件 `open` 没有 `O_NOFOLLOW`；锁 key 用 64 位 FNV 哈希 | 代码审查 |
| 低 | 新建文件/本地 `libliui_unix_file_open` 使用 `0666` 受进程 umask；景未显式设 umask 时可能是 0644；unixd 自身设了 0077 | 代码审查 |

## 2. 高：只读 shell 白名单可以被 Git 仓库配置绕过

【已验证】相关实现：

- `examples/jing/agent.cpp` 的 `readonly_program_allowlisted()` 把 `git` 放进
  只读程序白名单；`readonly_simple_command()` 允许 `git status`、`git diff`、
  `git log`、`git show` 等子命令；
- `AgentSettings::readonly_shell_auto_approve` 默认是 `true`；
- `Agent::shell_run()` 在 `read_only` 和默认的 `workspace_write` 下，对通过
  `shell_command_read_only()` 的命令不弹审批；
- `readonly_simple_command()` 会拒绝 `--output`、`--ext-diff`、`--textconv`
  等显式危险参数，但这不能关闭仓库 `.git/config` 里的配置型执行入口。

实际验证：在临时 Git 仓库中分别设置 `core.fsmonitor` 和 `diff.external`，执行
`git status` / `git diff` 时，配置的外部程序都会被执行。这不是理论推测。
同类已知问题可参考
[CVE-2026-45033（core.fsmonitor 配置执行）](https://vuldb.com/cve/CVE-2026-45033)
和
[CVE-2026-129128（diff.external 配置执行）](https://www.incibe.es/incibe-cert/alerta-temprana/vulnerabilidades/cve-2026-129128)。

影响：恶意仓库不需要 Agent 批准 shell，只要 Agent 在 `read_only` 或
`workspace_write` 模式下执行一条被判定为“只读”的 `git status`/`git diff`，
即可通过仓库本地配置执行用户权限命令，读取环境变量、文件或凭据。这直接
推翻“只读模式没有代码执行”这一边界。

建议：

1. **优先把 `git` 从只读自动审批程序列表移出**；保留显式审批最安全。
2. 若必须保留自动检查，至少以隔离配置运行（禁用仓库本地配置、外部 diff、
   fsmonitor、textconv、hooks 等），并禁止 `-c` / `--config-env` 等参数；
   不要只依靠拒绝若干命令行选项。
3. 补一条回归：恶意仓库配置下，`read_only` 和 `workspace_write` 都不能在无
   审批时执行配置命令。

## 3. 中：远端原子替换的临时文件不是安全创建

【代码审查】本地 `LocalFileProvider::replace()` 和远端
`RemoteFileProvider::replace()` 的路径不同：

- 本地用同目录临时名，`open(..., O_CREAT | O_EXCL | O_CLOEXEC, 0666)`，
  写后 `fchmod`、`fsync`、`rename`，并尽量处理目标符号链接；
- 远端用 `temp_path_for(path)` 生成 `目标名.jing-tmp-<pid>-<counter>`，然后
  通过 `file.open` 以 `O_CREAT | O_TRUNC` 创建/打开，最后 `file.rename`；
- `libliui_unix_file_open()` 只使用 `openat(AT_FDCWD, path, O_CREAT|O_TRUNC)`
  加 `0666`，没有 `O_EXCL`、`O_NOFOLLOW`；
- `unixd` 的 `handle_file_rename()` 在 `rename` 前对 `from` 直接
  `::chmod(from, mode)`，没有基于已打开 fd 的 `fchmod`。

因此，远端替换并不保证“临时文件是我新建的普通文件”。如果工作区或其他
可写目录中的另一个进程在临时路径放置符号链接/普通文件，`file.open` 可能
跟随链接并截断目标，`file.rename` 还可能把符号链接移到目标路径。可预测
临时名加上无 `O_EXCL` 的组合，是常见的临时文件竞态模式；类似的公开漏洞
模式见
[CVE-2026-86469](https://vuldb.com/cve/CVE-2026-86469) 和
[CVE-2026-55086](https://vuldb.com/cve/CVE-2026-55086)。

说明：这不等同于“任意远程未授权 RCE”。unixd 只接受同 UID 客户端；要利用
临时路径，需要攻击者能在目标目录写入或预先放置文件。对不可信工作区、共享
目录、被其他本地进程占用的 workspace 仍需按真实风险处理，不能把远端
`replace` 当成与本地同等强度的原子写。

建议：

- 临时文件用不可预测名或 `O_TMPFILE`；至少 `O_CREAT | O_EXCL | O_NOFOLLOW`
  （本地/远端对齐），并通过已经打开的 fd 做 `fchmod`、`fstat` 和写入；
- `file.rename` 改为在服务端使用 fd/dirfd 校验，不把可替换的 `from` 路径
  直接交给 `chmod`；目标父目录打开后执行 `renameat`；
- 对临时文件检查 inode/owner/mode，失败时清理，不要把“文件已存在”当成
  可重试的普通错误；
- 增加远端原子替换的 symlink/race 回归。

## 4. 中：路径检查与实际使用之间的 TOCTOU

【代码审查】景在多个位置先解析路径，再按原路径打开或替换：

- `Agent::within_workspace()` / `backup_guard_write_path()` 通过
  `weakly_canonical` 解析符号链接并做前缀判断；
- `fs_edit` / `fs_open` 随后又用 `path`（或重新解析的 `effective_path`）调用
  provider 的 `open` / `replace` / `lock_path`；
- 解析后的检查与真正 `open`/`rename` 之间，目录树可被另一个进程更换为符号
  链接或不同目录；Jing 没有用 `openat2(RESOLVE_BENEATH)`、目录 fd 或
  `O_NOFOLLOW` 把判断与打开绑定成一个内核操作。

这与公开讨论的路径验证符号链接竞态相同，参考
[Linux 路径验证与 TOCTOU](https://linuxsecurity.com/features/linux-path-validation-symlink-race)
及 rsync 的 `openat2(RESOLVE_BENEATH)` 讨论。静态仓库中的符号链接通常会被
`within_workspace` 拒绝，但**检查后才发生的替换**仍然可以绕过工作区/受保护
路径判断；需要本地同 UID 并发写者或其他可写进程参与，属于条件性风险。

另外，`backup_guard_write_path()` 是本地路径语义；在 `--unix-socket` 远端
文件 provider 下，写操作在远端执行，而该 guard 仍在本地解析 path。备份根
与远端工作区的路径语义不保证一致，不能把本地 guard 当成远端备份保护策略。

建议：

- 以工作区根目录 `openat` 得到 fd，后续路径解析/打开都用 `openat2`（Linux，
  `RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS`）或逐级 `openat(O_NOFOLLOW)`；
- 对 `backup_guard_write_path` 明确区分本地/远端 provider，或者把受保护根
  策略发送到远端执行，而不是只做本地字符串/路径判断；
- 检查打开后的 `fstat` 是否仍是预期目录/文件类型，失败即拒绝。

## 5. 中：`fs_edit` 的并发保护不是内容级 CAS

【代码审查】`fs_edit` 的最后检查是：

- 重新打开 `effective_path`；
- 比较 `size` 和 `mtime_ms`；
- 通过后 `replace`。

它没有比较 inode、ctime、纳秒级 mtime，也没有读取内容哈希；`mtime_ms` 只有
毫秒精度。外部进程在检查后、替换前写入同大小文件，或保留 mtime，都会让
检查通过并丢失其更新。`PathEditLock`/`file.lock` 只约束 Jing 自己的编辑
进程，不约束 VS Code、脚本、其他 SSH 会话或其他 Agent。

此外，本地/远端 provider 的`flock` key 是 canonical 路径；文件被 rename/
换 inode 后，锁住的仍是旧路径的锁文件，不能替代对目标 inode 的版本检查。

建议：

- 明确文档：原子替换只保证“读者不看到半文件”，不保证跨任意编辑器的
  无冲突更新；
- 需要更强语义时，在打开时保存 `dev/ino/ctime/mtime_ns` 和内容哈希，替换前
  再次 `fstat`/读取校验，或采用服务端 CAS/版本号；
- 至少把 `mtime_ms` 换成纳秒级 `statx`/ctime/inode 检查，并补并发测试。

## 6. 中：备份保护的字符串守卫不是安全边界

【代码审查】`backup_guard_write_path()` 对路径做 canonical 后与受保护根比较；
`backup_guard_shell_command()` 只是对命令文本做子串匹配（`btrfs` +
`subvolume` + `delete`，helper 名称 + `delete`/`prune`，以及受保护路径
token）。它容易受到：

- shell 变量/引号/拼接/别名/间接执行绕过；
- `cd` 后相对路径、符号链接换目录；
- 路径检查与真正写入之间的 TOCTOU；
- 通过非 `shell` 工具或外部进程修改受保护目录（guard 只覆盖部分入口）。

这套 guard 适合防误操作，不是防恶意命令的安全隔离。对于真正的安全边界，
需要服务端/独立 UID 的权限控制、只读挂载、文件系统 ACL 或独立沙箱，不能把
命令子串检查当成保证。

## 7. `libliui-unixd` 的部署安全边界

【代码审查 + 已有文档】`docs/UNIXD.md` 已明确：`libliui-unixd` 不是 Agent
Host，默认只监听当前用户 UDS，认证是 `SO_PEERCRED` 的 UID 相等和 socket
权限（默认 0600）；远程通过 `sshd`/PAM/streamlocal 转发。这个模型本身
正确，但需要认识到它的实际权限：

- **同 UID 即全权限**：任何同 UID 进程都能连接并调用 `shell.run`、
  `file.open/rename/remove`、`shell.start` 等，没有 per-app token、每会话
  ACL 或可执行文件校验；
- **没有路径沙箱**：unixd 不把操作限制在 workspace；`file.open` 可读写该
  用户可访问的任意路径，`shell.run` 可执行任意命令。Jing 的审批/路径检查
  是客户端策略，直接连 unixd 或其他客户端不会经过这套策略；
- **远端转发等于账号访问**：`ssh` 转发到该 socket 后，远端 Agent/进程获得
  的是本地用户的文件与 shell 权限；应当只把 socket 暴露给可信 Agent/网关；
- **相对路径语义**：`file.canonical` 和文件操作按 **unixd 进程 cwd** 解析，
  不是按客户端 cwd；应始终传绝对路径，或在协议层明确根目录；
- **资源限制不完全**：unixd 有连接、session、文件句柄、锁、帧/载荷/输出
  上限；本地景 shell 会尝试创建 cgroup v2 并设置 memory/pids（默认
  4 GiB/512，不可写时静默跳过），但 `--unix-socket` 的远端 shell 走
  unixd，没有同样的 cgroup/rlimit。一旦批准远端 shell，fork bomb、内存/
  磁盘耗尽、长期后台进程仍可能影响远端主机；
- **session id 不是 ACL**：`shell.start` 的随机 `job_id` 只防枚举；知道 id
  的同 UID 连接仍可 poll/input/signal/stop，这已在文档中说明；
- **文件锁目录**：默认 `$XDG_RUNTIME_DIR/libliui-jing-locks` 或
  `/tmp/libliui-jing-locks-<uid>`；检查属主但不检查已有目录 mode，锁文件
  `open` 没有 `O_NOFOLLOW`；同 UID 破坏不是越权，但可作为加固项；
- **stale socket 清理**：现有“先 connect 探测再 unlink”的流程仍存在极窄的
  同 UID 竞态；已有 socket 检查整体比直接 unlink 安全，建议保留并在启动
  文档中说明不要把 socket 放在共享可写目录。

## 8. 其他危险性

- **shell 审批不是沙箱**：`full_access` 或无审批的只读允许列表都按用户权限
  执行；批准后的命令可读取 `~/.ssh`、环境变量、cookie、API key、其他工作区。
  模型不应被假设为完全可信。
- **环境继承**：unixd/Jing 启动的 shell 继承进程环境（可能包括凭据、代理、
  `SSH_AUTH_SOCK`、`PATH` 等）；如果服务由 systemd 启动，需确认环境来源。
- **本地创建权限**：`libliui_unix_file_open` 使用 `0666` 受调用进程 umask；
  Jing 主进程没有统一设置 0077，`fs_open(create)` 的新文件可能为 0644；
  `unixd` 主进程设置了 0077，所以远端创建通常为 0600。含敏感内容的新文件
  应显式 chmod，或把手动新建路径限制到更安全的 mode。
- **本地临时文件也可加固**：本地替换虽然使用 `O_EXCL`，但临时路径仍可
  预测；打开后若目录被同 UID 进程改写，`rename` 的路径对象仍可能被替换。
  本地风险低于远端，但建议一起改为随机名/目录 fd。
- **崩溃持久性**：本地 `fsync_directory` 与 unixd rename 后的目录 `fsync`
  都忽略失败；`rename` 保证正常运行时读者看不到半文件，但不等于断电后
  一定保留新内容。`fs_edit` 返回的 `atomic=true` 不应被理解为强持久化保证。
- **已验证的好边界**：本地 temp 使用 `O_EXCL`；本地/远端都使用 `SOCK_CLOEXEC`/
  `accept4`（B-610）；unixd 设 0600 socket、限连接/session/句柄/输出；
  文件句柄按连接隔离；`SO_PEERCRED` 检查 UID；文件读写有大小/载荷上限；
  这些不应因为本次发现而被回退。

## 9. 建议的处理顺序

1. **P0**：从只读自动审批移除 `git`（或做严格隔离配置），并补恶意仓库测试；
2. **P1**：修复远端原子替换的 `O_EXCL`/`O_NOFOLLOW`/fd-based `fchmod`/rename；
3. **P1**：用 `openat2(RESOLVE_BENEATH)`/目录 fd 绑定工作区和受保护路径检查；
4. **P1**：明确 `fs_edit` 并发语义，升级到 inode/ctime/纳秒 mtime 检查；
5. **P2**：给 unixd shell 增加 rlimit/cgroup（若面向不可信 Agent），并补充
   per-app token/ACL 的决策；
6. **P2**：清理锁目录/锁文件加固、修正创建权限默认值、把备份 guard 从
   “安全”降级为“防误操作”并修正文档。

## 10. 参考

- [CVE-2026-45033：GitHub Copilot CLI core.fsmonitor 配置执行](https://vuldb.com/cve/CVE-2026-45033)
- [CVE-2026-129128：Goose CLI diff.external 配置执行](https://www.incibe.es/incibe-cert/alerta-temprana/vulnerabilidades/cve-2026-129128)
- [Linux 路径验证与符号链接 TOCTOU](https://linuxsecurity.com/features/linux-path-validation-symlink-race)
- [CVE-2026-86469：临时文件缺少 O_EXCL 的模式](https://vuldb.com/cve/CVE-2026-86469)
- [CVE-2026-55086：可预测临时名与共享目录竞态](https://vuldb.com/cve/CVE-2026-55086)

本记录最初只做代码审计和最小复现；随后按第 9 节顺序完成了一批修复，状态见
第 11 节。不要把 unixd socket 暴露给不受信任的本机/远程客户端。

## 11. 修复状态（2026-12-23）

- **已修复（P0）**：`git` 已从只读自动审批白名单移除，相关子命令不再被
  `shell_command_read_only()` 判为只读；`agent_test` 已覆盖。
- **已修复（P1 原子写）**：
  - 新增 `LIBLIUI_UNIX_FILE_EXCLUSIVE` / `LIBLIUI_UNIX_FILE_NOFOLLOW`，本地和
    远端临时文件都使用 O_EXCL/O_NOFOLLOW 和 0600 起始权限；临时名加入随机
    后缀，远端创建遇到 EEXIST 会重试并换名；
  - 本地 `replace` 改用父目录 fd + `openat`/`renameat`，目录 fsync 失败会
    报错；`unixd file.rename` 的 mode 改为 `O_NOFOLLOW` 打开普通文件后
    `fchmod`，不再对路径直接 `chmod`；
  - 远端 rename 的父目录 fsync 失败也改为报错。
- **已改善（P1 路径）**：`fs_edit`/`fs_open` 先解析一次 canonical path，再用
  该路径做权限检查与操作；读取/写入使用 nofollow；工作区路径检查与打开
  之间的静态符号链接问题已收紧；新增的 `NO_SYMLINKS` 使用
  `openat2(RESOLVE_NO_SYMLINKS)` 拒绝路径中的任意符号链接。2026-12-23 第二轮
  已增加工作区根 fd 的 `openat2(RESOLVE_BENEATH)`：本地 `fs_open`/`fs_edit`
  和远端 `file.open` 都按根目录相对路径解析，本地替换与远端提交都在根目录
  fd 内完成。
- **已修复（P1 并发）**：`libliui_unix_file_stat` 追加 inode/device/ctime_ms/
  mtime_ns，旧 `struct_size` 仍按原字段读取；`fs_edit` 现已比较这些字段和
  size/mtime。第二轮又加入了内容的 FNV-1a 哈希和 `file.commit` 的
  `expected_*` 校验；服务端在根目录 fd 内重新读取目标并校验版本后才
  rename。仍有理论上的“校验后、rename 前”窗口，但已不再只是客户端比较。
- **已修复（P2 资源）**：unixd 的 `shell.run`/`shell.run.stream`/`shell.start`
  增加 best-effort cgroup v2 memory/pids 限制（默认 4 GiB/512 pids，环境变量
  可覆盖；不可用则跳过）；支持可选 `cpu.max` 和
  `LIBLIUI_UNIXD_REQUIRE_SHELL_CGROUP=1` 失败关闭；本地 shell 原有 cgroup
  机制保持一致。
- **已修复（P2 维护）**：锁目录要求 0700 且属主匹配，锁文件使用 O_NOFOLLOW；
  本记录描述的备份 shell guard 仍只是防误操作，不当作安全边界。
- **已修复（第二轮）**：服务端 `file.stage`/`file.commit` 取代客户端临时名
  协议；`ss`/`journalctl` 等只读白名单继续收紧（`git` 已移除，补
  `journalctl` 的额外可变选项）；备份 Git 检查禁用 pager/fsmonitor/外部
  diff/hooks；新增可选 token gate（`LIBLIUI_UNIXD_TOKEN(S)` /
  `LIBLIUI_UNIX_TOKEN`）和 `PRIVATE` 文件创建模式。
- **保持边界**：unixd 仍以“同 UID 即信任”为边界，没有 per-app token/ACL、
  没有路径沙箱；可选的共享 token 只在配置后生效，不能替代不同 UID 或受控
  网关。`SO_PEERCRED`、0600 socket、同 UID 限制是有意设计。本地
  `fs_open(create)` 现在使用 PRIVATE/0600，但 shell 子进程仍受其 umask 影响；
  需要时由调用方/部署方显式设置。
