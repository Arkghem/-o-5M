#ifndef O5M_AREA_LIGHT_GLSL
#define O5M_AREA_LIGHT_GLSL

// Requires common/light.glsl, pbr/pbr.glsl (Surface) and pbr/ltc.glsl.

// Evaluates one rectangular LTC area light and accumulates it into Lo.
// The emitter normal is normalize(cross(half_extent_x, half_extent_y)); the
// light emits towards +normal unless params.x (two-sided) is set. The LTC
// integral already contains the solid-angle falloff and the 1/pi factor of the
// Lambertian lobe, so the light radiance is multiplied directly by the result.
void accumulateAreaLight(inout vec3 Lo, Surface s, vec3 worldPos,
                         AreaLight light) {
    vec3 center = light.position_radius.xyz;
    vec3 ex = light.half_extent_x.xyz;
    vec3 ey = light.half_extent_y.xyz;

    vec3 lightNormal = cross(ex, ey);
    float normalLenSq = dot(lightNormal, lightNormal);
    if (normalLenSq < 1e-12) {
        return;
    }
    lightNormal *= inversesqrt(normalLenSq);
    bool twoSided = light.params.x > 0.5;
    if (!twoSided && dot(worldPos - center, lightNormal) <= 0.0) {
        return;
    }

    vec3 points[4];
    // Reversed winding relative to cross(ex, ey): the LTC horizon clip expects
    // the polygon normal to point into the shading hemisphere (+N). On the
    // emitting side the shading normal faces the light (-lightNormal), so the
    // corners are ordered clockwise when seen from the emitter's +normal.
    points[0] = center - ex - ey;
    points[1] = center - ex + ey;
    points[2] = center + ex + ey;
    points[3] = center + ex - ey;

    float NdotV = clamp(dot(s.normal, s.view), 0.0, 1.0);
    mat3 Minv;
    vec4 lut2;
    ltcLookup(s.roughness, NdotV, Minv, lut2);

    float specIntegral = ltcEvaluate(
        s.normal, s.view, worldPos, Minv, points, twoSided);
    vec3 F0 = mix(vec3(0.04), s.albedo, s.metallic);
    vec3 specular = specIntegral * (F0 * lut2.x + (1.0 - F0) * lut2.y);

    vec3 diffuse = vec3(0.0);
    if (s.metallic < 0.999) {
        float diffIntegral = ltcEvaluate(
            s.normal, s.view, worldPos, mat3(1.0), points, twoSided);
        diffuse = (1.0 - s.metallic) * s.albedo * diffIntegral;
    }

    vec3 radiance = light.color_intensity.rgb * light.color_intensity.a;
    Lo += radiance * (diffuse + specular);
}

#endif // O5M_AREA_LIGHT_GLSL
