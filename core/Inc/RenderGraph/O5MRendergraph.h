#ifndef __O5MRENDERGRAPH__H
#define __O5MRENDERGRAPH__H

#include <array>
#include <string>
#include <vector>
#include <concepts>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDevice.h"
#include "RenderGraph/O5MRendergraphType.h"
#include "RenderGraph/O5MPassBuilder.h"
#include "RenderGraph/O5MRenderContext.h"

using namespace O5MRendergraphNS;

class O5MRendergraph {
private:
    std::unordered_map<ResourceHandle, std::array<SyncScope, 2>> m_stateRecords;
    std::unordered_map<ResourceHandle, ResourceInfo> m_resourceInfos; //only description, no physcial resource, thus we can copy this.
    std::unordered_map<ResourceHandle, PhysicalResource> m_physicalResources; //the place we put the physcial resource in

    std::vector<PassDesc> m_passDescs;
    std::vector<uint32_t> m_executionOrder;

    std::vector<ResourceHandle> m_outputResources;

    O5MDevice& m_device;
public:
    O5MRendergraph(O5MDevice& device) : m_device(device) {};

    void addResourceInfo(ResourceInfo& info) {
        m_resourceInfos.try_emplace(info.handle, info);
    }

    void markOutput(ResourceHandle handle) {
        if (!m_resourceInfos.contains(handle))
            throw std::runtime_error("Output resource handle " + std::to_string(handle) +
                                     " not found in the graph.");
        m_outputResources.push_back(handle);
    }

    //In the future we might need to write a pass handle generator to replace the index.
    template <typename SetupFn, typename ExecuteFn>
        requires std::invocable<SetupFn, O5MPassBuilder&> &&
                 std::invocable<ExecuteFn, O5MRenderContext&, vk::raii::CommandBuffer&> 
    void addGraphicPass(const std::string& debugName, SetupFn setup, ExecuteFn execute) {
        PassDesc passDesc {
            .debugName = debugName,
            .kind = PassKind::Graphic,
            .executeFunc = execute
        };

        O5MPassBuilder builder(this, passDesc);
        setup(builder);

        m_passDescs.push_back(passDesc);
    }

    template <typename SetupFn, typename ExecuteFn>
        requires std::invocable<SetupFn, O5MPassBuilder&> &&
                 std::invocable<ExecuteFn, O5MRenderContext&, vk::raii::CommandBuffer&> 
    void addComputePass(std::string debugName, SetupFn setup, ExecuteFn execute) {
        PassDesc passDesc {
            .debugName = debugName,
            .kind = PassKind::Compute,
            .executeFunc = execute
        };

        O5MPassBuilder builder(this, passDesc);
        setup(builder);

        m_passDescs.push_back(passDesc);
    }

    //external resource import. not clear if it will goes into m_physicalResources
    //currentStages: the stage scope of the last external access to the image
    //(see ImageInfo::initalStages). Leave at the default unless something
    //outside this application's submissions touches the image -- a swapchain
    //image passes the acquire wait stage (O5MFrameRing::kAcquireWaitStage).
    ResourceHandle importTexture(
        std::string debugName,
        vk::Image image,
        vk::ImageView view,
        vk::Format format,
        vk::Extent2D extent,
        vk::ImageUsageFlags actualUsage,
        vk::ImageLayout currentLayout,
        vk::PipelineStageFlags currentStages = vk::PipelineStageFlagBits::eTopOfPipe
    );

    ResourceHandle importBuffer(
        std::string debugName,
        vk::Buffer buffer,
        vk::DeviceSize size,
        vk::BufferUsageFlags actualUsage
    );

    void compile(void);
    void execute(vk::raii::CommandBuffer& commandBuffer, vk::Queue queue,
                 vk::raii::Fence* fence = nullptr, uint32_t frameIndex = 0,
                 vk::raii::Semaphore* waitSemaphore = nullptr,
                 vk::raii::Semaphore* signalSemaphore = nullptr);

    //debug only: print out the compile result
    void dump(void) const;

    // Layout an image resource ends the frame in. compile() simulates the
    // frame twice and leaves the steady-state result in m_stateRecords, so a
    // persistent image that is imported into the next frame must be imported
    // with exactly this layout -- otherwise its first barrier starts from a
    // lie (validation: oldLayout != current layout). Throws on an unknown handle.
    vk::ImageLayout finalLayout(ResourceHandle handle) const {
        const auto it = m_stateRecords.find(handle);
        if (it == m_stateRecords.end())
            throw std::runtime_error("finalLayout: resource handle " +
                                     std::to_string(handle) + " is not in the graph");
        return it->second[0].layout;
    }
};

#endif //__O5MRENDERGRAPH__H

