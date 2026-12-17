#version 450
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 0) uniform sampler2D textures[];
layout(push_constant) uniform PC {
    vec4 params;
    uint source_index;
    float extra0;
    float extra1;
    float extra2;
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    vec4 source = texture(textures[nonuniformEXT(pc.source_index)], v_uv);
    out_color = vec4(pc.extra0, pc.extra1, pc.extra2, 1.0) * source.a * pc.params;
}
