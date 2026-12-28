#version 450

// Showcase post pass (before the Khronos PBR Neutral tonemap): adds the
// blurred bloom to the HDR image. Scene exposure is normalised when the HDRI
// and light intensities are set up, so this pass only blends the glow; no
// tint, vignette or contrast grade is applied (keeps the PBR colours faithful).

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uHdrFinal;
layout(set = 0, binding = 1) uniform sampler2D uBloom;

const float kBloomStrength = 0.62;

void main() {
    vec3 hdr = texture(uHdrFinal, vUV).rgb;
    // The bloom chain keeps its quarter-resolution result in the top-left
    // quarter of a full-resolution target: sample that region and let bilinear
    // filtering upsample it.
    vec2 bloomUV = vUV * 0.25;
    vec3 bloom = texture(uBloom, bloomUV).rgb;
    outColor = vec4(hdr + bloom * kBloomStrength, 1.0);
}
