#include "app_common.hpp"
#include <libliui/core/base64.hpp>

#include <cstdlib>

namespace jing::app {

std::string env_or(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string();
}

bool is_kimi_model(std::string_view model) {
    return model.starts_with("kimi-");
}

std::string json_string_field(const nlohmann::json &object, const char *key,
                              std::string_view fallback) {
    if (!object.is_object() || !object.contains(key) ||
        !object[key].is_string()) {
        return std::string(fallback);
    }
    return object[key].get<std::string>();
}

std::int64_t json_int_field(const nlohmann::json &object, const char *key,
                            std::int64_t fallback) {
    if (!object.is_object() || !object.contains(key) ||
        !object[key].is_number_integer()) {
        return fallback;
    }
    return object[key].get<std::int64_t>();
}

bool json_bool_field(const nlohmann::json &object, const char *key,
                     bool fallback) {
    if (!object.is_object() || !object.contains(key) ||
        !object[key].is_boolean()) {
        return fallback;
    }
    return object[key].get<bool>();
}

std::string base64_encode_main(std::string_view input) {
    return libliui::base64::encode(input);
}

std::optional<std::string> base64_decode_main(std::string_view input) {
    return libliui::base64::decode(input);
}

} // namespace jing::app
