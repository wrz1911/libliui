// libliui 公共后台剪贴板模块：通过 ext-data-control-v1 在无窗口、无 Vulkan
// 依赖的进程里读取 selection、写入并在后台持续持有 selection。
//
// 授权由调用方显式传入（libliui_clipboard_access.flags），模块本身不开启任何
// 默认访问、不落盘、不记录内容。协议缺失明确返回 UNSUPPORTED。

#include "libliui/clipboard/clipboard.h"

#include <wayland-client.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <memory>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "ext-data-control-v1-client.h"

struct libliui_clipboard_item {
    uint32_t kind = 0;
    std::vector<uint8_t> bytes;
};

namespace {

using Clock = std::chrono::steady_clock;
using TimePoint = Clock::time_point;

constexpr std::array<std::string_view, 5> kTextMimeTypes{
    "text/plain;charset=utf-8",
    "text/plain",
    "UTF8_STRING",
    "STRING",
    "TEXT",
};

TimePoint makeDeadline(uint32_t timeoutMs) {
    return Clock::now() +
           std::chrono::milliseconds(std::max<uint32_t>(1u, timeoutMs));
}

int remainingMs(TimePoint deadline) {
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline -
                                                              Clock::now())
            .count();
    if (remaining <= 0)
        return 0;
    if (remaining > std::numeric_limits<int>::max())
        return std::numeric_limits<int>::max();
    return int(remaining);
}

bool flushDisplay(wl_display *display, TimePoint deadline) {
    for (;;) {
        const int result = wl_display_flush(display);
        if (result >= 0)
            return true;
        if (errno == EINTR)
            continue;
        if (errno != EAGAIN)
            return false;
        const int timeout = remainingMs(deadline);
        if (timeout <= 0)
            return false;
        pollfd descriptor{wl_display_get_fd(display), POLLOUT, 0};
        int polled = 0;
        do {
            polled = poll(&descriptor, 1, timeout);
        } while (polled < 0 && errno == EINTR);
        if (polled <= 0 ||
            (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)))
            return false;
    }
}

bool dispatchOnce(wl_display *display, TimePoint deadline) {
    for (int attempt = 0;; ++attempt) {
        if (wl_display_prepare_read(display) == 0)
            break;
        if (wl_display_dispatch_pending(display) < 0)
            return false;
        if (attempt >= 3 || remainingMs(deadline) <= 0)
            return false;
    }
    if (!flushDisplay(display, deadline)) {
        wl_display_cancel_read(display);
        return false;
    }
    const int timeout = remainingMs(deadline);
    if (timeout <= 0) {
        wl_display_cancel_read(display);
        return false;
    }
    pollfd descriptor{wl_display_get_fd(display), POLLIN, 0};
    int polled = 0;
    do {
        polled = poll(&descriptor, 1, timeout);
    } while (polled < 0 && errno == EINTR);
    if (polled <= 0 || !(descriptor.revents & POLLIN)) {
        wl_display_cancel_read(display);
        return false;
    }
    if (wl_display_read_events(display) < 0)
        return false;
    return wl_display_dispatch_pending(display) >= 0;
}

struct RoundtripState {
    bool done = false;
};

void roundtripDone(void *data, wl_callback *callback, uint32_t) {
    static_cast<RoundtripState *>(data)->done = true;
    wl_callback_destroy(callback);
}

bool roundtrip(wl_display *display, TimePoint deadline) {
    static const wl_callback_listener listener{roundtripDone};
    wl_callback *callback = wl_display_sync(display);
    if (!callback)
        return false;
    RoundtripState state;
    wl_callback_add_listener(callback, &listener, &state);
    while (!state.done) {
        if (!dispatchOnce(display, deadline))
            return false;
    }
    return true;
}

struct Discovery {
    bool seatFound = false;
    uint32_t seatName = 0;
    uint32_t seatVersion = 0;
    bool extFound = false;
    uint32_t extName = 0;
    uint32_t extVersion = 0;
};

void registryGlobal(void *data, wl_registry *, uint32_t name,
                    const char *interface, uint32_t version) {
    if (!interface)
        return;
    auto &discovery = *static_cast<Discovery *>(data);
    if (std::strcmp(interface, "wl_seat") == 0 && !discovery.seatFound) {
        discovery.seatFound = true;
        discovery.seatName = name;
        discovery.seatVersion = version;
    } else if (std::strcmp(interface, "ext_data_control_manager_v1") == 0 &&
               !discovery.extFound) {
        discovery.extFound = true;
        discovery.extName = name;
        discovery.extVersion = version;
    }
}

void registryRemove(void *, wl_registry *, uint32_t) {}
void seatCapabilities(void *, wl_seat *, uint32_t) {}
void seatName(void *, wl_seat *, const char *) {}

