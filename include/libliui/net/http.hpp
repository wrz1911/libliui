#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "libliui/net/http.h"

namespace libliui::net {

struct Error {
    libliui_result code;
    std::string_view message;
};

[[nodiscard]] inline Error make_error(libliui_result code) noexcept {
    return Error{code, std::string_view{libliui_net_result_message(code)}};
}

struct Request {
    std::string method = "GET";
    std::string url;
    std::string headers;
    std::string body;
    std::uint32_t timeout_ms = 30000;
    bool follow_redirects = false;
    std::function<bool()> cancelled;
    std::uint32_t connect_timeout_ms = 0;
    std::uint32_t idle_timeout_ms = 0;
    // 流式时是否同时把完整响应体缓存进 Response::body（默认 true 保持原语义；
    // SSE 模型流显式设 false 可省去全量 body 捕获内存，非 2xx 错误体与非 SSE JSON 仍会保留）。
    bool capture_body = true;
    // 可选逐行响应头回调（不含尾部 CRLF），返回 false 中止传输。
    std::function<bool(std::string_view)> on_headers;
};

struct Response {
    std::uint32_t status_code = 0;
    std::string headers;
    std::string body;
    std::uint64_t namelookup_us = 0;
    std::uint64_t connect_us = 0;
    std::uint64_t tls_us = 0;
    std::uint64_t ttfb_us = 0;
    std::uint64_t num_connects = 0;
    std::uint64_t total_us = 0;
};

namespace detail {
struct StreamBridge {
    const std::function<bool(std::string_view)> *on_chunk = nullptr;
};

inline bool LIBLIUI_CALL stream_bridge(void *userdata,
                                       const void *data,
                                       std::uint32_t length) {
    auto *bridge = static_cast<StreamBridge *>(userdata);
    if (bridge == nullptr || bridge->on_chunk == nullptr) {
        return false;
    }
    try {
        return (*bridge->on_chunk)(
            std::string_view(static_cast<const char *>(data), length));
    } catch (...) {
        return false;
    }
}

struct CancelBridge {
    const std::function<bool()> *cancelled = nullptr;
};

inline bool LIBLIUI_CALL cancel_bridge(void *userdata) {
    auto *bridge = static_cast<CancelBridge *>(userdata);
    if (bridge == nullptr || bridge->cancelled == nullptr ||
        !*bridge->cancelled) {
        return false;
    }
    try {
        return (*bridge->cancelled)();
    } catch (...) {
        return true;
    }
}

struct HeaderBridge {
    const std::function<bool(std::string_view)> *on_headers = nullptr;
};

inline bool LIBLIUI_CALL header_bridge(void *userdata,
                                       const char *line,
                                       std::uint32_t length) {
    auto *bridge = static_cast<HeaderBridge *>(userdata);
    if (bridge == nullptr || bridge->on_headers == nullptr ||
        !*bridge->on_headers) {
        return true;
    }
    try {
        return (*bridge->on_headers)(std::string_view(line, length));
    } catch (...) {
        return false;
    }
}

inline void fill_public_request(const Request &request,
                                libliui_net_request &out,
                                detail::CancelBridge &cancel_bridge,
                                detail::HeaderBridge &header_bridge) {
    out = {};
    out.struct_size = sizeof(out);
    out.method =
        request.method.empty() ? nullptr : request.method.data();
    out.method_length =
        static_cast<std::uint32_t>(request.method.size());
    out.url = request.url.empty() ? nullptr : request.url.data();
    out.url_length =
        static_cast<std::uint32_t>(request.url.size());
    out.headers =
        request.headers.empty() ? nullptr : request.headers.data();
    out.headers_length =
        static_cast<std::uint32_t>(request.headers.size());
    out.body =
        request.body.empty() ? nullptr : request.body.data();
    out.body_length =
        static_cast<std::uint32_t>(request.body.size());
    out.timeout_ms = request.timeout_ms;
    out.follow_redirects = request.follow_redirects;
    cancel_bridge = detail::CancelBridge{&request.cancelled};
    out.cancel = request.cancelled ? &detail::cancel_bridge : nullptr;
    out.cancel_userdata = &cancel_bridge;
    out.connect_timeout_ms = request.connect_timeout_ms;
    out.idle_timeout_ms = request.idle_timeout_ms;
    out.capture_body = request.capture_body;
    header_bridge = detail::HeaderBridge{&request.on_headers};
    out.on_headers = request.on_headers ? &detail::header_bridge : nullptr;
    out.header_userdata = &header_bridge;
}

inline Response extract_public_response(
    const libliui_net_response &public_response) {
    Response response;
    response.status_code = public_response.status_code;
    if (public_response.headers != nullptr &&
        public_response.headers_length != 0) {
        response.headers.assign(
            static_cast<const char *>(public_response.headers),
            public_response.headers_length);
    }
    if (public_response.body != nullptr &&
        public_response.body_length != 0) {
        response.body.assign(
            static_cast<const char *>(public_response.body),
            public_response.body_length);
    }
    response.namelookup_us = public_response.namelookup_us;
    response.connect_us = public_response.connect_us;
    response.tls_us = public_response.tls_us;
    response.ttfb_us = public_response.ttfb_us;
    response.num_connects = public_response.num_connects;
    response.total_us = public_response.total_us;
    return response;
}

inline bool sizes_fit(const Request &request) noexcept {
    return request.method.size() <= std::numeric_limits<std::uint32_t>::max() &&
           request.url.size() <= std::numeric_limits<std::uint32_t>::max() &&
           request.headers.size() <= std::numeric_limits<std::uint32_t>::max() &&
           request.body.size() <= std::numeric_limits<std::uint32_t>::max();
}
} // namespace detail

inline std::expected<Response, Error>
perform(const Request &request) {
    if (!detail::sizes_fit(request)) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_net_request public_request{};
    detail::CancelBridge cancel_bridge{};
    detail::HeaderBridge header_bridge{};
    detail::fill_public_request(request, public_request, cancel_bridge,
                                header_bridge);
    // 非流式 perform 始终捕获完整 body（C ABI 契约）。
    public_request.capture_body = true;
    libliui_net_response public_response{};
    public_response.struct_size = sizeof(public_response);
    const libliui_result result = libliui_net_http_perform(
        &public_request, &public_response);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    Response response = detail::extract_public_response(public_response);
    libliui_net_response_destroy(&public_response);
    return response;
}

inline std::expected<Response, Error>
perform_stream(const Request &request,
               const std::function<bool(std::string_view)> &on_chunk) {
    if (!on_chunk || !detail::sizes_fit(request)) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_net_request public_request{};
    detail::CancelBridge cancel_bridge{};
    detail::HeaderBridge header_bridge{};
    detail::fill_public_request(request, public_request, cancel_bridge,
                                header_bridge);
    detail::StreamBridge bridge{&on_chunk};
    libliui_net_stream_request public_stream{};
    public_stream.struct_size = sizeof(public_stream);
    public_stream.request = &public_request;
    public_stream.on_chunk = &detail::stream_bridge;
    public_stream.userdata = &bridge;
    libliui_net_response public_response{};
    public_response.struct_size = sizeof(public_response);
    const libliui_result result = libliui_net_http_stream(
        &public_stream, &public_response);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    Response response = detail::extract_public_response(public_response);
    libliui_net_response_destroy(&public_response);
    return response;
}

inline std::expected<Response, Error> get(std::string_view url) {
    Request request;
    request.url.assign(url);
    return perform(request);
}

inline std::expected<Response, Error> post(std::string_view url,
                                           std::string body) {
    Request request;
    request.method = "POST";
    request.url.assign(url);
    request.body = std::move(body);
    return perform(request);
}

} // namespace libliui::net
