# 景的数据存储、备份恢复与冷归档契约

> 本分册是景主契约的存储专题册：Schema 版本与单写者、事件/会话/作业表与 FTS5、artifact 与缓存限额、Git/btrfs 备份授权与轮换、用户恢复、容量淘汰与冷归档格式。
> 返回景主契约见 [JING.md](JING.md)；GUI 界面与面板 World 节点见 [JING-UI.md](JING-UI.md)。

- 会话事件是 append-only 的 `events` 行，按 `seq` 排序；
- `app_settings` 保存全局设置（`workspace_root`、`backup_source`、
  `git_backup_path`、`git_backup_enabled`、`btrfs_snapshot_enabled`、
  `git_history_retention_enabled`、`state_backup_path`、
  `state_retention_enabled`、`memory_db_limit_bytes`、
  `memory_blob_limit_bytes`、`memory_archive_enabled`、
  `memory_archive_days`、`archive_retention_days` 等），与单会话的
  `session_settings` 分离；
- `operations` 以工具调用的 `call_id` 为键记录一次工具执行：工具名、
  command、args、workspace_root、cwd、开始/结束时间和对应的 tool_call/
  tool_result 事件序号，另有 `boot_id` 与解析出的 `pid`；Agent 通过
  `operation_search` 跨本地会话检索（大 args 会被截断），尚无独立操作
  回忆 UI。执行主机归因记录在 `exec_host_kind`（`local` / `remote` /
  `unknown`，旧行为 `unknown`）、`exec_host_id`（machine-id 或 hostname
  回退）、`exec_hostname` 与 `exec_boot_id` 列；`--unix-socket` 时从
  unixd `hello` 的 `host_id`/`hostname`/`boot_id` 取值，远端
  `shell.poll` 返回的 pid 也会写回 Agent job 与账本（`pid` 现在是执行
  主机的进程组 id）。本机操作默认 `local` 并填本机 machine-id/boot id。
  `operation_context` 只在操作属于本机（`local`，或 host_id 等于本机
  machine-id，例如 localhost unixd）时查询本机 journal；远端或
  `unknown` 操作返回 `journal.available=false` 与原因，不再用本机 boot_id
  误归因（见 [`JING-RESEARCH.md`](history/JING-RESEARCH.md) §5）。
  `operations_fts` 使用 FTS5 trigram 索引 tool/command/args/workspace/
  cwd/call_id，与 operations 由触发器同步（external-content FTS）；schema 版本不符重建库时全新建表建索引，
  不做旧库索引迁移；
- `backups` 记录外部 Git 提交和 btrfs 快照的 source、target、ref、
  session_id、时间和消息；Git 备份使用标准 git 命令，把外部裸仓库作为
  GIT_DIR、备份源作为 work-tree，不会在备份源中创建 `.git`。手动备份和每轮
  结束后的自动备份（`git_backup_enabled`）共用同一路径，无新变化时不创建
  新提交；恢复前创建的 `pre-restore` 备份也写入此表；自动/手动备份带
  `turn_anchor_seq` 关联到最近会话事件，`origin` 区分
  manual/auto/agent/pre_restore/checkpoint，`backup_links` 记录
  operation call_id 与 backup 的 created/restored/pre_restore/checkpoint/
  turn_backup 关系，
  `verified_at`/`verification` 保存最近一次健康检查结果，
  `deleted_at`/`deletion_note` 记录审阅后的删除；
- `jobs` 保存异步 backup/recovery/verify/drill 任务的 kind、status、request、
  result/error、session/call_id 与时间；启动清理会把 owner_boot_id 不同、
  owner_pid 已退出或启动时刻不匹配的未完成 queued/running 标为 failed；
  owner 仍存活的 queued 任务可被任意 worker 通过原子 claim 领取，claim 写入
  owner 与 60 秒 lease，运行中每 10 秒续租；空闲 worker 会扫描数据库中的
  queued 任务（最多 32 条）以支持跨进程领取；Agent 用 `job_poll` 查询（`wait_ms` 可阻塞到任务离开
  queued/running 或到期，最大 300000 ms，长备份一次调用即可）；jobs 另有
  `progress`（JSON 阶段）、`cancel_requested` 与 `cancelled` 终结状态；
  结果超过 8 MiB 会转为 failed 而不是写入无界文本；只保留最近 2000 条 finished job，
  queued/running 不清理；
- 备份/恢复调用的外部 git/helper 进程 stdout+stderr 合计超过 16 MiB 时
  返回错误，避免大仓库输出撑爆内存；默认 30 分钟超时，超时会杀掉整个
  进程组并回收子进程，避免挂死备份任务；
- `memory_notes` 表保存跨会话长期记忆（`memory_note` 工具 add/list/delete，
  文本最长 64 KiB）；`memory_search` 结果含 `notes` 命中（ref 形如
  `note:<id>`），支持在各自时间窗内按子串匹配；
- `session_todos` 表保存每个会话的有序待办清单（`todo_write` 覆盖提交
  content + status: pending/in_progress/completed，最多 100 项；`todo_read`
  读回）；删除会话时一并清理；每一步的动态状态消息（位于历史之后）展示
  当前清单；
- `sessions` 记录可选 `parent_id`；`SessionStore::fork_current()` 复制当前
  会话的事件、Agent 历史、模型/思考强度与权限设置到新会话，原会话不变。
  `SessionStore::fork_from_entry()` 从指定用户消息之前分叉：复制此前事件、
  恢复该消息之前的 Agent 历史、保留已有用户消息检查点，并把原消息文本返回
  给调用方作为输入；`session.fork_from` 命令和右键消息菜单走同一路径；
