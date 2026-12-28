#ifndef O5M_LIGHT_CULLING_H
#define O5M_LIGHT_CULLING_H

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <vulkan/vulkan.hpp>

#include "RenderGraph/O5MRendergraph.h"
#include "RHI/O5MDescriptorAllocator.h"
#include "RHI/O5MDevice.h"
#include "Renderer/O5MLightTypes.h"

struct O5MLightCullingInit {
    O5MDevice& device;
    O5MDescriptorAllocator& descriptors;
    vk::DescriptorSetLayout globalSetLayout; // set 0: camera, lights, ...
    vk::Format hdrFormat;                    // format of hdrInput / hdrOutput
    uint32_t frameInFlight;                  // for per-frame CPU-written data
    std::string shaderRoot;                  // absolute root for #include lookup
    std::string assetRoot;                   // absolute asset root (LTC LUTs)
    // Fullscreen fragment shader of the deferred lighting pass. The default is
    // the Phase 4 exercise; an app can point it at its own implementation.
    std::string lightingFrag = "pbr/pbr_point_lights.frag";
};

struct O5MLightCullingInputViews {
    vk::Extent2D extent;
    // Needed by the deferred lighting pass only (addLightingPass); a
    // culling-only pipeline (Forward+) leaves them null.
    vk::ImageView sceneColor; // G-buffer albedo
    vk::ImageView normal;     // G-buffer normal
    // Needed by every strategy: tile-depth reads it.
    vk::ImageView depth;      // sampled depth
    // Deferred lighting pass only, see above.
    vk::ImageView hdrInput;   // lighting-global output
    // Optional G-buffer material channel (metallic / roughness / ao) for the
    // deferred lighting pass (set 1 b10 of the tile strategy).
    vk::ImageView material = nullptr;
};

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

// A light culling strategy is two halves that the render graph keeps in one
// dependency chain:
//   1. culling passes   -- read depth, build the per-tile light lists.
//   2. lighting pass    -- the deferred fullscreen pass that reads the lists
//                          and adds the culled lights on top of hdrInput.
// A deferred pipeline wants both (addPasses). Forward+ wants only the first
// half and binds the lists into its own geometry pass (lightListBindings /
// writeLightListSet), which is the point of the split.
class O5MLightCullingAlgorithm {
public:
    virtual ~O5MLightCullingAlgorithm() = default;

    virtual std::string_view name() const noexcept = 0;

    // Rewrites long-lived descriptor sets in place: only with the queue idle
    // (after a swapchain rebuild).
    virtual void updateInputs(const O5MLightCullingInputViews& inputs) = 0;

    virtual void prepare(const O5MLightCullingFrame& frame) {
        (void)frame;
    }

    // Half 1: the culling passes, e.g. tile-depth -> tile-cull. Must be
    // declared before whichever pass consumes the lists.
    virtual void addCullingPasses(O5MRendergraph& graph,
                                  const O5MLightCullingFrame& frame) = 0;

    // Half 2: the deferred lighting pass (reads hdrInput, writes hdrOutput).
    // Optional: a strategy without one is culling-only.
    virtual void addLightingPass(O5MRendergraph& graph,
                                 const O5MLightCullingFrame& frame) {
        (void)graph;
        (void)frame;
    }

    // Both halves, in order: what a deferred pipeline declares.
    void addPasses(O5MRendergraph& graph, const O5MLightCullingFrame& frame) {
        addCullingPasses(graph, frame);
        addLightingPass(graph, frame);
    }

    // The tile lists as a forward shading pass binds them: the bindings of a
    // descriptor set layout that, merged with the pass's own inputs, becomes
    // one set of that pass; writeLightListSet() then fills the list bindings
    // of a set allocated from such a layout. Call writeLightListSet() after
    // every updateInputs() (the list buffers are recreated on resize).
    // Empty for a strategy without lists.
    [[nodiscard]] virtual std::vector<BindingDesc> lightListBindings() const {
        return {};
    }
    virtual void writeLightListSet(DescriptorSet set) { (void)set; }

    // Optional LTC LUT textures a forward shading pass needs to evaluate the
    // culled area lights: merged into the same set as lightListBindings()
    // (tile strategy: bindings 8 / 9, matching lighting-points' set 1).
    // Empty / no-op for a strategy that does not provide them.
    [[nodiscard]] virtual std::vector<BindingDesc> areaLutBindings() const { return {}; }
    virtual void writeAreaLutSet(DescriptorSet set) { (void)set; }

    // The declaration that goes with that binding: call it in the setup
    // lambda of the pass that reads the lists, after addCullingPasses().
    // Without it the graph sees no reader of the lists, culls the culling
    // passes as dead, and the pass samples stale buffers (declare and bind
    // must come from the same source).
    virtual void declareLightListReads(O5MPassBuilder& builder) const { (void)builder; }
};

#endif // O5M_LIGHT_CULLING_H
