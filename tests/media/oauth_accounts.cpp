#include <cstdio>
#include <string>

#include "libliui/media/oauth_accounts.hpp"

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
    check(accounts.has_value(), "create accounts");
    if (!accounts) {
        return 1;
    }
    const libliui::media::Account identity{"oauth-binding-1", "provider-a",
                                            "Bound account", ""};
    libliui::media::OAuthToken token;
    token.access_token = "access-1";
    token.token_type = "Bearer";
    token.refresh_token = "refresh-1";
    token.scope = "read";
    token.expires_in = 3600;
    token.has_expires_in = true;
    check(libliui::media::bind_oauth_account(*accounts, identity, token)
              .has_value(),
          "bind oauth account");
    auto found = accounts->find(identity.id);
    check(found.has_value(), "find bound account");
    if (found) {
        check(found->provider == identity.provider &&
                  found->label == identity.label &&
                  found->token.starts_with("{\"access_token\":"),
              "bound account token json");
    }
    const auto loaded =
        libliui::media::oauth_token_from_account(*accounts, identity.id);
    check(loaded.has_value() && loaded->access_token == "access-1" &&
              loaded->refresh_token == "refresh-1" &&
              loaded->token_type == "Bearer" &&
              loaded->expires_in == 3600 && loaded->has_expires_in,
          "load oauth token from account");
    check(!libliui::media::oauth_token_from_account(*accounts, "missing")
               .has_value(),
          "missing account rejected");
    const libliui::media::Account bad_identity{"", "provider-a", "Bad", ""};
    check(!libliui::media::bind_oauth_account(*accounts, bad_identity, token)
               .has_value(),
          "invalid binding identity rejected");
    return failures == 0 ? 0 : 1;
}
