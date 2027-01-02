#include <libliui/core/base64.hpp>

#include <cstdio>
#include <string_view>

namespace {

int failures = 0;

void check(std::string_view input, std::string_view expected) {
    const std::string actual = libliui::base64::encode(input);
    if (actual != expected) {
        std::fprintf(stderr, "base64 mismatch for %zu bytes: got '%s' expected '%s'\n",
                     input.size(), actual.c_str(), std::string(expected).c_str());
        ++failures;
    }
}

void check_decode(std::string_view input, std::string_view expected) {
    const auto actual = libliui::base64::decode(input);
    if (!actual || *actual != expected) {
        std::fprintf(stderr,
                     "base64 decode mismatch for '%s': got %s expected %zu bytes\n",
                     std::string(input).c_str(),
                     actual ? "value" : "nullopt", expected.size());
        ++failures;
    }
}

void check_url(std::string_view input, std::string_view expected) {
    const std::string actual = libliui::base64::base64url_encode(input);
    if (actual != expected) {
        std::fprintf(stderr, "base64url mismatch for %zu bytes: got '%s' expected '%s'\n",
                     input.size(), actual.c_str(), std::string(expected).c_str());
        ++failures;
    }
}

} // namespace

int main() {
    check("", "");
    check("f", "Zg==");
    check("fo", "Zm8=");
    check("foo", "Zm9v");
    check("foob", "Zm9vYg==");
    check("fooba", "Zm9vYmE=");
    check("foobar", "Zm9vYmFy");
    check("\xff", "/w==");
    check("\xff\xff", "//8=");
    check("\xff\xff\xff", "////");
    check_decode("", "");
    check_decode("Zg==", "f");
    check_decode("Zm8=", "fo");
    check_decode("Zm9v", "foo");
    check_decode("Zm9vYg==", "foob");
    check_decode("/w==", "\xff");
    check_decode("//8=", "\xff\xff");
    check_decode("////", "\xff\xff\xff");
    check_url("", "");
    check_url("f", "Zg");
    check_url("fo", "Zm8");
    check_url("foo", "Zm9v");
    check_url("\xff", "_w");
    check_url("\xff\xff", "__8");
    if (libliui::base64::decode("Zg=") ||
        libliui::base64::decode("Zg==Zg==") ||
        libliui::base64::decode("Z===")) {
        std::fprintf(stderr, "base64 decode accepted malformed input\n");
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}
