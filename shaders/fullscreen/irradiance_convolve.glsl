#version 450

layout(local_size_x = 32, local_size_y = 32) in;

layout(set = 0, binding = 0) uniform samplerCube uSkyCube;
layout(set = 0, binding = 1, rgba16f) writeonly uniform imageCube uIrradianceCube; 

const float PI = 3.14159265358979;

const uint kThetaSteps = 64u;
const uint kPhiSteps   = 128u;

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
    ivec2 size  = imageSize(uIrradianceCube);
    ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    uint  face  = gl_GlobalInvocationID.z;

    if (face >= 6u || texel.x >= size.x || texel.y >= size.y)
        return;

    vec2 uvc = (vec2(texel) + 0.5) / vec2(size);
    vec3 N   = faceDirection(face, 2.0 * uvc - 1.0);

    vec3 up = abs(N.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
    vec3 T  = normalize(cross(up, N));
    vec3 B  = cross(N, T);

    float dTheta = 0.5 * PI / float(kThetaSteps);
    float dPhi   = 2.0 * PI / float(kPhiSteps);

    vec3 integral = vec3(0.0);
    for (uint i = 0u; i < kThetaSteps; ++i) {
        float theta    = (float(i) + 0.5) * dTheta;
        float sinTheta = sin(theta);
        float cosTheta = cos(theta);

        for (uint j = 0u; j < kPhiSteps; ++j) {
            float phi = (float(j) + 0.5) * dPhi;

            vec3 ts = vec3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
            vec3 L  = T * ts.x + B * ts.y + N * ts.z;

            vec3 radiance = textureLod(uSkyCube, L, 0.0).rgb;

            integral += radiance * (cosTheta * sinTheta);
        }
    }

    vec3 irradiance = integral * (dTheta * dPhi);

    imageStore(uIrradianceCube, ivec3(texel, int(face)), vec4(irradiance, 1.0));
}
