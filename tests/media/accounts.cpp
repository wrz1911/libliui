#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

#include "libliui/media/accounts.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    auto accounts = libliui::media::Accounts::create();
    check(accounts.has_value(), "create");
    if (!accounts) {
        return 1;
    }
    const libliui::media::Account first{"account-1", "provider-a",
                                        "First", "token-1"};
    const libliui::media::Account second{"account-2", "provider-b",
                                         "Second", "token-2"};
    check(accounts->set(first).has_value(), "set first");
    check(accounts->set(second).has_value(), "set second");
    auto count = accounts->count();
    check(count.has_value() && *count == 2, "count");
    auto by_index = accounts->get(0);
    check(by_index.has_value() && by_index->id == "account-1" &&
              by_index->provider == "provider-a" &&
              by_index->label == "First" &&
              by_index->token == "token-1",
          "get by index");
    auto found = accounts->find("account-2");
    check(found.has_value() && found->label == "Second" &&
              found->token == "token-2",
          "find by id");
    const libliui::media::Account replaced{"account-1", "provider-c",
                                           "First replaced", "token-3"};
    check(accounts->set(replaced).has_value(), "replace");
    count = accounts->count();
    check(count.has_value() && *count == 2, "replace keeps count");
    found = accounts->find("account-1");
    check(found.has_value() && found->provider == "provider-c" &&
              found->label == "First replaced" &&
              found->token == "token-3",
          "replace fields");
    check(accounts->remove("account-1").has_value(), "remove");
    check(!accounts->remove("account-1").has_value(), "remove missing");
    check(accounts->find("account-1").error().code ==
              LIBLIUI_RESULT_INVALID_STATE,
          "find missing code");
    count = accounts->count();
    check(count.has_value() && *count == 1, "count after remove");

    const libliui::media::Account invalid{"", "provider-a", "Bad", "token"};
    check(!accounts->set(invalid).has_value(), "empty id rejected");

    libliui_media_accounts_manager *raw = nullptr;
    check(libliui_media_accounts_create(&raw) == LIBLIUI_RESULT_OK &&
              raw != nullptr,
          "C ABI create");
    const std::string id = "raw";
    const std::string provider = "provider";
    const std::string label = "Raw";
    const std::string token = "raw-token";
    libliui_media_accounts_account account{};
    account.struct_size = sizeof(account);
    account.id = id.data();
    account.id_length = static_cast<std::uint32_t>(id.size());
    account.provider = provider.data();
    account.provider_length =
        static_cast<std::uint32_t>(provider.size());
    account.label = label.data();
    account.label_length = static_cast<std::uint32_t>(label.size());
    account.token = token.data();
    account.token_length = static_cast<std::uint32_t>(token.size());
    check(libliui_media_accounts_set(raw, &account) == LIBLIUI_RESULT_OK,
          "C ABI set");
    libliui_media_accounts_account output{};
    output.struct_size = sizeof(output);
    check(libliui_media_accounts_find(raw, id.data(), 3, &output) ==
                  LIBLIUI_RESULT_OK &&
              output.id_length == 3 &&
              std::string_view(output.token, output.token_length) ==
                  "raw-token",
          "C ABI find");
    std::uint32_t raw_count = 0;
    check(libliui_media_accounts_count(raw, &raw_count) ==
                  LIBLIUI_RESULT_OK &&
              raw_count == 1,
          "C ABI count");
    check(libliui_media_accounts_result_message(LIBLIUI_RESULT_OK) !=
              nullptr,
          "result message");
    check(libliui_media_accounts_remove(raw, id.data(), 3) ==
              LIBLIUI_RESULT_OK,
          "C ABI remove");
    libliui_media_accounts_destroy(raw);
    check(libliui_media_accounts_create(nullptr) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "C ABI null create");
    return failures == 0 ? 0 : 1;
}
