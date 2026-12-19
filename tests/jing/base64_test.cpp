#include "base64.hpp"

#include <cstdio>
#include <string_view>

namespace {

int failures = 0;

void check(std::string_view input, std::string_view expected) {
    const std::string actual = jing::base64_encode_fast(input);
    if (actual != expected) {
        std::fprintf(stderr, "base64 mismatch for %zu bytes: got '%s' expected '%s'\n",
                     input.size(), actual.c_str(), std::string(expected).c_str());
        ++failures;
    }
}

void check_decode(std::string_view input, std::string_view expected) {
    const auto actual = jing::base64_decode_fast(input);
    if (!actual || *actual != expected) {
        std::fprintf(stderr,
                     "base64 decode mismatch for '%s': got %s expected %zu bytes\n",
                     std::string(input).c_str(),
                     actual ? "value" : "nullopt", expected.size());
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
    if (jing::base64_decode_fast("Zg=") ||
        jing::base64_decode_fast("Zg==Zg==") ||
        jing::base64_decode_fast("Z===")) {
        std::fprintf(stderr, "base64 decode accepted malformed input\n");
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}