- FTS5 搜索索引每新增 2000 条事件会合并一次（`INSERT INTO
  events_fts(events_fts) VALUES('optimize')` + VACUUM，
  `app_settings.fts_optimize_events` 记录上次合并时的事件数），避免
  trigram 段无限增长（本机 43MB → 33.7MB）；
- `user_checkpoints`（以及 `session_state.history`）保存的 Agent 历史 JSON
  以 zstd 压缩 BLOB（magic `JZ2`；旧版 zlib `JZ1` 与明文 JSON 行仍可读）存储；首次打开
  时一次性把长旧行压缩并 VACUUM（`app_settings.history_compression=1` 标记，
  之后跳过）。本机 95MB 库中 checkpoint 占 29MB → 6.7MB；
- `user_checkpoints` 保存每条用户消息进入 Agent 历史前的快照；初始发送由
  界面/RPC 在启动回合前写入，排队消息由 Agent 的 `queued_message` 事件携带，
  分支恢复只依赖 SQLite，不另建树状事件库；每个会话只保留最新 64 个检查点
  （`max_user_checkpoints`，写入新检查点后同一事务外裁剪更旧的），被裁剪
  消息的 `fork_from_entry` 返回 false（界面提示“没有可用的分支快照”）；
  旧版本会话没有这些快照，仍可做完整分支，但不能从历史消息回退；
- `sessions.archived` 是归档标记，不是删除；`SessionStore::set_archived()`
  只改标记，事件、Agent 历史、artifact 和 FTS 索引都保留。归档当前会话时
  会切换到下一个未归档会话；没有未归档会话时新建当前会话；
- 真正的删除只发生在已归档会话的右键“删除”确认后：
  `SessionStore::session_tree_ids(id)` 返回该会话及 `parent_id` 后代，
  `SessionStore::delete_session_tree(id, &deleted)` 在一个事务里按树逐会话
  `DELETE` `events_fts`（FTS 影子表不随外键级联，必须手工删）、`events`、
  `operations`（触发器清 `operations_fts`）、`session_state`、
  `user_checkpoints`、`session_settings`、`sessions`，随后 `reload_sessions()`；
  当前会话在树内时返回 false（由界面先切走）。冷归档表、`backups`/
  `backup_links`、`jobs`、artifact 不在删除范围；
- `SessionStore::export_jsonl()` / `export_html()` 导出当前会话的可见事件；
  超过内联阈值的正文会从 artifact 还原；HTML 带独立样式并转义文本，
  `session.export` 返回 JSONL/HTML 文件路径；
- 超过 16 KiB 的事件正文自动存入 `blobs/<id>`，事件只保存
  `artifact_id + 预览`（`process` 思考过程条目例外，保持完整正文内联）；
  `SessionStore::read_artifact()` 可按范围读回原文；FTS5 索引保存完整正文，
  因此检索和 snippet 不只覆盖预览；
- `desktop_observe` 的 OCR 文本按原始帧内容 hash、尺寸和语言在本进程内
  缓存，命中时跳过 Tesseract，并在响应中返回 `ocr_cache_hit=true`；
- `observe.desktop` 还返回原始帧 `frame_hash` 与相对上一次成功观察的
  `frame_changed`，供内部 Agent/外部客户端复用不变画面；
- `frame_hash` 在本机 libxxhash 可用时使用 XXH3（缺失回退 FNV-1a）；
  它只是本地缓存/变化检测键，不是安全摘要或持久化 ID；
- 桌面预览的 box 缩放对整除比例使用固定块/移位快路径，非整除比例预计算
  边界；输出像素语义与原 box filter 一致；
- base64 编码使用预分配快速路径；已修复余 2 字节时多写 `=` 的 padding
  错误（影响 artifact/图像/远端 shell 的 base64 响应）；
- base64 解码也使用预分配路径，并拒绝 padding 出现在非末尾分组；
- 这套 base64 实现现在位于 `src/core/detail/core/base64.hpp`，unix、
  unixd、media 与景的渲染/解码路径共用，避免继续复制实现；
- 缩小的 PNG 预览使用 libpng fast 压缩（更快、文件更大）；完整尺寸 PNG
  保持默认压缩；
- `memory_status` 在热库统计之外增加 `local`：L2 OCR/帧/工具结果预览
  命中计数、RAM 总量/可用量、CPU 缓存层级与线程数，以及只读探测的
  ROCm/NPU 设备/运行时状态；这些字段只表示探测结果，`semantic_backend`
  当前为 false，语义计算仍未接入；
- OCR 缓存同时受 8 条和 1 MiB 文本上限约束，超限淘汰最旧条目；
- SQLite 热库连接显式使用 64 MiB `cache_size` + 256 MiB `mmap_size`，
  `memory_status.database` 报告实际 `sqlite_cache_bytes`/`sqlite_mmap_bytes`；
- 中文/英文全文检索 ≥3 字查询使用 FTS5 `trigram`（external-content 表 + 触发器同步，不手工改 `*_fts` 行）；
  **1~2 字短查询**因 trigram 不匹配 <3 字符，改走 `(ts DESC, id DESC)` 索引倒序 + `instr` 匹配全文（不用 `LIKE` 通配扫描）；
- 检索 API 支持当前会话或指定会话过滤，默认留空时扫描全部会话；
- SQLite 使用 WAL、`synchronous=NORMAL`、`busy_timeout=5000`、`auto_vacuum=INCREMENTAL`、
  `wal_autocheckpoint=1000`（WAL 下 `NORMAL` 在进程崩溃时不丢已提交事务，只牺牲极端掉电最后事务持久性以大幅降低 fsync）；
  会话切换默认只加载最近 1000 条到 UI/World，更早事件仍保存在 SQLite，可用 `session_read`/
  `session_search` 完整回查；UI 中按 PageUp 可每次向前加载 500 条；
