#include "tool_store.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace jing {
namespace {

bool valid_tool_name(std::string_view name) {
    if (name.empty() || name.size() > 64) {
        return false;
    }
    static constexpr std::string_view kReservedPrefixes[] = {
        "shell_",   "fs_",         "tool_",      "process_", "desktop_",
        "session_", "artifact_",   "web_",       "goal_",    "todo_",
        "memory_",  "job_",        "backup_",    "journal_", "document_",
        "kimi_",    "operation_",  "recovery_"};
    for (const std::string_view prefix : kReservedPrefixes) {
        if (name.starts_with(prefix)) {
            return false;
        }
    }
    if (name == "shell" || name == "schedule_timer" ||
        name == "cancel_timer" || name == "list_timers" ||
        name == "update_timer" || name == "create_goal" ||
        name == "update_goal" || name == "get_goal" ||
        name == "ask_user_question") {
        return false;
    }
    for (const char character : name) {
        if (!std::isalnum(static_cast<unsigned char>(character)) &&
            character != '_') {
            return false;
        }
    }
    return true;
}

bool valid_schema_type_name(std::string_view type_name) {
    return type_name == "object" || type_name == "array" ||
           type_name == "string" || type_name == "number" ||
           type_name == "integer" || type_name == "boolean" ||
           type_name == "null";
}

bool validate_schema_node(const nlohmann::json &node, int depth,
                          std::string *error) {
    const auto fail = [&](const std::string &message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };
    if (depth > 32) {
        return fail("schema 嵌套深度超过 32 层");
    }
    if (!node.is_object()) {
        return fail("schema 节点必须是 JSON object");
    }
    if (node.contains("type")) {
        const auto &type = node["type"];
        if (type.is_string()) {
            if (!valid_schema_type_name(type.get<std::string>())) {
                return fail("未知的 type 类型: " + type.get<std::string>());
            }
        } else if (type.is_array() && !type.empty()) {
            for (const auto &item : type) {
                if (!item.is_string() ||
                    !valid_schema_type_name(item.get<std::string>())) {
                    return fail("type 数组元素必须是合法类型字符串");
                }
            }
        } else {
            return fail("type 必须是非空类型字符串或类型字符串非空数组");
        }
    }
    if (node.contains("properties")) {
        const auto &props = node["properties"];
        if (!props.is_object()) {
            return fail("properties 必须是 JSON object");
        }
        for (auto it = props.begin(); it != props.end(); ++it) {
            std::string sub_error;
            if (!validate_schema_node(it.value(), depth + 1, &sub_error)) {
                return fail("properties." + it.key() + ": " + sub_error);
            }
        }
    }
    if (node.contains("required")) {
        const auto &required = node["required"];
        if (!required.is_array()) {
            return fail("required 必须是字符串数组");
        }
        for (const auto &entry : required) {
            if (!entry.is_string() || entry.get<std::string>().empty()) {
                return fail("required 元素必须是非空字符串");
            }
            const std::string key = entry.get<std::string>();
            if (!node.contains("properties") ||
                !node["properties"].is_object() ||
                !node["properties"].contains(key)) {
                return fail("required 指向不存在的属性: " + key);
            }
        }
    }
    if (node.contains("items")) {
        std::string sub_error;
        if (!validate_schema_node(node["items"], depth + 1, &sub_error)) {
            return fail("items: " + sub_error);
        }
    }
    if (node.contains("additionalProperties")) {
        const auto &ap = node["additionalProperties"];
        if (!ap.is_boolean()) {
            std::string sub_error;
            if (!validate_schema_node(ap, depth + 1, &sub_error)) {
                return fail("additionalProperties 必须是布尔值或合法 schema: " +
                            sub_error);
            }
        }
    }
    if (node.contains("enum")) {
        if (!node["enum"].is_array() || node["enum"].empty()) {
            return fail("enum 必须是非空数组");
        }
    }
    for (const char *keyword : {"anyOf", "oneOf", "allOf"}) {
        if (node.contains(keyword)) {
            const auto &list = node[keyword];
            if (!list.is_array() || list.empty()) {
                return fail(std::string(keyword) + " 必须是非空数组");
            }
            for (std::size_t idx = 0; idx < list.size(); ++idx) {
                std::string sub_error;
                if (!validate_schema_node(list[idx], depth + 1, &sub_error)) {
                    return fail(std::string(keyword) + "[" +
                                std::to_string(idx) + "]: " + sub_error);
                }
            }
        }
    }
    return true;
}

bool argument_matches_type(const nlohmann::json &value,
                           std::string_view type_name) {
    if (type_name == "string") {
        return value.is_string();
    }
    if (type_name == "boolean") {
        return value.is_boolean();
    }
    if (type_name == "integer") {
        return value.is_number_integer() && !value.is_boolean();
    }
    if (type_name == "number") {
        return value.is_number() && !value.is_boolean();
    }
    if (type_name == "object") {
        return value.is_object();
    }
    if (type_name == "array") {
        return value.is_array();
    }
    if (type_name == "null") {
        return value.is_null();
    }
    return true;
}

std::string validate_arguments_value(const nlohmann::json &schema,
                                     const nlohmann::json &value,
                                     int depth,
                                     const std::string &path_label) {
    if (!schema.is_object()) {
        return {};
    }
    // TL-05：超过最大嵌套深度不再放行（旧版 depth>32 直接 return {} 放行）
    if (depth > 32) {
        return path_label + " 参数嵌套层级超过 32 层上限";
    }
    if (schema.contains("type")) {
        const auto &type = schema["type"];
        bool matched = false;
        if (type.is_string()) {
            matched = argument_matches_type(value, type.get<std::string>());
        } else if (type.is_array()) {
            for (const auto &t : type) {
                if (t.is_string() &&
                    argument_matches_type(value, t.get<std::string>())) {
                    matched = true;
                    break;
                }
            }
        }
        if (!matched) {
            return path_label + " 类型不匹配（期望 " + type.dump() + "）";
        }
    }
    if (schema.contains("enum") && schema["enum"].is_array() &&
        !schema["enum"].empty()) {
        bool in_enum = false;
        for (const auto &allowed : schema["enum"]) {
            if (allowed == value) {
                in_enum = true;
                break;
            }
        }
        if (!in_enum) {
            return path_label + " 取值不在 enum 允许范围内";
        }
    }
    if (value.is_object()) {
        // 嵌套对象自身的 required（含无 properties 但有 required 的情况）
        if (schema.contains("required") && schema["required"].is_array()) {
            for (const auto &req : schema["required"]) {
                if (req.is_string()) {
                    const std::string key = req.get<std::string>();
                    if (!value.contains(key)) {
                        return path_label + " 缺少必填参数: " + key;
                    }
                }
            }
        }
        // additionalProperties: false 拒绝未声明多余键
        if (schema.contains("additionalProperties") &&
            schema["additionalProperties"].is_boolean() &&
            !schema["additionalProperties"].get<bool>()) {
            const auto props = schema.contains("properties") &&
                                       schema["properties"].is_object()
                                   ? schema["properties"]
                                   : nlohmann::json::object();
            for (auto it = value.begin(); it != value.end(); ++it) {
                if (!props.contains(it.key())) {
                    return path_label + " 包含未声明的额外参数: " + it.key();
                }
            }
        }
        if (schema.contains("properties") &&
            schema["properties"].is_object()) {
            for (auto it = schema["properties"].begin();
                 it != schema["properties"].end(); ++it) {
                if (!value.contains(it.key())) {
                    continue;
                }
                const std::string sub_error = validate_arguments_value(
                    it.value(), value[it.key()], depth + 1,
                    path_label + "." + it.key());
                if (!sub_error.empty()) {
                    return sub_error;
                }
            }
        }
    }
    // 数组 items 逐元素递归校验
    if (value.is_array() && schema.contains("items") &&
        schema["items"].is_object()) {
        for (std::size_t idx = 0; idx < value.size(); ++idx) {
            const std::string sub_error = validate_arguments_value(
                schema["items"], value[idx], depth + 1,
                path_label + "[" + std::to_string(idx) + "]");
            if (!sub_error.empty()) {
                return sub_error;
            }
        }
    }
    return {};
}

std::string read_text(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    return std::string((std::istreambuf_iterator<char>(file)),
                       std::istreambuf_iterator<char>());
}

bool write_text(const std::filesystem::path &path,
                std::string_view text) {
    static std::atomic<std::uint64_t> counter{0};
    std::filesystem::path temporary;
    int fd = -1;
    for (int attempt = 0; attempt < 8 && fd < 0; ++attempt) {
        temporary = path;
        temporary += ".tmp-" +
                     std::to_string(static_cast<long long>(::getpid())) +
                     "-" + std::to_string(counter.fetch_add(1));
        fd = ::open(temporary.c_str(),
                    O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0 && errno != EEXIST) {
            return false;
        }
    }
    if (fd < 0) {
        return false;
    }
    std::size_t written = 0;
    while (written < text.size()) {
        const ssize_t count =
            ::write(fd, text.data() + written, text.size() - written);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            (void)::close(fd);
            (void)::unlink(temporary.c_str());
            return false;
        }
        if (count == 0) {
            (void)::close(fd);
            (void)::unlink(temporary.c_str());
            return false;
        }
        written += static_cast<std::size_t>(count);
    }
    if (::fsync(fd) != 0) {
        const int error = errno;
        (void)::close(fd);
        (void)::unlink(temporary.c_str());
        errno = error;
        return false;
    }
    if (::close(fd) != 0) {
        const int error = errno;
        (void)::unlink(temporary.c_str());
        errno = error;
        return false;
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        (void)::unlink(temporary.c_str());
        return false;
    }
    const int dir_fd = ::open(path.parent_path().c_str(),
                              O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd >= 0) {
        (void)::fsync(dir_fd);
        (void)::close(dir_fd);
    }
    return true;
}

