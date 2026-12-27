#include "Renderer/O5MSceneCollector.h"

#include <algorithm>
#include <stdexcept>
#include <string>

#include "Renderer/O5MCullingSystem.h"
#include "Renderer/O5MMaterialTable.h"
#include "Resources/O5MMaterialResource.h"
#include "Resources/O5MMeshResource.h"
#include "Scene/O5MMeshComponent.h"
#include "Scene/O5MTransformComponent.h"
#include "Scene/O5MWorld.h"

O5MSceneCollector::O5MSceneCollector(O5MMaterialTable& materials) : m_materials(materials) {}

void O5MSceneCollector::addBuffers(O5MMeshBufferSet& outBuffers, const vk::Buffer vertexBuffer,
                                   const vk::DeviceSize vertexBytes, const vk::Buffer indexBuffer,
                                   const vk::DeviceSize indexBytes) {
    const auto push = [](std::vector<O5MMeshBufferSet::Entry>& list, const std::string& prefix,
                         const vk::Buffer buffer, const vk::DeviceSize bytes,
                         const vk::BufferUsageFlags usage) {
        for (const auto& entry : list) {
            if (entry.buffer == buffer)
                return;
        }
        std::string name = prefix + std::to_string(list.size());
        list.push_back(O5MMeshBufferSet::Entry{
            buffer, bytes, ResourceInfo(name, bytes, ResourceSource::Imported)});
        std::get<BufferInfo>(list.back().info.info).usage = usage;
    };
    push(outBuffers.vertexBuffers, "vb-", vertexBuffer, vertexBytes,
         vk::BufferUsageFlagBits::eVertexBuffer | vk::BufferUsageFlagBits::eIndexBuffer);
    push(outBuffers.indexBuffers, "ib-", indexBuffer, indexBytes,
         vk::BufferUsageFlagBits::eIndexBuffer);
}

const O5MDrawList& O5MSceneCollector::collect(O5MWorld& world, const glm::mat4& viewProj,
                                              O5MMeshBufferSet& outBuffers) {
    outBuffers.clear();
    m_candidates.clear();
    m_visible.clear();
    m_stats = Stats{};

    // ---- stage 2a: resolve handles and expand submeshes --------------------
    world.forEachEntity([&](O5MEntity& entity) {
        O5MTransformComponent* transform = entity.getComponent<O5MTransformComponent>();
        O5MMeshComponent* meshComponent = entity.getComponent<O5MMeshComponent>();
        if (!transform || !meshComponent || !meshComponent->isVisible())
            return;

        // The only `handle.get()` calls of the frame. The mesh, its buffers and
        // its materials must stay alive until this frame's fence signals.
        O5MMeshResource* mesh = meshComponent->mesh().get();
        if (!mesh || !mesh->isloaded())
            return;
        O5MMaterialResource* overrideMaterial = meshComponent->material().get();

        const vk::DeviceSize vertexBytes =
            vk::DeviceSize(mesh->getVertexCount()) * sizeof(O5MMeshResource::Vertex);
        const vk::DeviceSize indexBytes = vk::DeviceSize(mesh->getIndexCount()) * sizeof(uint32_t);
        addBuffers(outBuffers, mesh->getVertexBuffer(), vertexBytes, mesh->getIndexBuffer(),
                   indexBytes);

        const auto emit = [&](const uint32_t firstIndex, const uint32_t indexCount,
                              O5MMaterialResource* material) {
            if (indexCount == 0)
                return;
            O5MDrawItem item{};
            item.vertexBuffer = mesh->getVertexBuffer();
            item.indexBuffer = mesh->getIndexBuffer();
            item.indexCount = indexCount;
            item.firstIndex = firstIndex;
            item.vertexOffset = 0;
            item.model = transform->getWorldMatrix();
            item.boundsSphere = mesh->getBoundsSphere();
            item.material = material;
            if (!material) {
                ++m_stats.withoutMaterial;
                return;
            }
            if (!m_materials.contains(material)) {
                throw std::out_of_range(
                    "O5MSceneCollector: material '" + material->getName() +
                    "' is not in the material table; register it with materials().create() "
                    "or load it through models().load()");
            }
            item.materialIndex = m_materials.indexOf(material);
            m_candidates.push_back(item);
        };

        const auto subMeshes = mesh->getSubMeshes();
        if (subMeshes.empty()) {
            emit(0, mesh->getIndexCount(), overrideMaterial);
            return;
        }
        for (const O5MMeshResource::SubMesh& subMesh : subMeshes) {
            emit(subMesh.firstIndex, subMesh.indexCount,
                 overrideMaterial ? overrideMaterial : subMesh.material.get());
        }
    });
    m_stats.candidates = m_candidates.size();

    // ---- stage 2b: frustum cull --------------------------------------------
    m_visible = m_culling.cull(viewProj, m_candidates);
    m_stats.visible = m_visible.size();

    // ---- stage 2c: group by material so set 2 is rebound as little as possible
    std::stable_sort(m_visible.begin(), m_visible.end(),
                     [](const O5MDrawItem& a, const O5MDrawItem& b) {
                         return a.materialIndex < b.materialIndex;
                     });
    for (size_t i = 0; i < m_visible.size(); ++i) {
        if (i == 0 || m_visible[i].materialIndex != m_visible[i - 1].materialIndex)
            ++m_stats.textureSetBinds;
    }
    return m_visible;
}
