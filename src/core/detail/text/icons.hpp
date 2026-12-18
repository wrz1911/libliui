// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: namespace cleanup, application icon accessor removed, runtime icon registry added.

#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace libliui::text {

    // Bespoke rounded SVGs embedded from assets/icons (see CMakeLists.txt).
    struct IconSource {
        const char *name;
        const char *svg;
    };
    extern const IconSource icon_sources[];
    extern const std::size_t icon_source_count;

    // Rasterizes an icon to a size×size coverage bitmap; false if no icon has that name. A "-fill" suffix uses a
    // dedicated filled variant when present, or fills the base outline.
    bool rasterize_icon(std::string_view name, int size, std::vector<uint8_t> &coverage);

    // Rasterizes a full-color SVG into big-endian ARGB32 (StatusNotifierItem IconPixmap format).
    bool rasterize_svg_argb(std::string_view svg, int size, std::vector<uint8_t> &argb);

    // Runtime icon registry. Registered names override the compiled generic set.
    // Icons are cached by rendered size; registry changes invalidate cache
    // entries so later draws rasterize the new SVG.
    bool register_icon(std::string_view name, std::string_view svg);
    bool unregister_icon(std::string_view name);
    std::uint64_t icon_registry_revision() noexcept;

} // namespace libliui::text
