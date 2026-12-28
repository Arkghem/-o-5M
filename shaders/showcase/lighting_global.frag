#version 450

// Deferred lighting-global pass of the showcase: sky where the G-buffer depth
// is the far plane, otherwise sun (shadowed) + split-sum IBL + emissive.
// Culled point / area lights are added afterwards by lighting_points.frag.
//
// set 0: frame globals (camera b0, lights b1, shadow b2, IBL b3..b5)
// set 1: b0 albedo, b1 normal, b2 depth, b3 sky cube, b4 material, b5 emissive

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"
#include "common/light.glsl"
#include "common/math.glsl"
#include "pbr/pbr.glsl"
#include "showcase/shading_common.glsl"

layout(set = 1, binding = 0) uniform sampler2D   uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D   uNormal;
layout(set = 1, binding = 2) uniform sampler2D   uDepth;
layout(set = 1, binding = 3) uniform samplerCube uSkyCube;
layout(set = 1, binding = 4) uniform sampler2D   uMaterial;
layout(set = 1, binding = 5) uniform sampler2D   uEmissive;

void main() {
    float depth = texture(uDepth, vUV).r;
    if (depth >= 1.0) {
        outColor = vec4(texture(uSkyCube, showcaseViewRay(vUV)).rgb, 1.0);
        return;
    }

    vec3 worldPos = reconstructWorldPosition(vUV, depth);
    Surface s;
    s.albedo = texture(uAlbedo, vUV).rgb;
    s.normal = decodeGBufferNormal(texture(uNormal, vUV).rgb);
    vec3 material = texture(uMaterial, vUV).rgb;
    s.metallic = material.x;
    s.roughness = material.y;
    s.ao = material.z;
    s.view = normalize(camera.camPos.xyz - worldPos);

    vec3 Lo = texture(uEmissive, vUV).rgb;

    vec3 toSun = -normalize(lights.sun.direct.xyz);
    if (dot(s.normal, toSun) > 0.0) {
        float shadow = shadowFactor(worldPos, s.normal, toSun);
        accumulateDirect(Lo, s, toSun,
                         lights.sun.color_intensity.rgb * lights.sun.color_intensity.a * shadow);
    }

    Lo += evaluateIBL(s);
    outColor = vec4(Lo, 1.0);
}