std::string manifest_text(const SelfTool &tool,
                          const nlohmann::json &parameters) {
    nlohmann::json manifest = nlohmann::json::object();
    manifest["name"] = tool.name;
    manifest["description"] = tool.description;
    manifest["parameters"] = parameters;
    manifest["version"] = tool.version;
    manifest["entry"] = "run.sh";
    return manifest.dump(2);
}

bool stage_text(const std::filesystem::path &path,
                std::string_view text,
                std::filesystem::path &temporary) {
    static std::atomic<std::uint64_t> counter{0};
    temporary = path;
    temporary += ".stage-" +
                 std::to_string(static_cast<long long>(::getpid())) +
                 "-" + std::to_string(counter.fetch_add(1));
    return write_text(temporary, text);
}

std::optional<SelfTool>
read_manifest(const std::filesystem::path &directory) {
    const std::string text = read_text(directory / "manifest.json");
    if (text.empty()) {
        return std::nullopt;
    }
    try {
        const nlohmann::json manifest = nlohmann::json::parse(text);
        if (!manifest.is_object() ||
            !manifest.contains("name") ||
            !manifest["name"].is_string() ||
            !manifest.contains("description") ||
            !manifest["description"].is_string() ||
            !manifest.contains("parameters") ||
            !manifest["parameters"].is_object() ||
            !manifest.contains("version") ||
            !manifest["version"].is_number_integer()) {
            return std::nullopt;
        }
        SelfTool tool;
        tool.name = manifest["name"].get<std::string>();
        if (!valid_tool_name(tool.name) ||
            tool.name != directory.filename().string()) {
            return std::nullopt;
        }
        tool.description =
            manifest["description"].get<std::string>();
        tool.parameters = manifest["parameters"];
        if (!validate_tool_parameters_schema(tool.parameters, nullptr)) {
            return std::nullopt;
        }
        tool.version = manifest["version"].get<int>();
        if (tool.version < 1) {
            return std::nullopt;
        }
        tool.directory = directory;
        if (!std::filesystem::is_regular_file(tool.script_path())) {
            return std::nullopt;
        }
        return tool;
    } catch (...) {
        return std::nullopt;
    }
}

