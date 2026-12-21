// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: public, header-only animation primitives.
// See NOTICE.md, docs/PROVENANCE.md and src/ui/detail/LYREN-EXTRACT.md.

#pragma once

#include <algorithm>
#include <cmath>

namespace libliui::ui {

// CSS-style cubic-bezier timing curve through (0,0), (x1,y1), (x2,y2), (1,1).
struct Bezier {
    float x1 = 0.0f;
    float y1 = 0.0f;
    float x2 = 1.0f;
    float y2 = 1.0f;

    // Eased value for a time fraction in [0, 1].
    inline float operator()(float t) const {
        if (!(t > 0.0f)) {
            return 0.0f;
        }
        if (!(t < 1.0f)) {
            return 1.0f;
        }
        const float cx = 3.0f * x1;
        const float bx = 3.0f * (x2 - x1) - cx;
        const float ax = 1.0f - cx - bx;
        const float cy = 3.0f * y1;
        const float by = 3.0f * (y2 - y1) - cy;
        const float ay = 1.0f - cy - by;
        const auto sample_x = [&](float u) {
            return ((ax * u + bx) * u + cx) * u;
        };
        float u = t;
        for (int i = 0; i < 8; ++i) {
            const float error = sample_x(u) - t;
            if (std::abs(error) < 1e-5f) {
                return ((ay * u + by) * u + cy) * u;
            }
            const float slope = (3.0f * ax * u + 2.0f * bx) * u + cx;
            if (std::abs(slope) < 1e-6f) {
                break;
            }
            u -= error / slope;
        }
        float lo = 0.0f;
        float hi = 1.0f;
        u = t;
        for (int i = 0; i < 32; ++i) {
            const float value = sample_x(u);
            if (std::abs(value - t) < 1e-5f) {
                break;
            }
            (value < t ? lo : hi) = u;
            u = (lo + hi) * 0.5f;
        }
        return ((ay * u + by) * u + cy) * u;
    }
};

// Spring motion: response is the time to cover 99% of a step, in seconds.
// bounce in (0, 1) slightly overshoots before settling; 0 is critically damped.
struct Spring {
    double value = 0.0;
    double velocity = 0.0;

    inline void advance(double target, double dt, double response,
                        double bounce = 0.0) {
        if (!std::isfinite(target) || !std::isfinite(response) ||
            !std::isfinite(bounce) || std::isnan(dt)) {
            return;
        }
        if (response <= 0.0 || std::isinf(dt)) {
            if (response <= 0.0 || dt > 0.0) {
                value = target;
                velocity = 0.0;
            }
            return;
        }
        if (dt <= 0.0 || (value == target && velocity == 0.0)) {
            return;
        }
        const double omega = 6.64 / response;
        const double offset = value - target;
        if (bounce <= 1e-6) {
            const double carry = velocity + omega * offset;
            const double decay = std::exp(-omega * dt);
            value = target + (offset + carry * dt) * decay;
            velocity = (velocity - omega * carry * dt) * decay;
            return;
        }
        const double zeta = 1.0 - std::min(bounce, 0.999);
        const double natural = omega / zeta;
        const double rate = zeta * natural;
        const double frequency = natural * std::sqrt(1.0 - zeta * zeta);
        const double b = (velocity + rate * offset) / frequency;
        const double decay = std::exp(-rate * dt);
        const double c = std::cos(frequency * dt);
        const double s = std::sin(frequency * dt);
        value = target + decay * (offset * c + b * s);
        velocity = decay * ((b * frequency - rate * offset) * c -
                            (offset * frequency + rate * b) * s);
    }

    [[nodiscard]] inline bool settled(double target,
                                      double epsilon = 0.002) const {
        return std::abs(target - value) < epsilon &&
               std::abs(velocity) < epsilon;
    }
};

// Host-owned target/value channel. Set the target when state changes, then
// call advance(dt) (using stored response/bounce) or advance(dt, response,
// bounce) once per frame; Scene generators and leaf callbacks can read value()
// without carrying separate progress state.
struct AnimatedValue {
    Spring spring;
    double target = 0.0;
    double response = 0.22;
    double bounce = 0.0;

    inline void snap(double value) noexcept {
        target = value;
        spring.value = value;
        spring.velocity = 0.0;
    }

    inline void set_target(double value) noexcept {
        if (std::isfinite(value)) {
            target = value;
        }
    }

    inline void advance(double dt, double response, double bounce = 0.0) {
        spring.advance(target, dt, response, bounce);
    }

    inline void advance(double dt) {
        spring.advance(target, dt, response, bounce);
    }

    [[nodiscard]] inline double value() const noexcept {
        return spring.value;
    }

    [[nodiscard]] inline bool settled(double epsilon = 0.002) const {
        return spring.settled(target, epsilon);
    }
};

namespace ease {
inline constexpr Bezier standard{0.2f, 0.0f, 0.0f, 1.0f};
inline constexpr Bezier emphasized{0.05f, 0.7f, 0.1f, 1.0f};
inline constexpr Bezier exit{0.3f, 0.0f, 0.8f, 0.15f};
inline constexpr Bezier linear{0.0f, 0.0f, 1.0f, 1.0f};
} // namespace ease

} // namespace libliui::ui
