#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

#include "core/base64.hpp"
#include "libliui/desktop/desktop.h"
#include "libliui/image/image.h"
#include "session_store.hpp"

namespace {

int benchmark_scale = 1;

void fail(const char *message) {
    std::fprintf(stderr, "benchmark failed: %s\n", message);
    std::exit(1);
}

template <typename Fn>
void measure(const char *name, int iterations, Fn &&fn,
             int warmup = 1) {
    iterations *= benchmark_scale;
    for (int index = 0; index < warmup; ++index) {
        fn();
    }
    const auto start = std::chrono::steady_clock::now();
    for (int index = 0; index < iterations; ++index) {
        fn();
    }
    const auto end = std::chrono::steady_clock::now();
    const double ms =
        std::chrono::duration<double, std::milli>(end - start).count();
    std::printf("%-34s iterations=%-4d %9.3f ms/iter\n", name,
                iterations, ms / iterations);
}

std::vector<std::uint8_t> desktop_frame(std::uint32_t width,
                                         std::uint32_t height) {
    std::vector<std::uint8_t> pixels(
        static_cast<std::size_t>(width) * height * 4u);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t index =
                (static_cast<std::size_t>(y) * width + x) * 4u;
            const std::uint32_t value =
                (x * 13u + y * 7u + ((x ^ y) * 3u)) & 0xffu;
            pixels[index + 0] = static_cast<std::uint8_t>(value);
            pixels[index + 1] =
                static_cast<std::uint8_t>((value * 3u + 17u) & 0xffu);
            pixels[index + 2] =
                static_cast<std::uint8_t>((value * 5u + 29u) & 0xffu);
            pixels[index + 3] = 0xffu;
        }
    }
    return pixels;
}

void benchmark_desktop() {
    constexpr std::uint32_t width = 2560;
    constexpr std::uint32_t height = 1440;
    const auto pixels = desktop_frame(width, height);

    const auto run = [&](const char *name, std::uint32_t encoding,
                         std::uint32_t max_width,
                         std::uint32_t max_height, int iterations) {
        libliui_desktop_encode_options options{};
        options.struct_size = sizeof(options);
        options.encoding = encoding;
        options.max_width = max_width;
        options.max_height = max_height;
        options.quality = 85;
        measure(
            name, iterations,
            [&] {
                libliui_desktop_encoded_image image{};
                image.struct_size = sizeof(image);
                const libliui_result result =
                    libliui_desktop_encode_bgra8(
                        pixels.data(), width, height, width * 4u,
                        &options, &image);
                if (result != LIBLIUI_RESULT_OK) {
                    fail("desktop encode");
                }
                libliui_desktop_encoded_image_free(&image);
            },
            0);
    };

    run("desktop.jpeg_preview_1280", LIBLIUI_DESKTOP_IMAGE_ENCODING_JPEG,
        1280, 720, 10);
    run("desktop.png_preview_1280", LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG,
        1280, 720, 10);
    run("desktop.jpeg_full", LIBLIUI_DESKTOP_IMAGE_ENCODING_JPEG, 0, 0,
        5);
    run("desktop.png_full", LIBLIUI_DESKTOP_IMAGE_ENCODING_PNG, 0, 0, 2);
}

