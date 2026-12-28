#ifndef O5M_SHOWCASE_SHADING_COMMON_GLSL
#define O5M_SHOWCASE_SHADING_COMMON_GLSL

// Shared PBR lighting for the showcase shaders (deferred lighting-global,
// deferred lighting-points, Forward+ forward shader). The caller must include
// these first:
//   common/camera.glsl   (set 0 b0 camera)
//   common/light.glsl    (set 0 b1 lights, b6 point lights, b7 area lights)
//   common/math.glsl     (linearizeDepth)
//   pbr/pbr.glsl         (Surface, evaluateBRDF, accumulateDirect)
//
// Set 0 additions of the showcase frame globals:
//   b2 uShadowMap (sun shadow depth map; linear clamp sampler)
//   b3 uIrradianceCube / b4 uPrefilteredCube / b5 uBrdfLUT (IBL)
// The shadow volume constants must match apps/showcase/ShowcaseScene.cpp.

layout(set = 0, binding = 2) uniform sampler2D   uShadowMap;
layout(set = 0, binding = 3) uniform samplerCube uIrradianceCube;
layout(set = 0, binding = 4) uniform samplerCube uPrefilteredCube;
layout(set = 0, binding = 5) uniform sampler2D   uBrdfLUT;

const float kPrefilteredMipCount = 6.0;      // max LOD = mipCount - 1
const vec3  kShadowCenter        = vec3(0.0, 1.5, -2.0);
const float kShadowHalfExtent    = 46.0;
const float kShadowDistance      = 75.0;
const float kShadowNear          = 0.1;
const float kShadowFar           = 200.0;
const float kShadowMapSize       = 4096.0;
const float kPi                  = 3.14159265358979323846;

// Camera ray through a pixel: world-space unit direction from the eye.
// vUV has (0, 0) at the top-left, matching the fullscreen triangle and the
// Vulkan NDC y-down convention; inverse(proj * view) maps clip -> world.
vec3 showcaseViewRay(vec2 uv) {
    vec4 farPoint = inverse(camera.proj * camera.view) * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    return normalize(farPoint.xyz / farPoint.w - camera.camPos.xyz);
}

// World position from a G-buffer depth value (same reconstruction as the
// phase 4 lighting shaders: linearize along the view axis, then unproject).
vec3 reconstructWorldPosition(vec2 uv, float depth) {
    vec4 farView = inverse(camera.proj) * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    vec3 rayView = farView.xyz / farView.w;
    float zLinear = linearizeDepth(depth, camera.params.z, camera.params.w);
    vec3 viewPos = rayView * (zLinear / -rayView.z);
    return (inverse(camera.view) * vec4(viewPos, 1.0)).xyz;
}

vec3 decodeGBufferNormal(vec3 encoded) {
    return normalize(encoded * 2.0 - 1.0);
}

// --- sun shadow map -----------------------------------------------------------

// Light view-projection for the directional sun shadow: right-handed lookAt
// from `center + toSun * distance` towards `center`, orthographic projection
// with GLM's zero-to-one depth range. Mirrors the CPU matrix in
// apps/showcase/ShowcaseScene.cpp (glm::lookAt * glm::ortho).
mat4 showcaseLightViewProj(void) {
    vec3 travel = normalize(lights.sun.direct.xyz);
    vec3 toSun = -travel;
    vec3 up = abs(travel.y) > 0.99 ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 1.0, 0.0);
    vec3 f = normalize(travel);                // eye -> center
    vec3 s = normalize(cross(f, up));
    vec3 u = cross(s, f);
    vec3 eye = kShadowCenter + toSun * kShadowDistance;

    mat4 v = mat4(1.0);
    v[0][0] = s.x;  v[1][0] = s.y;  v[2][0] = s.z;  v[3][0] = -dot(s, eye);
    v[0][1] = u.x;  v[1][1] = u.y;  v[2][1] = u.z;  v[3][1] = -dot(u, eye);
    v[0][2] = -f.x; v[1][2] = -f.y; v[2][2] = -f.z; v[3][2] = dot(f, eye);

    mat4 p = mat4(1.0);
    p[0][0] = 1.0 / kShadowHalfExtent;
    p[1][1] = 1.0 / kShadowHalfExtent;
    p[2][2] = -1.0 / (kShadowFar - kShadowNear);
    p[3][2] = -kShadowNear / (kShadowFar - kShadowNear);
    return p * v;
}

