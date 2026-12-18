# 景异步 job：并发、进度与取消调研

日期：2026-12-18
范围：`AsyncBackupJobs` 从单 worker 队列扩展为可并发、可观察、可取消的任务执行；
不做脱敏、不引入沙箱，不把真实 root/btrfs/helper 验证纳入本轮。

## 调研来源

- [runway-queue-manager](https://packagist.org/packages/bad_cluster/runway-queue-manager#1)：
  SQLite/MySQL 后台队列，任务有 queued/running/done/failed/cancelled 状态、
  progress 与 cancellation；同一包声称由 worker 逐个执行、支持进度和取消。
  对本项目的意义：任务状态应包含 `cancelled`，进度/取消请求要成为持久化任务状态，
  不能只留在某个线程内存里。
- [lq](https://pkg.go.dev/github.com/oneapplab/lq#1)：多 worker、原子 claim、
  renewable lease、context-driven worker pool。
  对本项目的意义：多 worker 并发必须有明确的资源/任务所有权；本项目目前只有
  单进程内的队列，数据库 jobs 表只负责持久化和观察，因此先用进程内资源锁，
  不假装实现了跨进程原子 claim。
- [honker](https://pypi.org/project/honker/0.2.1/#1)：`claim_batch`、`ack`、
  visibility 超时和 WAL 唤醒。
  对本项目的意义：一旦未来允许多个进程同时消费 queued job，需要数据库级 claim
  和 lease；当前先不扩大到这个范围。
- [Windows Job Object / 子进程退出传播预览](https://zenodo.org/records/22279487/preview/2026-03-20-001-windows-app-safe-child-process-handling-job-object-exit-propagation-stdio-watchdog-zh-TW-2026-09-03.jekyll-source.md?include_deleted=0#1)：
  进程句柄、进程组与 Job Object 不是一回事，停止一个 future 不保证子进程已退出。
  对本项目的意义：现有 `run_process` 没有取消；在 btrfs/pkexec、Git、rsync 运行中
  强杀可能留下不完整状态。本轮不把“取消”宣称为能立即终止正在执行的写操作。

## 结论

1. **并发**
   - 使用小 worker pool（默认 3），但不是无约束并发。
   - 资源锁键：
     - `backup.git` → `git`
     - `backup.btrfs` → `btrfs`
     - `backup.state` → `state`
     - `verify` / `drill` → 目标备份 kind 对应的键
     - `recovery` → 同时取得 `git`、`btrfs`、`state`
   - 因而不同备份类型可以并行；同类操作和恢复仍互斥。不能为了“多 worker”
     让恢复和另一个 Git/状态备份同时改同一工作区。

2. **进度**
   - jobs 表增加 `progress`（JSON 文本），`job_poll` 返回结构化进度。
   - 进度是粗粒度阶段（例如 `pre-restore`、`restore`、`git-backup`、
     `verify`、`drill`、`cleanup`），不宣称精确百分比表示字节进度。
   - 进度更新只能放在有意义的阶段边界，避免把“线程已启动”误报成完成度。

3. **取消**
   - 状态集合增加 `cancelled`；queued job 可直接移除并标为 cancelled。
   - 运行中的 job 使用 `cancel_requested`，各操作在下一个安全阶段边界检查；
     btrfs/pkexec、Git、rsync 当前进程调用不保证可中断。
   - 取消请求需要持久化到 jobs 表，这样另一个景实例也能请求，同进程 worker
     也能在阶段边界观察；不把它做成纯内存 flag。
   - 不引入进程树强杀和回滚协议之前，不把运行中取消承诺为“立即停止写操作”。
   - 恢复任务如果在 pre-restore 之后、实际恢复之前取消，应保留 pre-restore
     安全备份并报告 cancelled，不继续修改工作区。

4. **跨实例**
   - 现有 owner_boot_id/owner_pid/owner_started_at 只用于启动清理。
   - 多个实例不能同时消费数据库里的同一 queued job；当前队列是进程内队列，
     因此不会出现数据库级 claim 冲突。若未来改为数据库 claim，需要 lease/
     heartbeat 和幂等操作。

5. **journal 与 turn 关联后续**
   - journal 查询已移出 store 互斥锁；加入 2 秒软超时，超时返回部分结果
     与 `timed_out`。
   - 自动备份以 UI 回合启动时记录的用户消息 event seq 作为
     `turn_start_seq`，随 outcome 传递；旧数据继续按最后 user 事件回退。

## 备注

以上是外部资料的结论与项目映射，不是直接照搬。实际实现以当前代码和测试为准。

## 已落地（2026-12-18）

- `AsyncBackupJobs` 默认 3 个 worker，`git`/`btrfs`/`state` 资源锁；
  `recovery` 同时取得三类锁，同类备份和恢复互斥。
- jobs 增加 `progress`、`cancel_requested` 和 `cancelled` 状态，`job_poll`
  返回进度/取消请求；`job_cancel` 工具接入 RPC/UI。
- queued job 立即取消；running job 在 pre-restore/restore、备份阶段、
  drill 阶段等安全边界检查取消。正在运行的 btrfs/pkexec、Git、rsync
  不会强杀。
- `jing.jobs` 用慢速 Git wrapper 验证 state 备份与 Git 备份并行、排队
  Git 任务取消、progress 可见和运行中恢复取消；`jing.agent` 覆盖
  `job_cancel` 分发。
