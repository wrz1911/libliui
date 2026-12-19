#version 450
// Stencil pass geometry: positions are already in clip space.
layout(location = 0) in vec2 position;
void main() {
    gl_Position = vec4(position, 0.0, 1.0);
}
