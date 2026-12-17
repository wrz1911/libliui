#version 450
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 0, binding = 0) uniform sampler2D textures[];
layout(set = 1, binding = 0, std140) uniform MaterialUbo {
    vec4 unused;
} ubo;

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
    vec4 uniforms[4];
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    // uniforms[0].xyz is the first row and uniforms[1].xyz the second row
    // of the inverse Canvas transform in normalized UV space.
    vec2 source_uv = vec2(
        dot(pc.uniforms[0].xyz, vec3(v_uv, 1.0)),
        dot(pc.uniforms[1].xyz, vec3(v_uv, 1.0)));
    if (source_uv.x < 0.0 || source_uv.x > 1.0 ||
        source_uv.y < 0.0 || source_uv.y > 1.0) {
        out_color = vec4(0.0);
        return;
    }
    out_color = texture(textures[nonuniformEXT(pc.source_index)], source_uv);
}
