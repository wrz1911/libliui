// libliui_clipboard 逻辑与授权语义测试：不连接真实显示服务器，只覆盖参数、
// 授权拒绝、限额与内容校验路径。真实协议集成测试在 tests/clipboard/integration
// （需要支持 ext-data-control-v1 的合成器）。

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "libliui/clipboard/clipboard.hpp"

namespace {

int failures = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            std::fprintf(stderr, "CHECK failed: %s at %s:%d\n", #condition,   \
                         __FILE__, __LINE__);                                  \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

libliui_clipboard_access accessWith(uint32_t flags) {
    libliui_clipboard_access access{};
    access.struct_size = sizeof(access);
    access.flags = flags;
    access.timeout_ms = 40;
    return access;
}

std::vector<uint8_t> fakePng(uint32_t width, uint32_t height) {
    std::vector<uint8_t> png{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    auto be32 = [&png](uint32_t value) {
        png.push_back(uint8_t(value >> 24));
        png.push_back(uint8_t(value >> 16));
        png.push_back(uint8_t(value >> 8));
        png.push_back(uint8_t(value));
    };
    be32(13);
    png.insert(png.end(), {'I', 'H', 'D', 'R'});
    be32(width);
    be32(height);
    png.insert(png.end(), {8, 6, 0, 0, 0});
    be32(0); // 不校验 CRC
    be32(0);
    png.insert(png.end(), {'I', 'E', 'N', 'D'});
    be32(0);
    return png;
}

std::vector<uint8_t> bytesOf(std::string_view view) {
    return std::vector<uint8_t>(view.begin(), view.end());
}

void testProbeValidation() {
    libliui_clipboard_capabilities caps{};
    caps.struct_size = sizeof(caps);
    CHECK(libliui_clipboard_probe(40, nullptr) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    caps.struct_size = 0;
    CHECK(libliui_clipboard_probe(40, &caps) == LIBLIUI_RESULT_INVALID_ARGUMENT);
}

void testAuthorization() {
    libliui_clipboard_item *item = nullptr;
    auto readAccess = accessWith(0);
    CHECK(libliui_clipboard_read(nullptr, &item) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(libliui_clipboard_read(&readAccess, &item) ==
          LIBLIUI_RESULT_PERMISSION_DENIED);
    readAccess = accessWith(LIBLIUI_CLIPBOARD_ACCESS_READ);
    readAccess.struct_size = 0;
    CHECK(libliui_clipboard_read(&readAccess, &item) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    readAccess = accessWith(LIBLIUI_CLIPBOARD_ACCESS_READ | 0x8000u);
    CHECK(libliui_clipboard_read(&readAccess, &item) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    auto writeAccess = accessWith(LIBLIUI_CLIPBOARD_ACCESS_READ);
    const auto text = bytesOf("hello");
    CHECK(libliui_clipboard_own(&writeAccess, LIBLIUI_CLIPBOARD_KIND_TEXT,
                                text.data(), uint32_t(text.size())) ==
          LIBLIUI_RESULT_PERMISSION_DENIED);
    CHECK(libliui_clipboard_serve(&writeAccess, LIBLIUI_CLIPBOARD_KIND_TEXT,
                                  text.data(), uint32_t(text.size())) ==
          LIBLIUI_RESULT_PERMISSION_DENIED);
    CHECK(libliui_clipboard_own(nullptr, LIBLIUI_CLIPBOARD_KIND_TEXT,
                                text.data(), uint32_t(text.size())) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
}

void testContentValidation() {
    const auto access = accessWith(LIBLIUI_CLIPBOARD_ACCESS_WRITE);

    // 空文本拒绝
    CHECK(libliui_clipboard_own(&access, LIBLIUI_CLIPBOARD_KIND_TEXT, nullptr,
                                0) == LIBLIUI_RESULT_INVALID_ARGUMENT);
    // 非法 UTF-8 拒绝
    const std::vector<uint8_t> badUtf8{0xC0, 0x80};
    CHECK(libliui_clipboard_own(&access, LIBLIUI_CLIPBOARD_KIND_TEXT,
                                badUtf8.data(), uint32_t(badUtf8.size())) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    const std::vector<uint8_t> overlong{0xE0, 0x80, 0x80};
    CHECK(libliui_clipboard_own(&access, LIBLIUI_CLIPBOARD_KIND_TEXT,
                                overlong.data(), uint32_t(overlong.size())) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    const std::vector<uint8_t> surrogate{0xED, 0xA0, 0x80};
    CHECK(libliui_clipboard_own(&access, LIBLIUI_CLIPBOARD_KIND_TEXT,
                                surrogate.data(),
                                uint32_t(surrogate.size())) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    // 合法 UTF-8 但超过自定义文本上限
    auto limited = access;
    limited.max_text_bytes = 4;
    const auto longText = bytesOf("你好世界");
    CHECK(libliui_clipboard_own(&limited, LIBLIUI_CLIPBOARD_KIND_TEXT,
                                longText.data(), uint32_t(longText.size())) ==
          LIBLIUI_RESULT_LIMIT_EXCEEDED);
    // 空/错误 kind
    const auto text = bytesOf("ok");
    CHECK(libliui_clipboard_own(&access, LIBLIUI_CLIPBOARD_KIND_EMPTY,
                                text.data(), uint32_t(text.size())) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
    CHECK(libliui_clipboard_own(&access, 99, text.data(),
                                uint32_t(text.size())) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);
}

void testPngValidation() {
    const auto access = accessWith(LIBLIUI_CLIPBOARD_ACCESS_WRITE);
    const auto good = fakePng(2, 2);
    auto limited = access;
    limited.max_image_bytes = uint32_t(good.size() - 1);
    CHECK(libliui_clipboard_own(&limited, LIBLIUI_CLIPBOARD_KIND_PNG,
                                good.data(), uint32_t(good.size())) ==
          LIBLIUI_RESULT_LIMIT_EXCEEDED);

    auto bad = good;
    bad[0] = 0;
    CHECK(libliui_clipboard_own(&access, LIBLIUI_CLIPBOARD_KIND_PNG,
                                bad.data(), uint32_t(bad.size())) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    const auto truncated = good.size() - 4;
    CHECK(libliui_clipboard_own(&access, LIBLIUI_CLIPBOARD_KIND_PNG,
                                good.data(), uint32_t(truncated)) ==
          LIBLIUI_RESULT_INVALID_ARGUMENT);

    auto pixels = access;
    pixels.max_image_pixels = 3;
    CHECK(libliui_clipboard_own(&pixels, LIBLIUI_CLIPBOARD_KIND_PNG,
                                good.data(), uint32_t(good.size())) ==
          LIBLIUI_RESULT_LIMIT_EXCEEDED);
}

void testNoDisplay() {
    // 指向不存在的显示，任何已授权的真实操作都应失败而不是挂起或访问桌面。
    setenv("WAYLAND_DISPLAY", "libliui-test-no-such-display", 1);
    libliui_clipboard_capabilities caps{};
    caps.struct_size = sizeof(caps);
    CHECK(libliui_clipboard_probe(30, &caps) == LIBLIUI_RESULT_PLATFORM);
    const auto access = accessWith(LIBLIUI_CLIPBOARD_ACCESS_READ);
    libliui_clipboard_item *item = nullptr;
    CHECK(libliui_clipboard_read(&access, &item) == LIBLIUI_RESULT_PLATFORM);
    CHECK(item == nullptr);
}

void testCppWrapper() {
    auto access = libliui::clipboard::Access{};
    const auto raw = access.raw();
    CHECK(raw.struct_size == sizeof(raw));
    CHECK(raw.flags == 0);
    access.allow_read = true;
    access.allow_write = true;
    CHECK((access.raw().flags &
           (LIBLIUI_CLIPBOARD_ACCESS_READ |
            LIBLIUI_CLIPBOARD_ACCESS_WRITE)) ==
          (LIBLIUI_CLIPBOARD_ACCESS_READ |
           LIBLIUI_CLIPBOARD_ACCESS_WRITE));

    const auto probe = libliui::clipboard::Client::probe(30);
    CHECK(!probe.has_value());

    auto readAccess = libliui::clipboard::Access{};
    const auto denied = libliui::clipboard::Client::read(readAccess);
    CHECK(!denied.has_value());
    CHECK(denied.error().code == LIBLIUI_RESULT_PERMISSION_DENIED);

    auto writeAccess = libliui::clipboard::Access{};
    const auto text = bytesOf("hello");
    const auto writeDenied = libliui::clipboard::Client::own(
        writeAccess, libliui::clipboard::Kind::text, text);
    CHECK(!writeDenied.has_value());
    CHECK(writeDenied.error().code == LIBLIUI_RESULT_PERMISSION_DENIED);
}

} // namespace

int main() {
    setenv("WAYLAND_DISPLAY", "libliui-test-no-such-display", 1);
    testProbeValidation();
    testAuthorization();
    testContentValidation();
    testPngValidation();
    testNoDisplay();
    testCppWrapper();
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("clipboard logic tests passed");
    return 0;
}
