#include "backup_agent.hpp"
#include <libliui/core/base64.hpp>

#include "backup.hpp"
#include "backup_helper_protocol.hpp"
#include "git_history.hpp"
#include "recovery.hpp"
#include "retention.hpp"
#include "session_store.hpp"
#include "state_backup.hpp"
#include "storage_capabilities.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <nlohmann/json.hpp>
#include <sqlite3.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace jing {
namespace {

constexpr std::size_t kMaxInspectBytes = 4u * 1024u * 1024u;
constexpr std::size_t kGitMaxReadBytes = 8u * 1024u * 1024u;
constexpr std::size_t kDefaultInspectBytes = 65536;
constexpr std::size_t kFileListLimit = 2000;

std::string dump_json(const nlohmann::json &value) {
    return value.dump(
        -1, ' ', false,
        nlohmann::json::error_handler_t::replace);
}

std::string error_json(std::string_view message) {
    return dump_json(
        nlohmann::json{{"ok", false}, {"error", message}});
}

std::string cancelled_json() {
    return dump_json(nlohmann::json{
        {"ok", false},
        {"cancelled", true},
        {"error", "任务已取消"},
    });
}

void report_job(JobObserver *observer, std::string_view stage,
                int percent) {
    if (observer != nullptr && observer->progress) {
        observer->progress(stage, percent);
    }
}

bool job_cancelled(JobObserver *observer) {
    return observer != nullptr && observer->cancelled &&
           observer->cancelled();
}

std::string trim_copy(std::string_view input) {
    std::size_t begin = 0;
    std::size_t end = input.size();
    while (begin < end &&
           std::isspace(static_cast<unsigned char>(input[begin])) != 0) {
        ++begin;
    }
    while (end > begin &&
           std::isspace(
               static_cast<unsigned char>(input[end - 1])) != 0) {
        --end;
    }
    return std::string(input.substr(begin, end - begin));
}

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::expected<std::filesystem::path, std::string>
make_drill_directory(std::string_view prefix) {
    std::error_code error;
    const auto base =
        std::filesystem::temp_directory_path(error);
    if (error) {
        return std::unexpected("不能定位临时目录");
    }
    const std::string pattern =
        (base / (std::string(prefix) + "XXXXXX")).string();
    std::vector<char> buffer(pattern.begin(), pattern.end());
    buffer.push_back('\0');
    const char *created = ::mkdtemp(buffer.data());
    if (created == nullptr) {
        return std::unexpected(
            "不能创建恢复演练临时目录: " +
            std::string(std::strerror(errno)));
    }
    return std::filesystem::path(created);
}

std::size_t count_regular_files(
    const std::filesystem::path &root) {
    std::error_code error;
    std::size_t count = 0;
    if (!std::filesystem::is_directory(root, error) || error) {
        return 0;
    }
    for (std::filesystem::recursive_directory_iterator iterator(
             root,
             std::filesystem::directory_options::skip_permission_denied,
             error),
         end;
         !error && iterator != end; iterator.increment(error)) {
        if (iterator->is_regular_file(error) && !error) {
            ++count;
        }
    }
    return count;
}

struct DrillDirectory {
    std::filesystem::path path;
    ~DrillDirectory() {
        if (!path.empty()) {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    }
};

bool quick_check_sqlite(const std::filesystem::path &path,
                        std::string &detail) {
    sqlite3 *db = nullptr;
    const int opened = ::sqlite3_open_v2(
        path.c_str(), &db,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    if (opened != SQLITE_OK || db == nullptr) {
        detail = db != nullptr ? ::sqlite3_errmsg(db)
                               : "open failed";
        if (db != nullptr) {
            ::sqlite3_close(db);
        }
        return false;
    }
    ::sqlite3_busy_timeout(db, 5000);
    sqlite3_stmt *statement = nullptr;
    const int prepared = ::sqlite3_prepare_v2(
        db, "PRAGMA quick_check;", -1, &statement, nullptr);
    if (prepared != SQLITE_OK || statement == nullptr) {
        detail = ::sqlite3_errmsg(db);
        (void)::sqlite3_finalize(statement);
        ::sqlite3_close(db);
        return false;
    }
    const int stepped = ::sqlite3_step(statement);
    if (stepped == SQLITE_ROW) {
        const char *text = reinterpret_cast<const char *>(
            ::sqlite3_column_text(statement, 0));
        detail = text == nullptr ? "" : text;
    } else {
        detail = ::sqlite3_errmsg(db);
    }
    (void)::sqlite3_finalize(statement);
    ::sqlite3_close(db);
    return detail == "ok";
}

bool safe_relative_path(std::string_view path) {
    if (path.empty() || path.front() == '/' ||
        path.find('\0') != std::string_view::npos) {
        return false;
    }
    for (const auto &component : std::filesystem::path(path)) {
        if (component == "..") {
            return false;
        }
    }
    return true;
}

std::string base64_encode(std::string_view input) {
    return libliui::base64::encode(input);
}

bool valid_utf8(std::string_view text) {
    std::size_t index = 0;
    while (index < text.size()) {
        const unsigned char first =
            static_cast<unsigned char>(text[index]);
        if (first < 0x80) {
            ++index;
            continue;
        }
        std::size_t extra = 0;
        if ((first & 0xE0u) == 0xC0u) {
            extra = 1;
        } else if ((first & 0xF0u) == 0xE0u) {
            extra = 2;
        } else if ((first & 0xF8u) == 0xF0u) {
            extra = 3;
        } else {
            return false;
        }
        if (index + extra >= text.size()) {
            return false;
        }
        for (std::size_t offset = 1; offset <= extra; ++offset) {
            if ((static_cast<unsigned char>(
                     text[index + offset]) &
                 0xC0u) != 0x80u) {
                return false;
            }
        }
        index += extra + 1;
    }
    return true;
}

struct ReadFileResult {
    std::string bytes;
    std::uint64_t size = 0;
    bool truncated = false;
};

std::optional<std::filesystem::path>
resolve_inside(const std::filesystem::path &root,
               std::string_view relative) {
    if (!safe_relative_path(relative)) {
        return std::nullopt;
    }
    std::error_code error;
    const auto canonical_root =
        std::filesystem::weakly_canonical(root, error);
    if (error) {
        return std::nullopt;
    }
    const auto candidate = std::filesystem::weakly_canonical(
        canonical_root / std::filesystem::path(relative), error);
    if (error || !path_is_within(canonical_root, candidate)) {
        return std::nullopt;
    }
    return candidate;
}

std::expected<std::string, std::string>
git_run(const BackupInfo &backup,
        const std::vector<std::string> &arguments) {
    std::vector<std::string> command = {
        "git", "--no-pager",
        "-c", "core.fsmonitor=false",
        "-c", "diff.external=",
        "-c", "core.hooksPath=/dev/null",
        "-c", "credential.helper=",
        "-c", "core.pager=cat",
        "--git-dir=" + backup.target};
    command.insert(command.end(), arguments.begin(), arguments.end());
    auto result = run_process(command);
    if (!result) {
        return std::unexpected(result.error());
    }
    if (result->exit_code != 0) {
        return std::unexpected(
            "git 备份检查失败: " + result->output);
    }
    return result->output;
}

std::expected<std::vector<std::string>, std::string>
git_list_files(const BackupInfo &backup, std::size_t limit,
               bool &truncated) {
    truncated = false;
    auto output = git_run(
        backup, {"ls-tree", "-r", "-z", "--name-only",
                 backup.ref});
    if (!output) {
        return std::unexpected(output.error());
    }
    std::vector<std::string> files;
    std::size_t begin = 0;
    while (begin < output->size()) {
        const std::size_t end = output->find('\0', begin);
        if (end == std::string::npos) {
            break;
        }
        if (end > begin) {
            if (files.size() >= limit) {
                truncated = true;
                break;
            }
            files.emplace_back(output->substr(begin, end - begin));
        }
        begin = end + 1;
    }
    return files;
}

std::expected<ReadFileResult, std::string>
git_read_file(const BackupInfo &backup, std::string_view path,
              std::size_t max_bytes) {
    if (!safe_relative_path(path)) {
        return std::unexpected("路径必须是备份内相对路径");
    }
    const std::string spec =
        backup.ref + ":" + std::string(path);
    auto size_output =
        git_run(backup, {"cat-file", "-s", spec});
    if (!size_output) {
        return std::unexpected(size_output.error());
    }
    std::size_t size = 0;
    try {
        size = static_cast<std::size_t>(
            std::stoull(trim_copy(*size_output)));
    } catch (...) {
        return std::unexpected("不能读取 Git 备份文件大小");
    }
    if (size > kGitMaxReadBytes) {
        return std::unexpected("文件过大，无法在工具中读取");
    }
    auto output =
        git_run(backup, {"cat-file", "blob", spec});
    if (!output) {
        return std::unexpected(output.error());
    }
    ReadFileResult result;
    result.size = size;
    result.bytes = std::move(*output);
    if (result.bytes.size() > max_bytes) {
        result.bytes.resize(max_bytes);
        result.truncated = true;
    }
    return result;
}

std::expected<ReadFileResult, std::string>
directory_read_file(const std::filesystem::path &root,
                    std::string_view path, std::size_t max_bytes) {
    const auto resolved = resolve_inside(root, path);
    if (!resolved) {
        return std::unexpected("路径越界或不存在");
    }
    std::error_code error;
    if (!std::filesystem::is_regular_file(*resolved, error) ||
        error) {
        return std::unexpected("备份中的路径不是普通文件");
    }
    const auto size =
        std::filesystem::file_size(*resolved, error);
    if (error) {
        return std::unexpected("不能读取备份文件大小");
    }
    ReadFileResult result;
    result.size = size;
    std::ifstream input(*resolved, std::ios::binary);
    if (!input) {
        return std::unexpected("不能打开备份文件");
    }
    const std::size_t wanted =
        std::min<std::size_t>(size, max_bytes);
    result.bytes.resize(wanted);
    if (wanted > 0) {
        input.read(result.bytes.data(),
                   static_cast<std::streamsize>(wanted));
    }
    result.truncated = size > max_bytes;
    if (!input && !input.eof()) {
        return std::unexpected("读取备份文件失败");
    }
    return result;
}

std::optional<bool> regular_files_equal(
    const std::filesystem::path &left,
    const std::filesystem::path &right) {
    std::error_code error;
    const auto left_size = std::filesystem::file_size(left, error);
    if (error) {
        return std::nullopt;
    }
    const auto right_size = std::filesystem::file_size(right, error);
    if (error || left_size != right_size) {
        return error ? std::nullopt : std::optional<bool>(false);
    }
    std::ifstream left_file(left, std::ios::binary);
    std::ifstream right_file(right, std::ios::binary);
    if (!left_file || !right_file) {
        return std::nullopt;
    }
    std::array<char, 65536> left_buffer{};
    std::array<char, 65536> right_buffer{};
    for (;;) {
        left_file.read(left_buffer.data(),
                       static_cast<std::streamsize>(left_buffer.size()));
        right_file.read(right_buffer.data(),
                        static_cast<std::streamsize>(right_buffer.size()));
        const auto left_count = left_file.gcount();
        const auto right_count = right_file.gcount();
        if (left_count != right_count) {
            return false;
        }
        if (left_count == 0) {
            return true;
        }
        if (std::memcmp(left_buffer.data(), right_buffer.data(),
                        static_cast<std::size_t>(left_count)) != 0) {
            return false;
        }
    }
}

std::expected<std::vector<std::string>, std::string>
directory_list_files(const std::filesystem::path &root,
                     std::size_t limit, bool &truncated) {
    truncated = false;
    std::error_code error;
    const auto canonical =
        std::filesystem::weakly_canonical(root, error);
    if (error || !std::filesystem::is_directory(canonical, error) ||
        error) {
        return std::unexpected("备份目录不存在");
    }
    std::vector<std::string> files;
    std::filesystem::recursive_directory_iterator iterator(
        canonical,
        std::filesystem::directory_options::skip_permission_denied,
        error);
    const std::filesystem::recursive_directory_iterator end;
    for (; !error && iterator != end;
         iterator.increment(error)) {
        if (!iterator->is_regular_file(error) || error) {
            error.clear();
            continue;
        }
        std::error_code relative_error;
        const auto relative =
            std::filesystem::relative(iterator->path(), canonical,
                                      relative_error);
        if (relative_error) {
            continue;
        }
        if (files.size() >= limit) {
            truncated = true;
            break;
        }
        files.push_back(relative.generic_string());
    }
    if (error) {
        return std::unexpected("遍历备份文件失败");
    }
    std::sort(files.begin(), files.end());
    return files;
}

nlohmann::json backup_json(const BackupInfo &backup) {
    std::error_code error;
    const bool target_exists =
        !backup.target.empty() &&
        std::filesystem::exists(backup.target, error) &&
        !error;
    return nlohmann::json{
        {"id", backup.id},
        {"kind", backup.kind},
        {"ref", backup.ref},
        {"ref_value", backup.ref},
        {"stable_ref", "backup:" + std::to_string(backup.id)},
        {"source", backup.source},
        {"target", backup.target},
        {"message", backup.message},
        {"session_id", backup.session_id},
        {"created_at", backup.created_at},
        {"origin", backup.origin},
        {"turn_anchor_seq", backup.turn_anchor_seq},
        {"verified_at", backup.verified_at},
        {"verification", backup.verification},
        {"deleted_at", backup.deleted_at},
        {"deletion_note", backup.deletion_note},
        {"target_exists", target_exists},
    };
}

std::expected<std::string, std::string>
helper_snapshot(const BackupAgentConfig &config,
                std::string_view label) {
    const std::string source = config.backup_source.string();
    if (source.empty()) {
        return std::unexpected("没有可用的备份源");
    }
    if (!is_btrfs_subvolume_root(source)) {
        return std::unexpected("备份源不是 btrfs 子卷");
    }
    if (config.helper_path.empty()) {
        return std::unexpected(
            config.helper_error.empty()
                ? "root 快照 helper 未配置"
                : config.helper_error);
    }
    auto result = run_backup_helper(
        config,
        {"snapshot", source, config.snapshot_root.string(),
         std::string(label)});
    if (!result) {
        return std::unexpected(result.error());
    }
    if (result->exit_code != 0) {
        const std::string output = trim_copy(result->output);
        return std::unexpected(
            output.empty() ? "Polkit 授权取消或快照失败" : output);
    }
    const std::string output = trim_copy(result->output);
    if (output.empty()) {
        return std::unexpected("快照 helper 未返回路径");
    }
    return output;
}

bool git_ref_exists(const BackupInfo &backup) {
    return git_run(backup,
                   {"cat-file", "-e",
                    backup.ref + "^{commit}"})
        .has_value();
}

std::string source_root(const SessionStore &store,
                        const BackupAgentConfig &config,
                        const BackupInfo &backup) {
    if (!config.backup_source.empty()) {
        return config.backup_source.string();
    }
    const auto setting =
        store.app_setting("backup_source");
    if (setting && !setting->empty()) {
        return *setting;
    }
    return backup.source;
}

} // namespace

namespace {

int helper_service_connect(uid_t uid) {
    const std::string name = backup_helper_socket_name(uid);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return -1;
    }
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    address.sun_path[0] = '\0';
    if (name.size() + 1 >= sizeof(address.sun_path)) {
        ::close(fd);
        return -1;
    }
    std::memcpy(address.sun_path + 1, name.data(), name.size());
    const socklen_t length = static_cast<socklen_t>(
        offsetof(sockaddr_un, sun_path) + 1 + name.size());
    int connected = 0;
    do {
        connected = ::connect(
            fd, reinterpret_cast<const sockaddr *>(&address), length);
    } while (connected != 0 && errno == EINTR);
    if (connected != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool helper_socket_send(int fd, std::string_view data) {
    while (!data.empty()) {
        const ssize_t sent =
            ::send(fd, data.data(), data.size(), MSG_NOSIGNAL);
        if (sent < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (sent == 0) {
            return false;
        }
        data.remove_prefix(static_cast<std::size_t>(sent));
    }
    return true;
}

std::expected<std::optional<nlohmann::json>, std::string>
helper_service_request(uid_t uid, const nlohmann::json &request) {
    const int fd = helper_service_connect(uid);
    if (fd < 0) {
        return std::optional<nlohmann::json>{};
    }
    std::string line = request.dump(
        -1, ' ', false, nlohmann::json::error_handler_t::replace);
    line.push_back('\n');
    if (!helper_socket_send(fd, line)) {
        ::close(fd);
        return std::unexpected("向备份授权服务发送请求失败");
    }
    std::string data;
    for (;;) {
        pollfd descriptor{fd, POLLIN, 0};
        const int ready = ::poll(&descriptor, 1, 300000);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            ::close(fd);
            return std::unexpected("等待备份授权服务响应失败");
        }
        if (ready == 0) {
            ::close(fd);
            return std::unexpected("等待备份授权服务响应超时");
        }
        char buffer[4096];
        const ssize_t count =
            ::recv(fd, buffer, sizeof(buffer), 0);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            ::close(fd);
            return std::unexpected("读取备份授权服务响应失败");
        }
        if (count == 0) {
            break;
        }
        data.append(buffer, static_cast<std::size_t>(count));
        if (data.size() > 4u * 1024u * 1024u ||
            data.find('\n') != std::string::npos) {
            break;
        }
    }
    ::close(fd);
    const auto newline = data.find('\n');
    if (newline != std::string::npos) {
        data.resize(newline);
    }
    if (data.empty()) {
        return std::unexpected("备份授权服务没有返回内容");
    }
    try {
        nlohmann::json response = nlohmann::json::parse(data);
        if (!response.is_object()) {
            return std::unexpected("备份授权服务返回了无效 JSON");
        }
        return std::optional<nlohmann::json>{std::move(response)};
    } catch (const std::exception &error) {
        return std::unexpected(
            std::string("不能解析备份授权服务响应: ") +
            error.what());
    }
}

std::expected<HelperProcessResult, std::string>
helper_process_result(const nlohmann::json &response) {
    if (!response.is_object()) {
        return std::unexpected("备份授权服务返回了无效响应");
    }
    const int exit_code =
        response.value("exit_code", -1);
    if (exit_code < 0) {
        return std::unexpected(
            response.value("error",
                           std::string("备份授权服务执行失败")));
    }
    HelperProcessResult result;
    result.exit_code = exit_code;
    result.output = response.value("output", std::string{});
    return result;
}

std::expected<HelperProcessResult, std::string>
run_direct_backup_helper(const BackupAgentConfig &config,
                         const std::vector<std::string> &arguments) {
    if (config.helper_path.empty()) {
        return std::unexpected(
            config.helper_error.empty()
                ? "root 快照 helper 未配置"
                : config.helper_error);
    }
    if (config.pkexec_path.empty()) {
        return std::unexpected("未找到 pkexec");
    }
    std::vector<std::string> command{
        config.pkexec_path, config.helper_path};
    command.insert(command.end(), arguments.begin(), arguments.end());
    auto result = run_process(command);
    if (!result) {
        return std::unexpected(result.error());
    }
    return HelperProcessResult{result->exit_code, result->output};
}

std::expected<void, std::string>
start_helper_service(const BackupAgentConfig &config, uid_t uid) {
    if (config.helper_path.empty()) {
        return std::unexpected(
            config.helper_error.empty()
                ? "root 快照 helper 未配置"
                : config.helper_error);
    }
    if (config.pkexec_path.empty()) {
        return std::unexpected("未找到 pkexec");
    }
    std::error_code error;
    const std::string systemd_run = "/usr/bin/systemd-run";
    if (!std::filesystem::is_regular_file(systemd_run, error) ||
        error) {
        return std::unexpected(
            "未找到 systemd-run，不能启动备份授权缓存");
    }
    const std::string ttl =
        std::to_string(kBackupHelperAuthCacheSeconds);
    const std::string uid_text =
        std::to_string(static_cast<unsigned long long>(uid));
    const std::string unit =
        "libliui-jing-backup-" + uid_text + "-" +
        std::to_string(static_cast<long long>(::getpid())) + "-" +
        std::to_string(now_ms());
    auto started = run_process(
        {config.pkexec_path, systemd_run, "--quiet", "--collect",
         "--unit=" + unit,
         "--property=RuntimeMaxSec=" + ttl, "--",
         config.helper_path, "serve", uid_text, ttl});
    if (!started) {
        return std::unexpected(started.error());
    }
    if (started->exit_code != 0) {
        const std::string output = trim_copy(started->output);
        return std::unexpected(
            output.empty()
                ? "备份授权缓存服务启动失败"
                : output);
    }
    for (int attempt = 0; attempt < 200; ++attempt) {
        auto ping = helper_service_request(
            uid, nlohmann::json{{"ping", true}});
        if (ping && ping->has_value() &&
            (*ping)->value("ok", false)) {
            return {};
        }
        std::this_thread::sleep_for(
            std::chrono::milliseconds(50));
    }
    return std::unexpected(
        "备份授权缓存服务未就绪；可能授权已取消");
}

} // namespace

std::expected<HelperProcessResult, std::string>
run_backup_helper(const BackupAgentConfig &config,
                  const std::vector<std::string> &arguments) {
    if (!config.helper_service) {
        return run_direct_backup_helper(config, arguments);
    }
    const uid_t uid = ::getuid();
    const nlohmann::json request{{"args", arguments}};
    static std::mutex start_mutex;
    auto response = helper_service_request(uid, request);
    if (!response) {
        return std::unexpected(response.error());
    }
    if (response->has_value()) {
        return helper_process_result(**response);
    }
    {
        std::lock_guard lock(start_mutex);
        response = helper_service_request(uid, request);
        if (!response) {
            return std::unexpected(response.error());
        }
        if (!response->has_value()) {
            auto started = start_helper_service(config, uid);
            if (!started) {
                return std::unexpected(started.error());
            }
            response = helper_service_request(uid, request);
            if (!response) {
                return std::unexpected(response.error());
            }
        }
    }
    if (!response || !response->has_value()) {
        return std::unexpected(
            "备份授权缓存服务不可用");
    }
    return helper_process_result(**response);
}

std::expected<void, std::string> shutdown_backup_helper() {
    const uid_t uid = ::getuid();
    auto response = helper_service_request(
        uid, nlohmann::json{{"shutdown", true}});
    if (!response) {
        return std::unexpected(response.error());
    }
    if (!response->has_value()) {
        return {};
    }
    if (!(*response)->value("ok", false)) {
        return std::unexpected(
            (*response)->value("error",
                               std::string("备份授权缓存服务关闭失败")));
    }
    return {};
}

std::string prune_state_backups_json(SessionStore &store, bool dry_run,
                                    std::time_t now) {
    nlohmann::json result{
        {"ok", true},
        {"removed", nlohmann::json::array()},
        {"candidates", nlohmann::json::array()},
        {"errors", nlohmann::json::array()},
    };
    const bool enabled =
        store.app_setting("state_retention_enabled")
            .value_or(std::string("1")) != "0";
    if (!enabled) {
        result["disabled"] = true;
        return dump_json(result);
    }
    std::vector<BackupInfo> all;
    std::uint64_t before_id = 0;
    for (;;) {
        bool has_more = false;
        auto page = store.search_backups("", "state", before_id,
                                         1000, has_more);
        if (page.empty()) {
            break;
        }
        const std::uint64_t last_id = page.back().id;
        all.insert(all.end(),
                   std::make_move_iterator(page.begin()),
                   std::make_move_iterator(page.end()));
        if (!has_more) {
            break;
        }
        before_id = last_id;
    }
    std::vector<BackupInfo> live;
    std::vector<StateBackupRetentionEntry> entries;
    for (const auto &backup : all) {
        if (backup.kind != "state" || backup.deleted_at != 0) {
            continue;
        }
        live.push_back(backup);
        entries.push_back({
            backup.id,
            backup.created_at > 0
                ? static_cast<std::time_t>(backup.created_at / 1000)
                : 0,
            backup.origin,
        });
    }
    const std::time_t effective_now =
        now > 0 ? now : std::time(nullptr);
    const auto candidates =
        state_backup_retention_candidates(entries, effective_now);
    const std::unordered_set<std::uint64_t> candidate_ids(
        candidates.begin(), candidates.end());
    std::unordered_set<std::string> protected_targets;
    std::unordered_map<std::uint64_t, BackupInfo> by_id;
    for (const auto &backup : live) {
        by_id[backup.id] = backup;
        if (!candidate_ids.contains(backup.id)) {
            protected_targets.insert(backup.target);
        }
    }
    for (const auto id : candidates) {
        result["candidates"].push_back(id);
        const auto found = by_id.find(id);
        if (found == by_id.end()) {
            result["errors"].push_back(
                nlohmann::json{{"id", id},
                               {"error", "状态备份记录不可用"}});
            continue;
        }
        const BackupInfo &backup = found->second;
        if (backup.target.empty() ||
            protected_targets.contains(backup.target)) {
            result["errors"].push_back(
                nlohmann::json{{"id", id},
                               {"error", "目标仍被保护"}});
            continue;
        }
        const std::filesystem::path target(backup.target);
        if (!target.is_absolute() ||
            !target.filename().string().starts_with("jing-state-")) {
            result["errors"].push_back(
                nlohmann::json{{"id", id},
                               {"error", "目标不是状态备份目录"}});
            continue;
        }
        std::error_code error;
        const auto status =
            std::filesystem::symlink_status(target, error);
        if (error || !std::filesystem::is_directory(status)) {
            result["errors"].push_back(
                nlohmann::json{{"id", id},
                               {"error", "目标不是普通目录"}});
            continue;
        }
        const auto canonical_target =
            std::filesystem::weakly_canonical(target, error);
        if (error) {
            result["errors"].push_back(
                nlohmann::json{{"id", id},
                               {"error", "不能解析状态备份路径"}});
            continue;
        }
        const auto canonical_state =
            std::filesystem::weakly_canonical(store.root(), error);
        if (error ||
            path_is_within(canonical_target, canonical_state) ||
            path_is_within(canonical_state, canonical_target)) {
            result["errors"].push_back(
                nlohmann::json{{"id", id},
                               {"error", "状态备份路径与状态目录重叠"}});
            continue;
        }
        if (!canonical_target.filename().string().starts_with(
                "jing-state-")) {
            result["errors"].push_back(
                nlohmann::json{{"id", id},
                               {"error", "解析后的目标不是状态备份目录"}});
            continue;
        }
        if (dry_run) {
            continue;
        }
        std::uintmax_t removed = 0;
        try {
            removed = std::filesystem::remove_all(
                canonical_target, error);
        } catch (const std::exception &exception) {
            error = std::make_error_code(
                std::errc::io_error);
            result["errors"].push_back(
                nlohmann::json{{"id", id},
                               {"error", exception.what()}});
            continue;
        }
        if (error || removed == 0) {
            result["errors"].push_back(
                nlohmann::json{
                    {"id", id},
                    {"error",
                     error ? error.message()
                           : std::string("没有删除任何文件")}});
            continue;
        }
        if (!store.mark_backup_deleted(
                id, "state retention")) {
            result["errors"].push_back(
                nlohmann::json{{"id", id},
                               {"error", "目录已删但记录标记失败"}});
            continue;
        }
        result["removed"].push_back(
            nlohmann::json{{"id", id},
                           {"target", backup.target}});
    }
    result["ok"] = result["errors"].empty();
    return dump_json(result);
}

std::string backup_status_json(const SessionStore &store,
                               const BackupAgentConfig &config,
                               std::size_t limit) {
    const std::size_t capped =
        std::clamp<std::size_t>(limit, 1, 200);
    nlohmann::json backups = nlohmann::json::array();
    for (const auto &backup : store.recent_backups(capped)) {
        backups.push_back(backup_json(backup));
    }
    nlohmann::json result{
        {"ok", true},
        {"backup_source", config.backup_source.string()},
        {"git_repository", config.git_repository.string()},
        {"snapshot_root", config.snapshot_root.string()},
        {"state_backup_directory",
         config.state_backup_directory.string()},
        {"helper_path", config.helper_path},
        {"helper_ready",
         !config.helper_path.empty() &&
             config.helper_error.empty()},
        {"helper_error", config.helper_error},
        {"pkexec_path", config.pkexec_path},
        {"snapshot_source_is_btrfs",
         !config.backup_source.empty() &&
             is_btrfs_subvolume_root(
                 config.backup_source.string())},
        {"deletion_available", false},
        {"state_restore_mode", "offline"},
        {"backups", std::move(backups)},
    };
    return dump_json(result);
}

std::string backup_search_json(const SessionStore &store,
                               std::string_view query,
                               std::string_view kind,
                               std::uint64_t before_id,
                               std::size_t limit) {
    if (!kind.empty() && kind != "git" && kind != "btrfs" &&
        kind != "state") {
        return error_json("kind 必须是 git、btrfs 或 state");
    }
    const std::size_t capped =
        std::clamp<std::size_t>(limit == 0 ? 50 : limit, 1, 200);
    bool has_more = false;
    const auto backups = store.search_backups(
        query, kind, before_id, capped, has_more);
    nlohmann::json items = nlohmann::json::array();
    for (const auto &backup : backups) {
        items.push_back(backup_json(backup));
    }
    nlohmann::json result{
        {"ok", true},
        {"query", query},
        {"kind", kind},
        {"backups", std::move(items)},
        {"has_more", has_more},
    };
    result["next_before_id"] =
        backups.empty()
            ? nlohmann::json(nullptr)
            : nlohmann::json(backups.back().id);
    return dump_json(result);
}

std::string backup_inspect_json(const SessionStore &store,
                                const BackupAgentConfig &config,
                                std::uint64_t backup_id,
                                std::string_view path,
                                std::size_t max_bytes) {
    const auto backup = store.backup(backup_id);
    if (!backup) {
        return error_json("找不到该备份");
    }
    const std::size_t capped_bytes =
        std::clamp<std::size_t>(
            max_bytes == 0 ? kDefaultInspectBytes : max_bytes,
            1, kMaxInspectBytes);
    try {
        if (backup->kind == "git") {
            if (path.empty()) {
                bool truncated = false;
                auto files =
                    git_list_files(*backup, kFileListLimit,
                                   truncated);
                if (!files) {
                    return error_json(files.error());
                }
                nlohmann::json list = nlohmann::json::array();
                for (const auto &file : *files) {
                    list.push_back(
                        nlohmann::json{{"path", file}});
                }
                return dump_json(
                    nlohmann::json{
                        {"ok", true},
                        {"backup", backup_json(*backup)},
                        {"files", std::move(list)},
                        {"truncated", truncated},
                    });
            }
            auto read =
                git_read_file(*backup, path, capped_bytes);
            if (!read) {
                return error_json(read.error());
            }
            nlohmann::json result{
                {"ok", true},
                {"backup", backup_json(*backup)},
                {"path", path},
                {"size", read->size},
                {"truncated", read->truncated},
            };
            if (valid_utf8(read->bytes)) {
                result["encoding"] = "utf8";
                result["content"] = std::move(read->bytes);
            } else {
                result["encoding"] = "base64";
                result["content_base64"] =
                    base64_encode(read->bytes);
            }
            return dump_json(result);
        }
        const std::filesystem::path root(backup->target);
        if (path.empty()) {
            bool truncated = false;
            auto files = directory_list_files(
                root, kFileListLimit, truncated);
            if (!files) {
                return error_json(files.error());
            }
            nlohmann::json list = nlohmann::json::array();
            std::error_code error;
            for (const auto &file : *files) {
                const auto full = root / std::filesystem::path(file);
                const auto size =
                    std::filesystem::file_size(full, error);
                nlohmann::json entry{{"path", file}};
                if (!error) {
                    entry["size"] = size;
                }
                list.push_back(std::move(entry));
            }
            return dump_json(
                nlohmann::json{
                    {"ok", true},
                    {"backup", backup_json(*backup)},
                    {"files", std::move(list)},
                    {"truncated", truncated},
                });
        }
        auto read =
            directory_read_file(root, path, capped_bytes);
        if (!read) {
            return error_json(read.error());
        }
        nlohmann::json result{
            {"ok", true},
            {"backup", backup_json(*backup)},
            {"path", path},
            {"size", read->size},
            {"truncated", read->truncated},
        };
        if (valid_utf8(read->bytes)) {
            result["encoding"] = "utf8";
            result["content"] = std::move(read->bytes);
        } else {
            result["encoding"] = "base64";
            result["content_base64"] =
                base64_encode(read->bytes);
        }
        return dump_json(result);
    } catch (const std::exception &error) {
        return error_json(error.what());
    } catch (...) {
        return error_json("检查备份发生未知错误");
    }
}

std::string backup_compare_json(const SessionStore &store,
                                const BackupAgentConfig &config,
                                std::uint64_t backup_id_a,
                                std::uint64_t backup_id_b,
                                std::size_t limit) {
    (void)config;
    if (backup_id_a == 0 || backup_id_b == 0) {
        return error_json("backup_id_a 和 backup_id_b 必须是正整数");
    }
    const auto first = store.backup(backup_id_a);
    const auto second = store.backup(backup_id_b);
    if (!first || !second) {
        return error_json("找不到待比较的备份");
    }
    if (first->kind != second->kind) {
        return error_json("只能比较同一类型的备份");
    }
    const std::size_t capped =
        std::clamp<std::size_t>(limit == 0 ? 200 : limit, 1,
                                kFileListLimit);
    std::size_t added = 0;
    std::size_t removed = 0;
    std::size_t modified = 0;
    bool truncated = false;
    nlohmann::json changes = nlohmann::json::array();
    try {
        if (first->kind == "git") {
            if (first->target != second->target) {
                return error_json("两个 Git 备份不在同一个备份库");
            }
            if (first->ref.empty() || second->ref.empty() ||
                first->ref.front() == '-' ||
                second->ref.front() == '-') {
                return error_json("Git 备份引用无效");
            }
            auto output = git_run(
                *first,
                {"diff", "--name-status", "--no-renames",
                 "--no-ext-diff", "--no-textconv",
                 first->ref, second->ref});
            if (!output) {
                return error_json(output.error());
            }
            std::size_t begin = 0;
            while (begin < output->size()) {
                const std::size_t end = output->find('\n', begin);
                const std::size_t line_end =
                    end == std::string::npos ? output->size() : end;
                const std::string_view line(
                    output->data() + begin, line_end - begin);
                begin = end == std::string::npos ? output->size()
                                                 : end + 1;
                if (line.size() < 3) {
                    continue;
                }
                const std::size_t tab = line.find('\t');
                if (tab == std::string_view::npos || tab + 1 >= line.size()) {
                    continue;
                }
                if (changes.size() >= capped) {
                    truncated = true;
                    break;
                }
                const char code = line.front();
                std::string status = "changed";
                if (code == 'A') {
                    status = "added";
                    ++added;
                } else if (code == 'D') {
                    status = "removed";
                    ++removed;
                } else if (code == 'M' || code == 'T') {
                    status = "modified";
                    ++modified;
                }
                changes.push_back(
                    nlohmann::json{{"path",
                                    std::string(line.substr(tab + 1))},
                                   {"status", status}});
            }
        } else {
            const std::filesystem::path root_a(first->target);
            const std::filesystem::path root_b(second->target);
            bool truncated_a = false;
            bool truncated_b = false;
            auto files_a =
                directory_list_files(root_a, kFileListLimit, truncated_a);
            auto files_b =
                directory_list_files(root_b, kFileListLimit, truncated_b);
            if (!files_a) {
                return error_json(files_a.error());
            }
            if (!files_b) {
                return error_json(files_b.error());
            }
            truncated = truncated_a || truncated_b;
            std::size_t index_a = 0;
            std::size_t index_b = 0;
            while (index_a < files_a->size() ||
                   index_b < files_b->size()) {
                if (changes.size() >= capped) {
                    truncated = true;
                    break;
                }
                if (index_b >= files_b->size() ||
                    (index_a < files_a->size() &&
                     (*files_a)[index_a] < (*files_b)[index_b])) {
                    changes.push_back(
                        nlohmann::json{{"path", (*files_a)[index_a]},
                                       {"status", "removed"}});
                    ++removed;
                    ++index_a;
                    continue;
                }
                if (index_a >= files_a->size() ||
                    (*files_b)[index_b] < (*files_a)[index_a]) {
                    changes.push_back(
                        nlohmann::json{{"path", (*files_b)[index_b]},
                                       {"status", "added"}});
                    ++added;
                    ++index_b;
                    continue;
                }
                const auto &path = (*files_a)[index_a];
                bool changed = false;
                const auto equal = regular_files_equal(
                    root_a / std::filesystem::path(path),
                    root_b / std::filesystem::path(path));
                if (!equal || !*equal) {
                    changed = true;
                }
                if (changed) {
                    changes.push_back(
                        nlohmann::json{{"path", path},
                                       {"status", "modified"}});
                    ++modified;
                }
                ++index_a;
                ++index_b;
            }
        }
    } catch (const std::exception &error) {
        return error_json(error.what());
    } catch (...) {
        return error_json("比较备份发生未知错误");
    }
    return dump_json(nlohmann::json{
        {"ok", true},
        {"a", backup_json(*first)},
        {"b", backup_json(*second)},
        {"changes", std::move(changes)},
        {"truncated", truncated},
        {"summary",
         {{"added", added},
          {"removed", removed},
          {"modified", modified},
          {"total", added + removed + modified}}},
    });
}

std::string recovery_preview_json(const SessionStore &store,
                                  const BackupAgentConfig &config,
                                  std::uint64_t backup_id,
                                  std::size_t limit) {
    const auto backup = store.backup(backup_id);
    if (!backup) {
        return error_json("找不到该备份");
    }
    if (backup->kind == "state") {
        return error_json(
            "状态备份只能在停止景后离线恢复；"
            "可用 backup_inspect 查看内容");
    }
    if (backup->kind != "git" && backup->kind != "btrfs") {
        return error_json("不支持的备份类型");
    }
    const std::string source =
        source_root(store, config, *backup);
    if (source.empty()) {
        return error_json("没有可用的恢复目标");
    }
    try {
        std::expected<std::vector<RecoveryFile>, std::string>
            files;
        if (backup->kind == "git") {
            files = git_changed_files(
                backup->target, source, backup->ref);
        } else {
            files = snapshot_changed_files(
                backup->target, source);
        }
        if (!files) {
            return error_json(files.error());
        }
        const std::size_t capped =
            std::clamp<std::size_t>(limit, 1, 1000);
        nlohmann::json list = nlohmann::json::array();
        for (std::size_t index = 0;
             index < files->size() && index < capped; ++index) {
            const auto &file = (*files)[index];
            list.push_back(
                nlohmann::json{{"path", file.path},
                               {"exists_in_workspace",
                                file.exists_in_workspace}});
        }
        return dump_json(
            nlohmann::json{
                {"ok", true},
                {"backup", backup_json(*backup)},
                {"files", std::move(list)},
                {"truncated", files->size() > capped},
                {"total", files->size()},
            });
    } catch (const std::exception &error) {
        return error_json(error.what());
    } catch (...) {
        return error_json("预览恢复发生未知错误");
    }
}

std::string backup_run_json(SessionStore &store,
                            const BackupAgentConfig &config,
                            std::string_view kind,
                            std::string_view call_id,
                            JobObserver *observer) {
    try {
        const std::string session_id = store.current_id();
        report_job(observer, "starting", 5);
        if (job_cancelled(observer)) {
            return cancelled_json();
        }
        if (kind == "git") {
            const std::string source =
                source_root(store, config, BackupInfo{});
            if (source.empty() || config.git_repository.empty()) {
                return error_json("没有设置工作区或 Git 备份目录");
            }
            report_job(observer, "git-backup", 20);
            if (job_cancelled(observer)) {
                return cancelled_json();
            }
            auto result = create_git_backup(
                source, config.git_repository,
                "AI Git backup " + std::to_string(now_ms()));
            if (!result) {
                return error_json(result.error());
            }
            report_job(observer, "recording", 80);
            const auto latest =
                store.latest_backup("git");
            std::optional<std::uint64_t> created_id;
            if (result->changed || !latest ||
                latest->ref != result->commit) {
                created_id = store.add_backup_record(
                        "git", config.git_repository.string(),
                        source, result->commit, "AI Git backup",
                        session_id, store.newest_entry_id(),
                        "agent");
                if (!created_id) {
                    return error_json("无法记录 Git 备份");
                }
            } else if (latest) {
                created_id = latest->id;
            }
            if (created_id && !call_id.empty()) {
                (void)store.link_backup(
                    session_id, call_id, *created_id, "created");
            }
            (void)retain_git_history_json(store, config);
            const auto saved =
                created_id
                    ? store.backup(*created_id)
                    : store.latest_backup("git");
            nlohmann::json result_json{
                {"ok", true},
                {"kind", "git"},
                {"changed", result->changed},
                {"commit", result->commit},
            };
            if (saved) {
                result_json["backup"] = backup_json(*saved);
            }
            return dump_json(result_json);
        }
        if (kind == "state") {
            if (config.state_backup_directory.empty()) {
                return error_json("没有设置状态备份目录");
            }
            report_job(observer, "state-backup", 20);
            if (job_cancelled(observer)) {
                return cancelled_json();
            }
            auto result = create_state_backup(
                store.root(),
                config.state_backup_directory,
                &store);
            if (!result) {
                return error_json(result.error());
            }
            report_job(observer, "recording", 80);
            const std::string ref =
                std::filesystem::path(result->path)
                    .filename()
                    .string();
            const auto created_id = store.add_backup_record(
                "state", result->path, store.root().string(),
                ref, "AI selective state backup", session_id,
                store.newest_entry_id(), "agent");
            if (!created_id) {
                return error_json("无法记录状态备份");
            }
            if (!call_id.empty()) {
                (void)store.link_backup(
                    session_id, call_id, *created_id, "created");
            }
            const auto saved = store.backup(*created_id);
            nlohmann::json result_json{
                {"ok", true},
                {"kind", "state"},
                {"path", result->path},
            };
            if (saved) {
                result_json["backup"] = backup_json(*saved);
            }
            (void)prune_state_backups_json(store);
            return dump_json(result_json);
        }
        if (kind == "btrfs") {
            report_job(observer, "btrfs-snapshot", 20);
            if (job_cancelled(observer)) {
                return cancelled_json();
            }
            auto created =
                helper_snapshot(config, "ai");
            if (!created) {
                return error_json(created.error());
            }
            report_job(observer, "recording", 80);
            const std::string source =
                config.backup_source.string();
            const std::string ref =
                std::filesystem::path(*created)
                    .filename()
                    .string();
            const auto created_id = store.add_backup_record(
                "btrfs", *created, source, ref,
                "AI btrfs snapshot", session_id,
                store.newest_entry_id(), "agent");
            if (!created_id) {
                return error_json("无法记录 btrfs 快照");
            }
            if (!call_id.empty()) {
                (void)store.link_backup(
                    session_id, call_id, *created_id, "created");
            }
            const auto saved = store.backup(*created_id);
            nlohmann::json result_json{
                {"ok", true},
                {"kind", "btrfs"},
                {"path", *created},
            };
            if (saved) {
                result_json["backup"] = backup_json(*saved);
            }
            return dump_json(result_json);
        }
        return error_json(
            "kind 必须是 git、btrfs 或 state");
    } catch (const std::exception &error) {
        return error_json(error.what());
    } catch (...) {
        return error_json("创建备份发生未知错误");
    }
}

std::string recovery_apply_json(
    SessionStore &store, const BackupAgentConfig &config,
    std::uint64_t backup_id, const std::vector<std::string> &paths,
    bool all, std::string_view call_id, JobObserver *observer) {
    const auto backup = store.backup(backup_id);
    if (!backup) {
        return error_json("找不到该备份");
    }
    if (backup->kind == "state") {
        return error_json(
            "状态备份只能在停止景后离线恢复；"
            "可用 backup_inspect 查看内容");
    }
    if (backup->kind != "git" && backup->kind != "btrfs") {
        return error_json("不支持的备份类型");
    }
    if (!all && paths.empty()) {
        return error_json("需要 paths 或 all=true");
    }
    const std::string source =
        source_root(store, config, *backup);
    if (source.empty()) {
        return error_json("没有可用的恢复目标");
    }
    std::error_code error;
    if (!std::filesystem::is_directory(source, error) || error) {
        return error_json("恢复目标目录不存在");
    }
    if (backup->kind == "btrfs") {
        if (!std::filesystem::is_directory(backup->target, error) ||
            error) {
            return error_json("btrfs 快照不存在");
        }
    } else {
        const auto head =
            std::filesystem::path(backup->target) / "HEAD";
        if (!std::filesystem::is_regular_file(head, error) ||
            error || !git_ref_exists(*backup)) {
            return error_json("Git 备份库或目标提交不存在");
        }
    }
    try {
        const std::string session_id = store.current_id();
        report_job(observer, "preparing", 5);
        if (job_cancelled(observer)) {
            return cancelled_json();
        }
        nlohmann::json pre_restore;
        const std::string message =
            "pre-restore " + std::to_string(now_ms());
        report_job(observer, "pre-restore", 20);
        if (job_cancelled(observer)) {
            return cancelled_json();
        }
        if (backup->kind == "git") {
            auto pre = create_git_backup(
                source, backup->target, message);
            if (!pre) {
                return error_json(
                    "恢复前 Git 安全备份失败: " + pre.error());
            }
            if (pre->changed) {
                const auto pre_id = store.add_backup_record(
                    "git", backup->target, source, pre->commit,
                    "pre-restore", session_id,
                    store.newest_entry_id(), "pre_restore");
                if (!pre_id) {
                    return error_json(
                        "无法记录恢复前 Git 安全备份");
                }
                if (!call_id.empty()) {
                    (void)store.link_backup(
                        session_id, call_id, *pre_id,
                        "pre_restore");
                }
            }
            pre_restore = {
                {"kind", "git"},
                {"commit", pre->commit},
                {"changed", pre->changed},
            };
        } else {
            auto pre = helper_snapshot(config, "pre-restore");
            if (!pre) {
                return error_json(
                    "恢复前 btrfs 安全快照失败: " + pre.error());
            }
            const std::string ref =
                std::filesystem::path(*pre)
                    .filename()
                    .string();
            const auto pre_id = store.add_backup_record(
                "btrfs", *pre, source, ref,
                "pre-restore", session_id,
                store.newest_entry_id(), "pre_restore");
            if (!pre_id) {
                return error_json(
                    "无法记录恢复前 btrfs 安全快照");
            }
            if (!call_id.empty()) {
                (void)store.link_backup(
                    session_id, call_id, *pre_id,
                    "pre_restore");
            }
            pre_restore = {
                {"kind", "btrfs"},
                {"path", *pre},
                {"ref", ref},
            };
        }
        report_job(observer, "restore", 50);
        if (job_cancelled(observer)) {
            return cancelled_json();
        }
        std::expected<void, std::string> restored;
        if (backup->kind == "git") {
            restored = restore_git_files(
                backup->target, source, backup->ref, paths, all);
        } else {
            restored = restore_snapshot_files(
                backup->target, source, paths, all);
        }
        if (!restored) {
            return error_json(restored.error());
        }
        report_job(observer, "recording", 90);
        if (!call_id.empty()) {
            (void)store.link_backup(
                session_id, call_id, backup->id, "restored");
        }
        nlohmann::json result{
            {"ok", true},
            {"backup", backup_json(*backup)},
            {"all", all},
            {"paths", paths},
            {"pre_restore", std::move(pre_restore)},
        };
        return dump_json(result);
    } catch (const std::exception &error) {
        return error_json(error.what());
    } catch (...) {
        return error_json("恢复发生未知错误");
    }
}

std::string backup_verify_json(SessionStore &store,
                               const BackupAgentConfig &,
                               std::uint64_t backup_id,
                               JobObserver *observer) {
    const auto backup = store.backup(backup_id);
    if (!backup) {
        return error_json("找不到该备份");
    }
    report_job(observer, "checking", 20);
    if (job_cancelled(observer)) {
        return cancelled_json();
    }
    nlohmann::json checks = nlohmann::json::array();
    bool healthy = true;
    auto add_check = [&](std::string_view name, bool ok,
                         std::string_view detail = {}) {
        checks.push_back(
            nlohmann::json{{"name", name},
                           {"ok", ok},
                           {"detail", detail}});
        if (!ok) {
            healthy = false;
        }
    };
    std::string failure;
    try {
        std::error_code error;
        const bool target_exists =
            !backup->target.empty() &&
            std::filesystem::exists(backup->target, error) &&
            !error;
        add_check("target_exists", target_exists,
                  target_exists ? "" : "target missing");
        if (target_exists) {
            if (backup->kind == "git") {
                auto bare = git_run(
                    *backup,
                    {"rev-parse", "--is-bare-repository"});
                const bool is_bare =
                    bare && trim_copy(*bare) == "true";
                add_check("git_bare_repository", is_bare,
                          bare ? trim_copy(*bare)
                               : bare.error());
                auto commit = git_run(
                    *backup,
                    {"cat-file", "-e",
                     backup->ref + "^{commit}"});
                add_check("commit_exists", commit.has_value(),
                          commit ? "" : commit.error());
                auto fsck = run_process(
                    {"git", "--no-pager",
                     "-c", "core.fsmonitor=false",
                     "-c", "core.hooksPath=/dev/null",
                     "-c", "credential.helper=",
                     "--git-dir=" + backup->target,
                     "fsck", "--no-progress",
                     "--connectivity-only"});
                if (!fsck) {
                    add_check("git_fsck", false, fsck.error());
                } else {
                    const std::string output =
                        trim_copy(fsck->output);
                    add_check(
                        "git_fsck", fsck->exit_code == 0,
                        fsck->exit_code == 0
                            ? ""
                            : (output.empty()
                                   ? "git fsck failed"
                                   : output.substr(
                                         0,
                                         std::min<std::size_t>(
                                             output.size(), 500))));
                }
            } else if (backup->kind == "btrfs") {
                const bool subvolume =
                    is_btrfs_subvolume_root(backup->target);
                add_check("btrfs_subvolume", subvolume,
                          subvolume ? "" : "not a btrfs subvolume");
                std::filesystem::directory_iterator iterator(
                    backup->target, error);
                add_check("readable", !error,
                          error ? error.message() : "");
            } else if (backup->kind == "state") {
                const auto database =
                    std::filesystem::path(backup->target) /
                    "jing.sqlite3";
                const bool database_exists =
                    std::filesystem::is_regular_file(
                        database, error) &&
                    !error;
                add_check("state_database", database_exists,
                          database_exists ? ""
                                          : "jing.sqlite3 missing");
                if (database_exists) {
                    sqlite3 *db = nullptr;
                    const int opened = ::sqlite3_open_v2(
                        database.c_str(), &db,
                        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX,
                        nullptr);
                    if (opened != SQLITE_OK || db == nullptr) {
                        add_check(
                            "sqlite_quick_check", false,
                            db != nullptr
                                ? ::sqlite3_errmsg(db)
                                : "open failed");
                    } else {
                        ::sqlite3_busy_timeout(db, 5000);
                        sqlite3_stmt *statement = nullptr;
                        const int prepared = ::sqlite3_prepare_v2(
                            db, "PRAGMA quick_check;", -1,
                            &statement, nullptr);
                        std::string check_result;
                        bool check_ok = false;
                        if (prepared == SQLITE_OK &&
                            statement != nullptr) {
                            const int stepped =
                                ::sqlite3_step(statement);
                            if (stepped == SQLITE_ROW) {
                                const char *text =
                                    reinterpret_cast<const char *>(
                                        ::sqlite3_column_text(
                                            statement, 0));
                                check_result =
                                    text == nullptr ? "" : text;
                                check_ok =
                                    check_result == "ok";
                            } else {
                                check_result =
                                    ::sqlite3_errmsg(db);
                            }
                            (void)::sqlite3_finalize(statement);
                        } else {
                            check_result =
                                ::sqlite3_errmsg(db);
                        }
                        add_check("sqlite_quick_check", check_ok,
                                  check_ok ? "" : check_result);
                    }
                    if (db != nullptr) {
                        ::sqlite3_close(db);
                    }
                }
            } else {
                add_check("kind_supported", false,
                          "unsupported backup kind");
            }
        }
    } catch (const std::exception &error) {
        healthy = false;
        failure = error.what();
    } catch (...) {
        healthy = false;
        failure = "verification failed";
    }
    if (!failure.empty()) {
        add_check("exception", false, failure);
    }
    const std::string verification =
        healthy ? "ok" : "verification failed";
    const bool marked = store.mark_backup_verified(
        backup->id, healthy, verification);
    const auto updated =
        marked ? store.backup(backup->id) : std::nullopt;
    return dump_json(nlohmann::json{
        {"ok", true},
        {"healthy", healthy},
        {"verification", verification},
        {"checks", std::move(checks)},
        {"backup",
         backup_json(updated ? *updated : *backup)},
    });
}

std::string backup_drill_json(SessionStore &store,
                              const BackupAgentConfig &,
                              std::uint64_t backup_id,
                              JobObserver *observer) {
    const auto backup = store.backup(backup_id);
    if (!backup) {
        return error_json("找不到该备份");
    }
    std::error_code error;
    if (!backup->target.empty() &&
        std::filesystem::exists(backup->target, error) &&
        !error && backup->deleted_at == 0) {
        // Continue into the isolated drill below.
    } else {
        const std::string message =
            backup->deleted_at != 0
                ? "备份已标记删除"
                : "备份目标不存在";
        (void)store.mark_backup_verified(
            backup->id, false, message);
        return error_json(message);
    }
    auto directory =
        make_drill_directory("libliui-jing-drill-");
    if (!directory) {
        return error_json(directory.error());
    }
    DrillDirectory cleanup{*directory};
    try {
        report_job(observer, "extracting", 20);
        if (job_cancelled(observer)) {
            return cancelled_json();
        }
        std::size_t restored_files = 0;
        std::string method;
        if (backup->kind == "git") {
            if (!git_ref_exists(*backup)) {
                (void)store.mark_backup_verified(
                    backup->id, false, "Git 备份库或提交不存在");
                return error_json("Git 备份库或提交不存在");
            }
            const auto archive_path =
                *directory / "archive.tar";
            const auto checkout = *directory / "checkout";
            std::filesystem::create_directories(checkout, error);
            if (error) {
                return error_json("不能创建演练检出目录");
            }
            auto archived = run_process(
                {"git", "--no-pager",
                 "-c", "core.fsmonitor=false",
                 "-c", "core.hooksPath=/dev/null",
                 "-c", "credential.helper=",
                 "--git-dir=" + backup->target,
                 "archive", "--format=tar",
                 "--output=" + archive_path.string(),
                 backup->ref});
            if (!archived) {
                return error_json(archived.error());
            }
            if (archived->exit_code != 0) {
                const std::string detail = trim_copy(archived->output);
                (void)store.mark_backup_verified(
                    backup->id, false, detail);
                return error_json(
                    "Git 备份导出演练失败: " + detail);
            }
            auto extracted = run_process(
                {"tar", "-xf", archive_path.string(),
                 "-C", checkout.string()});
            if (!extracted) {
                return error_json(extracted.error());
            }
            if (extracted->exit_code != 0) {
                const std::string detail =
                    trim_copy(extracted->output);
                (void)store.mark_backup_verified(
                    backup->id, false, detail);
                return error_json(
                    "Git 恢复演练解包失败: " + detail);
            }
            report_job(observer, "verifying", 70);
            if (job_cancelled(observer)) {
                return cancelled_json();
            }
            restored_files = count_regular_files(checkout);
            method = "git-archive";
        } else if (backup->kind == "btrfs" ||
                   backup->kind == "state") {
            auto copied = run_process(
                {"rsync", "-a", backup->target + "/",
                 directory->string() + "/"});
            if (!copied) {
                return error_json(copied.error());
            }
            if (copied->exit_code != 0) {
                const std::string detail = trim_copy(copied->output);
                (void)store.mark_backup_verified(
                    backup->id, false, detail);
                return error_json(detail);
            }
            if (backup->kind == "state") {
                std::string detail;
                if (!quick_check_sqlite(
                        *directory / "jing.sqlite3", detail)) {
                    (void)store.mark_backup_verified(
                        backup->id, false, detail);
                    return error_json(
                        "状态备份恢复演练 quick_check 失败: " +
                        detail);
                }
                method = "rsync-state";
            } else {
                method = "rsync-snapshot";
            }
            report_job(observer, "verifying", 70);
            if (job_cancelled(observer)) {
                return cancelled_json();
            }
            restored_files = count_regular_files(*directory);
        } else {
            return error_json("不支持的备份类型");
        }
        (void)store.mark_backup_verified(
            backup->id, true, "restore drill ok");
        report_job(observer, "recording", 90);
        const auto updated = store.backup(backup->id);
        return dump_json(nlohmann::json{
            {"ok", true},
            {"healthy", true},
            {"method", method},
            {"restored_files", restored_files},
            {"backup",
             backup_json(updated ? *updated : *backup)},
        });
    } catch (const std::exception &exception) {
        (void)store.mark_backup_verified(
            backup->id, false, exception.what());
        return error_json(exception.what());
    } catch (...) {
        (void)store.mark_backup_verified(
            backup->id, false, "restore drill failed");
        return error_json("恢复演练发生未知错误");
    }
}

namespace {

std::string basename_of(std::string_view word) {
    const auto slash = word.find_last_of('/');
    return std::string(
        slash == std::string_view::npos
            ? word
            : word.substr(slash + 1));
}

std::vector<std::string> split_words(std::string_view command) {
    std::vector<std::string> words;
    std::size_t begin = 0;
    while (begin < command.size()) {
        while (begin < command.size() &&
               std::isspace(
                   static_cast<unsigned char>(command[begin])) != 0) {
            ++begin;
        }
        if (begin >= command.size()) {
            break;
        }
        std::size_t end = begin;
        while (end < command.size() &&
               std::isspace(
                   static_cast<unsigned char>(command[end])) == 0) {
            ++end;
        }
        words.emplace_back(command.substr(begin, end - begin));
        begin = end;
    }
    return words;
}

bool is_safe_git_subcommand(std::string_view word) {
    static constexpr std::string_view safe[] = {
        "status", "log", "show", "diff", "rev-parse",
        "ls-files", "grep", "describe", "shortlog", "blame",
    };
    return std::find(std::begin(safe), std::end(safe), word) !=
           std::end(safe);
}

bool shell_command_is_read_only(std::string_view command) {
    if (command.empty() ||
        command.find_first_of("|&;><`\n\r") !=
            std::string_view::npos ||
        command.find("$(") != std::string_view::npos) {
        return false;
    }
    const auto words = split_words(command);
    if (words.empty()) {
        return false;
    }
    const std::string program = basename_of(words[0]);
    static constexpr std::string_view safe[] = {
        "ls", "pwd", "cat", "head", "tail", "wc", "stat",
        "file", "rg", "grep", "fd", "du", "df", "which",
        "uname", "whoami", "id", "ps", "env", "printenv",
        "true", "false", "echo", "printf", "find",
    };
    if (program == "git") {
        std::size_t index = 1;
        while (index < words.size()) {
            if (words[index] == "-C" || words[index] == "-c" ||
                words[index] == "--git-dir" ||
                words[index] == "--work-tree") {
                index += 2;
                continue;
            }
            if (words[index].starts_with("-")) {
                ++index;
                continue;
            }
            return is_safe_git_subcommand(words[index]);
        }
        return false;
    }
    if (std::find(std::begin(safe), std::end(safe), program) ==
        std::end(safe)) {
        return false;
    }
    if (program == "find") {
        for (const auto &word : words) {
            if (word == "-delete" || word == "-exec" ||
                word == "-execdir" || word == "-ok" ||
                word == "-okdir" || word == "-fls" ||
                word == "-fprint" || word == "-fprint0" ||
                word == "-fprintf") {
                return false;
            }
        }
    }
    return true;
}

bool tool_requires_checkpoint(std::string_view tool,
                              std::string_view arguments) {
    if (tool == "fs_write" || tool == "fs_truncate" ||
        tool == "shell_input") {
        return true;
    }
    if (tool == "shell" || tool == "shell_tty") {
        try {
            const auto parsed = nlohmann::json::parse(arguments);
            if (!parsed.is_object() || !parsed.contains("command") ||
                !parsed["command"].is_string()) {
                return true;
            }
            return !shell_command_is_read_only(
                parsed["command"].get<std::string>());
        } catch (...) {
            return true;
        }
    }
    if (tool == "fs_open") {
        try {
            const auto parsed = nlohmann::json::parse(arguments);
            if (!parsed.is_object()) {
                return true;
            }
            const bool write =
                parsed.value("write", false);
            const bool create =
                parsed.value("create", false);
            const bool truncate =
                parsed.value("truncate", false);
            return write || create || truncate;
        } catch (...) {
            return true;
        }
    }
    static constexpr std::string_view read_only[] = {
        "shell_poll", "shell_stop", "shell_signal",
        "fs_read", "fs_stat", "fs_list", "fs_watch",
        "fs_watch_poll", "fs_watch_close", "fs_close", "fs_sync",
        "process_list", "process_inspect", "process_tree",
        "tool_list", "tool_inspect",
        "session_search", "session_read", "artifact_read",
        "operation_search", "journal_query", "web_search",
        "memory_search", "operation_context",
        "backup_status", "backup_inspect", "recovery_preview",
        "backup_search", "backup_verify", "backup_run",
        "backup_drill", "recovery_apply", "job_poll", "job_cancel",
    };
    return std::find(std::begin(read_only), std::end(read_only),
                     tool) == std::end(read_only);
}

std::optional<std::uint64_t> find_backup_record(
    SessionStore &store, std::string_view kind,
    std::string_view target, std::string_view ref) {
    for (const auto &backup : store.recent_backups(256)) {
        if (backup.kind == kind && backup.target == target &&
            backup.ref == ref) {
            return backup.id;
        }
    }
    return std::nullopt;
}

} // namespace

bool is_mutating_tool_for_checkpoint(std::string_view tool,
                                     std::string_view arguments) {
    return tool_requires_checkpoint(tool, arguments);
}

std::string operation_checkpoint_json(
    SessionStore &store, const BackupAgentConfig &config,
    std::string_view tool, std::string_view arguments,
    std::string_view call_id) {
    if (call_id.empty() ||
        !tool_requires_checkpoint(tool, arguments)) {
        return dump_json(nlohmann::json{
            {"ok", true}, {"checkpointed", false},
            {"reason", "not_mutating"}});
    }
    const std::string source =
        source_root(store, config, BackupInfo{});
    if (source.empty() || config.git_repository.empty()) {
        return dump_json(nlohmann::json{
            {"ok", true}, {"checkpointed", false},
            {"reason", "git backup not configured"}});
    }
    try {
        auto created = create_git_backup(
            source, config.git_repository,
            "checkpoint " + std::string(tool));
        if (!created) {
            return dump_json(nlohmann::json{
                {"ok", false}, {"checkpointed", false},
                {"error", created.error()}});
        }
        std::optional<std::uint64_t> backup_id =
            find_backup_record(
                store, "git", config.git_repository.string(),
                created->commit);
        if (!backup_id) {
            backup_id = store.add_backup_record(
                "git", config.git_repository.string(), source,
                created->commit, "checkpoint " + std::string(tool),
                store.current_id(), store.newest_entry_id(),
                "checkpoint");
        }
        if (!backup_id) {
            return dump_json(nlohmann::json{
                {"ok", false}, {"checkpointed", false},
                {"error", "无法记录 checkpoint"}});
        }
        (void)store.link_backup(
            store.current_id(), call_id, *backup_id,
            "checkpoint");
        nlohmann::json result{
            {"ok", true},
            {"checkpointed", true},
            {"changed", created->changed},
            {"backup_id", *backup_id},
            {"commit", created->commit},
        };
        if (const auto backup = store.backup(*backup_id)) {
            result["backup"] = backup_json(*backup);
        }
        return dump_json(result);
    } catch (const std::exception &error) {
        return dump_json(nlohmann::json{
            {"ok", false}, {"checkpointed", false},
            {"error", error.what()}});
    } catch (...) {
        return dump_json(nlohmann::json{
            {"ok", false}, {"checkpointed", false},
            {"error", "checkpoint failed"}});
    }
}

namespace {

std::vector<std::filesystem::path> protected_roots(
    const BackupAgentConfig &config) {
    std::vector<std::filesystem::path> roots;
    if (!config.git_repository.empty()) {
        roots.push_back(config.git_repository);
        if (!config.git_repository.filename().empty()) {
            roots.push_back(
                config.git_repository.parent_path() /
                (config.git_repository.filename().string() +
                 ".archives"));
        }
    }
    if (!config.snapshot_root.empty()) {
        roots.push_back(config.snapshot_root);
    }
    if (!config.state_backup_directory.empty()) {
        roots.push_back(config.state_backup_directory);
    }
    return roots;
}

void add_protected_token(std::vector<std::string> &tokens,
                         const std::filesystem::path &path) {
    if (path.empty()) {
        return;
    }
    const std::string text = path.lexically_normal().string();
    if (text.empty() || text == ".") {
        return;
    }
    if (std::find(tokens.begin(), tokens.end(), text) ==
        tokens.end()) {
        tokens.push_back(text);
    }
}

std::vector<std::string> protected_command_tokens(
    const BackupAgentConfig &config) {
    std::vector<std::string> tokens;
    const std::filesystem::path home =
        std::getenv("HOME") != nullptr
            ? std::filesystem::path(std::getenv("HOME"))
            : std::filesystem::path{};
    for (const auto &root : protected_roots(config)) {
        add_protected_token(tokens, root);
        std::error_code error;
        const auto canonical =
            std::filesystem::weakly_canonical(root, error);
        if (!error) {
            add_protected_token(tokens, canonical);
        }
        if (!config.backup_source.empty()) {
            const auto relative =
                root.lexically_normal().lexically_relative(
                    config.backup_source.lexically_normal());
            if (!relative.empty() && relative != ".") {
                add_protected_token(tokens, relative);
            }
        }
        if (!home.empty()) {
            const auto relative =
                root.lexically_normal().lexically_relative(
                    home.lexically_normal());
            if (!relative.empty() && relative != "." &&
                relative.begin()->string() != "..") {
                const std::string tail = relative.string();
                for (const char *prefix :
                     {"~/", "$HOME/", "${HOME}/"}) {
                    const std::string text =
                        std::string(prefix) + tail;
                    if (std::find(tokens.begin(), tokens.end(),
                                  text) == tokens.end()) {
                        tokens.push_back(text);
                    }
                }
            }
        }
    }
    return tokens;
}

std::string lower_ascii(std::string_view text) {
    std::string result(text);
    for (char &character : result) {
        character = static_cast<char>(
            std::tolower(static_cast<unsigned char>(character)));
    }
    return result;
}

} // namespace

std::string backup_guard_write_path(
    const BackupAgentConfig &config, std::string_view path) {
    if (path.empty()) {
        return {};
    }
    std::error_code error;
    std::filesystem::path candidate(path);
    if (candidate.is_relative()) {
        candidate = std::filesystem::absolute(candidate, error);
        if (error) {
            return "不能解析受保护路径";
        }
    }
    candidate = std::filesystem::weakly_canonical(candidate, error);
    if (error) {
        return "不能解析受保护路径";
    }
    for (const auto &root : protected_roots(config)) {
        if (path_is_within(root, candidate)) {
            return "该路径属于备份/快照受保护范围，拒绝修改";
        }
    }
    return {};
}

std::string backup_guard_shell_command(
    const BackupAgentConfig &config, std::string_view command) {
    if (command.empty()) {
        return {};
    }
    const std::string lowered = lower_ascii(command);
    if (lowered.find("btrfs") != std::string::npos &&
        lowered.find("subvolume") != std::string::npos &&
        lowered.find("delete") != std::string::npos) {
        return "禁止通过 shell 删除 btrfs 快照";
    }
    if (!config.helper_path.empty()) {
        const std::string helper_name =
            std::filesystem::path(config.helper_path)
                .filename()
                .string();
        const bool mentions_helper =
            command.find(config.helper_path) !=
                std::string_view::npos ||
            (!helper_name.empty() &&
             command.find(helper_name) !=
                 std::string_view::npos);
        if (mentions_helper &&
            (lowered.find("delete") != std::string::npos ||
             lowered.find("prune") != std::string::npos)) {
            return "禁止通过 shell 调用备份 helper 删除快照";
        }
    }
    for (const std::string &text :
         protected_command_tokens(config)) {
        if (command.find(text) != std::string_view::npos) {
            return "该命令涉及备份/快照受保护路径；"
                   "请使用 backup_* 工具检查，删除只能由用户在设置中确认";
        }
    }
    return {};
}

} // namespace jing
