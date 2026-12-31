#pragma once

#include <filesystem>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>

namespace jing {

class DeepSeekAccount {
public:
    static std::shared_ptr<DeepSeekAccount>
    open(const std::filesystem::path &state_root);

    [[nodiscard]] bool logged_in() const;
    [[nodiscard]] std::string token() const;
    [[nodiscard]] std::string name() const;
    [[nodiscard]] std::string contact() const;
    [[nodiscard]] std::string auth_invalid_reason() const;
    // 仅当当前保存的 token 与被服务端 401 拒绝的 token 一致时才清除登录态，
    // 防止旧请求迟到 401 误删刚登录的新 token；清除时持久化失效原因。
    bool invalidate_rejected_token(std::string_view rejected_token,
                                   std::string_view reason);

    // Blocking browser authorization. Intended to run on a worker thread.
    bool login(std::stop_token stop, std::string &error);
    bool logout(std::string &error);

private:
    explicit DeepSeekAccount(std::filesystem::path state_root);
    bool load();
    bool save() const;
    std::string device_id();

    std::filesystem::path state_root_;
    std::filesystem::path account_file_;
    std::filesystem::path device_file_;
    mutable std::mutex mutex_;
    std::string token_;
    std::string name_;
    std::string contact_;
    std::string auth_invalid_reason_;
    std::string issuer_;
};

// Opens a URL with the desktop's default handler (xdg-open, falling back to
// "gio open"). Blocks until the launcher exits; GUI callers should run it on
// a worker thread.
bool open_external_url(std::string_view url);

} // namespace jing