bool write_manifest(const SelfTool &tool,
                    nlohmann::json parameters) {
    return write_text(tool.directory / "manifest.json",
                      manifest_text(tool, parameters));
}

} // namespace

bool validate_tool_parameters_schema(
    const nlohmann::json &parameters_schema, std::string *error) {
    if (!parameters_schema.is_object()) {
        if (error != nullptr) {
            *error = "工具参数根节点必须是 JSON object schema";
        }
        return false;
    }
    if (parameters_schema.contains("type")) {
        const auto &type = parameters_schema["type"];
        if (!type.is_string() || type.get<std::string>() != "object") {
            if (error != nullptr) {
                *error = "工具参数根节点 type 若声明必须为 \"object\"";
            }
            return false;
        }
    }
    return validate_schema_node(parameters_schema, 0, error);
}

std::string validate_tool_arguments(
    const nlohmann::json &parameters_schema,
    const nlohmann::json &arguments) {
    if (!arguments.is_object()) {
        return "入参必须是 JSON object";
    }
    if (parameters_schema.is_object()) {
        if (parameters_schema.contains("required") &&
            parameters_schema["required"].is_array()) {
            for (const auto &entry : parameters_schema["required"]) {
                if (entry.is_string()) {
                    const std::string key = entry.get<std::string>();
                    if (!arguments.contains(key)) {
                        return "缺少必填参数: " + key;
                    }
                }
            }
        }
        return validate_arguments_value(parameters_schema, arguments, 0,
                                        "参数");
    }
    return {};
}

