#ifndef O5M_DRAW_LIST_RECORDER_H
#define O5M_DRAW_LIST_RECORDER_H

#include <array>
#include <cstdint>
#include <limits>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "Renderer/O5MDeferredRenderer.h"   // O5MModelPushConstant
#include "Renderer/O5MMaterialTable.h"
#include "Renderer/O5MRenderFrame.h"
#include "RHI/O5MPipeline.h"

// Stage 3 helper: imports the frame's vertex / index buffers (stage-2 output,
// de-duplicated by the collector) and hands back their declarations, for
// `builder.read(info, BufRead::VertexIndex)` in the geometry pass's setup.
inline void O5MImportMeshBuffers(O5MRendergraph& graph, const O5MMeshBufferSet* meshBuffers,
                                 std::vector<ResourceInfo>& vertexBuffers,
                                 std::vector<ResourceInfo>& indexBuffers) {
    if (meshBuffers == nullptr)
        return;
    const auto import = [&graph](const std::vector<O5MMeshBufferSet::Entry>& entries,
                                 std::vector<ResourceInfo>& out) {
        for (const O5MMeshBufferSet::Entry& entry : entries) {
            graph.importBuffer(entry.info.debugName, entry.buffer, entry.size,
                               std::get<BufferInfo>(entry.info.info).usage);
            out.push_back(entry.info);
        }
    };
    import(meshBuffers->vertexBuffers, vertexBuffers);
    import(meshBuffers->indexBuffers, indexBuffers);
}

// Stage 5 helper shared by every geometry pass (deferred G-buffer, Forward+
// depth prepass and opaque pass): records the frame's draw list on a pipeline
// that was built with these set layouts, in this order:
//   set 0  frame globals of the slot        (O5MFrameGlobals::layout())
//   set 1  material params of the slot      (O5MMaterialTable::paramsLayout())
//   set 2  per-material textures            (O5MMaterialTable::textureLayout())
// and the push range of O5MModelPushConstant in the vertex and fragment
// stages. A pipeline with more sets (set 3 ..) must have them bound by the
// caller before this runs. Nothing here resolves a resource handle: the list
// is sorted by materialIndex, so set 2 is bound once per material run.
inline void O5MRecordDrawList(O5MPipeline& pipeline, vk::raii::CommandBuffer& cmd,
                              const O5MRenderFrame& frame, const O5MFrameGlobals& globals,
                              const O5MMaterialTable& materials) {
    if (frame.draws == nullptr)
        return;
    constexpr uint32_t kNoMaterial = std::numeric_limits<uint32_t>::max();
    constexpr auto kStages =
        vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment;

    pipeline.bindPipeline(cmd);
    pipeline.bindDescriptorSets(
        cmd, 0, std::array<vk::DescriptorSet, 2>{globals.set(frame.slot),
                                                 materials.paramSet(frame.slot)});
    uint32_t boundMaterial = kNoMaterial;
    for (const O5MDrawItem& item : *frame.draws) {
        if (item.materialIndex != boundMaterial) {
            boundMaterial = item.materialIndex;
            // bindDescriptorSet() would bind at set 0.
            pipeline.bindDescriptorSets(
                cmd, 2, std::array<vk::DescriptorSet, 1>{
                            materials.textureSet(item.materialIndex).set});
        }
        const O5MModelPushConstant push{item.model, item.materialIndex};
        pipeline.pushConstant(cmd, kStages, push);
        cmd.bindVertexBuffers(0, {item.vertexBuffer}, {0});
        cmd.bindIndexBuffer(item.indexBuffer, 0, vk::IndexType::eUint32);
        cmd.drawIndexed(item.indexCount, 1, item.firstIndex, item.vertexOffset, 0);
    }
}

#endif // !O5M_DRAW_LIST_RECORDER_H