- **Agent 模型历史采用增量事件溯源（R9 起）**：`session_messages` 表按 `(session_id, msg_seq)` append-only
  追加消息，压缩或截断写入屏障行并在 `history_snapshots` 存 ZSTD 压缩后的完整目标历史快照；重放 = 基线快照
  + `msg_seq > snapshot.msg_seq` 的非屏障增量 + `repair_tool_pairing`（保证 `tool_calls`/`tool` 配对）。
  `session_state` 只保存 `base_snapshot_id`/`head_msg_seq` 等游标与 `'[]'` 占位（不再存全量 JSON 历史）；
- **Schema 版本与零兼容重建**：主库以 `session_schema_version`（当前 **5**，写入 `PRAGMA user_version`）管理，
  冷归档库独立以 `archive_schema_version`（当前 **4**）管理；主库或归档库版本不符时，直接删除对应旧库文件
  （含 `-wal`/`-shm` 及关联的 `blobs/`、`archive/blobs/` 文件）并重建全新 schema（**无 `ALTER TABLE` 补列迁移、
  无 `migrate_legacy`、无旧 `sessions/<id>.jsonl` 自动导入**；JSONL/HTML 仅为导出的文件产物）。
  打开已有同版本主库前执行 `PRAGMA quick_check`，失败则把损坏文件改名隔离为
  `jing.sqlite3.corrupt-<时间戳>`（同时清理 WAL/SHM）并重建空库；
- **跨进程单写者**：`SessionStore::open` 在任何 `sqlite3_open_v2` 之前获取 `<state>/jing-writer.lock` 的 `flock`
  （进程内按路径共享 fd 且核对 `owner_pid == getpid()`）；后来者若存在 `rpc-server.sock` 则自动以 RPC relay
  接入 owner 而不直接写 SQLite，避免多进程双写。
- `SessionStore::checkpoint()` 可显式截断 WAL，供快照前使用；
  `SessionStore::snapshot()` 只有在状态目录是 btrfs 子卷时才会创建只读快照。
- 每轮 Agent 完成后，景会调用 `automatic_snapshot(7)`：如果状态目录是
  btrfs 子卷，就在同级 `<state>.snapshots/` 下创建只读快照并保留最近 7 个；
  普通 ext4 等文件系统直接返回空操作，不会伪造成功。
- `storage_capabilities.*` 提供文件系统类型、reflink、btrfs 子卷/快照探测，
  以及 `copy_file_reflink()`（支持时 `FICLONE`，否则普通复制）；
  btrfs 子卷探测优先使用 `BTRFS_IOC_GET_SUBVOL_INFO` 和根 inode 256，
  避免普通用户执行 `btrfs subvolume show` 时遇到的权限问题；命令探测仅
  作为兼容 fallback。

文件系统能力通过 `examples/jing/storage_capabilities.*` 探测：ext4/xfs 等
普通文件系统走 SQLite WAL 的完整可靠路径；检测到 btrfs 时额外提供子卷
快照和 reflink 能力。本机实际验证使用 `/mnt/data/jing-log` 子卷：自动快照
创建成功且 `ro=true`；删除快照仍需要相应的 btrfs 管理权限。

### 工作区 btrfs 快照 helper

设置面板“备份”页右栏的“btrfs 快照”分组卡片显示快照源、是否为 btrfs 子卷、快照
数量和快照列表，
并提供“初始化工作区子卷 / 创建 btrfs 快照 / 自动快照 / 删除”入口。默认
工作区 `~/jing` 初始是普通目录；btrfs 快照要求源是子卷，且快照不包含嵌套
子卷，所以先在空工作区上执行一次“初始化工作区子卷”（只允许空目录，不移动
已有文件）。默认快照目录是状态目录下的 `snapshots/`，由 helper 创建为
root 所有、0755，快照本身由 btrfs 创建为只读子卷。

提权通过 `pkexec` 调用 root helper，使用系统 Polkit/PAM 原生认证对话框；
helper 的源文件是 `examples/jing/backup_helper.cpp`，构建/安装：

```sh
cmake --build build --target libliui_jing_backup_helper
sudo install -D -o root -g root -m 0755 \
  build/libliui_jing_backup_helper \
  /usr/local/libexec/libliui_jing_backup_helper
```

应用默认查找 `${CMAKE_INSTALL_FULL_LIBEXECDIR}/libliui_jing_backup_helper`
（当前构建配置为 `/usr/local/libexec/...`），也可用 `JING_BACKUP_HELPER`
指向其他 root 拥有且 group/other 不可写的路径。helper 只接受
`ensure-subvolume`、`snapshot`、`snapshot-prune`、`prune`、`delete`、
`list` 白名单命令，不执行 shell；
它从 `PKEXEC_UID` 取得调用者、要求路径位于调用者家目录、校验源目录归属与
btrfs 子卷属性、快照目录权限和快照名格式，删除只允许 `jing-` 前缀的目标。
UI 删除快照需要两次点击确认（按钮变为“确认删除”），helper 再校验目标。

“自动快照”默认关闭；开启后每轮 Agent 结束尝试创建快照。默认情况下每次
特权 helper 操作经过 Polkit 认证；设置面板“备份”页可开启“备份授权缓存”，
通过受控的 root helper 服务减少重复授权（见下）。快照是本地、只读的历史版本，会保留
已删除的敏感数据，也不替代异地备份。`jing.backup_helper` 在支持用户命名空间
和 btrfs 家目录测试时验证子卷初始化、只读快照创建与列表；删除真实快照
需要 root/Polkit，未在自动测试中执行。