std::expected<ToolStore, std::string>
ToolStore::open(std::string_view root) {
    ToolStore store;
    store.root_ = std::filesystem::absolute(
        std::filesystem::path(std::string(root)));
    std::error_code error;
    std::filesystem::create_directories(store.root_, error);
    if (error) {
        return std::unexpected("不能创建工具目录: " + error.message());
    }
    store.reload();
    return store;
}

std::optional<SelfTool>
ToolStore::find(std::string_view name) const {
    const auto found = std::find_if(
        tools_.begin(), tools_.end(),
        [&](const SelfTool &tool) { return tool.name == name; });
    return found == tools_.end() ? std::nullopt : std::optional<SelfTool>(*found);
}

bool ToolStore::reload() {
    struct EntrySig {
        std::string dir_name;
        std::int64_t mtime_ns = 0;
        std::uintmax_t size = 0;
    };
    std::vector<EntrySig> sigs;
    std::string sig_text;
    std::error_code error;
    for (const auto &entry :
         std::filesystem::directory_iterator(root_, error)) {
        if (error) {
            break;
        }
        if (!entry.is_directory(error) || error) {
            error.clear();
            continue;
        }
        const auto manifest_path = entry.path() / "manifest.json";
        const auto mtime =
            std::filesystem::last_write_time(manifest_path, error);
        if (error) {
            error.clear();
            continue;
        }
        const auto fsize = std::filesystem::file_size(manifest_path, error);
        if (error) {
            error.clear();
            continue;
        }
        EntrySig es;
        es.dir_name = entry.path().filename().string();
        es.mtime_ns = static_cast<std::int64_t>(
            mtime.time_since_epoch().count());
        es.size = fsize;
        sig_text += es.dir_name + ":" + std::to_string(es.mtime_ns) +
                    ":" + std::to_string(static_cast<std::uint64_t>(es.size)) + ";";
        sigs.push_back(std::move(es));
    }
    // 磁盘 manifest 的 mtime/size/列表均未变化时直接短路，绝不每模型步全量重读 JSON 深拷贝
    if (sig_text == manifest_stat_sig_ && !tools_.empty()) {
        return true;
    }

    // 解析当前磁盘上的合法工具
    std::vector<SelfTool> fresh;
    for (const auto &entry :
         std::filesystem::directory_iterator(root_, error)) {
        if (error) {
            break;
        }
        if (!entry.is_directory(error) || error) {
            error.clear();
            continue;
        }
        auto tool = read_manifest(entry.path());
        if (tool) {
            fresh.push_back(std::move(*tool));
        }
    }
    // TL-04 append-only 顺序：保留已有工具在 tools_ 中的原位置（更新只刷新字段不挪位），
    // 新增自建工具一律按 mtime/名称稳定排在末尾追加，绝不按 name 插入中段打断前缀缓存。
    std::vector<bool> used(fresh.size(), false);
    std::vector<SelfTool> ordered;
    for (const auto &old_tool : tools_) {
        for (std::size_t i = 0; i < fresh.size(); ++i) {
            if (!used[i] && fresh[i].name == old_tool.name) {
                ordered.push_back(std::move(fresh[i]));
                used[i] = true;
                break;
            }
        }
    }
    std::vector<std::size_t> new_indices;
    for (std::size_t i = 0; i < fresh.size(); ++i) {
        if (!used[i]) new_indices.push_back(i);
    }
    std::sort(new_indices.begin(), new_indices.end(),
              [&](std::size_t a, std::size_t b_idx) {
                  std::error_code e1, e2;
                  const auto ta = std::filesystem::last_write_time(
                      fresh[a].directory / "manifest.json", e1);
                  const auto tb = std::filesystem::last_write_time(
                      fresh[b_idx].directory / "manifest.json", e2);
                  if (!e1 && !e2 && ta != tb) return ta < tb;
                  return fresh[a].name < fresh[b_idx].name;
              });
    for (const std::size_t idx : new_indices) {
        ordered.push_back(std::move(fresh[idx]));
    }
    tools_ = std::move(ordered);
    manifest_stat_sig_ = std::move(sig_text);
    ++revision_;
    return true;
}

