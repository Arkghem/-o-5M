#version 450

layout(local_size_x = 32, local_size_y = 32) in;

layout(set = 0, binding = 0) uniform samplerCube uSkyCube;
layout(set = 0, binding = 1, rgba16f) writeonly uniform imageCube uPrefilteredCube;

// Must stay in sync with PrefilterParams in apps/pbr_verify.cpp.
layout(push_constant) uniform Params {
    float roughness;    // 0 on mip 0, 1 on the last mip
    uint  sampleCount;  // GGX importance samples per texel
} pc;

const float PI = 3.14159265358979;

float Chi(float param) {
    return param > 0 ? 1.0f : 0;
}

// alpha is the GGX parameter itself (perceptualRoughness^2), not alpha^2.
float distributionGGX(float NdotH, float alpha) {
    float tmp = (NdotH * NdotH) * (alpha * alpha - 1) + 1; 
    return Chi(NdotH) * alpha * alpha / (PI * tmp * tmp);
}

float radicalInverse_VdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10; // 1 / 2^32
}

vec2 hammersley(uint i, uint sampleCount) {
    return vec2(float(i) / float(sampleCount), radicalInverse_VdC(i));
}

vec3 faceDirection(uint face, vec2 st) {
    vec3 dir;
    if (face == 0u)      dir = vec3( 1.0, -st.y, -st.x);
    else if (face == 1u) dir = vec3(-1.0, -st.y,  st.x);
    else if (face == 2u) dir = vec3( st.x, 1.0,   st.y);
    else if (face == 3u) dir = vec3( st.x, -1.0, -st.y);
    else if (face == 4u) dir = vec3( st.x, -st.y, 1.0);
    else                 dir = vec3(-st.x, -st.y, -1.0);
    return normalize(dir);
}

void main() {
    ivec2 size  = imageSize(uPrefilteredCube);
    ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    uint  face  = gl_GlobalInvocationID.z;

    if (face >= 6u || texel.x >= size.x || texel.y >= size.y)
        return;

    vec2 uvc = (vec2(texel) + 0.5) / vec2(size);
    vec3 N   = faceDirection(face, 2.0 * uvc - 1.0);

    vec3 up = abs(N.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
    vec3 T  = normalize(cross(up, N));
    vec3 B  = cross(N, T);

    vec3 V = N;

    float alpha = max(pc.roughness * pc.roughness, 1e-3);

    // Solid angle of one source texel (averaged over a cube face: the whole
    // face is 2pi/3, so 4pi/(6*res^2)) and of one texel of this output mip.
    // Both are only used to pick a source LOD, never to weight radiance.
    float srcRes     = float(textureSize(uSkyCube, 0).x);
    float srcMaxLod  = float(textureQueryLevels(uSkyCube)) - 1.0;
    float saTexel    = 4.0 * PI / (6.0 * srcRes * srcRes);
    float saOutTexel = 4.0 * PI / (6.0 * float(size.x) * float(size.x));

    vec3  sum         = vec3(0.0);
    float totalWeight = 0.0;

    for (uint i = 0; i < pc.sampleCount; ++i) {
        vec2 Xi = hammersley(i, pc.sampleCount);

        float phi      = 2.0 * PI * Xi.x;
        float cosTheta = sqrt((1.0 - Xi.y) / (1.0 + (alpha * alpha - 1.0) * Xi.y));
        float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));

        vec3 Hl = vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
        vec3 H  = normalize(T * Hl.x + B * Hl.y + N * Hl.z);   // local -> world

        vec3  L     = normalize(2.0 * dot(V, H) * H - V);
        float NdotL = dot(N, L);
        if (NdotL <= 0.0)
            continue;

        float g1 = 2.0 * NdotL /
                   (NdotL + sqrt(alpha * alpha + (1.0 - alpha * alpha) * NdotL * NdotL));

        float NdotH = max(dot(N, H), 0.0);
        float pdf   = distributionGGX(NdotH, alpha) * NdotH;

        float saSample = 1.0 / (pdf + 1e-4);
        float mip = 0.5 * log2((saSample + saOutTexel) / saTexel);
        mip = clamp(mip, 0.0, srcMaxLod);

        sum         += textureLod(uSkyCube, L, mip).rgb * g1;
        totalWeight += g1;
    }

    vec3 prefiltered = sum / max(totalWeight, 1e-4);
    imageStore(uPrefilteredCube, ivec3(texel, int(face)), vec4(prefiltered, 1.0));
}
