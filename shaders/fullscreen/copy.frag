#version 450

// Identity copy of one sampled image: the "screen -> backbuffer" pass of
// O5MPresentation's capture mode (setCaptureScreen). set 0 b0 = the source.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uSource;

void main() {
    outColor = texture(uSource, vUV);
}