struct Connection {
    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_seat *seat = nullptr;
    ext_data_control_manager_v1 *manager = nullptr;

    ~Connection() {
        if (manager)
            ext_data_control_manager_v1_destroy(manager);
        if (seat)
            wl_seat_destroy(seat);
        if (registry)
            wl_registry_destroy(registry);
        if (display)
            wl_display_disconnect(display);
    }

    bool discover(Discovery &discovery, TimePoint deadline) {
        display = wl_display_connect(nullptr);
        if (!display)
            return false;
        registry = wl_display_get_registry(display);
        if (!registry)
            return false;
        static const wl_registry_listener listener{registryGlobal,
                                                   registryRemove};
        wl_registry_add_listener(registry, &listener, &discovery);
        return roundtrip(display, deadline);
    }

    bool bindControls(const Discovery &discovery) {
        if (!discovery.extFound || !discovery.seatFound)
            return false;
        seat = static_cast<wl_seat *>(wl_registry_bind(
            registry, discovery.seatName, &wl_seat_interface,
            std::min<uint32_t>(discovery.seatVersion, 1)));
        if (!seat)
            return false;
        static const wl_seat_listener seatListener{seatCapabilities, seatName};
        wl_seat_add_listener(seat, &seatListener, nullptr);
        manager = static_cast<ext_data_control_manager_v1 *>(wl_registry_bind(
            registry, discovery.extName,
            &ext_data_control_manager_v1_interface,
            std::min<uint32_t>(discovery.extVersion, 1)));
        return manager != nullptr;
    }
};

bool validUtf8(std::string_view bytes) {
    size_t i = 0;
    while (i < bytes.size()) {
        const auto c = static_cast<unsigned char>(bytes[i]);
        if (c < 0x80) {
            ++i;
            continue;
        }
        int extra = 0;
        uint32_t codepoint = 0;
        if ((c & 0xE0) == 0xC0) {
            extra = 1;
            codepoint = c & 0x1Fu;
            if (codepoint < 2)
                return false;
        } else if ((c & 0xF0) == 0xE0) {
            extra = 2;
            codepoint = c & 0x0Fu;
        } else if ((c & 0xF8) == 0xF0) {
            extra = 3;
            codepoint = c & 0x07u;
            if (codepoint > 4)
                return false;
        } else {
            return false;
        }
        if (i + static_cast<size_t>(extra) >= bytes.size())
            return false;
        for (int k = 1; k <= extra; ++k) {
            const auto cc = static_cast<unsigned char>(bytes[i + k]);
            if ((cc & 0xC0) != 0x80)
                return false;
            codepoint = (codepoint << 6) | (cc & 0x3Fu);
        }
        if ((extra == 2 && codepoint < 0x800u) ||
            (extra == 3 && codepoint < 0x10000u))
            return false;
        if (codepoint > 0x10FFFFu ||
            (codepoint >= 0xD800u && codepoint <= 0xDFFFu))
            return false;
        i += static_cast<size_t>(extra) + 1;
    }
    return true;
}