### 备份授权缓存与常驻 helper

设置面板的“备份”页有“授权缓存”图形开关（app_settings
`btrfs_helper_authorization_cache`，默认关）。关闭时仍按旧路径：每次
btrfs helper 操作由 `pkexec` 单独认证一次。

开启后，第一次实际 helper 操作在需要时启动一个受 TTL 限制的 root helper
服务：

- 应用通过 `pkexec systemd-run --unit=... --property=RuntimeMaxSec=1800 ...`
  启动 `helper serve <uid> 1800`；
- 服务只在抽象 Unix socket `libliui-jing-backup-<uid>` 上接受同 uid 连接；
  对端 uid 由 `SO_PEERCRED` 校验；
- 每个请求由服务 fork/exec 同一个 helper，只接受
  ensure-subvolume/snapshot/snapshot-prune/prune/delete/list 白名单操作，
  并按请求方 uid 设置 PKEXEC_UID；
- 授权缓存默认有效 1800 秒；TTL 到期或用户在设置中关闭时停止，下次操作
  再请求一次授权；
- 缓存开启但服务无法启动/不可用时，helper 操作直接报错，不静默再弹一次
  `pkexec`；
- 这只缓存本次授权的 helper 能力，不改变 `/etc/polkit-1` 规则，也不缓存
  其他 `pkexec` 命令。

该服务依赖本机 `systemd-run`；如果没有 systemd-run 或 Polkit，授权缓存
会启动失败，关闭缓存即可回到每次授权。helper daemon 不跨登录/重启永久
常驻，退出后没有文件残留。`jing.backup_helper` 在用户命名空间验证
`serve` 的 ping/list/shutdown 协议，真实 systemd-run/Polkit 启动需在本机
重新安装 helper 后验证。

自动快照使用 `jing-auto-` 名称；保留策略按时间桶只保留一份：最近 24 小时
每小时、14 天每日、8 周每周、6 个月每月。`jing-pre-restore-` 保留最近
7 天每日一份并始终保留最新一份；`manual` 和 Agent 的 `ai` 快照不自动
清理。启用保留且新 helper 支持 `snapshot-prune` 时，同一次 helper 调用
会提交清理列表；旧 helper 不带清理能力，应用会在 retention
启用时按 `btrfs_auto_snapshot_cap`（默认 64）停止自动快照，避免无界增长。
磁盘剩余低于 256 MiB 时跳过自动 Git/btrfs 备份。更新 helper 后需重新
安装到 `/usr/local/libexec/libliui_jing_backup_helper` 才能启用自动清理。
自动快照还有最小间隔（`btrfs_auto_min_interval_seconds`，默认 300 秒；
设为 0 关闭）以减少重复 Polkit 交互；间隔未到时直接跳过。

### Git 备份历史轮换与归档

Git 提交是线性祖先链，不能像 btrfs 那样直接删除中间提交。景不重写提交
哈希；备份页签的“Git 历史轮换”默认开启（`git_history_retention_enabled`），
在以下时机运行（`retain_git_history_json`）：

- 景启动时；
- Agent 的 Git 备份任务中；
- UI Git 备份完成后的异步 `backup.git.history` 任务。

活动裸仓达到下列任一阈值时，会原地轮换为
`<repo>.archives/<YYYYmmdd-HHMMSS>/`，并重新初始化活动裸仓：

- `git_history_rotation_max_commits` 默认 2000；
- `git_history_rotation_max_age_days` 默认 180（最老提交年龄）；

轮换前建立归档目录、成功后把旧 `backups.target` 记录改指向归档路径；
原提交哈希不改变，仍可直接用 `git show`/恢复。新活动仓暂时为空，下一个
Git 备份会创建新基线提交。归档根也纳入备份写路径 guard，Agent shell
不能直接删除它。

归档超过 `git_history_archive_retention_days`（默认 180）后可自动清理，
但只删除其全部存活备份记录都是 `origin=auto` 或 `origin=checkpoint` 的
归档；只要包含 manual、agent 或 pre_restore 备份，整个归档保留。最新存活
Git 备份所在归档也始终保留。删除目录成功后才把相关备份记录标记
`deleted_at` / `git history retention`。检查点提交不会单独触发轮换，会
随下一次 Git 备份或下次启动纳入轮换。

### 用户主动恢复

“恢复”页签列出 `backups` 表中目标仍存在的 Git 备份和 btrfs 快照。点击
一行后先做只读比较（Git 用 `git diff --name-only`，btrfs 快照用
`rsync -anc -i` 的 dry-run），列出当前工作区相对该备份修改或缺失的文件；
此时不会写入工作区。文件列表支持滚轮、逐项勾选，底部提供“恢复选中”和
“恢复全部”；Agent 没有恢复命令，恢复只能由用户通过界面发起。

恢复前一定先留安全备份，失败则中止恢复：

- Git 备份：在选中的外部 bare repo 中为当前工作区创建一个 `pre-restore`
  提交（无变化时沿用现有 HEAD）；
- btrfs 快照：通过 `pkexec` helper 为当前工作区创建 `pre-restore` 只读快照。

安全备份也会写入 `backups`（`pre-restore` 消息），随后才执行恢复：Git 用
`git checkout <commit> -- ...`，btrfs 快照用 `rsync -aI`（选中文件使用
relative 路径）。恢复使用当前工作区作为目标，恢复全部只覆盖备份中存在的
文件，**不会删除**当前工作区后来新增的文件。

