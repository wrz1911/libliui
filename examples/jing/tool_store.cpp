#include "tool_store.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace jing {
namespace {

bool valid_tool_name(std::string_view name) {
    if (name.empty() || name.size() > 64) {
        return false;
    }
    if (name == "shell" || name == "shell_poll" || name == "shell_stop" ||
        name.starts_with("shell_") || name.starts_with("fs_") ||
        name.starts_with("tool_")) {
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
    const std::filesystem::path temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary,
                           std::ios::binary | std::ios::trunc);
        if (!file) {
            return false;
        }
        file.write(text.data(),
                   static_cast<std::streamsize>(text.size()));
        if (!file) {
            return false;
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    return !error;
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
    nlohmann::json manifest = nlohmann::json::object();
    manifest["name"] = tool.name;
    manifest["description"] = tool.description;
    manifest["parameters"] = std::move(parameters);
    manifest["version"] = tool.version;
    manifest["entry"] = "run.sh";
    return write_text(tool.directory / "manifest.json",
                      manifest.dump(2));
}

} // namespace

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
    tools_.clear();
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
        auto tool = read_manifest(entry.path());
        if (tool) {
            tools_.push_back(std::move(*tool));
        }
    }
    std::sort(tools_.begin(), tools_.end(),
              [](const SelfTool &left, const SelfTool &right) {
                  return left.name < right.name;
              });
    return true;
}

std::expected<SelfTool, std::string>
ToolStore::create(std::string name, std::string description,
                  nlohmann::json parameters, std::string script) {
    if (!valid_tool_name(name)) {
        return std::unexpected(
            "工具名必须是 [A-Za-z0-9_]+，且不能占用 shell_/fs_/tool_ 前缀");
    }
    if (description.empty()) {
        return std::unexpected("工具描述不能为空");
    }
    if (!parameters.is_object()) {
        return std::unexpected("工具参数必须是 JSON object schema");
    }
    if (script.empty()) {
        return std::unexpected("工具脚本不能为空");
    }
    const std::filesystem::path directory = root_ / name;
    std::error_code error;
    if (std::filesystem::exists(directory, error)) {
        return std::unexpected("工具已存在: " + name);
    }
    std::filesystem::create_directories(directory, error);
    if (error) {
        return std::unexpected("不能创建工具目录: " + error.message());
    }
    SelfTool tool;
    tool.name = std::move(name);
    tool.description = std::move(description);
    tool.parameters = std::move(parameters);
    tool.version = 1;
    tool.directory = directory;
    if (!write_text(tool.script_path(), script)) {
        return std::unexpected("不能写入工具脚本");
    }
    if (!write_manifest(tool, tool.parameters)) {
        return std::unexpected("不能写入工具 manifest");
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
    if (parameters && !parameters->is_object()) {
        return std::unexpected("工具参数必须是 JSON object schema");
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
    if (script) {
        if (!write_text(tool.script_path(), *script)) {
            return std::unexpected("不能写入新工具脚本");
        }
    }
    ++tool.version;
    if (!write_manifest(tool, tool.parameters)) {
        return std::unexpected("不能写入新工具 manifest");
    }
    reload();
    const auto updated = find(tool.name);
    if (!updated) {
        return std::unexpected("工具更新后无法加载");
    }
    return *updated;
}

} // namespace jing
