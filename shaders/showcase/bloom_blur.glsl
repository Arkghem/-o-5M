// Separable Gaussian blur of the quarter-resolution bloom buffer. Included by
// bloom_blur_h.comp (BLOOM_DIR 0) and bloom_blur_v.comp (BLOOM_DIR 1). Only
// the top-left quarter of the full-resolution fx targets holds data.

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D uSource;
layout(set = 0, binding = 1, rgba16f) uniform writeonly image2D oBloom;

const int kBlurRadius = 6;   // in quarter-resolution texels (4 screen pixels each)

void main() {
    ivec2 dst = ivec2(gl_GlobalInvocationID.xy);
    ivec2 srcSize = textureSize(uSource, 0);
    ivec2 quarterSize = (srcSize + 3) / 4;
    ivec2 outSize = imageSize(oBloom);
    if (any(greaterThanEqual(dst, quarterSize)))
        return;

    ivec2 stepDir = (BLOOM_DIR == 0) ? ivec2(1, 0) : ivec2(0, 1);
    vec3 sum = vec3(0.0);
    float weightSum = 0.0;
    for (int i = -kBlurRadius; i <= kBlurRadius; ++i) {
        ivec2 p = clamp(dst + stepDir * i, ivec2(0), quarterSize - 1);
        vec2 uv = (vec2(p) + 0.5) / vec2(srcSize);
        float x = float(i) / 2.4;
        float w = exp(-0.5 * x * x);
        sum += textureLod(uSource, uv, 0.0).rgb * w;
        weightSum += w;
    }
    if (all(lessThan(dst, outSize)))
        imageStore(oBloom, dst, vec4(sum / weightSum, 1.0));
}
