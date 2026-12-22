#pragma once

#include <stddef.h>
#include <stdint.h>

#include "libliui/core/canvas.h"
#include "libliui/core/image.h"
#include "libliui/core/error.h"
#include "libliui/core/export.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libliui_core_material libliui_core_material;

/*
 * Material v0 is a custom Vulkan fragment shader used as an offscreen Layer
 * filter. By default a fixed vertex stage supplies v_uv (top-left origin);
 * libliui_core_material_create_with_vertex can replace that stage with a
 * custom 4-vertex triangle-strip vertex shader. The fragment shader must use
 * the framework's pipeline layout:
 *   set 0 binding 0: sampler2D textures[];
 *   push constant: struct { vec4 params; uint source_index; };
 *     The framework's push block also carries float extra0, extra1 and
 *     extra2 at byte offsets 20, 24 and 28, four uint texture indices
 *     extra_texture0..3 at offsets 32, 36, 40 and 44, and four vec4 uniform
 *     slots uniform0..3 at offsets 48 through 111. Shaders may ignore the
 *     extra fields or declare the ones they use; the block is 112 bytes.
 *   set 1 binding 0: a 256-byte per-material std140 uniform buffer,
 *     exposed to the vertex and fragment stages; shaders may declare their
 *     own block layout and read data uploaded with
 *     libliui_core_material_set_uniform_buffer.
 *   final output: vec4 premultiplied color.
 * Current v0 limits: at most 4 extra texture slots (0..3); at most 256 live
 * Material handles per Renderer (dynamic uniform-buffer slots); the global
 * texture array holds 1024 images; the push block is 112 bytes and the
 * per-material uniform buffer is 256 bytes; the target is one
 * R16G16B16A16_SFLOAT attachment. Material filter Layers must use
 * LIBLIUI_CORE_COLOR_SPACE_LINEAR_BT2020. Destroyed MaterialIds are not
 * reused.
 * The shader can sample the source layer with
 * textures[nonuniformEXT(pc.source_index)] (GL_EXT_nonuniform_qualifier).
 * fragment_spirv must be a valid SPIR-V module for the active Vulkan 1.3
 * device and compile for the R16G16B16A16_SFLOAT render target. Material
 * creation requires an active Canvas. A Material handle may be destroyed after
 * the draw call that uses it returns; its uniform slot is released only after
 * that frame's submission completes, and the cached pipeline remains owned by
 * the renderer. A Layer
 * stores a MaterialId, so a layer that will be drawn again must clear or
 * replace its material before the Material is destroyed. A Vulkan device-loss
 * recovery invalidates existing material handles; destroy remains safe, while
 * setters return INVALID_STATE.
 */
LIBLIUI_API libliui_result
libliui_core_material_create(libliui_core_canvas *canvas,
                             const uint8_t *fragment_spirv,
                             size_t fragment_spirv_size,
                             libliui_core_material **out_material);
/*
 * Same as material_create, but a custom vertex shader replaces the fixed
 * full-screen vertex stage. The filter pass draws one 4-vertex triangle strip
 * with no vertex buffers; the vertex shader may derive geometry and v_uv from
 * gl_VertexIndex and read the filter push constants (the descriptor set is
 * fragment-stage, so texture sampling is fragment-only; vertex shaders can
 * read push constants and the per-material uniform buffer). It must output the
 * interface expected by its fragment shader. Material creation requires an
 * active Canvas.
 */
LIBLIUI_API libliui_result
libliui_core_material_create_with_vertex(
    libliui_core_canvas *canvas,
    const uint8_t *vertex_spirv, size_t vertex_spirv_size,
    const uint8_t *fragment_spirv, size_t fragment_spirv_size,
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
/*
 * Sets three additional scalar shader parameters (extra0, extra1, extra2).
 * Values must be finite; default is (1, 1, 1). They occupy the framework push
 * constant block's existing padding, so the pipeline layout does not change.
 */
LIBLIUI_API libliui_result
libliui_core_material_set_extra_params(libliui_core_material *material,
                                       const float params[3]);
/*
 * Binds an Image to material texture slot 0..3; the shader reads the id from
 * extra_texture<slot> and samples textures[nonuniformEXT(id)]. Passing NULL
 * clears the slot. The image must outlive every render pass using this
 * material. Slot changes take effect on the next material filter pass.
 */
LIBLIUI_API libliui_result
libliui_core_material_set_texture(libliui_core_material *material,
                                  uint32_t slot,
                                  const libliui_core_image *image);
/*
 * Sets one of four vec4 uniform slots (uniform0..uniform3) in the material
 * push block. Values must be finite; defaults are (0, 0, 0, 0).
 */
LIBLIUI_API libliui_result
libliui_core_material_set_uniform(libliui_core_material *material,
                                  uint32_t slot,
                                  const float values[4]);
/*
 * Uploads the material's 256-byte uniform buffer (set 1, binding 0, std140).
 * value_count is the number of floats (at most 64); the buffer is zero-padded
 * after the supplied prefix. Values must be finite. The buffer is available to
 * the vertex and fragment stages of material filter passes.
 */
LIBLIUI_API libliui_result
libliui_core_material_set_uniform_buffer(libliui_core_material *material,
                                         const float *values,
                                         size_t value_count);

#ifdef __cplusplus
}
#endif