uint32_t readBe32(const uint8_t *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
           (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

enum class PngCheck { Ok, Invalid, TooManyPixels };

// PNG 只做结构与尺寸校验（签名、IHDR、chunk 边界、IEND、像素上限），不解码。
PngCheck checkPng(std::string_view bytes, uint32_t maxBytes,
                  uint32_t maxPixels) {
    static constexpr std::array<uint8_t, 8> signature{
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    if (bytes.size() < 45 || bytes.size() > maxBytes)
        return PngCheck::Invalid;
    if (std::memcmp(bytes.data(), signature.data(), signature.size()) != 0)
        return PngCheck::Invalid;
    size_t pos = 8;
    bool sawHeader = false;
    bool sawEnd = false;
    while (pos + 8 <= bytes.size()) {
        const uint32_t length =
            readBe32(reinterpret_cast<const uint8_t *>(bytes.data() + pos));
        const auto *const type = bytes.data() + pos + 4;
        if (pos + 12 + size_t(length) > bytes.size())
            return PngCheck::Invalid;
        if (!sawHeader) {
            if (length != 13 || std::memcmp(type, "IHDR", 4) != 0)
                return PngCheck::Invalid;
            const auto *const payload =
                reinterpret_cast<const uint8_t *>(bytes.data() + pos + 8);
            const uint32_t width = readBe32(payload);
            const uint32_t height = readBe32(payload + 4);
            if (width == 0 || height == 0)
                return PngCheck::Invalid;
            if (uint64_t(width) * uint64_t(height) > maxPixels)
                return PngCheck::TooManyPixels;
            sawHeader = true;
        }
        if (std::memcmp(type, "IEND", 4) == 0) {
            if (length != 0)
                return PngCheck::Invalid;
            sawEnd = true;
            pos += 12;
            break;
        }
        pos += 12 + size_t(length);
    }
    return sawHeader && sawEnd && pos == bytes.size() ? PngCheck::Ok
                                                      : PngCheck::Invalid;
}

enum class ReceiveStatus { Ok, Invalid, LimitExceeded, Error };

struct ReceiveResult {
    ReceiveStatus status = ReceiveStatus::Error;
    std::vector<uint8_t> bytes;
};

ReceiveResult receiveMime(wl_display *display,
                          ext_data_control_offer_v1 *offer,
                          const std::string &mime, uint32_t maxBytes,
                          TimePoint deadline) {
    int descriptors[2];
    if (pipe2(descriptors, O_CLOEXEC) != 0)
        return {};
    const int flags = fcntl(descriptors[0], F_GETFL, 0);
    if (flags >= 0)
        (void)fcntl(descriptors[0], F_SETFL, flags | O_NONBLOCK);
    ext_data_control_offer_v1_receive(offer, mime.c_str(), descriptors[1]);
    const bool flushed = flushDisplay(display, deadline);
    close(descriptors[1]);
    if (!flushed) {
        close(descriptors[0]);
        return {};
    }
    ReceiveResult result;
    result.bytes.reserve(std::min<size_t>(maxBytes, 65536));
    for (;;) {
        const int timeout = remainingMs(deadline);
        if (timeout <= 0) {
            close(descriptors[0]);
            return {};
        }
        pollfd descriptor{descriptors[0], POLLIN, 0};
        int polled = 0;
        do {
            polled = poll(&descriptor, 1, timeout);
        } while (polled < 0 && errno == EINTR);
        if (polled <= 0 ||
            !(descriptor.revents & (POLLIN | POLLHUP | POLLERR))) {
            close(descriptors[0]);
            return {};
        }
        uint8_t buffer[65536];
        ssize_t count = 0;
        do {
            count = read(descriptors[0], buffer, sizeof(buffer));
        } while (count < 0 && errno == EINTR);
        if (count > 0) {
            if (size_t(count) > maxBytes - result.bytes.size()) {
                close(descriptors[0]);
                result.status = ReceiveStatus::LimitExceeded;
                result.bytes.clear();
                return result;
            }
            result.bytes.insert(result.bytes.end(), buffer,
                                buffer + size_t(count));
        } else if (count == 0) {
            close(descriptors[0]);
            result.status = ReceiveStatus::Ok;
            return result;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            continue;
        } else {
            close(descriptors[0]);
            return {};
        }
    }
}

struct OfferInfo {
    std::vector<std::string> mimes;
};

struct ReadState {
    ext_data_control_device_v1 *device = nullptr;
    ext_data_control_offer_v1 *selectedOffer = nullptr;
    OfferInfo *selectedInfo = nullptr;
    ext_data_control_offer_v1 *pendingOffer = nullptr;
    OfferInfo *pendingInfo = nullptr;
    bool selectionReceived = false;
    bool finished = false;

    ~ReadState() {
        delete selectedInfo;
        delete pendingInfo;
    }
};

void offerMime(void *data, ext_data_control_offer_v1 *, const char *mime) {
    if (mime)
        static_cast<OfferInfo *>(data)->mimes.emplace_back(mime);
}

void releaseSelected(ReadState &state) {
    if (state.selectedOffer)
        ext_data_control_offer_v1_destroy(state.selectedOffer);
    delete state.selectedInfo;
    state.selectedOffer = nullptr;
    state.selectedInfo = nullptr;
}

void releasePending(ReadState &state) {
    if (state.pendingOffer)
        ext_data_control_offer_v1_destroy(state.pendingOffer);
    delete state.pendingInfo;
    state.pendingOffer = nullptr;
    state.pendingInfo = nullptr;
}

void deviceDataOffer(void *data, ext_data_control_device_v1 *,
                     ext_data_control_offer_v1 *offer) {
    if (!offer)
        return;
    auto &state = *static_cast<ReadState *>(data);
    releasePending(state);
    auto *info = new OfferInfo;
    static const ext_data_control_offer_v1_listener listener{offerMime};
    ext_data_control_offer_v1_add_listener(offer, &listener, info);
    state.pendingOffer = offer;
    state.pendingInfo = info;
}

void deviceSelection(void *data, ext_data_control_device_v1 *,
                     ext_data_control_offer_v1 *offer) {
    auto &state = *static_cast<ReadState *>(data);
    const bool same = offer != nullptr && offer == state.pendingOffer;
    OfferInfo *info = nullptr;
    if (same) {
        info = state.pendingInfo;
        state.pendingOffer = nullptr;
        state.pendingInfo = nullptr;
    }
    releaseSelected(state);
    state.selectionReceived = true;
    if (!offer) {
        releasePending(state);
        return;
    }
    if (!same) {
        info = new OfferInfo;
        static const ext_data_control_offer_v1_listener listener{offerMime};
        ext_data_control_offer_v1_add_listener(offer, &listener, info);
    }
    state.selectedOffer = offer;
    state.selectedInfo = info;
}

void devicePrimarySelection(void *data, ext_data_control_device_v1 *,
                            ext_data_control_offer_v1 *offer) {
    if (!offer)
        return;
    auto &state = *static_cast<ReadState *>(data);
    if (state.pendingOffer == offer)
        releasePending(state);
}

void deviceFinished(void *data, ext_data_control_device_v1 *) {
    static_cast<ReadState *>(data)->finished = true;
}

bool hasMime(const std::vector<std::string> &mimes, std::string_view mime) {
    return std::any_of(mimes.begin(), mimes.end(),
                       [mime](const std::string &value) {
                           return std::string_view(value) == mime;
                       });
}

struct OwnerState {
    const uint8_t *data = nullptr;
    size_t size = 0;
    bool image = false;
    ext_data_control_device_v1 *device = nullptr;
    ext_data_control_source_v1 *source = nullptr;
    bool done = false;
    ext_data_control_offer_v1 *pendingOffer = nullptr;
    ext_data_control_offer_v1 *selectedOffer = nullptr;
};

void ownerReleasePending(OwnerState &state) {
    if (state.pendingOffer)
        ext_data_control_offer_v1_destroy(state.pendingOffer);
    state.pendingOffer = nullptr;
}

void ownerReleaseSelected(OwnerState &state) {
    if (state.selectedOffer)
        ext_data_control_offer_v1_destroy(state.selectedOffer);
    state.selectedOffer = nullptr;
}

void ownerOfferMime(void *, ext_data_control_offer_v1 *, const char *) {}

void ownerDataOffer(void *data, ext_data_control_device_v1 *,
                    ext_data_control_offer_v1 *offer) {
    if (!offer)
        return;
    auto &state = *static_cast<OwnerState *>(data);
    ownerReleasePending(state);
    static const ext_data_control_offer_v1_listener listener{ownerOfferMime};
    ext_data_control_offer_v1_add_listener(offer, &listener, nullptr);
    state.pendingOffer = offer;
}

void ownerSelection(void *data, ext_data_control_device_v1 *,
                    ext_data_control_offer_v1 *offer) {
    auto &state = *static_cast<OwnerState *>(data);
    ownerReleaseSelected(state);
    if (!offer) {
        ownerReleasePending(state);
        return;
    }
    if (state.pendingOffer == offer) {
        state.selectedOffer = offer;
        state.pendingOffer = nullptr;
        return;
    }
    static const ext_data_control_offer_v1_listener listener{ownerOfferMime};
    ext_data_control_offer_v1_add_listener(offer, &listener, nullptr);
    state.selectedOffer = offer;
}

void ownerPrimarySelection(void *data, ext_data_control_device_v1 *,
                           ext_data_control_offer_v1 *offer) {
    if (!offer)
        return;
    auto &state = *static_cast<OwnerState *>(data);
    if (state.pendingOffer == offer)
        ownerReleasePending(state);
}

void ownerDeviceFinished(void *data, ext_data_control_device_v1 *) {
    static_cast<OwnerState *>(data)->done = true;
}

bool writeAll(int fd, const uint8_t *data, size_t size, int timeoutMs = 5000) {
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    const TimePoint deadline =
        Clock::now() + std::chrono::milliseconds(std::max(1, timeoutMs));
    size_t offset = 0;
    while (offset < size) {
        const ssize_t count = write(fd, data + offset, size - offset);
        if (count > 0) {
            offset += size_t(count);
            continue;
        }
        if (count < 0 && errno == EINTR)
            continue;
        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            const int timeout = remainingMs(deadline);
            if (timeout <= 0)
                return false;
            pollfd descriptor{fd, POLLOUT, 0};
            int polled = 0;
            do {
                polled = poll(&descriptor, 1, timeout);
            } while (polled < 0 && errno == EINTR);
            if (polled <= 0 ||
                (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)))
                return false;
            continue;
        }
        return false;
    }
    return true;
}

bool ownerAccepts(const OwnerState &state, const char *mime) {
    if (!mime)
        return false;
    if (state.image)
        return std::strcmp(mime, "image/png") == 0;
    return std::any_of(kTextMimeTypes.begin(), kTextMimeTypes.end(),
                       [mime](std::string_view type) { return type == mime; });
}

void ownerSourceSend(void *data, ext_data_control_source_v1 *, const char *mime,
                     int32_t fd) {
    if (fd < 0)
        return;
    auto &state = *static_cast<OwnerState *>(data);
    if (mime && ownerAccepts(state, mime))
        (void)writeAll(fd, state.data, state.size);
    close(fd);
}

void ownerSourceCancelled(void *data, ext_data_control_source_v1 *) {
    static_cast<OwnerState *>(data)->done = true;
}

void closeInheritedFdsExcept(int keep) {
#ifdef SYS_close_range
    bool closed = true;
    if (keep > 3)
        closed = syscall(SYS_close_range, 3u, unsigned(keep - 1), 0u) == 0;
    if (closed)
        closed = syscall(SYS_close_range, unsigned(keep + 1), ~0u, 0u) == 0;
    if (closed)
        return;
#endif
    for (int fd = 3; fd < 1024; ++fd)
        if (fd != keep)
            close(fd);
}

struct Access {
    uint32_t flags = 0;
    uint32_t timeoutMs = LIBLIUI_CLIPBOARD_DEFAULT_TIMEOUT_MS;
    uint32_t maxTextBytes = 0;
    uint32_t maxImageBytes = 0;
    uint32_t maxImagePixels = 0;
};

libliui_result parseAccess(const libliui_clipboard_access *access,
                           uint32_t requiredFlags, bool writing,
                           Access &out) {
    if (access == nullptr ||
        access->struct_size != sizeof(libliui_clipboard_access))
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    constexpr uint32_t kKnownFlags = LIBLIUI_CLIPBOARD_ACCESS_READ |
                                     LIBLIUI_CLIPBOARD_ACCESS_WRITE;
    if (access->flags & ~kKnownFlags)
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    if ((access->flags & requiredFlags) != requiredFlags)
        return LIBLIUI_RESULT_PERMISSION_DENIED;
    out.flags = access->flags;
    out.timeoutMs = access->timeout_ms == 0
                        ? LIBLIUI_CLIPBOARD_DEFAULT_TIMEOUT_MS
                        : std::min(access->timeout_ms, 60000u);
    out.maxTextBytes =
        access->max_text_bytes == 0
            ? (writing ? LIBLIUI_CLIPBOARD_DEFAULT_WRITE_TEXT_BYTES
                       : LIBLIUI_CLIPBOARD_DEFAULT_READ_TEXT_BYTES)
            : std::min(access->max_text_bytes,
                       LIBLIUI_CLIPBOARD_DEFAULT_WRITE_TEXT_BYTES);
    out.maxImageBytes =
        access->max_image_bytes == 0
            ? LIBLIUI_CLIPBOARD_DEFAULT_PNG_BYTES
            : std::min(access->max_image_bytes,
                       LIBLIUI_CLIPBOARD_DEFAULT_PNG_BYTES);
    out.maxImagePixels =
        access->max_image_pixels == 0
            ? LIBLIUI_CLIPBOARD_DEFAULT_PNG_PIXELS
            : std::min(access->max_image_pixels,
                       LIBLIUI_CLIPBOARD_DEFAULT_PNG_PIXELS);
    return LIBLIUI_RESULT_OK;
}

libliui_result validateContent(uint32_t kind, const uint8_t *data, uint32_t size,
                               const Access &access) {
    if (kind == LIBLIUI_CLIPBOARD_KIND_TEXT) {
        if (data == nullptr || size == 0)
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        if (size > access.maxTextBytes)
            return LIBLIUI_RESULT_LIMIT_EXCEEDED;
        if (!validUtf8(std::string_view(
                reinterpret_cast<const char *>(data), size)))
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        return LIBLIUI_RESULT_OK;
    }
    if (kind == LIBLIUI_CLIPBOARD_KIND_PNG) {
        if (data == nullptr || size == 0)
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        if (size > access.maxImageBytes)
            return LIBLIUI_RESULT_LIMIT_EXCEEDED;
        const PngCheck check = checkPng(
            std::string_view(reinterpret_cast<const char *>(data), size),
            access.maxImageBytes, access.maxImagePixels);
        if (check == PngCheck::TooManyPixels)
            return LIBLIUI_RESULT_LIMIT_EXCEEDED;
        if (check != PngCheck::Ok)
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        return LIBLIUI_RESULT_OK;
    }
    return LIBLIUI_RESULT_INVALID_ARGUMENT;
}

// 进入阻塞持有：若 readyFd >= 0，在 selection 已在合成器上设置（或失败）后
// 写入一个 int32 结果码并关闭它，然后继续阻塞直到 selection 被取消/替代。
// 调用方保证位于独立单进程上下文，数据在函数返回前由调用方保持有效。
libliui_result serveSelection(const Access &access, uint32_t kind,
                              const uint8_t *data, uint32_t size,
                              int readyFd) {
    const bool image = kind == LIBLIUI_CLIPBOARD_KIND_PNG;
    const TimePoint setupDeadline = makeDeadline(access.timeoutMs);
    Discovery discovery;
    Connection connection;
    auto fail = [readyFd](libliui_result result) -> libliui_result {
        if (readyFd >= 0) {
            const int32_t code = static_cast<int32_t>(result);
            const ssize_t ignored = write(readyFd, &code, sizeof(code));
            (void)ignored;
            close(readyFd);
        }
        return result;
    };
    if (!connection.discover(discovery, setupDeadline))
        return fail(LIBLIUI_RESULT_PLATFORM);
    if (!discovery.extFound || !discovery.seatFound)
        return fail(LIBLIUI_RESULT_UNSUPPORTED);
    if (!connection.bindControls(discovery))
        return fail(LIBLIUI_RESULT_UNSUPPORTED);
    OwnerState state;
    state.data = data;
    state.size = size;
    state.image = image;
    state.device = ext_data_control_manager_v1_get_data_device(
        connection.manager, connection.seat);
    if (!state.device)
        return fail(LIBLIUI_RESULT_PLATFORM);
    static const ext_data_control_device_v1_listener deviceListener{
        ownerDataOffer, ownerSelection, ownerDeviceFinished,
        ownerPrimarySelection};
    ext_data_control_device_v1_add_listener(state.device, &deviceListener,
                                            &state);
    state.source =
        ext_data_control_manager_v1_create_data_source(connection.manager);
    if (!state.source) {
        ext_data_control_device_v1_destroy(state.device);
        return fail(LIBLIUI_RESULT_PLATFORM);
    }
    static const ext_data_control_source_v1_listener sourceListener{
        ownerSourceSend, ownerSourceCancelled};
    ext_data_control_source_v1_add_listener(state.source, &sourceListener,
                                            &state);
    if (image) {
        ext_data_control_source_v1_offer(state.source, "image/png");
    } else {
        for (const std::string_view type : kTextMimeTypes) {
            const std::string mime(type);
            ext_data_control_source_v1_offer(state.source, mime.c_str());
        }
    }
    ext_data_control_device_v1_set_selection(state.device, state.source);
    if (!flushDisplay(connection.display, setupDeadline) ||
        !roundtrip(connection.display, setupDeadline)) {
        ext_data_control_source_v1_destroy(state.source);
        ext_data_control_device_v1_destroy(state.device);
        return fail(LIBLIUI_RESULT_TIMEOUT);
    }
    if (readyFd >= 0) {
        const int32_t code = static_cast<int32_t>(LIBLIUI_RESULT_OK);
        const ssize_t ignored = write(readyFd, &code, sizeof(code));
        (void)ignored;
        close(readyFd);
    }
    while (!state.done) {
        if (wl_display_dispatch(connection.display) < 0)
            break;
    }
    ext_data_control_source_v1_destroy(state.source);
    ext_data_control_device_v1_destroy(state.device);
    ownerReleasePending(state);
    ownerReleaseSelected(state);
    (void)flushDisplay(connection.display,
                       Clock::now() + std::chrono::milliseconds(300));
    return LIBLIUI_RESULT_OK;
}

} // namespace

