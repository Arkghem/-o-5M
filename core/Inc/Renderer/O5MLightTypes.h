#ifndef O5M_LIGHT_TYPES_H
#define O5M_LIGHT_TYPES_H

#include <cstdint>

#include <glm/glm.hpp>

// Host mirrors of the layouts in shaders/common/light.glsl. Keep the field
// order and sizes in sync: the GPU shaders decode these buffers directly.

struct O5MDirLight {
    glm::vec4 direct;          // xyz: direction the light travels, w: unused
    glm::vec4 colorIntensity;  // rgb: color, a: intensity
};

// positionRadius.w is the M2.5 sphere-light radius (0 = point light).
// cullParams.x is the influence range, used by culling and attenuation.
struct O5MPointLight {
    glm::vec4 positionRadius;  // xyz: position, w: sphere-light radius
    glm::vec4 colorIntensity;  // rgb: color, a: intensity
    glm::vec4 cullParams;      // x: influence range, yzw: unused
};

// directionInner.w is cos(inner half-angle); cullParams.y is cos(outer).
struct O5MSpotLight {
    glm::vec4 positionRadius;  // xyz: position, w: sphere-light radius
    glm::vec4 directionInner;  // xyz: unit cone axis, w: cos(inner half-angle)
    glm::vec4 colorIntensity;  // rgb: color, a: intensity
    glm::vec4 cullParams;      // x: influence range, y: cos(outer half-angle)
};

// Mirrors the std140 `Lights` block: sun at 0, pointCount at 32, padded to 48.
struct O5MLightsHeader {
    O5MDirLight sun;
    int32_t pointCount;
    int32_t padding[3];
};

static_assert(sizeof(O5MDirLight) == 32,
              "O5MDirLight must match common/light.glsl DirLight");
static_assert(sizeof(O5MPointLight) == 48,
              "O5MPointLight must match common/light.glsl PointLight (std430)");
static_assert(sizeof(O5MSpotLight) == 64,
              "O5MSpotLight must match common/light.glsl SpotLight (std430)");
static_assert(sizeof(O5MLightsHeader) == 48,
              "O5MLightsHeader must match the std140 Lights block");

#endif // O5M_LIGHT_TYPES_H
