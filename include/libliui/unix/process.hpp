#pragma once
// Inline C++ convenience wrapper over libliui_unix process C ABI.

#include <string>
#include <vector>

#include "libliui/unix/process.h"

namespace libliui::unix {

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

inline ProcessInfo from_c_info(const libliui_unix_process_info &c) {
    ProcessInfo out;
    out.pid = c.pid;
    out.ppid = c.ppid;
    out.pgrp = c.pgrp;
    out.state = c.state != nullptr ? c.state : "";
    out.comm = c.comm != nullptr ? c.comm : "";
    out.cmdline = c.cmdline != nullptr ? c.cmdline : "";
    out.threads = static_cast<long long>(c.threads);
    out.start_time = static_cast<unsigned long long>(c.start_time);
    out.virtual_bytes = static_cast<unsigned long long>(c.virtual_bytes);
    out.rss_pages = static_cast<long long>(c.rss_pages);
    out.exe = c.exe != nullptr ? c.exe : "";
    out.cwd = c.cwd != nullptr ? c.cwd : "";
    return out;
}

inline libliui_unix_process_info to_c_info(const ProcessInfo &p) {
    libliui_unix_process_info c{};
    c.struct_size = sizeof(c);
    c.pid = p.pid;
    c.ppid = p.ppid;
    c.pgrp = p.pgrp;
    c.threads = static_cast<uint64_t>(p.threads);
    c.start_time = p.start_time;
    c.virtual_bytes = p.virtual_bytes;
    c.rss_pages = p.rss_pages;
    c.state = const_cast<char *>(p.state.c_str());
    c.comm = const_cast<char *>(p.comm.c_str());
    c.cmdline = const_cast<char *>(p.cmdline.c_str());
    c.exe = const_cast<char *>(p.exe.c_str());
    c.cwd = const_cast<char *>(p.cwd.c_str());
    return c;
}

inline bool process_read(int32_t pid, ProcessInfo &out) {
    libliui_unix_process_info raw{};
    if (libliui_unix_process_read(pid, &raw) != LIBLIUI_RESULT_OK) {
        return false;
    }
    out = from_c_info(raw);
    libliui_unix_process_info_destroy(&raw);
    return true;
}

inline std::vector<ProcessInfo> process_list(size_t recent_limit = 0) {
    libliui_unix_process_info *items = nullptr;
    size_t count = 0;
    std::vector<ProcessInfo> out;
    if (libliui_unix_process_list(recent_limit, &items, &count) !=
        LIBLIUI_RESULT_OK) {
        return out;
    }
    out.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        out.push_back(from_c_info(items[i]));
    }
    libliui_unix_process_list_destroy(items, count);
    return out;
}

} // namespace libliui::unix
