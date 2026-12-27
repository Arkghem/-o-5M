#version 450

// Placeholder fullscreen effect for app.effects().addFullscreen(): set 0 holds
// exactly the bindings the app registered, here b0 = the renderer's output
// ("hdrFinal") and b1 = what the compute effect produced ("fx:luma"). It
// writes an HDR target (RGBA16F) that the tonemap reads. Replace with your own
// post-process.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uSource;
layout(set = 0, binding = 1) uniform sampler2D uLuma;

void main() {
    vec3 hdr = texture(uSource, vUV).rgb;
    float luma = texture(uLuma, vUV).r;

    // Exposure and a warm tint, a vignette so the effect shows in a read-back,
    // and a little contrast around mid-grey driven by the compute pass's
    // luminance (so the compute output is really consumed).
    float vignette = 1.0 - dot(vUV - 0.5, vUV - 0.5) * 0.8;
    vec3 tinted = hdr * vec3(1.10, 1.00, 0.90) * 1.25 * vignette;
    float contrast = clamp((luma * 1.25 - 0.18) * 0.6, -0.25, 0.25);
    outColor = vec4(max(tinted + vec3(contrast), 0.0), 1.0);
}
