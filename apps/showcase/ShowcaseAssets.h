#ifndef O5M_SHOWCASE_ASSETS_H
#define O5M_SHOWCASE_ASSETS_H

// Showcase asset builder: loads CC0 textures/models from assets/showcase,
// creates materials and procedural meshes through the public resource API and
// spawns ECS entities (one draw item per spawned entity / model part).

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "App/O5MApplication.h"
#include "Renderer/O5MModelLibrary.h"
#include "Resources/O5MMaterialResource.h"
#include "Resources/O5MMeshResource.h"
#include "Resources/O5MTextureResource.h"

namespace showcase {

class Builder {
public:
    explicit Builder(O5MApplication& app);

    O5MApplication& app(void) { return m_app; }

    // --- textures & materials -------------------------------------------------
    O5MResourceHandle<O5MTextureResource> loadTexture(const std::string& relPath,
                                                      O5MTextureColorSpace colorSpace);
    // Loads showcase/textures/<texId>/<texId>_<res>_{diff,nor_gl,arm}.jpg and
    // builds a glTF metallic-roughness material. ARM packs AO / roughness /
    // metallic in R / G / B.
    O5MResourceHandle<O5MMaterialResource> texturedMaterial(
        const std::string& name, const std::string& texId, const std::string& res,
        float roughnessScale = 1.0f, float metallicScale = 1.0f, float normalScale = 1.0f,
        const glm::vec4& albedoFactor = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f));
    O5MResourceHandle<O5MMaterialResource> flatMaterial(
        const std::string& name, const glm::vec4& albedo, float metallic, float roughness,
        const glm::vec3& emissive = glm::vec3(0.0f), float emissiveStrength = 1.0f);
    // Mutates an existing material (takes effect on the next frame upload).
    void setRoughnessScale(const O5MResourceHandle<O5MMaterialResource>& material, float scale);
    void setEmissive(const O5MResourceHandle<O5MMaterialResource>& material,
                     const glm::vec3& color, float strength);

    // --- procedural meshes ----------------------------------------------------
    O5MResourceHandle<O5MMeshResource> createMesh(const std::string& name,
                                                  std::vector<O5MMeshResource::Vertex> vertices,
                                                  std::vector<uint32_t> indices);
    O5MResourceHandle<O5MMeshResource> makeBox(const std::string& name, const glm::vec3& size,
                                               float uvPerMeter);
    O5MResourceHandle<O5MMeshResource> makePlane(const std::string& name, float sizeX, float sizeZ,
                                                 float uvPerMeter);
    O5MResourceHandle<O5MMeshResource> makeCylinder(const std::string& name, float radiusBottom,
                                                    float radiusTop, float height, int segments,
                                                    float uvPerMeter, bool capped = true);
    O5MResourceHandle<O5MMeshResource> makeRing(const std::string& name, float innerRadius,
                                                float outerRadius, float height, int segments,
                                                float uvPerMeter);
    O5MResourceHandle<O5MMeshResource> makeColumn(const std::string& name, float radius,
                                                  float height, float uvPerMeter);
    O5MResourceHandle<O5MMeshResource> makeArchWall(const std::string& name, float width,
                                                    float height, float springHeight,
                                                    float radius, float thickness,
                                                    float uvPerMeter);
    O5MResourceHandle<O5MMeshResource> makeSphere(const std::string& name, float radius, int rings,
                                                  int segments, float uvPerMeter);

    // --- entities -------------------------------------------------------------
    O5MEntityHandle spawn(const O5MResourceHandle<O5MMeshResource>& mesh,
                          const O5MResourceHandle<O5MMaterialResource>& material,
                          const glm::vec3& position, float yawDegrees = 0.0f,
                          const glm::vec3& eulerDegrees = glm::vec3(0.0f),
                          const glm::vec3& scale = glm::vec3(1.0f));
    O5MEntityHandle spawnMatrix(const O5MResourceHandle<O5MMeshResource>& mesh,
                                const O5MResourceHandle<O5MMaterialResource>& material,
                                const glm::mat4& world);

    // --- imported models ------------------------------------------------------
    // Loads showcase/models/<name> via O5MModelLibrary, hides the entities the
    // library spawns at the origin and caches the model.
    const O5MModel& loadModel(const std::string& name);
    void spawnModel(const O5MModel& model, const glm::vec3& position, float yawDegrees,
                    float scale, const O5MResourceHandle<O5MMaterialResource>& overrideMaterial =
                                       {});
    void spawnModelMatrix(const O5MModel& model, const glm::mat4& world,
                          const O5MResourceHandle<O5MMaterialResource>& overrideMaterial = {});
    static void computeModelBounds(const O5MModel& model, glm::vec3& outMin, glm::vec3& outMax);
    // Finds an imported material whose name contains `needle` (nullptr if none).
    static O5MResourceHandle<O5MMaterialResource> findMaterial(const O5MModel& model,
                                                               const std::string& needle);

    // --- lights ---------------------------------------------------------------
    void addPointLight(const glm::vec3& position, const glm::vec3& color, float intensity,
                       float range);
    void addAreaLight(const glm::vec3& center, const glm::vec3& axisX, const glm::vec3& axisY,
                      float width, float height, const glm::vec3& color, float intensity,
                      bool twoSided = false);

    size_t entityCount(void) const { return m_entityCount; }
    size_t pointLightCount(void) const { return m_app.lights().points.size(); }
    size_t areaLightCount(void) const { return m_app.lights().areas.size(); }
    // Releases every resource created through this builder (materials, meshes,
    // textures) in reverse order. Must run while the Vulkan device is alive:
    // the resource manager is a process-wide singleton and would otherwise
    // destroy GPU objects after the device is gone.
    void releaseResources(void);

private:
    std::string assetPath(const std::string& rel) const;
    std::string uniqueName(const std::string& prefix, const std::string& name);

    O5MApplication& m_app;
    size_t m_nameCounter = 0;
    size_t m_entityCount = 0;
    std::vector<uint64_t> m_ownedIds;
    std::unordered_map<std::string, const O5MModel*> m_models;
};

// Transform helpers shared by the scene builders.
glm::mat4 makeTransform(const glm::vec3& position, float yawDegrees = 0.0f,
                        const glm::vec3& eulerDegrees = glm::vec3(0.0f),
                        const glm::vec3& scale = glm::vec3(1.0f));
bool decomposeTransform(const glm::mat4& matrix, glm::vec3& position, glm::quat& rotation,
                        glm::vec3& scale);

} // namespace showcase

#endif // O5M_SHOWCASE_ASSETS_H
