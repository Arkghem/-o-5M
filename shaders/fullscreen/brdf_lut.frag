#version 450

layout(location = 0) in vec2 vUV; // x: roughness, y: theta
layout(location = 0) out vec2 outColor; // R: scale, G: bias

layout(push_constant) uniform Params {
    uint tableSize;
    uint sampleCount;
} pc;

const float PI = 3.14159265358979;

float radicalInverse_VdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10; // 1 / 2^32
}

float Chi(float param) {
    return param > 0 ? 1.0f : 0;
}

float GGXLambda(float NdotS, float alpha) {
    NdotS = clamp(NdotS, 1e-4f, 1.0f - 1e-4f);
    float a = NdotS / (alpha * sqrt(1.0f - NdotS * NdotS));
    return (sqrt(1.0f + 1.0f/ (a * a)) - 1.0f) / 2;
}

float geometrySmithHeightRelated(float NdotV, float NdotL, float roughness) {
    return Chi(NdotV) * Chi(NdotL) / (1 + GGXLambda(NdotL, roughness * roughness) + GGXLambda(NdotV, roughness * roughness));
}

vec2 hammersley(uint i, uint sampleCount) {
    return vec2(float(i) / float(sampleCount), radicalInverse_VdC(i));
}

float geometrySmith(float NdotV, float NdotL, float roughness) {
    return geometrySmithHeightRelated(NdotV, NdotL, roughness);
}

vec3 fresnelSchlick(float VdotH, vec3 F0) {
    float tmp = 1 - max(VdotH, 0);
    return F0 + (1-F0) * tmp * tmp * tmp * tmp * tmp;
}

void main() {
    float roughness = vUV.x;
    float cosTheta = cos(vUV.y * 0.5 * PI); // ignore the lower-halp of the sphere
    float sinTheta = sin(vUV.y * 0.5 * PI);

    float Fscale = 0.0;
    float Fbias = 0.0;

    float alpha = max(roughness * roughness, 1e-3);

    for (uint i = 0; i < pc.sampleCount; ++i) {
        vec2 Xi = hammersley(i, pc.sampleCount);

        // GGX importance sample
        float phi      = 2.0 * PI * Xi.x;
        float HCosTheta = sqrt((1.0 - Xi.y) / (1.0 + (alpha * alpha - 1.0) * Xi.y));
        float HSinTheta = sqrt(max(0.0, 1.0 - HCosTheta * HCosTheta));

        // V = (sinTheta, 0, cosTheta), H = (HSinTheta*cos(phi), HSinTheta*sin(phi), HCosTheta).
        float VdotH = sinTheta * HSinTheta * cos(phi) + cosTheta * HCosTheta;
        float LCosTheta = 2.0 * VdotH * HCosTheta - cosTheta;

        if (LCosTheta <= 0.0)
            continue;

        float G = geometrySmith(cosTheta, LCosTheta,roughness);

        float tmp = 1 - max(VdotH, 0);
        float tmpbias = tmp * tmp * tmp * tmp * tmp;

        Fscale += G * VdotH * (1 - tmpbias) / (cosTheta * HCosTheta);
        Fbias += G * VdotH * tmpbias / (cosTheta * HCosTheta);
    }

    Fscale /= pc.sampleCount;
    Fbias /= pc.sampleCount;

    outColor = vec2(Fscale, Fbias);
}
