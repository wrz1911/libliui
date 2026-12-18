#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "gfx/color.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "color pipeline test: %s\n", message);
    }
}

bool near(float actual, float expected, float tolerance = 0.0005f) {
    return std::abs(actual - expected) <= tolerance;
}

bool near_rgb(const std::array<float, 3> &actual,
              const std::array<float, 3> &expected,
              float tolerance = 0.0005f) {
    return near(actual[0], expected[0], tolerance) &&
           near(actual[1], expected[1], tolerance) &&
           near(actual[2], expected[2], tolerance);
}

} // namespace

int color_pipeline_failures() {
    using libliui::gfx::OutputColorSpace;
    using libliui::gfx::decode_output_color;
    using libliui::gfx::encode_output_color;
    using libliui::gfx::output_luminance_nits;
    using libliui::gfx::srgb_decode_component;
    using libliui::gfx::srgb_encode_component;

    check(near(srgb_decode_component(0.0f), 0.0f),
          "sRGB decode black");
    check(near(srgb_decode_component(1.0f), 1.0f),
          "sRGB decode white");
    check(near(srgb_decode_component(0.5f), 0.21404114f),
          "sRGB decode mid gray");
    check(near(srgb_encode_component(srgb_decode_component(0.37f)),
               0.37f),
          "sRGB encode/decode round trip");

    check(near_rgb(encode_output_color({1.0f, 1.0f, 1.0f},
                                       OutputColorSpace::srgb),
                   {1.0f, 1.0f, 1.0f}),
          "sRGB output is identity");
    check(near_rgb(encode_output_color({0.5f, 0.5f, 0.5f},
                                       OutputColorSpace::scrgb_linear),
                   {0.5431294f, 0.5431294f, 0.5431294f}),
          "scRGB mid gray uses 203-nit reference white");
    check(near_rgb(encode_output_color({1.0f, 1.0f, 1.0f},
                                       OutputColorSpace::bt2100_pq),
                   {0.5806889f, 0.5806889f, 0.5806889f}),
          "BT.2100 PQ white uses 203-nit reference white");
    check(near_rgb(encode_output_color({1.0f, 0.0f, 0.0f},
                                       OutputColorSpace::bt2100_pq),
                   {0.5325460f, 0.3270232f, 0.2200693f}),
          "BT.2100 PQ red");
    check(near_rgb(encode_output_color({1.0f, 0.0f, 0.0f},
                                       OutputColorSpace::display_p3),
                   {0.9149899f, 0.2126942f, 0.1572590f}),
          "Display P3 red");
    check(near_rgb(encode_output_color({0.5f, 0.5f, 0.5f},
                                       OutputColorSpace::display_p3),
                   {0.4962272f, 0.4962272f, 0.4962272f}),
          "Display P3 neutral gray");

    const std::array<std::array<float, 3>, 6> samples{{
        {0.0f, 0.0f, 0.0f},
        {1.0f, 1.0f, 1.0f},
        {0.5f, 0.5f, 0.5f},
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
    }};
    for (const auto &sample : samples) {
        for (const OutputColorSpace space : {
                 OutputColorSpace::srgb,
                 OutputColorSpace::scrgb_linear,
                 OutputColorSpace::bt2100_pq,
                 OutputColorSpace::display_p3}) {
            const auto encoded = encode_output_color(sample, space);
            const auto decoded = decode_output_color(encoded, space);
            check(near_rgb(decoded, sample, 0.002f),
                  "output encode/decode round trip");
            const auto working_encoded =
                libliui::gfx::encode_linear_working_color(
                    libliui::gfx::working_from_srgb(sample), space);
            check(near_rgb(working_encoded, encoded, 0.002f),
                  "linear working output matches sRGB working output");
        }
    }
    for (const OutputColorSpace space : {
             OutputColorSpace::srgb,
             OutputColorSpace::scrgb_linear,
             OutputColorSpace::bt2100_pq,
             OutputColorSpace::display_p3}) {
        const auto white =
            encode_output_color({1.0f, 1.0f, 1.0f}, space);
        check(near(output_luminance_nits(white, space), 203.0f, 0.2f),
              "white output encodes 203 cd/m²");
        const auto gray =
            encode_output_color({0.5f, 0.5f, 0.5f}, space);
        check(near(output_luminance_nits(gray, space), 43.4504f,
                   0.2f),
              "mid-gray output encodes 43.45 cd/m²");
    }
    return failures;
}
