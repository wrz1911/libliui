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
    vec4 source = texture(textures[nonuniformEXT(pc.source_index)], v_uv);
    vec4 extra = texture(textures[nonuniformEXT(pc.extra_texture0)], v_uv);
    out_color = extra * source.a * pc.params;
}
