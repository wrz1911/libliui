#include "jing_app_state.hpp"

#include "app_common.hpp"

#include <cstdlib>
#include <utility>

#include <unistd.h>

namespace jing::app {

std::string session_root() {
    if (const char *value = std::getenv("JING_STATE_DIR")) {
        if (*value != '\0') {
            return value;
        }
    }
    if (const char *value = std::getenv("XDG_STATE_HOME")) {
        if (*value != '\0') {
            return std::string(value) + "/libliui/jing";
        }
    }
    if (!env_or("HOME").empty()) {
        return env_or("HOME") + "/.local/state/libliui/jing";
    }
    return "/tmp/libliui-jing";
}

InstanceLock::~InstanceLock() {
    if (fd >= 0) {
        (void)::close(fd);
    }
}

std::vector<RemoteHostConfig> parse_remote_hosts(std::string_view text) {
    std::vector<RemoteHostConfig> hosts;
    if (text.empty()) {
        return hosts;
    }
    try {
        const nlohmann::json parsed = nlohmann::json::parse(text);
        if (!parsed.is_array()) {
            return hosts;
        }
        for (const auto &item : parsed) {
            if (!item.is_object()) {
                continue;
            }
            RemoteHostConfig host;
            host.name = item.value("name", std::string());
            host.socket = item.value("socket", std::string());
            host.ssh = item.value("ssh", std::string());
            host.remote_socket =
                item.value("remote_socket", std::string());
            if (!host.name.empty() &&
                (!host.socket.empty() || !host.ssh.empty())) {
                hosts.push_back(std::move(host));
            }
        }
    } catch (...) {
    }
    return hosts;
}

std::string remote_hosts_to_json(
    const std::vector<RemoteHostConfig> &hosts) {
    nlohmann::json array = nlohmann::json::array();
    for (const RemoteHostConfig &host : hosts) {
        nlohmann::json item{{"name", host.name}, {"socket", host.socket}};
        if (!host.ssh.empty()) {
            item["ssh"] = host.ssh;
        }
        if (!host.remote_socket.empty()) {
            item["remote_socket"] = host.remote_socket;
        }
        array.push_back(std::move(item));
    }
    return array.dump();
}

std::string resolve_ssh_target(std::string_view hosts_json,
                               const std::string &name) {
    for (const RemoteHostConfig &host : parse_remote_hosts(hosts_json)) {
        if (host.name == name && !host.ssh.empty()) {
            return host.ssh;
        }
    }
    return name;
}

} // namespace jing::app
