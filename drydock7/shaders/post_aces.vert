#version 300 es
precision highp float;

out vec2 vUv;

// Zero-VBO fullscreen triangle driven purely by gl_VertexID (0, 1, 2)
void main() {
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    vUv = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
