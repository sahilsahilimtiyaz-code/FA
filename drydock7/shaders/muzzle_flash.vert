#version 300 es
precision highp float;

// Supports radial front billboard or crossed muzzle-cone quads
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;

uniform mat4 uViewProj;
uniform mat4 uModel;

out vec2 vUv;

void main() {
    vUv = aTexCoord;
    gl_Position = uViewProj * uModel * vec4(aPosition, 1.0);
}
