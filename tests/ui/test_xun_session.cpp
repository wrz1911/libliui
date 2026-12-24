#include "libliui/ui/xun.hpp"

#include <cstdio>
#include <string>
#include <utility>

int main() {
    auto session = libliui::ui::XunSession::create(
        libliui::ui::ThemeKind::dark);
    if (!session) {
        std::fprintf(stderr, "xun C++ session creation failed\n");
        return 1;
    }
    auto moved = std::move(*session);
    auto catalog = moved.run("{\"tool\":\"xun.catalog\"}");
    auto measure = moved.run(
        "{\"tool\":\"xun.measure\",\"node\":{\"id\":\"m\",\"kind\":\"text\","
        "\"role\":\"title\",\"text\":\"Hello\",\"layout\":{\"width\":{"
        "\"mode\":\"fixed\",\"value\":100},\"height\":{\"mode\":\"hug\"}}},"
        "\"viewport\":{\"width\":300,\"height\":200}}");
    auto malformed = moved.run("{");
    const bool ok = catalog && catalog->find("\"ok\":true") != std::string::npos &&
                    measure && measure->find("\"ok\":true") != std::string::npos &&
                    measure->find("\"line_count\":1") != std::string::npos &&
                    measure->find("\"box\"") != std::string::npos &&
                    malformed &&
                    malformed->find("\"ok\":false") != std::string::npos;
    if (!ok) {
        if (catalog) std::fprintf(stderr, "catalog=%s\n", catalog->c_str());
        if (measure) std::fprintf(stderr, "measure=%s\n", measure->c_str());
        if (malformed) std::fprintf(stderr, "malformed=%s\n", malformed->c_str());
        std::fprintf(stderr, "xun C++ session test failed\n");
        return 1;
    }
    std::printf("xun C++ session tests passed\n");
    return 0;
}
