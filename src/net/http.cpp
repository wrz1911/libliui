// Original libliui optional network module; uses the system libcurl easy API.
// See NOTICE.md for the libcurl dependency and license record.

#include "libliui/net/http.h"

#include <curl/curl.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

constexpr std::uint32_t default_timeout_ms = 30000;
constexpr std::size_t net_request_base_size =
    offsetof(libliui_net_request, cancel);

struct TransferCancel {
    libliui_net_cancel_fn callback = nullptr;
    void *userdata = nullptr;
};

int transfer_progress(void *userdata, curl_off_t, curl_off_t, curl_off_t,
                      curl_off_t) {
    auto *cancel = static_cast<TransferCancel *>(userdata);
    if (cancel == nullptr || cancel->callback == nullptr) {
        return 0;
    }
    return cancel->callback(cancel->userdata) ? 1 : 0;
}

struct CurlList {
    curl_slist *value = nullptr;
    ~CurlList() {
        if (value != nullptr) {
            curl_slist_free_all(value);
        }
    }
    CurlList(const CurlList &) = delete;
    CurlList &operator=(const CurlList &) = delete;
    CurlList() = default;
    CurlList(CurlList &&other) noexcept
        : value(std::exchange(other.value, nullptr)) {}
    CurlList &operator=(CurlList &&other) noexcept {
        if (this != &other) {
            if (value != nullptr) {
                curl_slist_free_all(value);
            }
            value = std::exchange(other.value, nullptr);
        }
        return *this;
    }
};

struct CurlHandle {
    CURL *value = nullptr;
    explicit CurlHandle(CURL *handle) noexcept : value(handle) {}
    ~CurlHandle() {
        if (value != nullptr) {
            curl_easy_cleanup(value);
        }
    }
    CurlHandle(const CurlHandle &) = delete;
    CurlHandle &operator=(const CurlHandle &) = delete;
};

struct Capture {
    std::string body;
    std::string headers;
    libliui_net_chunk_fn on_chunk = nullptr;
    void *chunk_userdata = nullptr;
    bool oom = false;
    bool chunk_failed = false;
    CURL *easy = nullptr;
    bool non_ok = false;
};

size_t write_body(char *data, size_t size, size_t count, void *userdata) {
    const size_t bytes = size * count;
    auto *capture = static_cast<Capture *>(userdata);
    try {
        capture->body.append(data, bytes);
    } catch (...) {
        capture->oom = true;
        return 0;
    }
    if (capture->easy != nullptr) {
        long status = 0;
        if (curl_easy_getinfo(capture->easy, CURLINFO_RESPONSE_CODE, &status) ==
                CURLE_OK && status >= 200) {
            capture->non_ok = (status < 200 || status >= 300);
        }
    }
    // NT-02：非 2xx 响应只收集完整错误 body，绝不喂给流式 on_chunk（防错误文本闪进预览）。
    if (capture->on_chunk != nullptr && !capture->non_ok &&
        !capture->on_chunk(capture->chunk_userdata, data,
                           static_cast<std::uint32_t>(bytes))) {
        capture->chunk_failed = true;
        return 0;
    }
    return bytes;
}

size_t write_headers(char *data, size_t size, size_t count, void *userdata) {
    const size_t bytes = size * count;
    auto *capture = static_cast<Capture *>(userdata);
    try {
        capture->headers.append(data, bytes);
    } catch (...) {
        capture->oom = true;
        return 0;
    }
    if (capture->easy != nullptr && bytes <= 2 &&
        (bytes == 0 || data[0] == '\r' || data[0] == '\n')) {
        long status = 0;
        if (curl_easy_getinfo(capture->easy, CURLINFO_RESPONSE_CODE, &status) ==
                CURLE_OK && status >= 200) {
            capture->non_ok = (status < 200 || status >= 300);
        }
    }
    return bytes;
}

CURLcode global_init_once() {
    static std::once_flag once;
    static CURLcode result = CURLE_OK;
    std::call_once(once, [] {
        result = curl_global_init(CURL_GLOBAL_DEFAULT);
    });
    return result;
}

bool valid_text(const char *text, std::uint32_t length) noexcept {
    return text != nullptr || length == 0;
}

