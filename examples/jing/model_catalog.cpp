#include "model_catalog.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>

#include <sys/stat.h>
#include <unistd.h>

#include <libliui/net/http.hpp>

namespace jing {
namespace {

constexpr std::string_view kUserAgent = "libliui-jing/0.4 (Linux; Wayland)";

std::int64_t now_epoch_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::uint64_t fnv1a64(std::string_view text, std::uint64_t seed) {
    std::uint64_t h = 14695981039346656037ULL ^ seed;
    for (const unsigned char c : text) {
        h ^= static_cast<std::uint64_t>(c);
        h *= 1099511628211ULL;
    }
    // 末尾再混合一次 avalanche
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    return h;
}

std::string to_hex16(std::uint64_t v) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out(16, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = digits[v & 0xF];
        v >>= 4;
    }
    return out;
}

std::uint64_t positive_uint_field(const nlohmann::json &obj, const char *key) {
    if (!obj.is_object() || !obj.contains(key) ||
        !obj[key].is_number_integer()) {
        return 0;
    }
    const auto value = obj[key].get<std::int64_t>();
    if (value <= 0 || value > 1000000000LL) {
        return 0;
    }
    return static_cast<std::uint64_t>(value);
}

std::string string_field(const nlohmann::json &obj, const char *key) {
    if (obj.is_object() && obj.contains(key) && obj[key].is_string()) {
        return obj[key].get<std::string>();
    }
    return {};
}

nlohmann::json entry_to_json(const ModelCatalogEntry &e) {
    return nlohmann::json{
        {"id", e.id},
        {"display_name", e.display_name},
        {"provider", e.provider},
        {"context_window", e.context_window},
        {"max_output_tokens", e.max_output_tokens},
        {"supports_image", e.supports_image},
        {"effort_levels", e.effort_levels},
        {"default_effort", e.default_effort},
        {"system_prompt_update", e.system_prompt_update},
        {"tool_update", e.tool_update},
    };
}

bool entry_from_json(const nlohmann::json &j, ModelCatalogEntry &out) {
    if (!j.is_object()) {
        return false;
    }
    ModelCatalogEntry e;
    e.id = string_field(j, "id");
    if (!is_valid_model_id(e.id)) {
        return false;
    }
    e.display_name = string_field(j, "display_name");
    if (e.display_name.empty()) {
        e.display_name = e.id;
    }
    e.provider = string_field(j, "provider");
    if (e.provider.empty()) {
        e.provider = "deepseek";
    }
    e.context_window = positive_uint_field(j, "context_window");
    e.max_output_tokens = positive_uint_field(j, "max_output_tokens");
    e.supports_image = j.value("supports_image", false);
    if (j.contains("effort_levels") && j["effort_levels"].is_array()) {
        for (const auto &lvl : j["effort_levels"]) {
            if (lvl.is_string()) {
                e.effort_levels.push_back(lvl.get<std::string>());
            }
        }
    }
    e.default_effort = string_field(j, "default_effort");
    e.system_prompt_update = string_field(j, "system_prompt_update");
    e.tool_update = string_field(j, "tool_update");
    out = std::move(e);
    return true;
}

bool local_supports_latest_reminder(std::string_view model) {
    return model == "deepseek-flash" ||
           model.rfind("deepseek-flash-", 0) == 0;
}

} // namespace

std::string models_endpoint_from_chat_url(std::string_view chat_endpoint) {
    if (chat_endpoint.empty()) {
        return "https://api.deepseek.com/models";
    }
    std::string url(chat_endpoint);
    static constexpr std::string_view kSuffix = "/chat/completions";
    const std::size_t pos = url.rfind(kSuffix);
    if (pos != std::string::npos) {
        return url.substr(0, pos) + "/models";
    }
    while (!url.empty() && url.back() == '/') {
        url.pop_back();
    }
    if (url.size() >= 7 && url.compare(url.size() - 7, 7, "/models") == 0) {
        return url;
    }
    return url + "/models";
}

std::string credential_cache_key(std::string_view api_key,
                                 std::string_view account_token) {
    std::string material;
    if (!account_token.empty()) {
        material = "acct:";
        material.append(account_token);
    } else if (!api_key.empty()) {
        material = "key:";
        material.append(api_key);
    } else {
        return "anon";
    }
    return "ck_" + to_hex16(fnv1a64(material, 0x9e3779b97f4a7c15ULL));
}