extern "C" {

const char *libliui_clipboard_result_message(libliui_result result) {
    switch (result) {
    case LIBLIUI_RESULT_OK:
        return "ok";
    case LIBLIUI_RESULT_INVALID_ARGUMENT:
        return "invalid argument";
    case LIBLIUI_RESULT_UNSUPPORTED:
        return "unsupported";
    case LIBLIUI_RESULT_INVALID_STATE:
        return "invalid state";
    case LIBLIUI_RESULT_OUT_OF_MEMORY:
        return "out of memory";
    case LIBLIUI_RESULT_PLATFORM:
        return "platform error";
    case LIBLIUI_RESULT_INTERNAL:
        return "internal error";
    case LIBLIUI_RESULT_PERMISSION_DENIED:
        return "permission denied";
    case LIBLIUI_RESULT_LIMIT_EXCEEDED:
        return "limit exceeded";
    case LIBLIUI_RESULT_TIMEOUT:
        return "timeout";
    }
    return "unknown result";
}

libliui_result libliui_clipboard_probe(
    uint32_t timeout_ms, libliui_clipboard_capabilities *out_capabilities) {
    if (out_capabilities == nullptr ||
        out_capabilities->struct_size != sizeof(libliui_clipboard_capabilities))
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    out_capabilities->backends = 0;
    out_capabilities->has_seat = 0;
    Discovery discovery;
    Connection connection;
    if (!connection.discover(
            discovery, makeDeadline(timeout_ms == 0
                                        ? LIBLIUI_CLIPBOARD_DEFAULT_TIMEOUT_MS
                                        : std::min(timeout_ms, 60000u))))
        return LIBLIUI_RESULT_PLATFORM;
    if (discovery.extFound)
        out_capabilities->backends |= LIBLIUI_CLIPBOARD_BACKEND_EXT_DATA_CONTROL;
    out_capabilities->has_seat = discovery.seatFound ? 1 : 0;
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_clipboard_read(const libliui_clipboard_access *access,
                                      libliui_clipboard_item **out_item) {
    if (out_item == nullptr)
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    *out_item = nullptr;
    Access parsed;
    const libliui_result permission =
        parseAccess(access, LIBLIUI_CLIPBOARD_ACCESS_READ, false, parsed);
    if (permission != LIBLIUI_RESULT_OK)
        return permission;
    const TimePoint deadline = makeDeadline(parsed.timeoutMs);
    Discovery discovery;
    Connection connection;
    if (!connection.discover(discovery, deadline))
        return LIBLIUI_RESULT_PLATFORM;
    if (!discovery.extFound || !discovery.seatFound)
        return LIBLIUI_RESULT_UNSUPPORTED;
    if (!connection.bindControls(discovery))
        return LIBLIUI_RESULT_UNSUPPORTED;
    ReadState state;
    struct DeviceGuard {
        ext_data_control_device_v1 *device;
        ~DeviceGuard() {
            if (device)
                ext_data_control_device_v1_destroy(device);
        }
    } guard{ext_data_control_manager_v1_get_data_device(
        connection.manager, connection.seat)};
    state.device = guard.device;
    if (!state.device)
        return LIBLIUI_RESULT_PLATFORM;
    static const ext_data_control_device_v1_listener deviceListener{
        deviceDataOffer, deviceSelection, deviceFinished,
        devicePrimarySelection};
    ext_data_control_device_v1_add_listener(state.device, &deviceListener,
                                            &state);
    while (!state.selectionReceived && !state.finished) {
        if (!dispatchOnce(connection.display, deadline))
            return LIBLIUI_RESULT_TIMEOUT;
    }
    auto makeEmpty = [out_item]() {
        auto *item = new libliui_clipboard_item{};
        item->kind = LIBLIUI_CLIPBOARD_KIND_EMPTY;
        *out_item = item;
        return LIBLIUI_RESULT_OK;
    };
    if (state.finished || !state.selectionReceived)
        return LIBLIUI_RESULT_PLATFORM;
    if (state.selectedOffer == nullptr)
        return makeEmpty();
    const std::vector<std::string> mimes =
        state.selectedInfo ? state.selectedInfo->mimes
                           : std::vector<std::string>{};
    bool textCandidate = false;
    bool imageCandidate = false;
    for (const std::string_view type : kTextMimeTypes) {
        if (hasMime(mimes, type)) {
            textCandidate = true;
            break;
        }
    }
    imageCandidate = hasMime(mimes, "image/png");
    if (!textCandidate && !imageCandidate)
        return makeEmpty();
    auto makeItem = [out_item](uint32_t kind, std::vector<uint8_t> bytes) {
        auto *item = new libliui_clipboard_item{};
        item->kind = kind;
        item->bytes = std::move(bytes);
        *out_item = item;
        return LIBLIUI_RESULT_OK;
    };
    bool anyLimit = false;
    bool anyInvalid = false;
    if (imageCandidate) {
        if (remainingMs(deadline) <= 0)
            return makeEmpty();
        ReceiveResult received = receiveMime(
            connection.display, state.selectedOffer, "image/png",
            parsed.maxImageBytes, deadline);
        if (received.status == ReceiveStatus::LimitExceeded) {
            anyLimit = true;
        } else if (received.status == ReceiveStatus::Ok &&
                   !received.bytes.empty()) {
            const PngCheck check = checkPng(
                std::string_view(
                    reinterpret_cast<const char *>(received.bytes.data()),
                    received.bytes.size()),
                parsed.maxImageBytes, parsed.maxImagePixels);
            if (check == PngCheck::Ok)
                return makeItem(LIBLIUI_CLIPBOARD_KIND_PNG,
                                std::move(received.bytes));
            if (check == PngCheck::TooManyPixels)
                anyLimit = true;
            else
                anyInvalid = true;
        } else {
            anyInvalid = true;
        }
    }
    for (const std::string_view type : kTextMimeTypes) {
        if (!hasMime(mimes, type))
            continue;
        if (remainingMs(deadline) <= 0)
            return makeEmpty();
        const uint32_t limit = parsed.maxTextBytes;
        ReceiveResult received = receiveMime(
            connection.display, state.selectedOffer, std::string(type), limit,
            deadline);
        if (received.status == ReceiveStatus::LimitExceeded) {
            anyLimit = true;
            continue;
        }
        if (received.status != ReceiveStatus::Ok) {
            anyInvalid = true;
            continue;
        }
        if (received.bytes.empty())
            return makeEmpty();
        if (received.bytes.size() > limit) {
            anyLimit = true;
            continue;
        }
        if (!validUtf8(std::string_view(
                reinterpret_cast<const char *>(received.bytes.data()),
                received.bytes.size()))) {
            anyInvalid = true;
            continue;
        }
        return makeItem(LIBLIUI_CLIPBOARD_KIND_TEXT,
                        std::move(received.bytes));
    }
    if (anyLimit)
        return LIBLIUI_RESULT_LIMIT_EXCEEDED;
    if (anyInvalid)
        return LIBLIUI_RESULT_INVALID_STATE;
    return makeEmpty();
}

void libliui_clipboard_item_destroy(libliui_clipboard_item *item) {
    delete item;
}

uint32_t libliui_clipboard_item_kind(const libliui_clipboard_item *item) {
    return item ? item->kind : LIBLIUI_CLIPBOARD_KIND_EMPTY;
}

const uint8_t *libliui_clipboard_item_data(const libliui_clipboard_item *item) {
    if (item == nullptr || item->bytes.empty())
        return nullptr;
    return item->bytes.data();
}

uint32_t libliui_clipboard_item_size(const libliui_clipboard_item *item) {
    if (item == nullptr)
        return 0;
    return static_cast<uint32_t>(item->bytes.size());
}

libliui_result libliui_clipboard_own(const libliui_clipboard_access *access,
                                     uint32_t kind, const uint8_t *data,
                                     uint32_t size) {
    Access parsed;
    const libliui_result permission =
        parseAccess(access, LIBLIUI_CLIPBOARD_ACCESS_WRITE, true, parsed);
    if (permission != LIBLIUI_RESULT_OK)
        return permission;
    const libliui_result valid = validateContent(kind, data, size, parsed);
    if (valid != LIBLIUI_RESULT_OK)
        return valid;
    const std::vector<uint8_t> payload(data, data + size);

    int readyPipe[2];
    if (pipe2(readyPipe, O_CLOEXEC) != 0)
        return LIBLIUI_RESULT_PLATFORM;
    const pid_t middle = fork();
    if (middle < 0) {
        close(readyPipe[0]);
        close(readyPipe[1]);
        return LIBLIUI_RESULT_PLATFORM;
    }
    if (middle == 0) {
        // 中间进程：再 fork 出持有 selection 的孙进程，让孙进程被 init 收养，
        // 调用方不会留下僵尸子进程。
        close(readyPipe[0]);
        const pid_t owner = fork();
        if (owner < 0)
            _exit(1);
        if (owner > 0)
            _exit(0);
        (void)setsid();
        signal(SIGPIPE, SIG_IGN);
        signal(SIGHUP, SIG_IGN);
        closeInheritedFdsExcept(readyPipe[1]);
        const int nullDescriptor = open("/dev/null", O_RDWR);
        if (nullDescriptor >= 0) {
            (void)dup2(nullDescriptor, STDIN_FILENO);
            (void)dup2(nullDescriptor, STDOUT_FILENO);
            (void)dup2(nullDescriptor, STDERR_FILENO);
            if (nullDescriptor > STDERR_FILENO)
                close(nullDescriptor);
        }
        (void)serveSelection(parsed, kind, payload.data(),
                             static_cast<uint32_t>(payload.size()),
                             readyPipe[1]);
        _exit(1);
    }
    close(readyPipe[1]);
    int status = 0;
    while (waitpid(middle, &status, 0) < 0 && errno == EINTR) {
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) != 0) {
        close(readyPipe[0]);
        return LIBLIUI_RESULT_PLATFORM;
    }
    libliui_result result = LIBLIUI_RESULT_TIMEOUT;
    const TimePoint deadline = makeDeadline(parsed.timeoutMs);
    for (;;) {
        const int timeout = remainingMs(deadline);
        if (timeout <= 0)
            break;
        pollfd descriptor{readyPipe[0], POLLIN, 0};
        int polled = 0;
        do {
            polled = poll(&descriptor, 1, timeout);
        } while (polled < 0 && errno == EINTR);
        if (polled <= 0)
            break;
        int32_t code = -1;
        ssize_t count = 0;
        do {
            count = read(readyPipe[0], &code, sizeof(code));
        } while (count < 0 && errno == EINTR);
        if (count == static_cast<ssize_t>(sizeof(code)) && code >= 0 &&
            code <= LIBLIUI_RESULT_TIMEOUT)
            result = static_cast<libliui_result>(code);
        break;
    }
    close(readyPipe[0]);
    return result;
}

libliui_result libliui_clipboard_serve(const libliui_clipboard_access *access,
                                       uint32_t kind, const uint8_t *data,
                                       uint32_t size) {
    Access parsed;
    const libliui_result permission =
        parseAccess(access, LIBLIUI_CLIPBOARD_ACCESS_WRITE, true, parsed);
    if (permission != LIBLIUI_RESULT_OK)
        return permission;
    const libliui_result valid = validateContent(kind, data, size, parsed);
    if (valid != LIBLIUI_RESULT_OK)
        return valid;
    return serveSelection(parsed, kind, data, size, -1);
}

} // extern "C"