每次恢复在 `operations` 表中记录一条 `tool = restore` 的操作，包含备份
kind/ref、选中路径（或 `all`）、开始/结束时间；它不写会话事件，因此
`event_seq/result_seq` 为 0。快照比较/恢复依赖 `rsync`；Git 恢复保留备份
库中的提交。

### 离线恢复包

恢复页签选中备份后点击“导出离线包”，通过原生目录选择器指定一个导出
目录；导出不会修改工作区，后台执行：

- Git 备份：`git bundle create <dir>/jing-recovery-git-<ref>.bundle HEAD`，
  并写同名的 `.txt` 说明和 `.sh` 恢复脚本；bundle 包含 HEAD 历史，选中的
  提交必须位于 HEAD 历史中（否则导出直接报错）；
- btrfs 快照：用 `rsync -a` 将只读快照复制为
  `<dir>/jing-recovery-btrfs-<snapshot>/`，并写 `.txt` 说明和 `.sh` 恢复
  脚本。

恢复脚本都接受一个目标目录参数：Git 脚本 `git clone` bundle 后 checkout
所选提交；btrfs 脚本用 `rsync -a` 把导出的快照副本复制到目标目录。脚本
和导出物本身是普通用户拥有的文件，系统级/离线恢复由用户在 live 环境或
故障恢复环境挂载目标文件系统后主动运行；景不自动执行系统级/根文件系统
恢复。`jing.recovery` 验证 bundle 导出、快照副本导出及两个恢复脚本。

### 选择性状态备份

“备份”页左列的状态备份区用于备份景自己的状态，默认只纳入：

- `jing.sqlite3`：通过 SQLite online backup API 生成一致副本，不复制运行中
  的 WAL/SHM 文件；
- `archive/jing-archive.sqlite3` 与 `archive/blobs/`：同样用在线备份/按
  目录复制；
- `blobs/` 与 `tools/`：按目录递归复制。

默认排除 `deepseek-account.json`、`deepseek-device.json`、`exports/`、
`snapshots/` 以及任何未列入白名单的文件。用户选择状态备份目录后点击
“立即备份景状态”，会在该目录下生成唯一的
`jing-state-YYYYMMDD-HHMMSS/`，并写入 `README.txt`、数据库、blobs 和
tools；内容先写入隐藏的临时目录，完成后再整体 rename 为最终备份目录，
避免崩溃留下半个可见备份；备份记录写入 `backups`（`kind=state`）。备份目录不能位于状态目录
内。状态恢复需要先停止景，再按备份目录中的 README 离线复制数据库、blobs
和 tools；景不自动替换运行中的数据库。

状态备份自动保留（`app_settings.state_retention_enabled`，默认开，状态
页签可切换）：始终保留最新一份，最近 24 小时内全部保留，之后按 14 天每日、
8 周每周、6 个月每月各保留一份，更旧或被同桶覆盖的删除。与 btrfs 快照
不同，当前状态备份没有单独的 auto origin，手动/AI/未来 auto 记录都参与
保留；删除前校验目标必须是绝对路径、`jing-state-*` 普通目录且不与状态
目录重叠，删除成功后才把 `backups` 记录标记 `deleted_at` 并写
`state retention`。清理会在景启动、打开开关、Agent 状态备份完成后以及
UI 状态备份完成后的异步维护任务中执行；关闭开关不会删除任何状态备份。

### 热库容量限制与写入降级

`SessionStore::storage_stats()` 统计热库主文件/WAL/SHM、sessions、events、
operations、artifact 的行数与文本字节，以及磁盘剩余空间；Agent 通过只读
工具 `memory_status()` 读取这些数字和当前限制。两个 app_settings 控制写入：

- `memory_db_limit_bytes`：热数据库（主文件+WAL+SHM）默认上限 1 GiB；
- `memory_blob_limit_bytes`：artifact 文件总量默认上限 512 MiB；
- 设为 0 表示该项不限制。

当超过热库或 blob 限制时，`put_artifact` 返回明确错误；普通事件写入仍继续。
若 >16 KiB 的事件本应写入 artifact，`append` 会降级为前 2 KiB 的有效 UTF-8
预览并附加“存储降级：完整内容未保存”标记，事件不会丢失，FTS 只索引这份
预览；`memory_status` 的 `degraded` 反映当前是否处于超限状态。写入背压
与冷归档是两条独立路径：即使 artifact 写入被截断，已有旧数据仍会按下面
的冷归档规则迁移。

### 冷归档（events / operations / blobs）

冷库是状态目录下的 `archive/jing-archive.sqlite3`，包含
`archived_events`、`archived_operations` 及各自的 FTS5 表；被移走的
artifact 文件位于 `archive/blobs/<id>`。热库仍保留 `sessions` 行，所以
侧栏会话列表和最老事件引用不会消失。

- `memory_archive_enabled` 默认开，`memory_archive_days` 默认 90；景启动
  和 Agent 每轮结束时，把非当前会话中 `updated_at` 超过阈值的整会话
  events/operations（以及 session_state、user_checkpoints）移到冷库；
- 如果热库超过 `memory_db_limit_bytes`，同样的维护会忽略年龄阈值，按
  `updated_at` 从旧到新迁移非当前会话，直到热库回到限制以下；
- 当前会话永不归档；整会话迁移前保留原始事件/操作 id 与 seq；仅当某个
  artifact 不再被任何热事件引用时才把它移到 `archive/blobs/`；
- `archive_retention_days` 默认 365；归档维护时删除 `archived_at` 超过
  该天数的归档会话（连同其冷库 events/operations/state/checkpoints、FTS、
  `archived_sessions` 映射和热库 `sessions` 行）；设为 0 关闭自动清理；
