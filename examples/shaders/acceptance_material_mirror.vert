#version 450

layout(set = 1, binding = 0, std140) uniform MaterialUbo {
    vec4 params;
} ubo;

layout(location = 0) out vec2 v_uv;

void main() {
    vec2 p = vec2(float(gl_VertexIndex & 1u),
                  float((gl_VertexIndex >> 1u) & 1u));
    v_uv = vec2(ubo.params.x > 0.5 ? 1.0 - p.x : p.x, p.y);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
