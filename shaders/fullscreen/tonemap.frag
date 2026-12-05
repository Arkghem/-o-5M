#version 450

// Tonemap: the HDR scene (hdrColor) to the swapchain. Skeleton only -- the
// exposure and the curve are yours.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uHdrColor;

void main() {
    vec3 hdr = texture(uHdrColor, vUV).rgb;

    // TODO(you): exposure, then the tonemap curve (ACES / Reinhard). Values
    //   above 1.0 are simply clipped until then.

    // The swapchain is an sRGB format: the hardware encodes this linear value.
    outColor = vec4(hdr, 1.0);
}
