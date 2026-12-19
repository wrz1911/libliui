#version 460
// Built-in Layer filter for Paint color-matrix. The source is premultiplied
// working-space color; the matrix is applied to straight RGBA and the result
// is clamped and re-premultiplied.
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 0) uniform sampler2D textures[];
layout(set = 1, binding = 0, std140) uniform ColorMatrix {
    vec4 rows[4];
    vec4 offset;
} ubo;

layout(push_constant) uniform PC {
    vec4 params;
    uint source_index;
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    vec4 source = texture(textures[nonuniformEXT(pc.source_index)], v_uv);
    float alpha = source.a;
    vec3 rgb = alpha > 1.0e-5 ? source.rgb / alpha : vec3(0.0);
    vec4 c = vec4(rgb, alpha);
    vec4 result = vec4(dot(ubo.rows[0], c), dot(ubo.rows[1], c),
                       dot(ubo.rows[2], c), dot(ubo.rows[3], c)) +
                  ubo.offset;
    result = clamp(result, vec4(0.0), vec4(1.0));
    result.rgb *= result.a;
    out_color = result;
}
