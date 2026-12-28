#ifndef O5M_RENDER_FRAME_H
#define O5M_RENDER_FRAME_H

#include <cstdint>
#include <string>

#include <glm/glm.hpp>
#include <vulkan/vulkan.hpp>

#include "Renderer/O5MDrawItem.h"
#include "Renderer/O5MFrameGlobals.h"
#include "Renderer/O5MIBLBaker.h"
#include "Renderer/O5MMaterialTable.h"
#include "Renderer/O5MSceneCollector.h"
#include "Renderer/O5MShaderLibrary.h"

class O5MPersistentTargets;

// What one frame hands to the renderer's stage 3 (and to onBuildGraph). Filled
// by O5MApplication between stage 2 and stage 3. It is a frame snapshot: the
// buffers it names must stay alive until this frame's fence signals.
struct O5MRenderFrame {
    uint32_t slot = 0;          // frames-in-flight slot: index into per-slot buffers
    uint32_t imageIndex = 0;    // acquired swapchain image
    vk::Extent2D extent{};
    float timeSeconds = 0.f;    // wall time since the loop started
    float deltaTime = 0.f;
    O5MCameraData camera;       // what set 0 b0 holds for this frame
    glm::mat4 viewProj{1.f};
    // Stage 2 results; null when scene collection is off.
    const O5MDrawList* draws = nullptr;            // culled, sorted by materialIndex
    const O5MMeshBufferSet* meshBuffers = nullptr; // de-duplicated VB/IB, for importBuffer
    // Set 0 of this slot: the four global buffers, already imported.
    O5MFrameGlobals::FrameResources globals;
    // The acquired swapchain image, already imported as "backbuffer" with the
    // layout it is really in. The last pass writes it with TexWrite::Present.
    ResourceInfo& backbuffer;
};

// The renderer kit: the services every O5MSceneRenderer shares, owned by
// O5MApplication and handed to each renderer by reference.
struct O5MRenderKit {
    O5MDevice& device;
    O5MDescriptorAllocator& descriptors;
    O5MShaderLibrary& shaders;       // also knows the shader root
    O5MFrameGlobals& globals;        // set 0 + the lights of the frame
    O5MMaterialTable& materials;     // set 1 (params) + set 2 (textures)
    O5MIblSet* ibl = nullptr;        // null until the bake ran (import() is non-const)
    std::string assetRoot;
    uint32_t framesInFlight = 2;
    vk::Format swapchainFormat = vk::Format::eUndefined;
    vk::Extent2D swapchainExtent{};  // initial; renderers learn changes through onResize()
    vk::Format hdrFormat = vk::Format::eR16G16B16A16Sfloat;
    // The application's own persistent targets: a renderer whose desc names an
    // app target (the shadow map) imports it from here.
    O5MPersistentTargets* appTargets = nullptr;
};

#endif // !O5M_RENDER_FRAME_H
