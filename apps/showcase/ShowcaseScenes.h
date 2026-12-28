#ifndef O5M_SHOWCASE_SCENES_H
#define O5M_SHOWCASE_SCENES_H

// Shot configurations and the two showcase scenes:
//   * courtyard : a sunlit / lantern-lit arcaded market plaza (1171 entities,
//                 111 point lights, 24 area lights, sun shadow map)
//   * gallery   : a long marble gallery hall with arches, columns, exhibits,
//                 chandeliers, painted area-light windows (30 point + 18 area)

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace showcase {

class Builder;

struct ShotConfig {
    std::string name;
    std::string scene;      // "courtyard" or "gallery"
    std::string summary;    // one-line description for logs / README

    glm::vec3 cameraEye{0.0f, 2.0f, 5.0f};
    glm::vec3 cameraTarget{0.0f, 1.0f, 0.0f};
    float fovDeg = 55.0f;
    float nearPlane = 0.1f;
    float farPlane = 500.0f;

    // Environment / IBL bake
    std::string hdriRel;    // relative to assets/
    float hdriScale = 1.0f;
    float hdriMaxRadiance = 0.0f;
    float skyYawDeg = 0.0f;
    uint32_t skyCubeSize = 1024;
    uint32_t prefilteredSize = 128;
    uint32_t prefilteredMips = 6;
    uint32_t prefilterSamples = 512;

    // Sun (or moon) direct light.
    glm::vec3 sunToSun{0.0f, 1.0f, 0.0f};
    glm::vec3 sunColor{1.0f, 0.95f, 0.85f};
    float sunIntensity = 0.0f;
    bool useShadow = false;

    // Scale factors applied to the lights / floor roughness the scene builds.
    float pointLightScale = 1.0f;
    float areaLightScale = 1.0f;
    float floorRoughnessScale = 1.0f;
};

struct SceneStats {
    size_t entities = 0;
    size_t pointLights = 0;
    size_t areaLights = 0;
    size_t materials = 0;
};

std::vector<std::string> shotNames();
const ShotConfig& shotConfig(const std::string& shotName);
void buildScene(Builder& builder, const ShotConfig& shot, SceneStats& stats);

// Must stay in sync with the shadow volume constants in
// shaders/showcase/shading_common.glsl.
constexpr float kShadowCenterX = 0.0f;
constexpr float kShadowCenterY = 1.5f;
constexpr float kShadowCenterZ = -2.0f;
constexpr float kShadowHalfExtent = 46.0f;
constexpr float kShadowDistance = 75.0f;
constexpr float kShadowNear = 0.1f;
constexpr float kShadowFar = 200.0f;
constexpr uint32_t kShadowMapSize = 4096;

} // namespace showcase

#endif // O5M_SHOWCASE_SCENES_H