// Sun visibility in [0, 1] with a 5x5 PCF kernel. Uses a world-space normal
// offset plus a small slope-scaled depth bias.
float shadowFactor(vec3 worldPos, vec3 N, vec3 toSun) {
    float NdotL = max(dot(N, toSun), 0.0);
    if (NdotL <= 0.0)
        return 0.0;
    vec3 offsetPos = worldPos + N * 0.045;
    vec4 clip = showcaseLightViewProj() * vec4(offsetPos, 1.0);
    if (clip.w <= 0.0)
        return 1.0;
    vec3 ndc = clip.xyz / clip.w;
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) ||
        ndc.z < 0.0 || ndc.z > 1.0)
        return 1.0;

    float bias = mix(0.0010, 0.00030, NdotL);
    float texel = 1.0 / kShadowMapSize;
    float lit = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            float stored = texture(uShadowMap, uv + vec2(x, y) * texel).r;
            lit += (ndc.z - bias <= stored) ? 1.0 : 0.0;
        }
    }
    return lit / 25.0;
}

// --- IBL ----------------------------------------------------------------------

vec3 evaluateIBL(Surface s) {
    float NdotV = max(dot(s.normal, s.view), 1e-4);
    vec3 F0 = mix(vec3(0.04), s.albedo, s.metallic);
    vec3 F = F0 + (max(vec3(1.0 - s.roughness), F0) - F0) * pow(1.0 - NdotV, 5.0);
    vec3 kD = (vec3(1.0) - F) * (1.0 - s.metallic);

    // Diffuse: irradiance cube holds integral(L * cos) dOmega; Lambert BRDF
    // divides by pi.
    vec3 irradiance = texture(uIrradianceCube, s.normal).rgb;
    vec3 diffuse = kD * s.albedo * irradiance * (1.0 / kPi);

    // Specular: split-sum prefiltered radiance * BRDF LUT. The LUT's u axis is
    // roughness and its v axis is theta = acos(NdotV) / (pi/2).
    vec3 R = reflect(-s.view, s.normal);
    float maxLod = kPrefilteredMipCount - 1.0;
    vec3 prefiltered = textureLod(uPrefilteredCube, R, s.roughness * maxLod).rgb;
    vec2 brdfUV = vec2(s.roughness, acos(clamp(NdotV, 0.0, 1.0)) / (0.5 * kPi));
    vec2 envBRDF = texture(uBrdfLUT, brdfUV).rg;
    vec3 specular = prefiltered * (F0 * envBRDF.x + envBRDF.y);

    float occlusion = s.ao;
    return diffuse * occlusion + specular * mix(1.0, occlusion, 0.6);
}

// --- punctual lights ----------------------------------------------------------

// Inverse-square falloff with a smooth window over the light's influence range
// (cull_params.x): zero at the range boundary, continuous value and slope of
// zero there.
void accumulatePointLight(inout vec3 Lo, Surface s, vec3 worldPos, PointLight light) {
    vec3 toLight = light.position_radius.xyz - worldPos;
    float dist2 = dot(toLight, toLight);
    float range = max(light.cull_params.x, 1e-3);
    if (dist2 >= range * range)
        return;
    float dist = sqrt(dist2);
    vec3 L = toLight / max(dist, 1e-4);
    if (dot(s.normal, L) <= 0.0)
        return;
    float ratio = dist / range;
    float ratio2 = ratio * ratio;
    float window = clamp(1.0 - ratio2 * ratio2, 0.0, 1.0);
    window *= window;
    float atten = window / max(dist2, 0.02);
    vec3 radiance = light.color_intensity.rgb * light.color_intensity.a * atten;
    accumulateDirect(Lo, s, L, radiance);
}

#endif // O5M_SHOWCASE_SHADING_COMMON_GLSL
