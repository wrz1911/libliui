#include "process.hpp"
#include <libliui/unix/process.h>
#include <libliui/unix/unix.h>
#include <cstdlib>
#include <cstring>

#include <algorithm>
#include <cstdlib>
#include <dirent.h>
#include <unistd.h>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace libliui::native {
namespace {

std::string read_text_file(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(file),
                       std::istreambuf_iterator<char>());
}

} // namespace

bool read_process_info(int pid, ProcessInfo &info) {
    const std::string stat =
        read_text_file("/proc/" + std::to_string(pid) + "/stat");
    if (stat.empty()) {
        return false;
    }
    const auto open = stat.find('(');
    const auto close = stat.rfind(')');
    if (open == std::string::npos || close == std::string::npos ||
        close <= open || close + 2 >= stat.size()) {
        return false;
    }
    info.pid = pid;
    info.comm = stat.substr(open + 1, close - open - 1);
    std::istringstream stream(stat.substr(close + 2));
    long long ppid = 0;
    long long pgrp = 0;
    long long session = 0;
    long long tty = 0;
    long long tpgid = 0;
    long long flags = 0;
    long long minflt = 0;
    long long cminflt = 0;
    long long majflt = 0;
    long long cmajflt = 0;
    long long utime = 0;
    long long stime = 0;
    long long cutime = 0;
    long long cstime = 0;
    long long priority = 0;
    long long nice = 0;
    long long itrealvalue = 0;
    stream >> info.state >> ppid >> pgrp >> session >> tty >> tpgid >>
        flags >> minflt >> cminflt >> majflt >> cmajflt >> utime >>
        stime >> cutime >> cstime >> priority >> nice >> info.threads >>
        itrealvalue >> info.start_time >> info.virtual_bytes >>
        info.rss_pages;
    if (stream.fail()) {
        return false;
    }
    info.ppid = static_cast<int>(ppid);
    info.pgrp = static_cast<int>(pgrp);
    std::string cmdline = read_text_file(
        "/proc/" + std::to_string(pid) + "/cmdline");
    for (char &character : cmdline) {
        if (character == '\0') {
            character = ' ';
        }
    }
    while (!cmdline.empty() && cmdline.back() == ' ') {
        cmdline.pop_back();
    }
    info.cmdline = cmdline.empty() ? info.comm : std::move(cmdline);
    std::error_code error;
    const auto exe = std::filesystem::read_symlink(
        "/proc/" + std::to_string(pid) + "/exe", error);
    if (!error) {
        info.exe = exe.string();
    }
    error.clear();
    const auto cwd = std::filesystem::read_symlink(
        "/proc/" + std::to_string(pid) + "/cwd", error);
    if (!error) {
        info.cwd = cwd.string();
    }
    return true;
}

nlohmann::json process_info_json(const ProcessInfo &info) {
    nlohmann::json value = nlohmann::json::object();
    value["pid"] = info.pid;
    value["ppid"] = info.ppid;
    value["pgrp"] = info.pgrp;
    value["state"] = info.state;
    value["comm"] = info.comm;
    value["cmdline"] = info.cmdline;
    value["threads"] = info.threads;
    value["start_time"] = info.start_time;
    value["virtual_bytes"] = info.virtual_bytes;
    value["rss_pages"] = info.rss_pages;
    if (!info.exe.empty()) {
        value["exe"] = info.exe;
    }
    if (!info.cwd.empty()) {
        value["cwd"] = info.cwd;
    }
    return value;
}

std::vector<ProcessInfo> scan_processes() {
    std::vector<ProcessInfo> result;
    std::error_code error;
    for (const auto &entry :
         std::filesystem::directory_iterator("/proc", error)) {
        if (error) {
            break;
        }
        const std::string name = entry.path().filename().string();
        if (name.empty() ||
            !std::all_of(name.begin(), name.end(), [](unsigned char c) {
                return std::isdigit(c) != 0;
            })) {
            continue;
        }
        ProcessInfo info;
        if (read_process_info(std::stoi(name), info)) {
            result.push_back(std::move(info));
        }
    }
    std::sort(result.begin(), result.end(),
              [](const ProcessInfo &left, const ProcessInfo &right) {
                  return left.pid < right.pid;
              });
    return result;
}

