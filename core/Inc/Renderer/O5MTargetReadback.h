#ifndef O5M_TARGET_READBACK_H
#define O5M_TARGET_READBACK_H

#include <cstdint>
#include <string>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDevice.h"
#include "RenderGraph/O5MRendergraph.h"
#include "Renderer/O5MPersistentTargets.h"

// Development tool: copies one persistent color target back to the CPU after a
// frame, for unattended checks and captures (no display or screen-recording
// permission needed). One request = one frame. The target must have been
// created with the eTransferSrc usage bit.
class O5MTargetReadback {
public:
    O5MTargetReadback(O5MDevice& device, O5MPersistentTargets& targets, std::string targetName);

    // Copy the target on the next frame whose graph goes through addPass().
    void request(void) { m_requested = true; }
    [[nodiscard]] bool requested(void) const { return m_requested; }

    // Stage 3: adds the copy pass. Call it after the pass that produces the
    // target. Returns true when a copy was scheduled for this frame.
    bool addPass(O5MRendergraph& graph);

    // After the copied frame's fence has signalled (O5MFrameRing::waitAllIdle is
    // enough): the raw texels, row-major, top row first, in the target's
    // format. Only valid after addPass() returned true for that frame.
    std::vector<uint8_t> readTexels(void) const;

    [[nodiscard]] vk::Extent2D extent(void) const { return m_extent; }
    [[nodiscard]] vk::Format format(void) const;

private:
    void ensureBuffer(vk::Extent2D extent);

    O5MDevice& m_device;
    O5MPersistentTargets& m_targets;
    const std::string m_targetName;
    bool m_requested = false;
    bool m_hasBuffer = false;
    vk::Extent2D m_extent{};
    std::pair<vk::raii::Buffer, vk::raii::DeviceMemory> m_staging{nullptr, nullptr};
    std::string m_bufferName;
};

#endif // !O5M_TARGET_READBACK_H
