#version 450

// Showcase Forward+ sky pass: passes the opaque color where the depth prepass
// hit geometry, samples the baked sky cube where depth == 1 (the far plane).
// set 0: camera; set 1: b0 hdrColor, b1 depth, b2 sky cube.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"

layout(set = 1, binding = 0) uniform sampler2D   uHdrColor;
layout(set = 1, binding = 1) uniform sampler2D   uDepth;
layout(set = 1, binding = 2) uniform samplerCube uSkyCube;

void main() {
    if (texture(uDepth, vUV).r < 1.0) {
        outColor = vec4(texture(uHdrColor, vUV).rgb, 1.0);
        return;
    }
    vec4 farPoint = inverse(camera.proj * camera.view) * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 dir = normalize(farPoint.xyz / farPoint.w - camera.camPos.xyz);
    outColor = vec4(texture(uSkyCube, dir).rgb, 1.0);
}
