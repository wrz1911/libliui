# 景备份 helper：常驻授权与 Polkit 交互调研

日期：2026-12-18
范围：在保持 helper 操作白名单和本地用户身份校验的前提下，减少自动 btrfs
操作的重复 Polkit 授权次数；不改变存储安全/信息泄露安全的定位（见
`JING.md` §6.1）。

## 调研来源

- [asuvpn 对 pkexec 授权的说明](https://pypi.org/project/asuvpn/0.13.3/#files#3)：
  `pkexec` 统一经过 `org.freedesktop.policykit.exec`，polkit 每次重新评估规则，
  只有在当前评估返回 `_KEEP` 时才使用临时授权的缓存；缓存规则按路径配置时
  会影响该路径上的所有 pkexec 调用。对本项目的意义：依赖全局 polkit 规则
  缓存会把授权范围扩大到所有 pkexec，而不是只授权这个白名单 helper。
- [sudo-proxy 的 pkexec 缓存说明](https://github.com/tarides/sudo-proxy/blob/e4250d7a06b1815a26b2b2734188ff3eae7e402/docs/pkexec.md#1)：
  为 pkexec 增加 polkit rule 可缓存几分钟，但规则对用户的所有 pkexec 生效，
  且没有区分调用程序；这是用户决策，不适合作为景的默认方案。
- [polkit-agent-helper issue #169](https://github.com/polkit-org/polkit/issues/169#1)：
  socket activation 可以由 systemd 启动一个受限 helper 实例，而不是 setuid
  helper。对本项目的意义：临时 root helper 服务可以由 systemd 管理生命周期，
  不需要把 root 能力暴露成长期用户态进程。
- [hermes-agent 的 SO_PEERCRED + capability gate](https://github.com/NousResearch/hermes-agent/commit/0e7639202a929d268c376f620840fe17a6dc6f77#1)：
  daemon 在接受连接时用 `SO_PEERCRED` 校验可信 uid，并绑定 uid 能力。
  对本项目的意义：uid 专属 socket + peer credentials 是本地授权通道的基础；
  但 uid 相同仍意味着同一用户的进程共享信任，不能把它描述成对抗同 uid
  恶意进程的沙箱。
- [same-UID peer broker gate 问题](https://github.com/Unjuno/agent-interface/issues/594#1)：
  仅依赖 UID 的 `SO_PEERCRED` 不能在同 uid 内区分调用方。对本项目的意义：
  这正好与 B-436 的定位一致——保护边界是避免无授权提权和误操作，不是
  同 uid 内的保密/沙箱。

## 结论

1. **不用全局 Polkit 规则缓存。** 按路径写 pkexec 缓存会影响同一用户的全部
   pkexec 调用，范围超过景的 helper 白名单。B-439 采用专用 helper socket，
   不改 `/etc/polkit-1` 规则。
2. **缓存是 helper 服务的有限授权。** helper 新增 `serve` 模式，由
   `pkexec systemd-run` 启动为 root 瞬态服务；TTL 1800 秒，加载 runtime 上限
   和 daemon 自身 TTL 双重兜底；设置关闭时发送 shutdown。服务退出后 unit
   随 `--collect` 清理，不常驻登录会话或重启。
3. **最小授权面仍是白名单。** 服务只接受同 uid 连接（`SO_PEERCRED`），
   每个请求 fork/exec 原 helper，只允许
   ensure-subvolume/snapshot/snapshot-prune/prune/delete/list；子进程使用请求
   方 uid 的 `PKEXEC_UID`。服务本身不执行任意 shell。
4. **接受同 uid 共享信任。** 设计目标不是防同 uid 进程泄露或防恶意本地进程；
   这是存储安全/授权边界，不是信息泄露安全（B-436）。
5. **实现选择直接、可核查。** 每次 helper 请求仍走原 CLI 白名单代码，daemon
   只负责 socket、UID 验证、TTL 和子进程管理；代价是每次多一个短命 helper
   子进程，换来更小的改动面和更可复用的原有校验。

## 验证

- `jing.backup_helper` 在用户命名空间验证 `serve` 的 ping/list/shutdown；
- helper 与客户端协议使用 `libliui-jing-backup-<uid>` 抽象 Unix socket；
- 真实 `pkexec systemd-run` 启动需要重新安装 helper 并在当前用户 Polkit
  会话中验证；自动测试不执行真实 Polkit。