std::vector<ProcessInfo> scan_recent_processes(std::size_t limit) {
    std::vector<int> pids;
    DIR *dir = ::opendir("/proc");
    if (dir != nullptr) {
        while (const dirent *entry = ::readdir(dir)) {
            const char *name = entry->d_name;
            if (name == nullptr || name[0] == '\0') continue;
            bool digits = true;
            for (const char *p = name; *p != '\0'; ++p) {
                if (*p < '0' || *p > '9') { digits = false; break; }
            }
            if (digits) pids.push_back(std::atoi(name));
        }
        ::closedir(dir);
    }
    std::sort(pids.begin(), pids.end(), [](int a, int b) { return a > b; });
    std::vector<ProcessInfo> result;
    if (limit == 0) return result;
    result.reserve(std::min(limit, pids.size()));
    for (const int pid : pids) {
        if (result.size() >= limit) break;
        ProcessInfo info;
        if (read_process_info(pid, info)) result.push_back(std::move(info));
    }
    return result;
}

nlohmann::json process_tree_json(int root_pid, std::size_t limit) {
    std::map<int, ProcessInfo> by_pid;
    std::map<int, std::vector<int>> children;
    std::vector<ProcessInfo> scanned = scan_processes();
    for (const ProcessInfo &info : scanned) {
        by_pid[info.pid] = info;
        children[info.ppid].push_back(info.pid);
    }
    for (auto &entry : children) {
        std::sort(entry.second.begin(), entry.second.end());
    }
    std::vector<int> roots;
    if (root_pid > 0) {
        if (by_pid.contains(root_pid)) {
            roots.push_back(root_pid);
        }
    } else {
        for (const auto &[pid, info] : by_pid) {
            if (info.ppid <= 0 || !by_pid.contains(info.ppid)) {
                roots.push_back(pid);
            }
        }
    }
    nlohmann::json nodes = nlohmann::json::array();
    std::vector<int> stack;
    for (auto iterator = roots.rbegin(); iterator != roots.rend(); ++iterator) {
        stack.push_back(*iterator);
    }
    while (!stack.empty() && nodes.size() < limit) {
        const int pid = stack.back();
        stack.pop_back();
        const auto found = by_pid.find(pid);
        if (found == by_pid.end()) {
            continue;
        }
        nlohmann::json node = process_info_json(found->second);
        int depth = 0;
        int parent = found->second.ppid;
        while (parent > 0 && by_pid.contains(parent) && depth < 128) {
            ++depth;
            parent = by_pid.at(parent).ppid;
        }
        node["depth"] = depth;
        nodes.push_back(std::move(node));
        const auto child_list = children.find(pid);
        if (child_list != children.end()) {
            for (auto child = child_list->second.rbegin();
                 child != child_list->second.rend(); ++child) {
                stack.push_back(*child);
            }
        }
    }
    nlohmann::json result = nlohmann::json::object();
    result["nodes"] = std::move(nodes);
    result["truncated"] = scanned.size() > limit || !stack.empty();
    result["root_missing"] = root_pid > 0 && !by_pid.contains(root_pid);
    return result;
}

} // namespace libliui::native

