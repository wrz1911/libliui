#pragma once
// libliui_unix 内部接口（不进公共 include/，供 unixd 链接使用）。
#include "libliui/unix/unix.h"
#include <cstdint>

#define LIBLIUI_UNIX_INTERNAL_API __attribute__((visibility("default")))

extern "C" {


using libliui_unix_internal_read_gate_fn = bool (*)(void *, int);
using libliui_unix_internal_cg_create_fn = char *(*)(void *);
using libliui_unix_internal_cg_attach_fn = void (*)(const char *, int32_t, void *);
using libliui_unix_internal_cg_release_fn = void (*)(const char *, bool, void *);

// 带背压读门控的 shell 执行：read_gate(gate_ud, is_stderr)==false 时暂停读对应 stdout/stderr fd。
LIBLIUI_UNIX_INTERNAL_API libliui_result libliui_unix_internal_shell_run_gated(
    const char *command, uint32_t command_length, uint32_t timeout_ms,
    int32_t stdin_fd, libliui_unix_shell_stream_fn callback, void *userdata,
    libliui_unix_shell_continue_fn continue_fn, void *continue_userdata,
    libliui_unix_shell_started_fn started_fn, void *started_userdata,
    libliui_unix_internal_read_gate_fn read_gate, void *gate_ud,
    libliui_unix_run_result *out_result);

// 注册外部 cgroup 提供者（如 unixd 自身的 cgroup 限额）；传 nullptr 清除恢复内置实现。
LIBLIUI_UNIX_INTERNAL_API void libliui_unix_internal_set_cgroup_hooks(
    libliui_unix_internal_cg_create_fn create_fn,
    libliui_unix_internal_cg_attach_fn attach_fn,
    libliui_unix_internal_cg_release_fn release_fn,
    void *userdata);

// 调用方（如景 Agent 本地沙箱）已自行管理 cgroup 时关闭 libliui_unix 内置默认 cgroup。
LIBLIUI_UNIX_INTERNAL_API void libliui_unix_internal_set_builtin_cgroup_enabled(int enabled);

}
