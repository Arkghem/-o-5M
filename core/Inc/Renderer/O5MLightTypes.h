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

// Rectangular area light (one quad). The emitter faces the direction
// normalize(cross(halfExtentX, halfExtentY)); a single-sided light illuminates
// only the half-space on that side. The rectangle's corners are
// center +/- halfExtentX +/- halfExtentY, so a bounding sphere of radius
// length(halfExtentX) + length(halfExtentY) conservatively encloses it.
// Mirrors common/light.glsl AreaLight (std430, five vec4 = 80 bytes).
struct O5MAreaLight {
    glm::vec4 positionRadius;  // xyz: center, w: bounding sphere radius (culling)
    glm::vec4 halfExtentX;     // xyz: half-width vector along local X
    glm::vec4 halfExtentY;     // xyz: half-height vector along local Y
    glm::vec4 colorIntensity;  // rgb: color, a: intensity (radiance)
    glm::vec4 params;          // x: two-sided (0/1), yzw: reserved
};

// Builds an area light from a center, two world-space axes and full width /
// height. The axes are normalized here; the emitter faces
// normalize(cross(axisX, axisY)). Pass twoSided = true for a double-sided
// emitter. See docs/phase4-area-lights-ltc.md for the shading convention.
inline O5MAreaLight makeRectAreaLight(
    const glm::vec3& center,
    const glm::vec3& axisX,
    const glm::vec3& axisY,
    float width,
    float height,
    const glm::vec3& color,
    float intensity,
    bool twoSided = false) {
    const glm::vec3 unitX = glm::normalize(axisX);
    const glm::vec3 unitY = glm::normalize(axisY);
    const glm::vec3 ex = unitX * (width * 0.5f);
    const glm::vec3 ey = unitY * (height * 0.5f);
    O5MAreaLight light{};
    light.positionRadius = glm::vec4(
        center, glm::length(ex) + glm::length(ey));
    light.halfExtentX = glm::vec4(ex, 0.0f);
    light.halfExtentY = glm::vec4(ey, 0.0f);
    light.colorIntensity = glm::vec4(color, intensity);
    light.params = glm::vec4(twoSided ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
    return light;
}

// Mirrors the std140 `Lights` block: sun at 0, pointCount at 32, areaCount at
// 36, padded to 48.
struct O5MLightsHeader {
    O5MDirLight sun;
    int32_t pointCount;
    int32_t areaCount;
    int32_t padding[2];
};

static_assert(sizeof(O5MDirLight) == 32,
              "O5MDirLight must match common/light.glsl DirLight");
static_assert(sizeof(O5MPointLight) == 48,
              "O5MPointLight must match common/light.glsl PointLight (std430)");
static_assert(sizeof(O5MSpotLight) == 64,
              "O5MSpotLight must match common/light.glsl SpotLight (std430)");
static_assert(sizeof(O5MAreaLight) == 80,
              "O5MAreaLight must match common/light.glsl AreaLight (std430)");
static_assert(sizeof(O5MLightsHeader) == 48,
              "O5MLightsHeader must match the std140 Lights block");

#endif // O5M_LIGHT_TYPES_H
