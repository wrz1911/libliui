#version 450
// A single oversized triangle covers the mask viewport.
void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1u) & 2u),
                  float(gl_VertexIndex & 2u));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