bool valid_request(const libliui_net_request *request) noexcept {
    return request != nullptr &&
           request->struct_size >= net_request_base_size &&
           valid_text(request->method, request->method_length) &&
           valid_text(request->url, request->url_length) &&
           valid_text(request->headers, request->headers_length) &&
           (request->body != nullptr || request->body_length == 0);
}

std::optional<CurlList> request_headers(std::string_view text) {
    CurlList list;
    while (!text.empty()) {
        const size_t newline = text.find('\n');
        std::string_view line = text.substr(0, newline);
        text = newline == std::string_view::npos
                   ? std::string_view{}
                   : text.substr(newline + 1);
        while (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.empty()) {
            continue;
        }
        std::string copy(line);
        curl_slist *appended = curl_slist_append(list.value, copy.c_str());
        if (appended == nullptr) {
            return std::nullopt;
        }
        list.value = appended;
    }
    return list;
}

} // namespace

extern "C" const char *
libliui_net_result_message(libliui_result result) {
    switch (result) {
        case LIBLIUI_RESULT_OK:
            return "ok";
        case LIBLIUI_RESULT_INVALID_ARGUMENT:
            return "invalid argument";
        case LIBLIUI_RESULT_UNSUPPORTED:
            return "unsupported network operation";
        case LIBLIUI_RESULT_INVALID_STATE:
            return "invalid state";
        case LIBLIUI_RESULT_OUT_OF_MEMORY:
            return "out of memory";
        case LIBLIUI_RESULT_PLATFORM:
            return "network/platform error";
        case LIBLIUI_RESULT_INTERNAL:
            return "internal network error";
    }
    return "unknown network error";
}

