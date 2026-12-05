#version 450

// Deferred PBR lighting: a fullscreen triangle reads the G-buffer and the baked
// IBL, and writes HDR into hdrColor. Skeleton only -- the TODO blocks are yours.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

#include "common/camera.glsl"     // set 0 b0
#include "common/light.glsl"      // set 0 b1
#include "common/math.glsl"
#include "pbr/pbr.glsl"           // Surface, evaluateBRDF, accumulateDirect

// ---------------------------------------------------------------------------
// - Bindings (keep in sync with the layouts in apps/pbr_verify.cpp)
// ---------------------------------------------------------------------------
// set 0 b2 is reserved for the shadow comparison sampler (M3).
layout(set = 0, binding = 3) uniform samplerCube uIrradianceCube;
layout(set = 0, binding = 4) uniform samplerCube uPrefilteredCube;
layout(set = 0, binding = 5) uniform sampler2D   uBrdfLUT;

// G-buffer + background sky.
layout(set = 1, binding = 0) uniform sampler2D uSceneColor;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uDepth;
layout(set = 1, binding = 3) uniform samplerCube uSkyCube;

// Must match kPrefilteredMipLevels in apps/pbr_verify.cpp.
const float kPrefilteredMipLevels = 5.0;

void main() {
    float depth = texture(uDepth, vUV).r;

    // vUV has (0, 0) at the top-left, the same orientation as Vulkan NDC, so it
    // maps to clip space directly. The far-plane point is enough for the view
    // ray; the surface branch below reuses worldPos.
    vec4 farPoint = inverse(camera.proj * camera.view) * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 worldPos = farPoint.xyz / farPoint.w;

    // Nothing was drawn here: show the sky along the view ray.
    if (depth >= 1.0) {
        vec3 dir = normalize(worldPos - camera.camPos.xyz);
        outColor = vec4(texture(uSkyCube, dir).rgb, 1.0);
        return;
    }

    // --- G-buffer -----------------------------------------------------------
    vec3 albedo = texture(uSceneColor, vUV).rgb;
    // normalBuffer is R8G8B8A8Unorm: normals are stored in [0, 1].
    vec3 normal = normalize(texture(uNormal, vUV).xyz * 2.0 - 1.0);
    vec3 view   = normalize(camera.camPos.xyz - worldPos);

    Surface s;
    s.albedo   = albedo;
    s.normal   = normal;
    s.view     = view;
    // TODO(M1): metallic / roughness / ao are not in the G-buffer yet.
    s.metallic  = 0.0;
    s.roughness = 0.5;
    s.ao        = 1.0;

    vec3 Lo = vec3(0.0);

    // TODO(you): direct lighting. L = -lights.sun.direct (`direct` is the
    //   direction the light travels), radiance = color_intensity.rgb * .a.

    // TODO(you): IBL diffuse. Sample the irradiance cube along N.

    // TODO(you): IBL specular. textureLod(uPrefilteredCube, R,
    //   roughness * (kPrefilteredMipLevels - 1.0)) times (F0 * scale + bias),
    //   with (scale, bias) from uBrdfLUT.

    outColor = vec4(Lo, 1.0);
}