- `session_search`/`memory_search`/`operation_search` 同时查热库与冷库
  FTS；`session_read`、`operation_by_id`、`read_artifact` 有冷库回退；
- `switch_to` 打开一个已归档会话时会把它的事件/操作移回热库（保留 id/
  seq），从而继续编辑和追加；已移动的 blob 仍可经归档路径读取；
- 冷归档文件是单个 SQLite 文件，不是月度分片；自动清理只对过期归档会话
  生效，未引用的冷 blob 暂不单独垃圾回收。`state_backup` 会通过 SQLite online backup 复制归档数据库并复制
  `archive/blobs/`，因此离线状态备份包含冷数据。

外部 Agent 可以通过 World 的 `session.new/list/open` 命令调用同一套会话路径；
`jing.session` 节点提供当前会话 id/标题。右侧系统消息以
`jing.message.*` 的 `role=log` 节点投影，因此外部 Agent 也可以观察系统流
（超过 16KB 的条目 `value` 为头尾预览，完整文本用节点 id 中的 entry id 查会话
记录）。

景的 Agent 可以按需回忆历史：

```text
session_search(query?, session_id?, since?, until?, limit?, channel?, kind?)
                                              # 默认搜索全部本地会话；
                                              # since/until 时间窗（-30m、now、
                                              # YYYY-MM-DD HH:MM[:SS] 本地时间、
                                              # Unix 秒/毫秒），query 为空时按
                                              # 时间窗列出事件（旧→新）；
                                              # channel=conversation/system，
                                              # kind=user/assistant/process/
                                              # tool/error/meta 过滤
session_compare(session_a, session_b, limit?)   # 比较两个会话/分支的公共前缀与分叉后事件
session_merge(source_id, target_id, from_seq?, to_seq?, limit?)
                                              # 将分支事件追加到目标会话；默认只合并公共前缀后的事件
session_read(session_id, after_seq?, limit?)  # 按 seq 读取事件窗口
artifact_read(artifact_id, offset?, max_bytes?) # 读取大内容范围
operation_search(query?, workspace?, since_ms?, until_ms?, limit?)
                                              # 结构化操作账本
memory_search(query?, since?, until?, limit?)    # 会话/操作/备份统一检索；
                                              # since/until 同 session_search，
                                              # query 为空时按时间窗列出三类
memory_status()                                # 容量/降级 + 本地缓存/CPU/RAM/加速器探测
operation_context(operation_id, journal_limit?)
                                              # 操作+事件+备份+journal
backup_status(limit?)                          # 当前配置/helper/最近备份引用
backup_search(query?, kind?, before_id?, limit?) # 旧备份分页搜索
backup_inspect(backup_id, path?, max_bytes?)   # 列出或读取备份内容
backup_compare(backup_id_a, backup_id_b, limit?) # 比较同类型备份的两个时间点
recovery_preview(backup_id, limit?)            # 只读比较 Git/btrfs 备份
recovery_apply(backup_id, paths?, all?)        # 恢复选中或全部文件
backup_run(kind)                              # 创建 git/btrfs/state 备份
backup_verify(backup_id)                      # 检查备份健康并记录验证时间
job_poll(job_id, wait_ms?)                    # 查询异步任务状态（可阻塞等待）；
                                              # wait_ms 最大 300000
job_cancel(job_id)                            # 排队立即取消；运行中安全阶段停止
job_retry(job_id)                             # 失败/取消任务按原请求重新排队
kimi_batch(action, batch_id?, requests?, jsonl?, completion_window?)
                                              # Kimi 离线 Batch API：
                                              # submit/status/results
memory_note(action, text?, id?, limit?)       # 长期记忆 add/list/delete
todo_write(todos[]) / todo_read()             # 会话待办清单（覆盖式）
fs_edit(path, old_string, new_string, replace_all?)
                                              # 文本精确字符串替换
backup_drill(backup_id)                       # 临时目录真实恢复演练（异步）
journal_query(since?, until?, scope?, boot?, unit?, comm?, pid?,
              priority?, query?, limit?)       # 按需查询 systemd journal
web_search(queries[])                         # 联网搜索 1-5 个查询，合并最多 10 个来源

World: session.search / session.read / artifact.read /
       desktop.windows / desktop.activate_window
```

`session_read_json()`（`session.entries` 的返回体）带 `has_more` 与
`next_after_seq`：先读 `limit` 条，再多探测 1 条判断是否还有下一页。
`SessionStore::read_entries()` 的上限是 10000（`Agent::session_read` 工具
层仍限制 1..200）；远程会话窗口的 mirror 在首次拉取与打开未镜像会话时
按 5000 条一页循环拉取直到 `has_more=false`（旧 server 没有 `has_more`
时以“整页 5000 条”作为还有下一页的信号），不再被旧的 200 条钳制截断；
`SessionStore` 内部持有一把递归互斥量（`mutex_`，随移动构造转移）：
所有方法和访问器都加锁，`current_id()`/`current_title()`/
`agent_history()`/`newest_entry_id()`/`model_setting()` 等返回加锁拷贝，
`sessions()`/`entries()` 也返回加锁拷贝；热点路径改用
`sessions_snapshot()`/`entries_snapshot()` 的共享只读快照（写路径失效后
懒拷贝，`draw()`/`sync_world()` 不再每帧复制整份会话），
因此 GUI 的 worker 回调、`AsyncBackupJobs` 线程、RPC 的回合 worker 与
UI/主循环线程可以共享同一个 `SessionStore`；`append()` 返回新事件在本会话
内的 seq（失败返回 0），需要新 id 的调用方直接用它，不再 `append()` 后
再 `newest_entry_id()`（那样会与并发 append 竞争）；RPC 模式因此去掉了
外部 `store_mutex`（40 处 lock_guard）；`append_to()` 只就地更新缓存
summary 并按 `updated_at`/`id` 重排，不再每条后台事件都 `reload_sessions()`
做一次全表查询；后台会话事件同样把完整正文交给 `append()` 路径（超过
16 KiB 走 artifact 预览），不再额外截断到 8000 字符；`append_entry()`
写库失败时返回 0 而不是上一条的 id；`compact_context()` 的摘要请求使用
当前活跃模型（fallback 接管后即 fallback 模型）；

