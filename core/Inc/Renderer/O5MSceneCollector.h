#ifndef O5M_SCENE_COLLECTOR_H
#define O5M_SCENE_COLLECTOR_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <vulkan/vulkan.hpp>

#include "Renderer/O5MCullingSystem.h"
#include "Renderer/O5MDrawItem.h"
#include "RenderGraph/O5MRendergraphType.h"

using namespace O5MRendergraphNS;

class O5MWorld;
class O5MMaterialTable;

// Per-frame, de-duplicated vertex/index buffers of everything that is drawn,
// ready for importBuffer(). Names are stable ("vb-0", "ib-0", ...): they are
// interned process-wide by the render graph.
struct O5MMeshBufferSet {
    struct Entry {
        vk::Buffer buffer;
        vk::DeviceSize size;
        ResourceInfo info;
    };
    std::vector<Entry> vertexBuffers;
    std::vector<Entry> indexBuffers;

    void clear(void) {
        vertexBuffers.clear();
        indexBuffers.clear();
    }
};

// Frame stage 2 (collect): walks the ECS, resolves handles, expands submeshes,
// culls and sorts. This is the ONE place in a frame where `handle.get()` is
// allowed; the record stage only ever sees the raw vk::Buffer copies below.
class O5MSceneCollector {
public:
    struct Stats {
        size_t candidates = 0;        // draw items before culling
        size_t visible = 0;           // draw items after culling (the output)
        size_t withoutMaterial = 0;   // items skipped: no material to resolve
        size_t textureSetBinds = 0;   // material changes in the sorted list (set 2 rebinds)
    };

    explicit O5MSceneCollector(O5MMaterialTable& materials);

    // Fills `outBuffers` and returns the frame's draw list: frustum-culled and
    // stably sorted by materialIndex. The returned list is owned by the
    // collector and valid until the next collect(). Every draw item's
    // material must be registered in the table (throws std::out_of_range
    // otherwise); items without any material are skipped and counted.
    const O5MDrawList& collect(O5MWorld& world, const glm::mat4& viewProj,
                               O5MMeshBufferSet& outBuffers);

    [[nodiscard]] const Stats& stats(void) const { return m_stats; }
    // The list returned by the last collect().
    [[nodiscard]] const O5MDrawList& lastDrawList(void) const { return m_visible; }

private:
    void addBuffers(O5MMeshBufferSet& outBuffers, vk::Buffer vertexBuffer, vk::DeviceSize vertexBytes,
                    vk::Buffer indexBuffer, vk::DeviceSize indexBytes);

    O5MMaterialTable& m_materials;
    O5MCullingSystem m_culling;
    O5MDrawList m_candidates;
    O5MDrawList m_visible;
    Stats m_stats;
};

#endif // !O5M_SCENE_COLLECTOR_H
