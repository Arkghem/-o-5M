#ifndef O5M_FRAME_RING_H
#define O5M_FRAME_RING_H

#include <cstdint>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDevice.h"
#include "RHI/O5MSwapchain.h"
#include "RenderGraph/O5MRendergraph.h"

// The frames-in-flight ring plus the two semaphore pools of the P2 design:
// command buffers, fences, imageAvailable and every per-slot CPU buffer live
// per FRAME SLOT, renderFinished lives per SWAPCHAIN IMAGE (the presentation
// engine still holds an image until it is re-acquired).
class O5MFrameRing {
public:
    // Stage at which every submit waits on the acquire semaphore. Must match
    // the wait stage O5MRendergraph::execute() hard-codes, and is the stage an
    // imported swapchain image must declare as its external scope
    // (importTexture's currentStages): the presentation engine's access to the
    // image is ordered only by this wait.
    static constexpr vk::PipelineStageFlags kAcquireWaitStage =
        vk::PipelineStageFlagBits::eColorAttachmentOutput;

    struct Ticket {
        uint32_t slot = 0;          // index into every per-slot array
        uint32_t imageIndex = 0;    // acquired swapchain image
        bool needsRebuild = false;  // out of date / suboptimal: rebuild() and skip the frame
        vk::raii::CommandBuffer* commandBuffer = nullptr;
    };

    O5MFrameRing(O5MDevice& device, O5MSwapchain& swapchain, uint32_t queueFamily,
                 uint32_t slots);

    O5MFrameRing(const O5MFrameRing&) = delete;
    O5MFrameRing& operator=(const O5MFrameRing&) = delete;

    // Stage 6/7 entry: waits for the slot's previous submission, then acquires
    // an image. On needsRebuild nothing was reset: call rebuild() and continue.
    Ticket beginFrame(void);

    // Records + submits the compiled graph on the slot's command buffer (frame
    // fence, imageAvailable wait, renderFinished signal) and presents.
    // Returns false when the swapchain needs a rebuild.
    bool endFrame(O5MRendergraph& graph);

    // Presents the acquired image without drawing anything, so the slot's
    // fence still signals and the image returns to the swapchain.
    // Returns false when the swapchain needs a rebuild.
    bool skipFrame(void);

    // Swapchain rebuild plus both semaphore pools. Blocks until the queue is
    // idle (inside O5MSwapchain::rebuild).
    void rebuild(vk::Extent2D extent);

    // Blocks until every submitted frame has finished.
    void waitAllIdle(void);

    [[nodiscard]] uint32_t slotCount(void) const { return m_slots; }
    [[nodiscard]] uint64_t frameCount(void) const { return m_frameCounter; }

private:
    bool submitAndPresent(O5MRendergraph* graph);

    O5MDevice& m_device;
    O5MSwapchain& m_swapchain;
    const uint32_t m_slots;
    uint64_t m_frameCounter = 0;
    Ticket m_current;

    vk::raii::CommandPool m_commandPool;
    vk::raii::CommandBuffers m_commandBuffers;
    std::vector<vk::raii::Fence> m_frameFences;
    std::vector<vk::raii::Semaphore> m_imageAvailable;   // one per frame slot
    std::vector<vk::raii::Semaphore> m_renderFinished;   // one per swapchain image
};

#endif // !O5M_FRAME_RING_H
