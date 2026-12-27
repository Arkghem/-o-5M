//common/light.glsl
//
// Global frame data, set 0. One binding-number convention for every pass:
// b1 is for the lights that need no culling, b6 for the culled punctual lights
// and b7 for the culled rectangular area lights. All three are read from
// fragment and compute shaders, so the stage flags of these bindings include
// eCompute (see apps/pbr_verify.cpp).

// Same conventions as PointLight below. direction_inner.w is the cosine of
// the inner cone half-angle; the outer cosine is cull_params.y (inner >= outer).
// Four vec4 = 64 bytes, std430-friendly.
struct SpotLight {
     vec4 position_radius;   // xyz position, w sphere radius (0 = point light)
     vec4 direction_inner;   // xyz unit cone axis, w cos(inner half-angle)
     vec4 color_intensity;   // rgb color, a intensity
     vec4 cull_params;       // x influence range, y cos(outer half-angle), zw unused
};

struct DirLight { vec4 direct; vec4 color_intensity; };

// position_radius.w is the M2.5 sphere-light radius (0 = point light).
// cull_params.x is the influence range, used by culling and attenuation.
// They are different quantities: a sphere light needs a range too.
struct PointLight { vec4 position_radius; vec4 color_intensity; vec4 cull_params; };

// Rectangular area light, std430-friendly (five vec4 = 80 bytes). The emitter
// faces normalize(cross(axis_x_half_width.xyz, axis_y_half_height.xyz)) and is
// single-sided unless params.x != 0. position_radius.w is the conservative
// bounding sphere radius: length(axis_x_half_width) + length(axis_y_half_height).
struct AreaLight {
     vec4 position_radius;   // xyz center, w bounding sphere radius
     vec4 half_extent_x;     // xyz half-width vector along local X
     vec4 half_extent_y;     // xyz half-height vector along local Y
     vec4 color_intensity;   // rgb color, a intensity (radiance)
     vec4 params;            // x two-sided (0/1), yzw reserved
};

layout(set = 0, binding = 1, std140) uniform Lights {
     DirLight sun;
     int      pointCount;
     int      areaCount;
} lights;

// std430 with three vec4 per light: 48 bytes, no padding. The host mirror is
// PointLightGpu in apps/pbr_verify.cpp.
layout(set = 0, binding = 6, std430) readonly buffer PointLights {
     PointLight p[];
} pointLights;

// std430 with five vec4 per light: 80 bytes, no padding. The host mirror is
// O5MAreaLight in core/Inc/Renderer/O5MLightTypes.h.
layout(set = 0, binding = 7, std430) readonly buffer AreaLights {
     AreaLight p[];
} areaLights;
