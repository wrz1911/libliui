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
};

struct Response {
    std::uint32_t status_code = 0;
    std::string headers;
    std::string body;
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
} // namespace detail

inline std::expected<Response, Error>
perform(const Request &request) {
    if (request.method.size() > std::numeric_limits<std::uint32_t>::max() ||
        request.url.size() > std::numeric_limits<std::uint32_t>::max() ||
        request.headers.size() > std::numeric_limits<std::uint32_t>::max() ||
        request.body.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_net_request public_request{};
    public_request.struct_size = sizeof(public_request);
    public_request.method =
        request.method.empty() ? nullptr : request.method.data();
    public_request.method_length =
        static_cast<std::uint32_t>(request.method.size());
    public_request.url = request.url.empty() ? nullptr : request.url.data();
    public_request.url_length =
        static_cast<std::uint32_t>(request.url.size());
    public_request.headers =
        request.headers.empty() ? nullptr : request.headers.data();
    public_request.headers_length =
        static_cast<std::uint32_t>(request.headers.size());
    public_request.body =
        request.body.empty() ? nullptr : request.body.data();
    public_request.body_length =
        static_cast<std::uint32_t>(request.body.size());
    public_request.timeout_ms = request.timeout_ms;
    public_request.follow_redirects = request.follow_redirects;
    detail::CancelBridge cancel_bridge{&request.cancelled};
    public_request.cancel = request.cancelled
                                ? &detail::cancel_bridge
                                : nullptr;
    public_request.cancel_userdata = &cancel_bridge;
    libliui_net_response public_response{};
    public_response.struct_size = sizeof(public_response);
    const libliui_result result = libliui_net_http_perform(
        &public_request, &public_response);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(make_error(result));
    }
    Response response;
    response.status_code = public_response.status_code;
    if (public_response.headers != nullptr && public_response.headers_length != 0) {
        const auto *bytes =
            static_cast<const char *>(public_response.headers);
        response.headers.assign(bytes, public_response.headers_length);
    }
    if (public_response.body != nullptr && public_response.body_length != 0) {
        const auto *bytes = static_cast<const char *>(public_response.body);
        response.body.assign(bytes, public_response.body_length);
    }
    libliui_net_response_destroy(&public_response);
    return response;
}

inline std::expected<Response, Error>
perform_stream(const Request &request,
               const std::function<bool(std::string_view)> &on_chunk) {
    if (!on_chunk ||
        request.method.size() > std::numeric_limits<std::uint32_t>::max() ||
        request.url.size() > std::numeric_limits<std::uint32_t>::max() ||
        request.headers.size() > std::numeric_limits<std::uint32_t>::max() ||
        request.body.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::unexpected(
            make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    libliui_net_request public_request{};
    public_request.struct_size = sizeof(public_request);
    public_request.method =
        request.method.empty() ? nullptr : request.method.data();
    public_request.method_length =
        static_cast<std::uint32_t>(request.method.size());
    public_request.url =
        request.url.empty() ? nullptr : request.url.data();
    public_request.url_length =
        static_cast<std::uint32_t>(request.url.size());
    public_request.headers =
        request.headers.empty() ? nullptr : request.headers.data();
    public_request.headers_length =
        static_cast<std::uint32_t>(request.headers.size());
    public_request.body =
        request.body.empty() ? nullptr : request.body.data();
    public_request.body_length =
        static_cast<std::uint32_t>(request.body.size());
    public_request.timeout_ms = request.timeout_ms;
    public_request.follow_redirects = request.follow_redirects;
    detail::CancelBridge cancel_bridge{&request.cancelled};
    public_request.cancel = request.cancelled
                                ? &detail::cancel_bridge
                                : nullptr;
    public_request.cancel_userdata = &cancel_bridge;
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
    Response response;
    response.status_code = public_response.status_code;
    if (public_response.headers != nullptr &&
        public_response.headers_length != 0) {
        const auto *bytes =
            static_cast<const char *>(public_response.headers);
        response.headers.assign(bytes, public_response.headers_length);
    }
    if (public_response.body != nullptr &&
        public_response.body_length != 0) {
        const auto *bytes =
            static_cast<const char *>(public_response.body);
        response.body.assign(bytes, public_response.body_length);
    }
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
