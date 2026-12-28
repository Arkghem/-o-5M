#ifndef O5M_LTC_GLSL
#define O5M_LTC_GLSL

// Linearly Transformed Cosines (Heitz, Dupuy, Hill, Neubelt, SIGGRAPH 2016).
// Adapted from the reference implementation at
// https://github.com/selfshadow/ltc_code (BSD-3-Clause; see
// assets/ltc/LICENSE.txt). The 64x64 RGBA16F tables are the GGX fit from that
// repository, loaded into set 1 b8 (inverse matrix terms) and b9 (magnitude /
// Fresnel scale and bias).
//
// The two tables are parameterised by (roughness, sqrt(1 - NdotV)), not by
// alpha = roughness^2. LTC2.x is the BRDF lobe norm and LTC2.y is the average
// Schlick term, so the GGX response is:
//     F0 * LTC2.x + (1 - F0) * LTC2.y
// For a Lambertian diffuse lobe the identity matrix is used: the polygon
// integral then returns (1/pi) * integral max(0, N.L) dOmega over the emitter.

// The deferred lighting-points pass binds the LUTs in set 1; a forward shading
// pass can define O5M_LTC_SET before including this file to bind them in its
// tile-list set (set 3) instead.
#ifndef O5M_LTC_SET
#define O5M_LTC_SET 1
#endif
layout(set = O5M_LTC_SET, binding = 8) uniform sampler2D uLtcLut1;
layout(set = O5M_LTC_SET, binding = 9) uniform sampler2D uLtcLut2;

const float kLtcLutSize  = 64.0;
const float kLtcLutScale = (kLtcLutSize - 1.0) / kLtcLutSize;
const float kLtcLutBias  = 0.5 / kLtcLutSize;

vec3 ltcIntegrateEdgeVec(vec3 v1, vec3 v2) {
    float x = dot(v1, v2);
    float y = abs(x);

    float a = 0.8543985 + (0.4965155 + 0.0145206 * y) * y;
    float b = 3.4175940 + (4.1616724 + y) * y;
    float v = a / b;

    float thetaSinTheta = (x > 0.0)
        ? v
        : 0.5 * inversesqrt(max(1.0 - x * x, 1e-7)) - v;
    return cross(v1, v2) * thetaSinTheta;
}

float ltcIntegrateEdge(vec3 v1, vec3 v2) {
    return ltcIntegrateEdgeVec(v1, v2).z;
}

// Clips the convex polygon L[0..3] to the upper hemisphere (z > 0) and
// returns the (1/pi)-normalised integral of the clamped cosine over it.
// Clipping is a plain Sutherland-Hodgman pass against z = 0; a convex quad
// clipped by one plane yields at most five vertices.
float ltcEvaluate(vec3 N, vec3 V, vec3 P, mat3 Minv,
                  vec3 points[4], bool twoSided) {
    // Orthonormal tangent frame around N with V in the T1 half-plane.
    vec3 T1 = V - N * dot(V, N);
    if (dot(T1, T1) < 1e-8) {
        vec3 up = abs(N.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
        T1 = cross(up, N);
    }
    T1 = normalize(T1);
    vec3 T2 = cross(N, T1);

    // World directions -> tangent frame -> LTC space.
    mat3 M = Minv * transpose(mat3(T1, T2, N));
    vec3 L[4];
    for (int i = 0; i < 4; ++i) {
        L[i] = M * (points[i] - P);
    }

    vec3 clipped[5];
    int n = 0;
    for (int i = 0; i < 4; ++i) {
        vec3 a = L[i];
        vec3 b = L[(i + 1) % 4];
        bool aInside = a.z > 0.0;
        bool bInside = b.z > 0.0;
        if (aInside && n < 5) {
            clipped[n++] = a;
        }
        if (aInside != bInside && n < 5) {
            float t = a.z / (a.z - b.z);
            clipped[n++] = a + (b - a) * t;
        }
    }
    if (n == 0) {
        return 0.0;
    }

    float sum = 0.0;
    vec3 previous = normalize(clipped[n - 1]);
    for (int i = 0; i < n; ++i) {
        vec3 current = normalize(clipped[i]);
        sum += ltcIntegrateEdge(previous, current);
        previous = current;
    }
    return twoSided ? abs(sum) : max(0.0, sum);
}

// Fetches the GGX LTC inverse matrix and the Fresnel/magnitude terms for a
// surface with perceptual roughness and NdotV in [0, 1].
void ltcLookup(float roughness, float NdotV, out mat3 Minv, out vec4 lut2) {
    vec2 uv = vec2(clamp(roughness, 0.0, 1.0),
                   sqrt(clamp(1.0 - NdotV, 0.0, 1.0)));
    uv = uv * kLtcLutScale + kLtcLutBias;

    vec4 t1 = texture(uLtcLut1, uv);
    lut2 = texture(uLtcLut2, uv);
    Minv = mat3(
        vec3(t1.x, 0.0, t1.y),
        vec3(0.0,  1.0, 0.0),
        vec3(t1.z, 0.0, t1.w));
}

#endif // O5M_LTC_GLSL