上下文被裁剪时，系统提示会告诉模型使用这些工具回查，而不是要求用户重述。
跨会话长期记忆保存在 `memory_notes` 表（`memory_note`）：`action=add` 存一条
文本，`list` 按 id 倒序列出，`delete` 按 id 删除；同样会在 `memory_search`
的 `notes` 字段里返回（ref `note:<id>`）。每个会话的待办清单存在
`session_todos` 表（`todo_write` 覆盖提交完整列表，`todo_read` 读回），
每一步的动态系统状态消息会显示当前清单。修改文本文件优先用 `fs_edit`（见
下一节），无需整文件重写或 `sed -i`。
这与 SQLite FTS5 和 artifact 存储使用同一份数据，不另建一套历史副本。

`operation_search` 返回命令/工具、workspace/cwd、Unix 毫秒时间、`boot_id`、
`pid` 以及 `exec_host_kind`/`exec_host_id`/`exec_hostname`/`exec_boot_id`，
按时间倒序；`journal_query` 使用原生 `sd-journal` 按需读取
systemd journal，不把日志复制进 SQLite。它支持相对时间（如 `-15m`）、
Unix 秒/毫秒、ISO 本地时间、`now`、`@0`，按 boot/current、unit、PID、
comm、priority 过滤并按消息子串过滤；省略 since/until 时默认只查最近
24 小时，显式 `since=@0` 才扫描全部历史。结果按时间正序返回，包含格式化
时间、`realtime_usec`、`boot_id`、`pid`、comm、systemd unit、priority 和
截断后的 message。扫描有 2 秒软上限（`timeout_ms`，0 为关闭），超时会
返回已扫描条目并置 `timed_out=true`；底层 journal 调用本身不可中断。
日志正文是外部不可信数据；可用 operation_search 的时间/boot/pid 关联
定位对应系统日志。

AI 也可以直接使用备份/恢复能力（无需打开设置面板）：

- `backup_status` 返回当前备份源、Git 库、快照目录、状态备份目录、helper
  状态和最近备份记录，包含稳定 `backup_id`；
- `backup_inspect` 对 Git、btrfs 和状态备份列出文件，或读取单个相对路径；
  文本按 UTF-8 返回，二进制返回 base64，超过上限返回 `truncated=true`；
- `backup_compare` 比较两个同类型备份：同仓库 Git 备份用
  `git diff --name-status --no-renames`，快照/状态备份按文件内容比较，
  返回 `added/removed/modified` 路径与 `summary`；只读，不改变备份；
- `recovery_preview` 只读比较 Git 或 btrfs 备份与当前备份源；
- `recovery_apply` 恢复选中路径或 `all=true`；恢复前自动创建 Git pre-restore
  提交或 btrfs pre-restore 快照，并写入 backups。恢复需要 workspace-write
  或 full-access 权限；状态备份只能在停止景后离线恢复；
- `backup_run` 可以创建 Git、btrfs 或状态备份；btrfs 创建经 Polkit helper，
  可能弹出系统认证；
- `backup_verify` 实际检查 Git 仓库/提交/连接性、btrfs 子卷可读性或状态
  SQLite `quick_check`，并把 `verified_at`/`verification` 写回 backups；
- `backup_search` 支持按 query/kind 过滤和 `before_id` 向下分页，覆盖
  recent window 之外的旧备份；`backup_drill` 把 Git/btrfs/状态备份实际恢复
  到隔离临时目录并核对（Git archive/tar、rsync、SQLite quick_check），
  临时目录由 `mkdtemp` 以 0700 创建，完成后删除临时副本，不触碰当前
  工作区；它也是异步 job；
- `backup_run`、`recovery_apply`、`backup_verify`、`backup_drill` 是异步
  job：返回 `job_id`，用 `job_poll` 轮询到 `succeeded`/`failed`/
  `cancelled`；任务持久化在 jobs 表，长备份/恢复/Polkit 不再阻塞模型
  回合。默认 3 个 worker，用 `git`/`btrfs`/`state` 资源锁隔离同类操作，
  `recovery` 同时持有三类锁；不同类备份可以并行，同类操作和恢复互斥。
  `job_cancel` 对排队任务立即取消，对运行中任务只在安全阶段边界生效；
  `job_retry` 只接受 failed/cancelled 任务，按原 kind/request/call_id
  创建新的 queued job；`job_poll` 返回 `progress` 和 `cancel_requested`；
- `kimi_batch` 是 Kimi Batch API 的离线入口：`action=submit` 把
  `requests`（Chat Completions 请求体数组）或预构建 `jsonl` 上传到
  Files API 后创建 `/v1/batches`（endpoint `/v1/chat/completions`，默认
  `completion_window=24h`），返回 batch_id；`status` 查询状态；`results`
  在完成后下载输出/错误文件，按 `custom_id` 统计成功失败，汇总
  prompt/completion/total/cached/cache_write token，并标记
  `batch=true` 与 `billing_multiplier=0.6`。Batch 不阻塞交互回合，
  缓存命中为 best-effort；提交时去掉 `stream`/`stream_options`，需要
  Kimi API key；
