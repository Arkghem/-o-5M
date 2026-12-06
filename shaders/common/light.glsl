//common/light.glsl
//
// Global frame data, set 0. One binding-number convention for every pass:
// b1 is for the lights that need no culling, b6 for the punctual lights that
// do. Both are read from fragment and compute shaders, so the stage flags of
// these bindings include eCompute (see apps/pbr_verify.cpp).

struct DirLight { vec4 direct; vec4 color_intensity; };

// position_radius.w is the M2.5 sphere-light radius (0 = point light).
// cull_params.x is the influence range, used by culling and attenuation.
// They are different quantities: a sphere light needs a range too.
struct PointLight { vec4 position_radius; vec4 color_intensity; vec4 cull_params; };

layout(set = 0, binding = 1, std140) uniform Lights {
     DirLight sun;
     int      pointCount;
} lights;

// std430 with three vec4 per light: 48 bytes, no padding. The host mirror is
// PointLightGpu in apps/pbr_verify.cpp.
layout(set = 0, binding = 6, std430) readonly buffer PointLights {
     PointLight p[];
} pointLights;
