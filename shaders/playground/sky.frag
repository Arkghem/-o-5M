#version 450

// Placeholder sky pass of O5MForwardPlusRenderer: fullscreen, set 0 = frame
// globals, set 1 = b0 hdrColor (forward-opaque), b1 depth (prepass), b2 sky
// cube. Where the prepass left the far plane the sky cube is shown, elsewhere
// the lit color passes through. Replace with pbr/sky.frag if you want the sun
// disk or an atmosphere here.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"

layout(set = 1, binding = 0) uniform sampler2D uHdrColor;
layout(set = 1, binding = 1) uniform sampler2D uDepth;
layout(set = 1, binding = 2) uniform samplerCube uSkyCube;

void main() {
    if (texture(uDepth, vUV).r < 1.0) {
        outColor = vec4(texture(uHdrColor, vUV).rgb, 1.0);
        return;
    }
    // Same ray as gbuffer_read.glsl's viewRay().
    vec4 farPoint = inverse(camera.proj * camera.view) * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 dir = normalize(farPoint.xyz / farPoint.w - camera.camPos.xyz);
    outColor = vec4(texture(uSkyCube, dir).rgb, 1.0);
}