namespace {

char *dup_cstr(const std::string &s) {
    char *p = static_cast<char *>(std::malloc(s.size() + 1u));
    if (p != nullptr) {
        std::memcpy(p, s.data(), s.size());
        p[s.size()] = '\0';
    }
    return p;
}

libliui_unix_process_info to_c_proc(const libliui::native::ProcessInfo &in) {
    libliui_unix_process_info out{};
    out.struct_size = sizeof(out);
    out.pid = in.pid;
    out.ppid = in.ppid;
    out.pgrp = in.pgrp;
    out.threads = static_cast<uint64_t>(in.threads);
    out.start_time = static_cast<uint64_t>(in.start_time);
    out.virtual_bytes = static_cast<uint64_t>(in.virtual_bytes);
    out.rss_pages = in.rss_pages;
    out.state = dup_cstr(in.state);
    out.comm = dup_cstr(in.comm);
    out.cmdline = dup_cstr(in.cmdline);
    out.exe = dup_cstr(in.exe);
    out.cwd = dup_cstr(in.cwd);
    return out;
}

libliui_result fill_json_string(const nlohmann::json &value, char **out_json) {
    if (out_json == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    const std::string text = value.dump();
    char *copy = dup_cstr(text);
    if (copy == nullptr) return LIBLIUI_RESULT_OUT_OF_MEMORY;
    *out_json = copy;
    return LIBLIUI_RESULT_OK;
}

} // namespace

extern "C" {

libliui_result libliui_unix_process_read(int32_t pid, libliui_unix_process_info *out_info) {
    if (out_info == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    std::memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = sizeof(*out_info);
    libliui::native::ProcessInfo info{};
    if (!libliui::native::read_process_info(pid, info)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_info = to_c_proc(info);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_unix_process_list(size_t recent_limit,
                                         libliui_unix_process_info **out_items,
                                         size_t *out_count) {
    if (out_items == nullptr || out_count == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    *out_items = nullptr;
    *out_count = 0;
    const auto list = recent_limit > 0 ? libliui::native::scan_recent_processes(recent_limit)
                                       : libliui::native::scan_processes();
    if (list.empty()) return LIBLIUI_RESULT_OK;
    auto *items = static_cast<libliui_unix_process_info *>(
        std::calloc(list.size(), sizeof(libliui_unix_process_info)));
    if (items == nullptr) return LIBLIUI_RESULT_OUT_OF_MEMORY;
    for (size_t i = 0; i < list.size(); ++i) items[i] = to_c_proc(list[i]);
    *out_items = items;
    *out_count = list.size();
    return LIBLIUI_RESULT_OK;
}

void libliui_unix_process_info_destroy(libliui_unix_process_info *info) {
    if (info == nullptr) return;
    std::free(info->state);
    std::free(info->comm);
    std::free(info->cmdline);
    std::free(info->exe);
    std::free(info->cwd);
    std::memset(info, 0, sizeof(*info));
}

void libliui_unix_process_list_destroy(libliui_unix_process_info *items, size_t count) {
    if (items == nullptr) return;
    for (size_t i = 0; i < count; ++i) libliui_unix_process_info_destroy(&items[i]);
    std::free(items);
}

libliui_result libliui_unix_process_info_json(const libliui_unix_process_info *info, char **out_json) {
    if (info == nullptr) return LIBLIUI_RESULT_INVALID_ARGUMENT;
    libliui::native::ProcessInfo p{};
    p.pid = info->pid; p.ppid = info->ppid; p.pgrp = info->pgrp;
    p.threads = info->threads; p.start_time = info->start_time;
    p.virtual_bytes = info->virtual_bytes; p.rss_pages = info->rss_pages;
    p.state = info->state ? info->state : "";
    p.comm = info->comm ? info->comm : "";
    p.cmdline = info->cmdline ? info->cmdline : "";
    p.exe = info->exe ? info->exe : "";
    p.cwd = info->cwd ? info->cwd : "";
    return fill_json_string(libliui::native::process_info_json(p), out_json);
}

libliui_result libliui_unix_process_tree_json(int32_t root_pid, size_t limit, char **out_json) {
    return fill_json_string(libliui::native::process_tree_json(root_pid, limit), out_json);
}

} // extern "C"
