#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace libliui::native {

// Internal Linux /proc reader shared by Jing and libliui-unixd. This is not a
// public ABI; both executables compile the implementation directly.
struct ProcessInfo {
    int pid = 0;
    int ppid = 0;
    int pgrp = 0;
    std::string state;
    std::string comm;
    std::string cmdline;
    long long threads = 0;
    unsigned long long start_time = 0;
    unsigned long long virtual_bytes = 0;
    long long rss_pages = 0;
    std::string exe;
    std::string cwd;
};

bool read_process_info(int pid, ProcessInfo &info);
std::vector<ProcessInfo> scan_processes();
// TL-09：先轻量收集 pid 按新到旧排序，只补前 limit 个详情，不先全扫详情。
std::vector<ProcessInfo> scan_recent_processes(std::size_t limit);
nlohmann::json process_info_json(const ProcessInfo &info);
nlohmann::json process_tree_json(int root_pid, std::size_t limit);

} // namespace libliui::native
