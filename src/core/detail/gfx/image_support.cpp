// libliui-specific implementation of the Lyren gfx::downscale interface;
// Lyren is Copyright (c) 2026 huxint, MIT. See NOTICE.md and licenses/lyren-MIT.txt.

#include "gfx/image.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace libliui::gfx {

// Minimal area-averaged downscaler for colour glyph bitmaps. The image
// decoder/encoder path is not part of the first library slice.
Image downscale(const Image &src, uint32_t w, uint32_t h) {
    if (w == src.w && h == src.h) {
        return src;
    }
    Image out{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4)};
    if (src.w == 0 || src.h == 0 || w == 0 || h == 0) {
        return out;
    }
    const double sx = static_cast<double>(src.w) / static_cast<double>(w);
    const double sy = static_cast<double>(src.h) / static_cast<double>(h);
    for (uint32_t y = 0; y < h; ++y) {
        const double y0 = y * sy;
        const double y1 = y0 + sy;
        for (uint32_t x = 0; x < w; ++x) {
            const double x0 = x * sx;
            const double x1 = x0 + sx;
            double acc[4]{};
            double area = 0;
            const uint32_t yy_end = std::min<uint32_t>(src.h, static_cast<uint32_t>(std::ceil(y1)));
            const uint32_t xx_end = std::min<uint32_t>(src.w, static_cast<uint32_t>(std::ceil(x1)));
            for (uint32_t yy = static_cast<uint32_t>(y0); yy < yy_end; ++yy) {
                const double wy = std::min(y1, yy + 1.0) - std::max(y0, static_cast<double>(yy));
                for (uint32_t xx = static_cast<uint32_t>(x0); xx < xx_end; ++xx) {
                    const double wx = std::min(x1, xx + 1.0) - std::max(x0, static_cast<double>(xx));
                    const double weight = wx * wy;
                    const uint8_t *p = &src.px[(static_cast<size_t>(yy) * src.w + xx) * 4];
                    for (size_t c = 0; c < 4; ++c) {
                        acc[c] += p[c] * weight;
                    }
                    area += weight;
                }
            }
            uint8_t *o = &out.px[(static_cast<size_t>(y) * w + x) * 4];
            for (size_t c = 0; c < 4; ++c) {
                o[c] = area > 0 ? static_cast<uint8_t>(std::lround(acc[c] / area)) : 0;
            }
        }
    }
    return out;
}

} // namespace libliui::gfx
