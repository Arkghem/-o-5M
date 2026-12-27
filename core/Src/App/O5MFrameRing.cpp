#include "App/O5MFrameRing.h"

#include <algorithm>
#include <stdexcept>

namespace {

vk::raii::CommandPool makeCommandPool(const vk::raii::Device& device, uint32_t queueFamily) {
    vk::CommandPoolCreateInfo info;
    info.setFlags(vk::CommandPoolCreateFlagBits::eResetCommandBuffer)
        .setQueueFamilyIndex(queueFamily);
    return vk::raii::CommandPool(device, info);
}

vk::raii::CommandBuffers makeCommandBuffers(const vk::raii::Device& device,
                                            const vk::raii::CommandPool& pool,
                                            uint32_t count) {
    vk::CommandBufferAllocateInfo info;
    info.setCommandPool(*pool)
        .setLevel(vk::CommandBufferLevel::ePrimary)
        .setCommandBufferCount(count);
    return vk::raii::CommandBuffers(device, info);
}

vk::raii::Fence makeSignaledFence(const vk::raii::Device& device) {
    vk::FenceCreateInfo info;
    info.setFlags(vk::FenceCreateFlagBits::eSignaled);
    return vk::raii::Fence(device, info);
}

vk::raii::Semaphore makeSemaphore(const vk::raii::Device& device) {
    return vk::raii::Semaphore(device, vk::SemaphoreCreateInfo());
}

std::vector<vk::raii::Semaphore> makeSemaphores(const vk::raii::Device& device, uint32_t count) {
    std::vector<vk::raii::Semaphore> pool;
    pool.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
        pool.push_back(makeSemaphore(device));
    return pool;
}

} // namespace

O5MFrameRing::O5MFrameRing(O5MDevice& device, O5MSwapchain& swapchain, uint32_t queueFamily,
                           uint32_t slots)
    : m_device(device),
      m_swapchain(swapchain),
      m_slots(std::max(1u, slots)),
      m_commandPool(makeCommandPool(device.getDevice(), queueFamily)),
      m_commandBuffers(makeCommandBuffers(device.getDevice(), m_commandPool, m_slots)) {
    // Fences start signaled: the first wait of every slot is a no-op.
    m_frameFences.reserve(m_slots);
    m_imageAvailable.reserve(m_slots);
    for (uint32_t i = 0; i < m_slots; ++i) {
        m_frameFences.push_back(makeSignaledFence(device.getDevice()));
        m_imageAvailable.push_back(makeSemaphore(device.getDevice()));
    }
    m_renderFinished = makeSemaphores(device.getDevice(), swapchain.getImageCount());
}

O5MFrameRing::Ticket O5MFrameRing::beginFrame(void) {
    Ticket ticket;
    ticket.slot = static_cast<uint32_t>(m_frameCounter % m_slots);
    ticket.commandBuffer = &m_commandBuffers[ticket.slot];

    // The slot's previous submission must be done before any per-slot
    // resource (command buffer, UBO) is touched again.
    (void)m_device.getDevice().waitForFences(*m_frameFences[ticket.slot], true, UINT64_MAX);

    const auto [imageIndex, needsRebuild] = m_swapchain.acquire(m_imageAvailable[ticket.slot]);
    ticket.imageIndex = imageIndex;
    if (needsRebuild) {
        // The fence stays signaled, so the next wait on this slot is a no-op.
        ticket.needsRebuild = true;
        return ticket;
    }
    // Fences are only reset once a submit is certain to happen.
    m_device.getDevice().resetFences(*m_frameFences[ticket.slot]);

    m_current = ticket;
    return ticket;
}

bool O5MFrameRing::endFrame(O5MRendergraph& graph) {
    return submitAndPresent(&graph);
}

bool O5MFrameRing::skipFrame(void) {
    return submitAndPresent(nullptr);
}

bool O5MFrameRing::submitAndPresent(O5MRendergraph* graph) {
    const uint32_t slot = m_current.slot;
    const uint32_t imageIndex = m_current.imageIndex;
    vk::raii::CommandBuffer& cmd = *m_current.commandBuffer;
    vk::raii::Semaphore& renderFinished = m_renderFinished[imageIndex];

    if (graph) {
        graph->execute(cmd, *m_device.getQueue(), &m_frameFences[slot], 0,
                       &m_imageAvailable[slot], &renderFinished);
    } else {
        cmd.begin({});
        cmd.end();
        vk::SubmitInfo submitInfo;
        // SubmitInfo only stores the POINTER to the wait stage mask and the
        // ArrayProxy rejects rvalues, hence the static member.
        submitInfo.setCommandBuffers(*cmd)
            .setWaitSemaphores(*m_imageAvailable[slot])
            .setWaitDstStageMask(kAcquireWaitStage)
            .setSignalSemaphores(*renderFinished);
        m_device.getQueue().submit(submitInfo, *m_frameFences[slot]);
    }

    ++m_frameCounter;
    return m_swapchain.present(*m_device.getQueue(), imageIndex, renderFinished);
}

void O5MFrameRing::rebuild(const vk::Extent2D extent) {
    // Idle first: O5MSwapchain::rebuild waits for the queue, and the old
    // semaphores may still be named by pending submits or presents.
    m_swapchain.rebuild(extent);
    m_imageAvailable = makeSemaphores(m_device.getDevice(), m_slots);
    m_renderFinished = makeSemaphores(m_device.getDevice(), m_swapchain.getImageCount());
}

void O5MFrameRing::waitAllIdle(void) {
    std::vector<vk::Fence> fences;
    fences.reserve(m_frameFences.size());
    for (const auto& fence : m_frameFences)
        fences.push_back(*fence);
    (void)m_device.getDevice().waitForFences(fences, true, UINT64_MAX);
}