bool is_valid_model_id(std::string_view model) {
    if (model.empty() || model.size() > 128) {
        return false;
    }
    for (const unsigned char c : model) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' ||
            c == '/' || c == ':') {
            continue;
        }
        return false;
    }
    return true;
}

ModelCatalog::ModelCatalog() = default;

ModelCatalog::ModelCatalog(Options options) : options_(std::move(options)) {
}

std::vector<ModelCatalogEntry> ModelCatalog::builtin_deepseek_models() {
    ModelCatalogEntry flash;
    flash.id = "deepseek-flash";
    flash.display_name = "DeepSeek Flash";
    flash.context_window = 1048576;
    flash.max_output_tokens = 393216;
    flash.supports_image = true;
    flash.effort_levels = {"low", "high", "max"};
    flash.default_effort = "high";
    flash.system_prompt_update = "in-history";
    flash.tool_update = "addition-only";

    ModelCatalogEntry pro;
    pro.id = "deepseek-v4-pro";
    pro.display_name = "DeepSeek V4 Pro";
    pro.context_window = 1048576;
    pro.max_output_tokens = 393216;
    pro.supports_image = false;
    pro.effort_levels = {"low", "high", "max"};
    pro.default_effort = "high";
    pro.system_prompt_update = "leading-only";
    pro.tool_update = "leading-only";
    return {flash, pro};
}

std::vector<ModelCatalogEntry> ModelCatalog::builtin_kimi_models() {
    ModelCatalogEntry k;
    k.id = "kimi-k3.1-pro";
    k.display_name = "Kimi K3.1 Pro";
    k.provider = "kimi";
    k.context_window = 1048576;
    k.supports_image = false;
    k.effort_levels = {"low", "high", "max"};
    k.default_effort = "high";
    return {k};
}

bool ModelCatalog::parse_models_json(const nlohmann::json &root,
                                     std::vector<ModelCatalogEntry> &out) {
    out.clear();
    if (!root.is_object() || !root.contains("data") ||
        !root["data"].is_array()) {
        return false;
    }
    for (const auto &item : root["data"]) {
        if (!item.is_object()) {
            continue;
        }
        ModelCatalogEntry e;
        e.id = string_field(item, "id");
        if (!is_valid_model_id(e.id)) {
            continue;
        }
        if (std::any_of(out.begin(), out.end(),
                        [&](const ModelCatalogEntry &existing) {
                            return existing.id == e.id;
                        })) {
            continue;
        }
        e.display_name = string_field(item, "name");
        if (e.display_name.empty()) {
            e.display_name = e.id;
        }
        e.provider = "deepseek";
        e.context_window = positive_uint_field(item, "context_window");
        e.max_output_tokens = positive_uint_field(item, "max_output_tokens");
        if (item.contains("input_modalities") &&
            item["input_modalities"].is_array()) {
            for (const auto &mod : item["input_modalities"]) {
                if (mod.is_string() && mod.get<std::string>() == "image") {
                    e.supports_image = true;
                    break;
                }
            }
        }
        if (item.contains("effort") && item["effort"].is_object()) {
            const auto &eff = item["effort"];
            if (eff.contains("supported_levels") &&
                eff["supported_levels"].is_array()) {
                for (const auto &lvl : eff["supported_levels"]) {
                    if (lvl.is_string()) {
                        e.effort_levels.push_back(lvl.get<std::string>());
                    }
                }
            }
            e.default_effort = string_field(eff, "default_level");
        }
        if (item.contains("api_capabilities") &&
            item["api_capabilities"].is_object()) {
            const auto &caps = item["api_capabilities"];
            if (caps.contains("anthropic_messages") &&
                caps["anthropic_messages"].is_object()) {
                const auto &am = caps["anthropic_messages"];
                e.system_prompt_update =
                    string_field(am, "system_prompt_update");
                e.tool_update = string_field(am, "tool_update");
            }
        }
        out.push_back(std::move(e));
    }
    return true;
}

