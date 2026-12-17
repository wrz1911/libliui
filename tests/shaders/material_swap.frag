#version 450
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 0) uniform sampler2D textures[];
layout(push_constant) uniform PC {
    vec4 params;
    uint source_index;
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    vec4 color = texture(textures[nonuniformEXT(pc.source_index)], v_uv);
    out_color = vec4(color.b, color.g, color.r, color.a) * pc.params;
}
