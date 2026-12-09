#version 450

// Tonemap: the HDR scene (hdrFinal, the output of lighting-points) to the
// swapchain. Skeleton only -- the exposure and the curve are yours.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uHdrFinal;

const float startCompression = 0.8 - 0.04; // 0.76
const float desaturation = 0.15;
void main() {
    vec3 hdr = texture(uHdrFinal, vUV).rgb;
    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;   // x - x²/(4·0.04)
    hdr -= offset;

    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) return hdr;

    const float d = 1. - startCompression;
    float newPeak = 1. - d * d / (peak + d - startCompression);

    hdr *= newPeak / peak;
    float g = 1. - 1. / (desaturation * (peak - newPeak) + 1.);

    outColor = vec4(mix(hdr, newPeak * vec3(1, 1, 1), g), 1.0);
}