- 可能修改工作区的 Agent 操作（`fs_write`/`fs_truncate`、写 flags 的
  `fs_open`、非只读 shell、`shell_input`、未知自定义工具）会在执行前
  自动创建 Git checkpoint，写入 backups.origin=checkpoint，并以
  `backup_links.role=checkpoint` 链接到该 operation；只读 shell/工具跳过；
- Agent 的 shell 和写路径检查会拒绝触及 Git 仓库、快照目录或状态备份目录
  的写入；shell 检查同时识别工作区/家目录相对路径及 `~`、`$HOME`、
  `${HOME}` 变体，并在出现 helper 文件名时拒绝 delete/prune；
  `btrfs subvolume delete` 也会被拒绝。这是 best-effort 工具层边界，
  仍可通过间接命令/编码绕过，不是文件系统沙箱，也不是隐私/泄密防护；
- operations 的 command/args 以及新写入的 tool 类事件文本会对常见
  password/token/secret/Authorization/Bearer/api_key 等值脱敏；用户/
  助手消息、process/error 事件和 Agent 的运行时/持久化历史仍可能保留
  原始文本；已存在的事件与 artifact 不会追溯重写；
- **Agent 不提供删除备份/快照的工具**；删除仍只能通过设置面板由用户主动
  两次确认；快照删除/自动清理会在 backups 记录 deleted_at/deletion_note。

AI 的回溯闭环按稳定引用连接：

```text
event:<session_id>:<seq>
operation:<operation_id>
backup:<backup_id>
```

`memory_search` 同时查会话 FTS（`events.ts`）、operations_fts
（`started_at`）和 backups（`created_at`），`since`/`until` 时间窗对三类同时
生效；返回的这些引用
可交给 `session_read`、`operation_context`、`backup_inspect` 展开。备份对象
保留 `ref` 兼容字段，同时提供无歧义的 `stable_ref`（`backup:<id>`）和
`ref_value`（实际提交/快照名）。
`operation_context` 会返回操作本身、邻近事件、通过 `backup_links` 显式
关联的 created/restored/pre_restore/checkpoint/turn_backup 备份，以及按
boot_id/时间窗查询的 journal（仅本机操作；远端/`unknown` 操作返回
`available=false` 而不是拿本机 journal 顶替）；UI 在回合开始时记录用户
消息的 event seq，
自动 Git/btrfs/状态备份把 `turn_start_seq` 随 outcome 传下并挂到
`(turn_start_seq, turn_anchor_seq]` 内的全部 operation；旧会话、无显式
起点时退回最后一条 user 事件，再退回锚点前最后一个 operation。journal
内容仍是外部不可信数据。

## 工程易错点：SQLite、FTS 与台账一致性（自原 AGENTS 迁入）

- **SQLite 性能与写合批**：`synchronous=NORMAL` + `busy_timeout=5000` + `wal_autocheckpoint=1000` + `auto_vacuum=INCREMENTAL`；用 prepared 语句缓存与
  `run_write_batch` 同事务合批（失败整体 ROLLBACK 并重载内存缓存）；`storage_stats()` 全表 `sum(length)` 别高频背靠背跑防锁饥饿。
- **重活放锁外**：JSON `dump`、配对检查、ZSTD 压缩（level 1）与内容 hash 都在 `store_lock` 外完成，锁内只写已压缩 blob；
  指纹缓存必须核对 `persisted_hash_version_ == cur_version`（防跨实例写入后拿旧指纹 diff 分叉）；冲突保留 disk 用 `force_version_bump` 只升版本不插行。
- **先落库成功再改内存状态**：`SessionStore::create_new` 等必须先等 SQL `INSERT` 成功再更新 `current_id_`/`entries_`（ENOSPC 失败时保留原会话可继续写）。
- **台账不丢不重**：`usage_ledger` 记录显式非空 `sid`（空 sid **拒写+WARN**，绝不 fallback 到 `current_id_`）；每次尝试入 `pending_ledger_`，`flush_usage_ledger` 写失败放回队首重试（上限 8192 防 OOM）并打 warn；
  `compact_now` 用 RAII ScopeGuard 全出口 flush（压缩失败但摘要 token 已消耗，漏 flush 会造成对账 missing）；`usage_ledger` INSERT 19 列占位符精确 19 个；
  摘要 token 以 `summary_prompt_tokens` 等增量字段传给 UI 统计，**绝不并入 `last_prompt_tokens_`/`prompt_tokens` 污染上下文占用条**。
- **FTS5 external-content 规则**：4 张 FTS 表由触发器自动同步，**严禁手工 INSERT/普通 DELETE `*_fts` 行**（维护用 `'rebuild'`/`'optimize'`/`'integrity-check'` 命令）；
  跨库归档表 `archive.*` 的 `MATCH`/`bm25`/`snippet` 参数里**不能带 `archive.` 前缀或表别名**（报 `no such column`），用子查询 `FROM archive.xxx_fts` 内写裸表名；
  `UNION ALL` 分支带 `ORDER BY...LIMIT` 要套 `SELECT * FROM (...)` 派生表；≥3 字走 trigram FTS，1~2 字走 `(ts DESC,id DESC)` 索引 + `instr`。
- **只读探测不抢写锁**：在抢 `jing.lock` 前探测设置必须用 `SQLITE_OPEN_READONLY` + `PRAGMA query_only=ON`（不能直接 `SessionStore::open` 把后来者卡在写者锁上）。
