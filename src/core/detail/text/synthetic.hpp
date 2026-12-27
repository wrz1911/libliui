// Synthetic oblique/bold outline helpers shared by the glyph atlas and text
// outlines. Internal only.
#pragma once

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#include "text/style.hpp"

namespace libliui::text {

    // Oblique shear (~12 degrees) for faces that have no real italic face.
    inline constexpr float synthetic_italic_shear = 0.2126f;

    // Applies the synthetic horizontal shear in place. Emboldening is applied
    // by the caller because scaled slots (FT_GlyphSlot_Embolden) and unscaled
    // outlines (FT_Outline_Embolden with upem/24) use different units.
    inline void apply_synthetic_shear(FT_Outline &outline,
                                      std::uint8_t synthetic) noexcept {
        if ((synthetic & synthetic_italic) == 0) {
            return;
        }
        const FT_Matrix matrix{
            0x10000,
            static_cast<FT_Fixed>(synthetic_italic_shear * 65536.0f),
            0,
            0x10000,
        };
        FT_Outline_Transform(&outline, &matrix);
    }

} // namespace libliui::text
