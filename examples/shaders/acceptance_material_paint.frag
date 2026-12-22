#version 450
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 0) uniform sampler2D textures[];
layout(push_constant) uniform PC {
    vec4 params;
    uint source_index;
    float extra0;
    float extra1;
    float extra2;
    uint extra_texture0;
    uint extra_texture1;
    uint extra_texture2;
    uint extra_texture3;
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    float coverage =
        texture(textures[nonuniformEXT(pc.source_index)], v_uv).a;
    vec4 tint =
        texture(textures[nonuniformEXT(pc.extra_texture0)], vec2(0.5, 0.5));
    out_color = vec4(tint.rgb * pc.params.rgb, 1.0) * coverage;
}
