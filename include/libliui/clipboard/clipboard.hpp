#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <utility>

#include "libliui/clipboard/clipboard.h"

namespace libliui::clipboard {

struct Error {
    libliui_result code;
    std::string_view message;
};

[[nodiscard]] inline Error make_error(libliui_result code) noexcept {
    return Error{code, std::string_view{libliui_clipboard_result_message(code)}};
}

enum class Kind : std::uint32_t {
    empty = LIBLIUI_CLIPBOARD_KIND_EMPTY,
    text = LIBLIUI_CLIPBOARD_KIND_TEXT,
    png = LIBLIUI_CLIPBOARD_KIND_PNG,
};

struct Access {
    bool allow_read = false;
    bool allow_write = false;
    std::uint32_t timeout_ms = 0;
    std::uint32_t max_text_bytes = 0;
    std::uint32_t max_image_bytes = 0;
    std::uint32_t max_image_pixels = 0;

    [[nodiscard]] libliui_clipboard_access raw() const noexcept {
        libliui_clipboard_access value{};
        value.struct_size = sizeof(value);
        if (allow_read)
            value.flags |= LIBLIUI_CLIPBOARD_ACCESS_READ;
        if (allow_write)
            value.flags |= LIBLIUI_CLIPBOARD_ACCESS_WRITE;
        value.timeout_ms = timeout_ms;
        value.max_text_bytes = max_text_bytes;
        value.max_image_bytes = max_image_bytes;
        value.max_image_pixels = max_image_pixels;
        return value;
    }
};

struct Capabilities {
    std::uint32_t backends = 0;
    bool has_seat = false;
};

class Item {
public:
    Item() = default;
    ~Item() {
        libliui_clipboard_item_destroy(handle_);
    }
    Item(const Item &) = delete;
    Item &operator=(const Item &) = delete;
    Item(Item &&other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}
    Item &operator=(Item &&other) noexcept {
        if (this != &other) {
            libliui_clipboard_item_destroy(handle_);
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    explicit operator bool() const noexcept { return handle_ != nullptr; }

    [[nodiscard]] Kind kind() const noexcept {
        return static_cast<Kind>(libliui_clipboard_item_kind(handle_));
    }
    [[nodiscard]] std::size_t size() const noexcept {
        return libliui_clipboard_item_size(handle_);
    }
    [[nodiscard]] std::span<const std::uint8_t> bytes() const noexcept {
        const auto *data = libliui_clipboard_item_data(handle_);
        return data != nullptr
                   ? std::span<const std::uint8_t>(data, size())
                   : std::span<const std::uint8_t>{};
    }

private:
    friend class Client;
    explicit Item(libliui_clipboard_item *handle) : handle_(handle) {}
    libliui_clipboard_item *handle_ = nullptr;
};

class Client {
public:
    // 探测后端；不创建 selection 内容。
    [[nodiscard]] static std::expected<Capabilities, Error>
    probe(std::uint32_t timeout_ms = 0) {
        libliui_clipboard_capabilities capabilities{};
        capabilities.struct_size = sizeof(capabilities);
        const libliui_result result =
            libliui_clipboard_probe(timeout_ms, &capabilities);
        if (result != LIBLIUI_RESULT_OK)
            return std::unexpected(make_error(result));
        return Capabilities{capabilities.backends, capabilities.has_seat != 0};
    }

    [[nodiscard]] static std::expected<Item, Error> read(const Access &access) {
        auto raw = access.raw();
        libliui_clipboard_item *handle = nullptr;
        const libliui_result result = libliui_clipboard_read(&raw, &handle);
        if (result != LIBLIUI_RESULT_OK)
            return std::unexpected(make_error(result));
        return Item{handle};
    }

    // 写入并在后台独立进程持续持有 selection；调用方可在返回后退出。
    [[nodiscard]] static std::expected<void, Error>
    own(const Access &access, Kind kind, std::span<const std::uint8_t> data) {
        auto raw = access.raw();
        const libliui_result result = libliui_clipboard_own(
            &raw, static_cast<std::uint32_t>(kind),
            data.empty() ? nullptr : data.data(),
            static_cast<std::uint32_t>(data.size()));
        if (result != LIBLIUI_RESULT_OK)
            return std::unexpected(make_error(result));
        return {};
    }

    // 在当前进程阻塞持有 selection（不 fork）。
    [[nodiscard]] static std::expected<void, Error>
    serve(const Access &access, Kind kind, std::span<const std::uint8_t> data) {
        auto raw = access.raw();
        const libliui_result result = libliui_clipboard_serve(
            &raw, static_cast<std::uint32_t>(kind),
            data.empty() ? nullptr : data.data(),
            static_cast<std::uint32_t>(data.size()));
        if (result != LIBLIUI_RESULT_OK)
            return std::unexpected(make_error(result));
        return {};
    }
};

} // namespace libliui::clipboard
