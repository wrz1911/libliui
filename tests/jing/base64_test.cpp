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
    return failures == 0 ? 0 : 1;
}