void benchmark_image() {
    constexpr std::uint32_t width = 1024;
    constexpr std::uint32_t height = 1024;
    std::vector<std::uint8_t> pixels(
        static_cast<std::size_t>(width) * height * 4u);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t index =
                (static_cast<std::size_t>(y) * width + x) * 4u;
            const std::uint32_t alpha = (x + y * 3u) & 0xffu;
            const std::uint32_t red = (x * 17u + y * 5u) & 0xffu;
            const std::uint32_t green = (x * 7u + y * 19u) & 0xffu;
            const std::uint32_t blue = (x * 3u + y * 23u) & 0xffu;
            pixels[index + 0] = static_cast<std::uint8_t>(
                (red * alpha + 128u) / 255u);
            pixels[index + 1] = static_cast<std::uint8_t>(
                (green * alpha + 128u) / 255u);
            pixels[index + 2] = static_cast<std::uint8_t>(
                (blue * alpha + 128u) / 255u);
            pixels[index + 3] = static_cast<std::uint8_t>(alpha);
        }
    }
    libliui_image *image = nullptr;
    if (libliui_image_create(
            width, height, pixels.data(),
            static_cast<std::uint32_t>(pixels.size()), &image) !=
            LIBLIUI_RESULT_OK ||
        image == nullptr) {
        fail("image create");
    }

    libliui_image_buffer encoded{};
    encoded.struct_size = sizeof(encoded);
    if (libliui_image_encode_png(image, &encoded) !=
            LIBLIUI_RESULT_OK ||
        encoded.data == nullptr) {
        fail("image encode warmup");
    }
    measure(
        "image.png_encode_1024", 5,
        [&] {
            libliui_image_buffer buffer{};
            buffer.struct_size = sizeof(buffer);
            if (libliui_image_encode_png(image, &buffer) !=
                LIBLIUI_RESULT_OK) {
                fail("image encode");
            }
            libliui_image_buffer_destroy(&buffer);
        },
        0);
    measure(
        "image.png_decode_1024", 5,
        [&] {
            libliui_image *decoded = nullptr;
            if (libliui_image_decode_png(encoded.data, encoded.length,
                                         &decoded) !=
                    LIBLIUI_RESULT_OK ||
                decoded == nullptr) {
                fail("image decode");
            }
            libliui_image_destroy(decoded);
        },
        0);
    libliui_image_buffer_destroy(&encoded);
    libliui_image_destroy(image);
}

void benchmark_base64() {
    std::string raw(1u << 20, 'x');
    for (std::size_t index = 0; index < raw.size(); ++index) {
        raw[index] = static_cast<char>(
            (static_cast<unsigned>(index) * 17u + 3u) & 0xffu);
    }
    const std::string encoded = libliui::base64::encode(raw);
    if (encoded.empty()) {
        fail("base64 encode warmup");
    }
    measure(
        "base64.encode_1MiB", 30,
        [&] {
            if (libliui::base64::encode(raw).empty()) {
                fail("base64 encode");
            }
        },
        0);
    measure(
        "base64.decode_1MiB", 30,
        [&] {
            if (!libliui::base64::decode(encoded)) {
                fail("base64 decode");
            }
        },
        0);
}

void benchmark_artifacts() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("libliui-local-opt-bench-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove_all(root, error);
    auto opened = jing::SessionStore::open(root.string());
    if (!opened) {
        fail("open session store");
    }
    jing::SessionStore store = std::move(*opened);
    if (!store.create_new()) {
        fail("create benchmark session");
    }
    std::string payload(1u << 20, 'a');
    for (std::size_t index = 0; index < payload.size(); ++index) {
        payload[index] =
            static_cast<char>((static_cast<unsigned>(index) * 29u + 7u) &
                              0xffu);
    }
    const auto stored = store.put_artifact(payload, "text/plain");
    if (!stored) {
        fail("artifact first put");
    }
    const std::string container = stored->id;
    measure(
        "artifact.put_new_1MiB", 1,
        [&] {
            std::string unique = payload;
            unique[0] = static_cast<char>(unique[0] + 1);
            const auto artifact =
                store.put_artifact(unique, "text/plain");
            if (!artifact) {
                fail("artifact new put");
            }
        },
        0);
    measure(
        "artifact.dedup_1MiB", 30,
        [&] {
            const auto artifact =
                store.put_artifact(payload, "text/plain");
            if (!artifact || artifact->id.empty()) {
                fail("artifact dedup");
            }
        },
        0);
    measure(
        "artifact.read_1MiB", 10,
        [&] {
            const auto data =
                store.read_artifact(container, 0, payload.size());
            if (!data || *data != payload) {
                fail("artifact read");
            }
        },
        0);
    std::filesystem::remove_all(root, error);
}

} // namespace

int main(int argc, char **argv) {
    int scale = 1;
    for (int index = 1; index < argc; ++index) {
        if (std::string_view(argv[index]) == "--scale" &&
            index + 1 < argc) {
            scale = std::max(1, std::atoi(argv[++index]));
        }
    }
    benchmark_scale = scale;
    try {
        std::printf("libliui local optimization benchmark\n");
        benchmark_base64();
        benchmark_desktop();
        benchmark_image();
        benchmark_artifacts();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "benchmark exception: %s\n", error.what());
        return 1;
    }
    return 0;
}
