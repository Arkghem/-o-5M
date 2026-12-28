#ifndef O5M_DEFERRED_RENDERER_H
#define O5M_DEFERRED_RENDERER_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDescriptorAllocator.h"
#include "Renderer/O5MLightCulling.h"
#include "Renderer/O5MPersistentTargets.h"
#include "Renderer/O5MSceneRenderer.h"

// Push constant block of every geometry pass. Mirrors shaders/common/model.glsl.
struct O5MModelPushConstant {
    glm::mat4 model{1.0f};        // object -> world
    uint32_t materialIndex = 0;   // index into the material table (set 1)
    float width = 0.0f;           // outline width (the P3 stencil outline pass)
    uint32_t debugFlags = 0;
    uint32_t pad = 0;
};
static_assert(sizeof(O5MModelPushConstant) == 80, "O5MModelPushConstant must match common/model.glsl");

// What the G-buffer holds. Channel i is fragment output location i of the
// G-buffer fragment shader and also a persistent target of that name. The
// table drives the targets, the G-buffer pipeline's color formats and set 1 of
// the lighting-global pass, so shaders and descriptors cannot drift apart.
struct O5MGBufferLayout {
    struct Channel {
        std::string name;            // also the persistent target's name
        vk::Format format = vk::Format::eUndefined;
        uint32_t lightingBinding = 0;   // set 1 binding of lighting-global
    };
    std::vector<Channel> channels;
    // eUndefined: query the device (O5MPersistentTargets::pickDepthFormat).
    vk::Format depthFormat = vk::Format::eUndefined;
    // Bindings of what is not a channel in set 1 of lighting-global. The
    // defaults match shaders/pbr/gbuffer_read.glsl (b2 depth, b3 sky cube).
    uint32_t depthLightingBinding = 2;
    uint32_t skyLightingBinding = 3;

    // What geometry/object.frag writes today: albedo, normal, material,
    // emissive. Channels 0 / 1 must stay albedo / normal: the light culling
    // strategy samples them as such. Channels 2 / 3 take the first free
    // bindings (b4 / b5) so gbuffer_read.glsl keeps its b0..b3 unchanged.
    static O5MGBufferLayout standard(void);

    [[nodiscard]] std::vector<vk::Format> colorFormats(void) const;
};

struct O5MDeferredRendererDesc {
    O5MGBufferLayout gbuffer = O5MGBufferLayout::standard();
    std::string gbufferVert = "geometry/object.vert";
    std::string gbufferFrag = "geometry/object.frag";
    std::string lightingFrag = "pbr/pbr_lighting.frag";
    std::string fullscreenVert = "fullscreen/quad.vert";
    // Added to every color target of this renderer, e.g. eTransferSrc to read
    // a G-buffer channel back with O5MTargetReadback.
    vk::ImageUsageFlags colorTargetExtraUsage = {};
    // The culling strategy that owns the passes between lighting-global and
    // tonemap (tile-depth, tile-cull, lighting-points). Empty = the tile
    // strategy. It must read hdrInput and write hdrOutput: that is what makes
    // this pipeline deferred.
    std::function<std::unique_ptr<O5MLightCullingAlgorithm>(const O5MLightCullingInit&)>
        makeCulling;
    // Optional: name of an application persistent depth target (app.targets())
    // that a separate pass in onBuildGraph fills with a sun shadow depth map.
    // When set, lighting-global declares a sampled read of it, so the graph
    // orders the shadow pass before lighting; the shader samples frame set 0 b2.
    std::string shadowTarget;
};

// Deferred pipeline (docs/phase4-light-culling.md, "runtime graph" pass table):
//   gbuffer            draw list -> G-buffer channels + depth/stencil
//   lighting-global    sun + IBL + sky -> hdrColor      (reads set 0 + set 1)
//   culling passes     strategy passes, hdrColor -> hdrFinal
// The output is hdrFinal; O5MPresentation tonemaps it (or shows a debug view).
// The render graph is single-writer, so the sky lives in lighting-global and
// the culled lights are added on top of it in a second target.
class O5MDeferredRenderer final : public O5MSceneRenderer {
public:
    static constexpr const char* kDepth = "depth";
    static constexpr const char* kHdrColor = "hdrColor";   // lighting-global output
    static constexpr const char* kHdrFinal = "hdrFinal";   // the output

    // Creates targets, descriptor sets, pipelines and the culling strategy.
    // The kit's IBL pointer is read here: bakeIBL() first for a sky.
    O5MDeferredRenderer(O5MRenderKit& kit, O5MDeferredRendererDesc desc = {});
    ~O5MDeferredRenderer(void) override;

    [[nodiscard]] std::string_view name(void) const override { return "deferred"; }
    void onResize(vk::Extent2D extent) override;
    void buildGraph(O5MRendergraph& graph, O5MRenderFrame& frame) override;
    void syncLayouts(const O5MRendergraph& graph) override;

    // This renderer's targets: the G-buffer channels, kDepth, kHdrColor, kHdrFinal.
    [[nodiscard]] O5MPersistentTargets& targets(void) override { return m_targets; }
    [[nodiscard]] const O5MPersistentTarget& output(void) const override {
        return m_targets.at(kHdrFinal);
    }
    [[nodiscard]] const O5MDeferredRendererDesc& desc(void) const { return m_desc; }

    // Depth, then the G-buffer channels in table order, then the tile counts.
    [[nodiscard]] std::vector<O5MDebugView> debugViews(void) const override;
    void collectDebugSources(O5MDebugSources& out) const override;

private:
    void createTargets(void);
    void createDescriptorSets(void);
    void createPipelines(void);
    void createCulling(void);
    // Rewritten in place when the targets are recreated (queue idle).
    void writeLightingSet(void);
    void updateCullingInputs(void);

    O5MRenderKit& m_kit;
    O5MDeferredRendererDesc m_desc;
    vk::Extent2D m_extent;
    O5MPersistentTargets m_targets;
    vk::raii::Sampler m_sampler = nullptr;
    DescriptorSetLayoutHandle m_lightingLayout{};
    DescriptorSet m_lightingSet{};
    std::unique_ptr<O5MPipeline> m_gbufferPipeline;
    std::unique_ptr<O5MPipeline> m_lightingPipeline;
    std::unique_ptr<O5MLightCullingAlgorithm> m_culling;
};

#endif // !O5M_DEFERRED_RENDERER_H
