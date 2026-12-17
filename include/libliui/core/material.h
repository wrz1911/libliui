#pragma once

#include <stddef.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_core_material libliui_core_material;

/*
 * Material v0 is a custom Vulkan fragment shader used as an offscreen Layer
 * filter. The fixed vertex stage supplies v_uv (top-left origin). The fragment
 * shader must use the framework's pipeline layout:
 *   set 0 binding 0: sampler2D textures[];
 *   push constant: struct { vec4 params; uint source_index; };
 *   final output: vec4 premultiplied color.
 * The shader can sample the source layer with
 * textures[nonuniformEXT(pc.source_index)] (GL_EXT_nonuniform_qualifier).
 * fragment_spirv must be a valid SPIR-V module for the active Vulkan 1.3
 * device and compile for the R16G16B16A16_SFLOAT render target. Material
 * creation requires an active Canvas. A Material must outlive the render
 * passes that reference it; Layer stores a MaterialId, so destroying the
 * Material before a pending Layer filter silently drops that filter. Destroy
 * waits for the renderer before releasing the pipeline.
 */
LIBLIUI_API libliui_result
libliui_core_material_create(libliui_core_canvas *canvas,
                             const uint8_t *fragment_spirv,
                             size_t fragment_spirv_size,
                             libliui_core_material **out_material);
LIBLIUI_API void
libliui_core_material_destroy(libliui_core_material *material);
/*
 * Sets the shader's `params` push-constant vector. Values must be finite;
 * default is (1, 1, 1, 1). Parameters are per material and affect every render
 * pass using that material.
 */
LIBLIUI_API libliui_result
libliui_core_material_set_params(libliui_core_material *material,
                                 const float params[4]);

#ifdef __cplusplus
}
#endif
