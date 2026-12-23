#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uHdrFinal;

const float startCompression = 0.8 - 0.04; // 0.76
const float desaturation = 0.15;
void main() {
    vec3 hdr = texture(uHdrFinal, vUV).rgb;
    float x = min(hdr.r, min(hdr.g, hdr.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;   // x - x²/(4·0.04)
    hdr -= offset;

    float peak = max(hdr.r, max(hdr.g, hdr.b));
    if (peak < startCompression) {
        outColor = vec4(hdr, 1.0);
        return;
    }

    const float d = 1. - startCompression;
    float newPeak = 1. - d * d / (peak + d - startCompression);

    hdr *= newPeak / peak;
    float g = 1. - 1. / (desaturation * (peak - newPeak) + 1.);

    outColor = vec4(mix(hdr, newPeak * vec3(1, 1, 1), g), 1.0);
}
