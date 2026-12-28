#ifndef O5M_FORWARD_PLUS_RENDERER_H
#define O5M_FORWARD_PLUS_RENDERER_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDescriptorAllocator.h"
#include "Renderer/O5MLightCulling.h"
#include "Renderer/O5MPersistentTargets.h"
#include "Renderer/O5MSceneRenderer.h"

struct O5MForwardPlusRendererDesc {
    // eUndefined: query the device (O5MPersistentTargets::pickDepthFormat).
    vk::Format depthFormat = vk::Format::eUndefined;
    // Both geometry passes share the vertex shader (object.vert); a Forward+
    // fragment shader gets the same varyings.
    std::string geometryVert = "geometry/object.vert";
    std::string depthOnlyFrag = "geometry/depth_only.frag";   // the prepass writes depth only
    std::string forwardFrag = "pbr/pbr_forward.frag";         // shades with the tile lists
    std::string skyFrag = "pbr/sky.frag";                     // sky where depth == 1
    std::string fullscreenVert = "fullscreen/quad.vert";
    // Added to both color targets (eTransferSrc to read one back).
    vk::ImageUsageFlags colorTargetExtraUsage = {};
    // Empty = the tile strategy. Only its culling passes are declared; its
    // tile lists are bound into the opaque pass (set 3).
    std::function<std::unique_ptr<O5MLightCullingAlgorithm>(const O5MLightCullingInit&)>
        makeCulling;
    // Optional shadow map target name, see O5MDeferredRendererDesc::shadowTarget.
    std::string shadowTarget;
};

// Forward+ pipeline:
//   depth-prepass    draw list -> depth (depth-only pipeline)
//   culling passes   the strategy's addCullingPasses(): tile-depth, tile-cull
//   forward-opaque   draw list -> hdrColor; the shader reads depth (set 3 b0)
//                    and the tile lists (set 3 b4..b7) and lights each pixel
//   sky              fullscreen: hdrColor passthrough, sky where depth == 1 -> hdrFinal
// The output is hdrFinal; O5MPresentation tonemaps it (or shows a debug view).
//
// Why the opaque pass tests depth in the shader instead of binding the depth
// attachment: the render graph is single-writer and has no use for "depth
// attachment, read-only", so a second pass touching depth can only declare
// TexRead::Sampled. Adding that use is an exercise for the app author
// (docs/phase5-app-layer.md section 5); the pass then gains early-Z.
//
// Shader bindings of forward-opaque:
//   set 0  frame globals   set 1  material params   set 2  material textures
//   set 3  b0 depth (sampler2D)  +  the strategy's list bindings (tile: b4
//        tileLightCount, b5 tileLightList, b6 tileAreaLightCount, b7 tileAreaLightList)
// and of sky: set 0 frame globals, set 1 b0 hdrColor, b1 depth, b2 sky cube.
class O5MForwardPlusRenderer final : public O5MSceneRenderer {
public:
    static constexpr const char* kDepth = "depth";
    static constexpr const char* kHdrColor = "hdrColor";   // forward-opaque output
    static constexpr const char* kHdrFinal = "hdrFinal";   // sky output: the renderer's output
    static constexpr uint32_t kDepthBinding = 0;           // set 3 of forward-opaque

    O5MForwardPlusRenderer(O5MRenderKit& kit, O5MForwardPlusRendererDesc desc = {});
    ~O5MForwardPlusRenderer(void) override;

    [[nodiscard]] std::string_view name(void) const override { return "forward+"; }
    void onResize(vk::Extent2D extent) override;
    void buildGraph(O5MRendergraph& graph, O5MRenderFrame& frame) override;
    void syncLayouts(const O5MRendergraph& graph) override;

    [[nodiscard]] O5MPersistentTargets& targets(void) override { return m_targets; }
    [[nodiscard]] const O5MPersistentTarget& output(void) const override {
        return m_targets.at(kHdrFinal);
    }
    [[nodiscard]] const O5MForwardPlusRendererDesc& desc(void) const { return m_desc; }

    // No G-buffer here: depth and the tile counts.
    [[nodiscard]] std::vector<O5MDebugView> debugViews(void) const override;
    void collectDebugSources(O5MDebugSources& out) const override;

private:
    void createTargets(void);
    void createCulling(void);
    void createDescriptorSets(void);
    void createPipelines(void);
    // Rewritten in place when the targets are recreated (queue idle).
    void writeOpaqueSet(void);
    void writeSkySet(void);
    void updateCullingInputs(void);

    O5MRenderKit& m_kit;
    O5MForwardPlusRendererDesc m_desc;
    vk::Extent2D m_extent;
    O5MPersistentTargets m_targets;
    vk::raii::Sampler m_sampler = nullptr;
    std::unique_ptr<O5MLightCullingAlgorithm> m_culling;
    DescriptorSetLayoutHandle m_opaqueLayout{};
    DescriptorSetLayoutHandle m_skyLayout{};
    DescriptorSet m_opaqueSet{};
    DescriptorSet m_skySet{};
    std::unique_ptr<O5MPipeline> m_prepassPipeline;
    std::unique_ptr<O5MPipeline> m_opaquePipeline;
    std::unique_ptr<O5MPipeline> m_skyPipeline;
};

#endif // !O5M_FORWARD_PLUS_RENDERER_H
