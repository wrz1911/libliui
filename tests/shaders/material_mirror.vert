#version 450

layout(location = 0) out vec2 v_uv;

void main() {
    vec2 p = vec2(float(gl_VertexIndex & 1u), float((gl_VertexIndex >> 1u) & 1u));
    v_uv = vec2(1.0 - p.x, p.y);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
