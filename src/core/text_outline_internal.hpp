#pragma once

#include <cstdint>

#include "libliui/core/canvas.h"
#include "libliui/core/path.h"
#include "libliui/core/text_layout.h"

namespace libliui::core::detail {
    libliui_result outline_text_runs(
        libliui_core_canvas *canvas, float x, float y,
        const libliui_core_text_run *runs, std::uint32_t run_count,
        float max_width, libliui_core_path *out_path);
    libliui_result outline_text_runs_supported(
        libliui_core_canvas *canvas,
        const libliui_core_text_run *runs, std::uint32_t run_count,
        float max_width, bool *out_supported);
}
