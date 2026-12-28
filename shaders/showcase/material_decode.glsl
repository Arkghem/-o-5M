#ifndef O5M_SHOWCASE_MATERIAL_DECODE_GLSL
#define O5M_SHOWCASE_MATERIAL_DECODE_GLSL

// Material table + per-material texture decode shared by the showcase G-buffer
// and Forward+ shaders. Requires common/material.glsl and pbr/pbr.glsl first.
//
// Normal mapping uses a screen-space cotangent frame instead of vertex
// tangents: it works for every glTF mesh (with or without TANGENT attributes).
// glTF UVs have v pointing down while the OpenGL-convention normal maps store
// +Y "up in the image" (= -dP/dv), hence the negated bitangent.

bool decodeShowcaseMaterial(uint materialIndex, vec2 uv, vec3 worldPos, vec3 geometricNormal,
                            vec3 viewDir, out Surface s, out vec3 emissive) {
    MaterialParams m = materials.items[materialIndex];

    vec4 base = m.albedoFactor * texture(uBaseColorMap, uv);
    int flags = int(m.flags.x + 0.5);
    int alphaMode = (flags >> 1) & 3;
    if (alphaMode == 1 && base.a < m.flags.y)
        return false;

    vec4 mr = texture(uMetallicRoughnessMap, uv);
    float metallic = clamp(m.mrFactor.x * mr.b, 0.0, 1.0);
    float roughness = clamp(m.mrFactor.y * mr.g, 0.045, 1.0);
    float occlusionTex = texture(uOccusionMap, uv).r;
    float ao = clamp(1.0 + m.flags.w * (occlusionTex - 1.0), 0.0, 1.0);

    vec3 N = normalize(geometricNormal);
    vec3 nTex = texture(uNormalMap, uv).rgb * 2.0 - 1.0;
    nTex.xy *= m.flags.z;
    nTex.y = -nTex.y;   // OpenGL normal map + glTF (v-down) UVs

    vec3 dp1 = dFdx(worldPos);
    vec3 dp2 = dFdy(worldPos);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float inverseMax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-12);
    mat3 tbn = mat3(T * inverseMax, B * inverseMax, N);
    vec3 worldNormal = normalize(tbn * nTex);

    s.albedo = base.rgb;
    s.normal = worldNormal;
    s.view = viewDir;
    s.metallic = metallic;
    s.roughness = roughness;
    s.ao = ao;

    emissive = m.emissiveFactor.rgb * texture(uEmissiveMap, uv).rgb * m.emissiveFactor.w;
    return true;
}

#endif // O5M_SHOWCASE_MATERIAL_DECODE_GLSL
