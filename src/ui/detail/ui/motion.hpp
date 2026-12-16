// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: namespace cleanup, generic theme integration, application i18n removed.
// See NOTICE.md, docs/PROVENANCE.md and src/ui/detail/LYREN-EXTRACT.md.

#pragma once

namespace libliui::ui {

    // CSS-style cubic-bezier timing curve through (0,0), (x1,y1), (x2,y2), (1,1).
    struct Bezier {
        float x1, y1, x2, y2;
        // Eased value for time fraction t in 0..1.
        float operator()(float t) const;
    };

    // Spring motion: response is the time to cover 99% of a step, in seconds. With bounce (0..1) it overshoots a
    // little and settles back; 0 is critically damped.
    struct Spring {
        double value = 0, velocity = 0;
        void advance(double target, double dt, double response, double bounce = 0);
    };

    namespace ease {
        inline constexpr Bezier standard{0.2f, 0, 0, 1};          // hover, toggles, sliding indicators
        inline constexpr Bezier emphasized{0.05f, 0.7f, 0.1f, 1}; // things arriving: pages, popups, panels
        inline constexpr Bezier exit{0.3f, 0, 0.8f, 0.15f};       // things leaving
        inline constexpr Bezier linear{0, 0, 1, 1};
    } // namespace ease

} // namespace libliui::ui