std::vector<ModelCatalogEntry>
ModelCatalog::deepseek_models_for(std::string_view cred_key) const {
    std::lock_guard lock(mutex_);
    const auto it = cache_.find(cred_key);
    if (it != cache_.end() && it->second.valid &&
        !it->second.models.empty()) {
        return it->second.models;
    }
    return builtin_deepseek_models();
}

std::vector<ModelCatalogEntry>
ModelCatalog::menu_models_for(std::string_view cred_key) const {
    auto out = deepseek_models_for(cred_key);
    for (const auto &k : builtin_kimi_models()) {
        if (std::none_of(out.begin(), out.end(),
                         [&](const ModelCatalogEntry &e) {
                             return e.id == k.id;
                         })) {
            out.push_back(k);
        }
    }
    return out;
}

bool ModelCatalog::needs_refresh(std::string_view cred_key) const {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(mutex_);
    const auto it = cache_.find(cred_key);
    if (it == cache_.end() || !it->second.valid) {
        if (it != cache_.end() && it->second.attempted &&
            now - it->second.last_attempt_steady <
                options_.failure_cooldown) {
            return false;
        }
        return true;
    }
    if (now - it->second.fetched_steady < options_.max_age) {
        return false;
    }
    if (it->second.attempted &&
        now - it->second.last_attempt_steady <
            options_.failure_cooldown) {
        return false;
    }
    return true;
}

bool ModelCatalog::refresh(std::string_view cred_key,
                           std::string_view chat_endpoint,
                           std::string_view api_key,
                           std::string_view account_token,
                           std::string_view client_version,
                           std::function<bool()> cancelled) {
    {
        std::lock_guard lock(mutex_);
        auto &entry = cache_[std::string(cred_key)];
        entry.attempted = true;
        entry.last_attempt_steady = std::chrono::steady_clock::now();
    }

    if (cancelled && cancelled()) {
        return false;
    }
    const std::string url = options_.models_endpoint_override.empty()
                                ? models_endpoint_from_chat_url(chat_endpoint)
                                : options_.models_endpoint_override;
    libliui::net::Request req;
    req.method = "GET";
    req.url = url;
    req.timeout_ms = options_.timeout_ms;
    req.follow_redirects = false;
    req.cancelled = std::move(cancelled);
    req.headers = "Accept: application/json\r\nUser-Agent: ";
    req.headers.append(kUserAgent);
    req.headers += "\r\n";
    if (!account_token.empty()) {
        req.headers += "x-dsh-auth-token: ";
        req.headers.append(account_token);
        req.headers += "\r\nx-client-platform: desktop-linux\r\nx-client-version: ";
        req.headers.append(client_version);
        req.headers += "\r\nx-client-bundle-id: \r\nx-client-locale: zh_CN\r\n";
    } else if (!api_key.empty()) {
        req.headers += "Authorization: Bearer ";
        req.headers.append(api_key);
        req.headers += "\r\n";
    }

    auto resp = libliui::net::perform(req);
    if (cancelled && cancelled()) {
        return false;
    }
    if (!resp.has_value() || resp->status_code < 200 ||
        resp->status_code >= 300) {
        return false;
    }
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(resp->body);
    } catch (...) {
        return false;
    }
    std::vector<ModelCatalogEntry> models;
    if (!parse_models_json(parsed, models) || models.empty()) {
        return false;
    }

    {
        std::lock_guard lock(mutex_);
        auto &entry = cache_[std::string(cred_key)];
        entry.models = std::move(models);
        entry.fetched_steady = std::chrono::steady_clock::now();
        entry.fetched_epoch_ms = now_epoch_ms();
        entry.valid = true;
        entry.attempted = true;
        entry.last_attempt_steady = entry.fetched_steady;
    }
    save_to_disk();
    return true;
}

std::size_t
ModelCatalog::cached_remote_count(std::string_view cred_key) const {
    std::lock_guard lock(mutex_);
    const auto it = cache_.find(cred_key);
    if (it == cache_.end() || !it->second.valid) {
        return 0;
    }
    return it->second.models.size();
}