namespace {

libliui_result
perform_http(const libliui_net_request *request,
             libliui_net_response *out_response,
             libliui_net_chunk_fn on_chunk, void *chunk_userdata) {
    if (out_response == nullptr ||
        out_response->struct_size < sizeof(*out_response) ||
        !valid_request(request) || request->url == nullptr ||
        request->url_length == 0) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_response->status_code = 0;
    out_response->body = nullptr;
    out_response->body_length = 0;
    out_response->headers = nullptr;
    out_response->headers_length = 0;
    if (global_init_once() != CURLE_OK) {
        return LIBLIUI_RESULT_PLATFORM;
    }
    try {
        const std::string method =
            request->method_length != 0
                ? std::string(request->method, request->method_length)
                : std::string("GET");
        const std::string url(request->url, request->url_length);
        const std::string headers =
            request->headers_length != 0
                ? std::string(request->headers, request->headers_length)
                : std::string();
        auto *handle = curl_easy_init();
        if (handle == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        CurlHandle easy(handle);
        auto header_list = request_headers(headers);
        if (!header_list) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        Capture capture;
        capture.on_chunk = on_chunk;
        capture.chunk_userdata = chunk_userdata;
        capture.easy = easy.value;
        const bool has_body = request->body_length != 0;
        const std::uint32_t timeout =
            request->timeout_ms != 0 ? request->timeout_ms
                                     : default_timeout_ms;
        curl_easy_setopt(easy.value, CURLOPT_URL, url.c_str());
        curl_easy_setopt(easy.value, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(easy.value, CURLOPT_TIMEOUT_MS,
                         static_cast<long>(timeout));
        curl_easy_setopt(easy.value, CURLOPT_CONNECTTIMEOUT_MS,
                         static_cast<long>(std::min<std::uint32_t>(timeout, 10000u)));
        curl_easy_setopt(easy.value, CURLOPT_FOLLOWLOCATION,
                         request->follow_redirects ? 1L : 0L);
        TransferCancel cancel{};
        if (request->struct_size >= sizeof(*request) &&
            request->cancel != nullptr) {
            cancel.callback = request->cancel;
            cancel.userdata = request->cancel_userdata;
        }
        if (cancel.callback != nullptr) {
            curl_easy_setopt(easy.value, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(easy.value, CURLOPT_XFERINFOFUNCTION,
                             transfer_progress);
            curl_easy_setopt(easy.value, CURLOPT_XFERINFODATA, &cancel);
        } else {
            curl_easy_setopt(easy.value, CURLOPT_NOPROGRESS, 1L);
        }
        if (request->follow_redirects) {
            curl_easy_setopt(easy.value, CURLOPT_MAXREDIRS, 5L);
        }
        curl_easy_setopt(easy.value, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(easy.value, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(easy.value, CURLOPT_WRITEFUNCTION, write_body);
        curl_easy_setopt(easy.value, CURLOPT_WRITEDATA, &capture);
        curl_easy_setopt(easy.value, CURLOPT_HEADERFUNCTION, write_headers);
        curl_easy_setopt(easy.value, CURLOPT_HEADERDATA, &capture);
        if (header_list->value != nullptr) {
            curl_easy_setopt(easy.value, CURLOPT_HTTPHEADER,
                             header_list->value);
        }
        curl_easy_setopt(easy.value, CURLOPT_CUSTOMREQUEST, method.c_str());
        const bool sends_body = has_body || method == "POST" ||
                                method == "PUT" || method == "PATCH";
        if (sends_body) {
            curl_easy_setopt(easy.value, CURLOPT_POSTFIELDS,
                             has_body ? request->body : "");
            curl_easy_setopt(easy.value, CURLOPT_POSTFIELDSIZE_LARGE,
                             static_cast<curl_off_t>(request->body_length));
        }
        if (method == "HEAD") {
            curl_easy_setopt(easy.value, CURLOPT_NOBODY, 1L);
        }
        const CURLcode perform_result = curl_easy_perform(easy.value);
        if (capture.oom) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        // 主动短路（上层收到 [DONE]/流内 error 后 on_chunk 返回 false）：libcurl 返回
        // CURLE_WRITE_ERROR，按正常完成处理并返回已收响应，不误报断流（libcurl 官方语义）。
        const bool short_circuited =
            capture.chunk_failed && perform_result == CURLE_WRITE_ERROR;
        if (capture.chunk_failed && !short_circuited) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        if (perform_result != CURLE_OK && !short_circuited) {
            if (perform_result == CURLE_URL_MALFORMAT) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (perform_result == CURLE_UNSUPPORTED_PROTOCOL) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            if (perform_result == CURLE_OUT_OF_MEMORY) {
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
            return LIBLIUI_RESULT_PLATFORM;
        }
        long status = 0;
        (void)curl_easy_getinfo(easy.value, CURLINFO_RESPONSE_CODE, &status);
        if (capture.body.size() >
                std::numeric_limits<std::uint32_t>::max() ||
            capture.headers.size() >
                std::numeric_limits<std::uint32_t>::max()) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        void *body = std::malloc(capture.body.size() + 1);
        void *response_headers = std::malloc(capture.headers.size() + 1);
        if (body == nullptr || response_headers == nullptr) {
            std::free(body);
            std::free(response_headers);
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(body, capture.body.data(), capture.body.size());
        static_cast<char *>(body)[capture.body.size()] = '\0';
        std::memcpy(response_headers, capture.headers.data(),
                    capture.headers.size());
        static_cast<char *>(response_headers)[capture.headers.size()] = '\0';
        out_response->status_code = static_cast<std::uint32_t>(status);
        out_response->body = body;
        out_response->body_length =
            static_cast<std::uint32_t>(capture.body.size());
        out_response->headers = response_headers;
        out_response->headers_length =
            static_cast<std::uint32_t>(capture.headers.size());
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

} // namespace

extern "C" libliui_result
libliui_net_http_perform(const libliui_net_request *request,
                         libliui_net_response *out_response) {
    return perform_http(request, out_response, nullptr, nullptr);
}

extern "C" libliui_result
libliui_net_http_stream(const libliui_net_stream_request *request,
                        libliui_net_response *out_response) {
    if (request == nullptr ||
        request->struct_size < sizeof(*request) ||
        request->request == nullptr || request->on_chunk == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return perform_http(request->request, out_response,
                        request->on_chunk, request->userdata);
}

extern "C" void
libliui_net_response_destroy(libliui_net_response *response) {
    if (response == nullptr) {
        return;
    }
    std::free(response->body);
    std::free(response->headers);
    response->body = nullptr;
    response->body_length = 0;
    response->headers = nullptr;
    response->headers_length = 0;
    response->status_code = 0;
}
