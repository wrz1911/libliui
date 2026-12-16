#include <cstdlib>
#include <cstdio>
#include <string>

#include "libliui/media/accounts_keyring.hpp"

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
    const char *enabled = std::getenv("LIBLIUI_TEST_KEYRING");
    if (enabled == nullptr || std::string(enabled) != "1") {
        std::printf("SKIP: set LIBLIUI_TEST_KEYRING=1 to exercise OS keyring\n");
        return 0;
    }
    auto accounts = libliui::media::Accounts::create();
    check(accounts.has_value(), "create");
    if (!accounts) {
        return 1;
    }
    const libliui::media::Account first{"keyring-1", "provider-a",
                                        "Keyring first",
                                        "keyring-token-1"};
    const libliui::media::Account second{"keyring-2", "provider-b",
                                         "Keyring second",
                                         "keyring-token-2"};
    check(accounts->set(first).has_value(), "set first");
    check(accounts->set(second).has_value(), "set second");
    auto saved = libliui::media::save_accounts_keyring(*accounts);
    if (!saved) {
        if (saved.error().code == LIBLIUI_RESULT_UNSUPPORTED) {
            std::printf("SKIP: no Secret Service available\n");
            return 0;
        }
        check(false, "save");
        std::fprintf(stderr, "save failed with code %d\n",
                     static_cast<int>(saved.error().code));
        return 1;
    }
    auto loaded = libliui::media::Accounts::create();
    check(loaded.has_value(), "create loaded");
    if (!loaded) {
        return 1;
    }
    auto loaded_count =
        libliui::media::load_accounts_keyring(*loaded);
    check(loaded_count.has_value() && *loaded_count == 2,
          "load count");
    auto found = loaded->find("keyring-2");
    check(found.has_value() && found->provider == "provider-b" &&
              found->label == "Keyring second" &&
              found->token == "keyring-token-2",
          "load fields");
    auto empty = libliui::media::Accounts::create();
    check(empty.has_value() &&
              libliui::media::save_accounts_keyring(*empty).has_value(),
          "cleanup keyring entries");
    return failures == 0 ? 0 : 1;
}
