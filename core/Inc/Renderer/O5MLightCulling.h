#ifndef O5M_LIGHT_CULLING_H
#define O5M_LIGHT_CULLING_H

#include <span>
#include <string>
#include <string_view>

#include <glm/glm.hpp>
#include <vulkan/vulkan.hpp>

#include "RenderGraph/O5MRendergraph.h"
#include "RHI/O5MDescriptorAllocator.h"
#include "RHI/O5MDevice.h"
#include "Renderer/O5MLightTypes.h"

// Initialization data for a light culling algorithm. The algorithm owns its
// culling resources, descriptor sets and pipelines; the device, allocator and
// global set layout must outlive it.
struct O5MLightCullingInit {
    O5MDevice& device;
    O5MDescriptorAllocator& descriptors;
    vk::DescriptorSetLayout globalSetLayout; // set 0: camera, lights, ...
    vk::Format hdrFormat;                    // format of hdrInput / hdrOutput
    uint32_t frameInFlight;                  // for per-frame CPU-written data
    std::string shaderRoot;                  // absolute root for #include lookup
    std::string assetRoot;                   // absolute asset root (LTC LUTs)
};

// Raw handles behind the input resources. Only changes when an input image is
// recreated (initial setup and resize). Callers must ensure the device is idle
// when calling updateInputs(): descriptor sets are rewritten in place.
struct O5MLightCullingInputViews {
    vk::Extent2D extent;
    vk::ImageView sceneColor; // G-buffer albedo
    vk::ImageView normal;     // G-buffer normal
    vk::ImageView depth;      // sampled depth
    vk::ImageView hdrInput;   // lighting-global output
};

// Per-frame input to prepare() and addPasses(). The ResourceInfo fields are
// graph declarations for the same resources as InputViews (plus camera, lights,
// pointLightsBuffer, areaLightsBuffer and the final hdrOutput target).
struct O5MLightCullingFrame {
    uint32_t frameSlot = 0;
    vk::DescriptorSet globalSet = nullptr;
    glm::mat4 viewProj{1.0f};
    std::span<const O5MPointLight> pointLights;
    std::span<const O5MAreaLight> areaLights;
    O5MRendergraphNS::ResourceInfo camera;
    O5MRendergraphNS::ResourceInfo lights;
    O5MRendergraphNS::ResourceInfo pointLightsBuffer;
    O5MRendergraphNS::ResourceInfo areaLightsBuffer;
    O5MRendergraphNS::ResourceInfo sceneColor;
    O5MRendergraphNS::ResourceInfo normal;
    O5MRendergraphNS::ResourceInfo depth;
    O5MRendergraphNS::ResourceInfo hdrInput;
    O5MRendergraphNS::ResourceInfo hdrOutput;
};

// Strategy interface for light culling (punctual + rectangular area lights).
// A backend owns both the culling passes and the light shading pass(es) that
// turn hdrInput into hdrOutput, so its producer/consumer data layout stays
// internal. The app only supplies frame inputs, the graph, and the output
// target.
class O5MLightCullingAlgorithm {
public:
    virtual ~O5MLightCullingAlgorithm() = default;

    virtual std::string_view name() const noexcept = 0;

    // Rebuild extent-dependent resources and rewrite long-lived descriptor
    // sets. Called once at startup and on every resize/input-view change while
    // the queue is idle.
    virtual void updateInputs(const O5MLightCullingInputViews& inputs) = 0;

    // CPU-side per-frame work (culling / uploads) before graph construction.
    // Must respect the frame-slot rule for any CPU-written GPU resource.
    virtual void prepare(const O5MLightCullingFrame& frame) {
        (void)frame;
    }

    // Register this algorithm's culling and point-light shading passes. Must
    // not allocate Vulkan objects, compile shaders or rewrite descriptors.
    // Must ensure hdrOutput is written even when there are zero lights.
    virtual void addPasses(O5MRendergraph& graph,
                           const O5MLightCullingFrame& frame) = 0;
};

#endif // O5M_LIGHT_CULLING_H
