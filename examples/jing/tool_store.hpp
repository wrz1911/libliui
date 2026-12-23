#pragma once

#include <expected>
#include <filesystem>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace jing {

struct SelfTool {
    std::string name;
    std::string description;
    nlohmann::json parameters = nlohmann::json::object();
    int version = 1;
    std::filesystem::path directory;

    [[nodiscard]] std::filesystem::path script_path() const {
        return directory / "run.sh";
    }
};

/*
 * On-disk tool packages authored by the Agent:
 *
 *   <root>/<name>/manifest.json
 *   <root>/<name>/run.sh
 *   <root>/<name>/versions/v<old>/...
 *
 * The Manifest is the schema the model sees; run.sh is invoked with bash and
 * receives one argument: the path to a JSON file containing the tool input.
 */
class ToolStore {
public:
    static std::expected<ToolStore, std::string>
    open(std::string_view root);

    ToolStore() = default;
    ToolStore(ToolStore &&) noexcept = default;
    ToolStore &operator=(ToolStore &&) noexcept = default;
    ToolStore(const ToolStore &) = delete;
    ToolStore &operator=(const ToolStore &) = delete;

    [[nodiscard]] const std::vector<SelfTool> &tools() const noexcept {
        return tools_;
    }
    [[nodiscard]] const std::filesystem::path &root() const noexcept {
        return root_;
    }
    [[nodiscard]] std::optional<SelfTool> find(std::string_view name) const;
    bool reload();

    std::expected<SelfTool, std::string>
    create(std::string name, std::string description,
           nlohmann::json parameters, std::string script);

    std::expected<SelfTool, std::string>
    update(std::string_view name,
           std::optional<std::string> description,
           std::optional<nlohmann::json> parameters,
           std::optional<std::string> script);

    // Restores the contents archived as versions/v<version> as a new,
    // monotonically versioned tool. The current version is archived first.
    std::expected<SelfTool, std::string>
    rollback(std::string_view name, std::uint64_t version);

private:
    std::filesystem::path root_;
    std::vector<SelfTool> tools_;
};

} // namespace jing
