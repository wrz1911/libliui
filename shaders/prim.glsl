// Derived from Lyren (MIT, Copyright (c) 2026 huxint); see NOTICE.md.
// Shared by ui.vert and ui.frag; must match gfx::Prim.
#extension GL_EXT_buffer_reference : require

const uint KIND_RECT = 0u;
const uint KIND_SHADOW = 1u;
const uint KIND_GLYPH = 2u;
const uint KIND_IMAGE = 3u;
const uint KIND_ARC = 4u;
const uint KIND_WAVE = 5u;
const uint KIND_MASK_SHADOW = 6u;
const uint KIND_MASK_GRADIENT = 7u;
const uint KIND_MASK_RADIAL_GRADIENT = 8u;
const uint KIND_MASK_IMAGE = 9u;
const uint KIND_MASKED_LAYER = 10u;
const uint KIND_FILTERED_LAYER = 11u;
const uint KIND_PRESENT = 12u;
const uint KIND_MASK_CONIC_GRADIENT = 13u;
const uint FLAG_GRADIENT = 1u;
const uint FLAG_CUTOUT = 2u;
const uint FLAG_HGRADIENT = 4u;
const uint FLAG_SHIMMER = 8u;
const uint FLAG_ALPHA_MASK = 16u;
const uint FLAG_GRADIENT_LUT = 2048u;
const uint FLAG_IMAGE_TILE = 4096u;
const uint FLAG_IMAGE_TILE_X = 16384u;
const uint FLAG_IMAGE_TILE_Y = 32768u;
const uint FLAG_PATTERN = 65536u;
const uint FLAG_PATTERN_REPEAT_X = 131072u;
const uint FLAG_PATTERN_REPEAT_Y = 262144u;
const uint FLAG_SOURCE_COLOR_SPACE_SHIFT = 8u;

struct Prim {
    vec4 rect;   // x, y, w, h in buffer pixels
    vec4 clip;   // x0, y0, x1, y1
    vec4 uv;     // u0, v0, u1, v1; wave: x played width in buffer pixels
    uvec4 info;  // x kind, y texture, z flags
    vec4 color;  // premultiplied
    vec4 color2; // premultiplied border colour or gradient end
    vec4 radii;  // top-left, top-right, bottom-right, bottom-left; wave: x pluck position, y its height, z its width
    vec4 params; // rect: x border width (or with FLAG_SHIMMER: xy axis / half-width, z centre / half-width), w angle;
                 // shadow: y sigma, w angle; image: w angle (clockwise radians about centre);
                 // arc: thickness, start, sweep; wave: thickness, amplitude, wavelength, phase;
                 // glyph with FLAG_GRADIENT: wipe x, half its width;
                 // mask_shadow: x blur radius, radii: x padding, z/w source size
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Prims {
    Prim p[];
};
layout(push_constant) uniform PC {
    Prims prims;
    vec2 screen;
}
pc;
