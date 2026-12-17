#version 450

// Fixed fullscreen vertex stage for Material fragment shaders. Kept separate
// from ui.vert so material authors do not depend on the Prim push-constant ABI.
layout(location = 0) out vec2 v_uv;

void main() {
    vec2 p = vec2(float(gl_VertexIndex & 1u), float((gl_VertexIndex >> 1u) & 1u));
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
