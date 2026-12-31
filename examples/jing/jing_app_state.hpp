#pragma once

// 景应用级共享状态结构与状态目录/配置读写（ARCH-1 目标 1：jing_app_state）。
// 应用层内部接口，零公共 C ABI。

#include <string>
#include <string_view>
#include <vector>

namespace jing::app {

// 解析当前状态根目录（JING_STATE_DIR > XDG_STATE_HOME/libliui/jing > HOME/.local/state/libliui/jing）。
std::string session_root();

// 单实例文件锁 RAII：持有 <state>/jing.lock 的 flock 描述符，析构自动 close。
struct InstanceLock {
    int fd = -1;
    InstanceLock() = default;
    InstanceLock(const InstanceLock &) = delete;
    InstanceLock &operator=(const InstanceLock &) = delete;
    ~InstanceLock();
};

// 已配置的远程主机条目与 JSON 编解码（session/setting 持久化键对应格式）。
struct RemoteHostConfig {
    std::string name;
    std::string socket;
    std::string ssh;
    std::string remote_socket;
};

std::vector<RemoteHostConfig> parse_remote_hosts(std::string_view text);
std::string remote_hosts_to_json(const std::vector<RemoteHostConfig> &hosts);
std::string resolve_ssh_target(std::string_view hosts_json, const std::string &name);

struct RemoteHostProbeOutcome {
    RemoteHostConfig host;
    std::string note;
    std::string error;
};

} // namespace jing::app