std::expected<SelfTool, std::string>
ToolStore::create(std::string name, std::string description,
                  nlohmann::json parameters, std::string script) {
    if (!valid_tool_name(name)) {
        return std::unexpected(
            "工具名必须是 [A-Za-z0-9_]+（≤64 字符），且不能与内置工具同名或占用内置保留前缀");
    }
    if (description.empty()) {
        return std::unexpected("工具描述不能为空");
    }
    std::string schema_error;
    if (!validate_tool_parameters_schema(parameters, &schema_error)) {
        return std::unexpected("工具参数 schema 不合法: " + schema_error);
    }
    if (script.empty()) {
        return std::unexpected("工具脚本不能为空");
    }
    const std::filesystem::path directory = root_ / name;
    std::error_code error;
    if (std::filesystem::exists(directory, error)) {
        return std::unexpected("工具已存在: " + name);
    }
    std::filesystem::path staging;
    for (int attempt = 0; attempt < 8 && staging.empty(); ++attempt) {
        static std::atomic<std::uint64_t> counter{0};
        const std::filesystem::path candidate =
            root_ / (".tool-" + std::string(name) + "-" +
                     std::to_string(static_cast<long long>(::getpid())) +
                     "-" + std::to_string(counter.fetch_add(1)));
        if (std::filesystem::create_directory(candidate, error) &&
            !error) {
            staging = candidate;
        }
    }
    if (staging.empty()) {
        return std::unexpected("不能创建工具临时目录");
    }
    const auto discard_staging = [&] {
        std::error_code cleanup;
        std::filesystem::remove_all(staging, cleanup);
    };
    SelfTool tool;
    tool.name = std::move(name);
    tool.description = std::move(description);
    tool.parameters = std::move(parameters);
    tool.version = 1;
    tool.directory = staging;
    if (!write_text(tool.script_path(), script)) {
        discard_staging();
        return std::unexpected("不能写入工具脚本");
    }
    if (!write_manifest(tool, tool.parameters)) {
        discard_staging();
        return std::unexpected("不能写入工具 manifest");
    }
    std::filesystem::rename(staging, directory, error);
    if (error) {
        discard_staging();
        return std::unexpected("不能提交工具目录: " + error.message());
    }
    tool.directory = directory;
    const int root_fd = ::open(root_.c_str(),
                               O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (root_fd >= 0) {
        (void)::fsync(root_fd);
        (void)::close(root_fd);
    }
    reload();
    const auto created = find(tool.name);
    if (!created) {
        return std::unexpected("工具写入后无法加载");
    }
    return *created;
}

std::expected<SelfTool, std::string>
ToolStore::update(std::string_view name,
                  std::optional<std::string> description,
                  std::optional<nlohmann::json> parameters,
                  std::optional<std::string> script) {
    const auto current = find(name);
    if (!current) {
        return std::unexpected("工具不存在: " + std::string(name));
    }
    if (!description && !parameters && !script) {
        return std::unexpected("工具更新需要 description/parameters/script 之一");
    }
    if (parameters) {
        std::string schema_error;
        if (!validate_tool_parameters_schema(*parameters, &schema_error)) {
            return std::unexpected("工具参数 schema 不合法: " + schema_error);
        }
    }
    if (script && script->empty()) {
        return std::unexpected("工具脚本不能为空");
    }
    SelfTool tool = *current;
    const std::filesystem::path archive =
        tool.directory / "versions" /
        ("v" + std::to_string(tool.version));
    std::error_code error;
    std::filesystem::create_directories(archive, error);
    if (error) {
        return std::unexpected("不能创建工具版本目录: " + error.message());
    }
    std::filesystem::copy_file(
        tool.script_path(), archive / "run.sh",
        std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
        return std::unexpected("不能归档旧工具脚本: " + error.message());
    }
    std::filesystem::copy_file(
        tool.directory / "manifest.json", archive / "manifest.json",
        std::filesystem::copy_options::overwrite_existing, error);
    if (error) {
        return std::unexpected("不能归档旧工具 manifest: " + error.message());
    }
    if (description) {
        tool.description = std::move(*description);
    }
    if (parameters) {
        tool.parameters = std::move(*parameters);
    }
    ++tool.version;
    std::filesystem::path script_temp;
    std::filesystem::path manifest_temp;
    if (script && !stage_text(tool.script_path(), *script,
                              script_temp)) {
        return std::unexpected("不能写入新工具脚本");
    }
    if (!stage_text(tool.directory / "manifest.json",
                    manifest_text(tool, tool.parameters),
                    manifest_temp)) {
        if (!script_temp.empty()) {
            std::error_code cleanup;
            std::filesystem::remove(script_temp, cleanup);
        }
        return std::unexpected("不能写入新工具 manifest");
    }
    bool script_committed = false;
    if (!script_temp.empty()) {
        error.clear();
        std::filesystem::rename(script_temp, tool.script_path(), error);
        if (error) {
            std::error_code cleanup;
            std::filesystem::remove(script_temp, cleanup);
            std::filesystem::remove(manifest_temp, cleanup);
            return std::unexpected("不能提交新工具脚本: " + error.message());
        }
        script_committed = true;
    }
    error.clear();
    std::filesystem::rename(manifest_temp,
                            tool.directory / "manifest.json", error);
    if (error) {
        std::error_code cleanup;
        if (script_committed) {
            std::error_code restore_error;
            std::filesystem::copy_file(
                archive / "run.sh", tool.script_path(),
                std::filesystem::copy_options::overwrite_existing,
                restore_error);
        }
        std::filesystem::remove(manifest_temp, cleanup);
        return std::unexpected("不能提交新工具 manifest: " + error.message());
    }
    const int dir_fd = ::open(tool.directory.c_str(),
                              O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd >= 0) {
        (void)::fsync(dir_fd);
        (void)::close(dir_fd);
    }
    reload();
    const auto updated = find(tool.name);
    if (!updated) {
        return std::unexpected("工具更新后无法加载");
    }
    return *updated;
}

std::expected<SelfTool, std::string>
ToolStore::rollback(std::string_view name, std::uint64_t version) {
    const auto current = find(name);
    if (!current) {
        return std::unexpected("工具不存在: " + std::string(name));
    }
    if (version == 0 || version >=
                            static_cast<std::uint64_t>(current->version)) {
        return std::unexpected("回滚版本必须早于当前版本");
    }
    SelfTool tool = *current;
    const std::filesystem::path archive =
        tool.directory / "versions" /
        ("v" + std::to_string(version));
    std::error_code error;
    if (!std::filesystem::is_directory(archive, error) || error) {
        return std::unexpected("找不到归档版本 v" +
                               std::to_string(version));
    }
    const std::filesystem::path archived_script = archive / "run.sh";
    const std::filesystem::path archived_manifest =
        archive / "manifest.json";
    if (!std::filesystem::is_regular_file(archived_script, error) ||
        error ||
        !std::filesystem::is_regular_file(archived_manifest, error) ||
        error) {
        return std::unexpected("归档版本不完整: v" +
                               std::to_string(version));
    }
    nlohmann::json manifest;
    try {
        manifest = nlohmann::json::parse(read_text(archived_manifest));
    } catch (...) {
        return std::unexpected("归档 manifest 不是合法 JSON");
    }
    if (!manifest.is_object() ||
        !manifest.contains("name") ||
        !manifest["name"].is_string() ||
        manifest["name"].get<std::string>() != tool.name ||
        !manifest.contains("version") ||
        !manifest["version"].is_number_integer() ||
        manifest["version"].get<std::int64_t>() !=
            static_cast<std::int64_t>(version) ||
        !manifest.contains("description") ||
        !manifest["description"].is_string() ||
        !manifest.contains("parameters") ||
        !manifest["parameters"].is_object() ||
        (manifest.contains("entry") &&
         (!manifest["entry"].is_string() ||
          manifest["entry"].get<std::string>() != "run.sh"))) {
        return std::unexpected("归档 manifest 与请求版本不匹配");
    }
    const std::string script = read_text(archived_script);
    if (script.empty()) {
        return std::unexpected("归档工具脚本不能为空");
    }

    const std::filesystem::path current_archive =
        tool.directory / "versions" /
        ("v" + std::to_string(tool.version));
    if (!std::filesystem::exists(current_archive, error) && !error) {
        std::filesystem::create_directories(current_archive, error);
        if (error) {
            return std::unexpected("不能创建当前版本归档: " +
                                   error.message());
        }
        std::filesystem::copy_file(
            tool.script_path(), current_archive / "run.sh",
            std::filesystem::copy_options::overwrite_existing, error);
        if (error) {
            return std::unexpected("不能归档当前工具脚本: " +
                                   error.message());
        }
        std::filesystem::copy_file(
            tool.directory / "manifest.json",
            current_archive / "manifest.json",
            std::filesystem::copy_options::overwrite_existing, error);
        if (error) {
            return std::unexpected("不能归档当前工具 manifest: " +
                                   error.message());
        }
    } else if (error) {
        return std::unexpected("不能检查当前版本归档: " +
                               error.message());
    }

    SelfTool restored = tool;
    restored.description = manifest["description"].get<std::string>();
    restored.parameters = manifest["parameters"];
    restored.version = tool.version + 1;
    std::filesystem::path script_temp;
    std::filesystem::path manifest_temp;
    if (!stage_text(tool.script_path(), script, script_temp)) {
        return std::unexpected("不能写入回滚脚本");
    }
    if (!stage_text(tool.directory / "manifest.json",
                    manifest_text(restored, restored.parameters),
                    manifest_temp)) {
        std::error_code cleanup;
        std::filesystem::remove(script_temp, cleanup);
        return std::unexpected("不能写入回滚 manifest");
    }
    error.clear();
    std::filesystem::rename(script_temp, tool.script_path(), error);
    if (error) {
        std::error_code cleanup;
        std::filesystem::remove(script_temp, cleanup);
        std::filesystem::remove(manifest_temp, cleanup);
        return std::unexpected("不能提交回滚脚本: " +
                               error.message());
    }
    error.clear();
    std::filesystem::rename(
        manifest_temp, tool.directory / "manifest.json", error);
    if (error) {
        std::error_code cleanup;
        std::error_code restore_error;
        std::filesystem::copy_file(
            current_archive / "run.sh", tool.script_path(),
            std::filesystem::copy_options::overwrite_existing,
            restore_error);
        std::filesystem::remove(manifest_temp, cleanup);
        return std::unexpected("不能提交回滚 manifest: " +
                               error.message());
    }
    const int dir_fd = ::open(tool.directory.c_str(),
                              O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir_fd >= 0) {
        (void)::fsync(dir_fd);
        (void)::close(dir_fd);
    }
    reload();
    const auto updated = find(tool.name);
    if (!updated) {
        return std::unexpected("工具回滚后无法加载");
    }
    return *updated;
}

} // namespace jing
