#pragma once

// Linux Landlock LSM 执行沙箱（景应用层内部模块，纯 syscall，不改公共 ABI）。
// 设计参考内核官方 userspace-api/landlock 文档与开源同类项目踩坑经验：
// - 同一 policy layer 内路径上多条规则取并集（union）；跨多次 restrict_self 的 layer 之间才取交集；
// - landlock_create_ruleset 的 size 仅传 sizeof(uint64_t)（首成员 handled_access_fs），
//   避免新头文件结构体在旧内核上因 E2BIG 失败；
// - 只读沙箱要求 ABI >= 3（必须有 TRUNCATE 位），否则 O_RDONLY|O_TRUNC 可截断文件形成绕过；
// - /dev/null 与 /dev/zero 单独授予 WRITE_FILE（否则 shell 的 2>/dev/null 重定向报 EACCES）；
// - 父进程在 fork 前完成 ruleset fd 与 argv/environ 构造，子进程只调纯 syscall 与 execve（零 malloc 防多线程死锁）；
// - 子进程沙箱施加失败一律 _exit(126) 拒绝执行命令，绝不裸跑；
// - 边界声明：Landlock 限制文件系统写入（内容/创建/删除/截断/重命名），不限制文件读取（数据保密不在此边界），
//   不限制 chmod/chown/utime/xattr 等元数据（内核当前未覆盖），也不提供网络隔离或 PID namespace 隔离。

#include <cstdint>
#include <string>
#include <string_view>

#include <libliui/unix/unix.hpp>

namespace jing {

enum class ShellSandboxMode {
    none,            // 不施加沙箱
    read_only,       // 全盘只读可执行，仅 /dev/null、/dev/zero 可写
    workspace_write, // 全盘只读可执行，另加 workspace_root 可读写、/dev/null、/dev/zero 可写
};

// 返回内核支持的 Landlock ABI 版本（未支持/禁用返回 0）。
int landlock_abi_version();

// 安全只读/工作区沙箱是否可用（要求 ABI >= 3，支持 TRUNCATE 权限位）。
bool landlock_sandbox_supported();

// 在父进程构造好沙箱 ruleset fd（带 FD_CLOEXEC）；失败返回 -1 并填 error。
// 调用方负责 close 返回的 fd；若传给 fork 子进程，子进程 restrict_self 后也负责关闭。
int prepare_landlock_ruleset(ShellSandboxMode mode,
                             std::string_view workspace_root,
                             std::string &error);

// 子进程 exec 前调用（仅纯 syscall 与 write，零内存分配）：成功施加返回 true，失败返回 false。
bool enforce_landlock_fd_in_child(int ruleset_fd) noexcept;

// 在 Landlock 沙箱内执行一条本地非交互 shell 命令（非 PTY，stdin=/dev/null，防 TIOCSTI 终端注入）。
// 支持实时 stdout/stderr 回调、started(pid) 回调（用于挂载 cgroup）、超时与外部取消进程组清理。
std::expected<libliui::native::RunResult, std::string> run_shell_sandboxed(
    std::string_view command, std::uint32_t timeout_ms,
    ShellSandboxMode mode, std::string_view workspace_root,
    const libliui::native::StreamCallback &stream,
    const libliui::native::ContinueCallback &continue_run,
    const libliui::native::StartedCallback &started,
    std::string_view working_directory = {});

} // namespace jing