ResolvedModelProfile
ModelCatalog::resolve_profile(std::string_view model,
                              std::string_view cred_key) const {
    ResolvedModelProfile p;
    p.model = std::string(model);
    p.provider = model.starts_with("kimi-") ? "kimi" : "deepseek";
    p.supports_latest_reminder =
        p.provider == "deepseek" && local_supports_latest_reminder(model);

    auto fill = [&](const ModelCatalogEntry &e, bool remote) {
        p.provider = e.provider;
        p.context_window = e.context_window;
        p.max_output_tokens = e.max_output_tokens;
        p.supports_image = e.supports_image;
        p.default_effort = e.default_effort;
        p.effort_levels = e.effort_levels;
        p.system_prompt_in_history =
            e.system_prompt_update != "leading-only";
        p.from_remote_catalog = remote;
        return p;
    };

    {
        std::lock_guard lock(mutex_);
        const auto it = cache_.find(cred_key);
        if (it != cache_.end() && it->second.valid) {
            for (const auto &e : it->second.models) {
                if (e.id == model) {
                    return fill(e, true);
                }
            }
        }
    }
    for (const auto &e : builtin_deepseek_models()) {
        if (e.id == model) {
            return fill(e, false);
        }
    }
    for (const auto &e : builtin_kimi_models()) {
        if (e.id == model) {
            return fill(e, false);
        }
    }
    return p;
}

void ModelCatalog::load_from_disk() {
    if (options_.cache_file_path.empty()) {
        return;
    }
    std::ifstream in(options_.cache_file_path);
    if (!in) {
        return;
    }
    nlohmann::json root;
    try {
        in >> root;
    } catch (...) {
        return;
    }
    if (!root.is_object() || root.value("version", 0) != 1 ||
        !root.contains("entries") || !root["entries"].is_object()) {
        return;
    }
    const auto now_steady = std::chrono::steady_clock::now();
    const auto now_ms = now_epoch_ms();
    std::map<std::string, CacheEntry, std::less<>> loaded;
    for (auto it = root["entries"].begin();
         it != root["entries"].end(); ++it) {
        const auto &v = it.value();
        if (!v.is_object() || !v.contains("models") ||
            !v["models"].is_array()) {
            continue;
        }
        CacheEntry entry;
        entry.fetched_epoch_ms =
            v.value("fetched_at_ms", static_cast<std::int64_t>(0));
        std::int64_t age_ms =
            entry.fetched_epoch_ms > 0 ? now_ms - entry.fetched_epoch_ms
                                       : 0;
        if (age_ms < 0) {
            age_ms = 0;
        }
        if (age_ms > 24LL * 3600 * 1000) {
            age_ms = 24LL * 3600 * 1000;
        }
        entry.fetched_steady =
            now_steady - std::chrono::milliseconds(age_ms);
        for (const auto &item : v["models"]) {
            ModelCatalogEntry e;
            if (entry_from_json(item, e)) {
                entry.models.push_back(std::move(e));
            }
        }
        if (!entry.models.empty()) {
            entry.valid = true;
            loaded[it.key()] = std::move(entry);
        }
    }
    if (!loaded.empty()) {
        std::lock_guard lock(mutex_);
        for (auto &kv : loaded) {
            if (cache_.find(kv.first) == cache_.end()) {
                cache_.emplace(std::move(kv));
            }
        }
    }
}

void ModelCatalog::save_to_disk() const {
    if (options_.cache_file_path.empty()) {
        return;
    }
    nlohmann::json entries = nlohmann::json::object();
    {
        std::lock_guard lock(mutex_);
        for (const auto &kv : cache_) {
            if (!kv.second.valid || kv.second.models.empty()) {
                continue;
            }
            nlohmann::json models = nlohmann::json::array();
            for (const auto &e : kv.second.models) {
                models.push_back(entry_to_json(e));
            }
            entries[kv.first] = {
                {"fetched_at_ms", kv.second.fetched_epoch_ms},
                {"models", std::move(models)},
            };
        }
    }
    if (entries.empty()) {
        return;
    }
    try {
        const std::filesystem::path path(options_.cache_file_path);
        if (path.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        const std::filesystem::path tmp =
            path.string() + ".tmp." + std::to_string(::getpid());
        {
            std::ofstream out(tmp, std::ios::trunc);
            if (!out) {
                return;
            }
            const nlohmann::json root{
                {"version", 1}, {"entries", std::move(entries)}};
            out << root.dump();
        }
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            return;
        }
        (void)::chmod(path.c_str(), 0600);
    } catch (...) {
    }
}

} // namespace jing
