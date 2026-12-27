#ifndef O5M_PRESENTATION_H
#define O5M_PRESENTATION_H

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDescriptorAllocator.h"
#include "Renderer/O5MDebugView.h"
#include "Renderer/O5MPersistentTargets.h"
#include "Renderer/O5MRenderFrame.h"
#include "Renderer/O5MSceneRenderer.h"

class O5MPipeline;
class O5MRendergraph;

// How an effect touches a resource. One O5MEffectBinding drives both halves:
// the pass declaration in the render graph and the descriptor write.
enum class O5MEffectAccess : uint8_t { Sampled, StorageRead, StorageWrite };

struct O5MEffectBinding {
    // A persistent target by name, looked up in this order: the presentation's
    // own targets ("fx:<name>", what effects produce), then the active
    // renderer's, then the application's (O5MApplication::targets()).
    std::string resource;
    uint32_t binding = 0;
    O5MEffectAccess access = O5MEffectAccess::Sampled;
    // Only read for a resource the presentation creates on this binding
    // ("fx:<name>" + StorageWrite, or a fullscreen effect's output).
    vk::Format format = vk::Format::eR16G16B16A16Sfloat;
};

struct O5MPresentationDesc {
    std::string tonemapFrag = "fullscreen/tonemap.frag";
    std::string debugFrag = "fullscreen/pbr_debug.frag";
    std::string fullscreenVert = "fullscreen/quad.vert";
    std::string copyFrag = "fullscreen/copy.frag";   // only with setCaptureScreen(true)
    vk::Format hdrFormat = vk::Format::eR16G16B16A16Sfloat;
};

// "HDR -> screen": everything between the active renderer's output and the
// backbuffer.
//
//   renderer output ──► fullscreen effects in registration order ──► tonemap ──► backbuffer
//   compute effects: declared first, produce "fx:" targets any later pass can bind
//   debug view (replaces tonemap): the renderer's G-buffer / depth / tile lists
//
// An app registers effects at load time with one binding list per effect; the
// presentation derives the pass declarations, the set layouts and the
// descriptor writes from that single list, so an effect cannot bind something
// it did not declare. Descriptor sets exist per frames-in-flight slot and are
// rewritten at the start of each frame (the slot's previous frame has
// completed by then), which is what makes switching renderers or debug views
// between frames safe.
//
// Debug shader contract (default fullscreen/pbr_debug.frag):
//   set 0  frame globals (common/camera.glsl)
//   set 1  b0 uAlbedo, b1 uNormal, b2 uMaterial, b3 uEmissive (sampler2D);
//          the culling strategy's list bindings (tile: b4 count, b5 list,
//          b6 area count, b7 area list); b8 uDepth.
//          A view the renderer does not have binds another of its views.
//   push constant { uint mode; } = O5MDebugView, fragment stage.
class O5MPresentation {
public:
    // Namespace of the targets effects produce: bind them as "fx:<name>".
    static constexpr const char* kEffectPrefix = "fx:";
    // LDR target of setCaptureScreen(true): what goes to the backbuffer.
    static constexpr const char* kScreen = "screen";
    static constexpr uint32_t kDepthBinding = 8;

    O5MPresentation(O5MRenderKit& kit, O5MPersistentTargets& appTargets,
                    O5MPresentationDesc desc = {});
    ~O5MPresentation(void);

    // --- effects (load time, before run()) ---------------------------------
    // Fullscreen pass after the renderer (and after every earlier effect):
    // reads `bindings`, writes the HDR target "fx:<name>". The tonemap reads
    // the last fullscreen effect's output.
    void addFullscreen(const std::string& name, const std::string& fragPath,
                       std::vector<O5MEffectBinding> bindings);
    // Compute pass before the fullscreen effects: one thread group per
    // `threadGroupSize` pixels of the swapchain extent. An output is a
    // binding with access StorageWrite on "fx:<name>": the presentation
    // allocates that target (swapchain-sized, `format`) and the pass declares
    // the write.
    void addCompute(const std::string& name, const std::string& compPath,
                    std::array<uint32_t, 3> threadGroupSize,
                    std::vector<O5MEffectBinding> bindings);
    [[nodiscard]] size_t effectCount(void) const { return m_effects.size(); }
    // What tonemap reads: the renderer's output name, or "fx:<name>".
    [[nodiscard]] std::string finalSource(void) const;

    // --- debug views ----------------------------------------------------------
    [[nodiscard]] O5MDebugView debugView(void) const { return m_debugView; }
    // Of the active renderer, in cycling order. Empty: no debug pass.
    [[nodiscard]] const std::vector<O5MDebugView>& debugViews(void) const {
        return m_debugViews;
    }
    // Throws std::invalid_argument when the active renderer cannot show it.
    void setDebugView(O5MDebugView view);
    // Off -> first -> ... -> last -> Off, over the active renderer's views.
    void cycleDebugView(void);

    // Development: the tonemap / debug pass renders into the LDR target
    // kScreen and a copy pass writes the backbuffer, so a read-back of
    // kScreen captures what is on screen. Needs the queue idle (load time).
    void setCaptureScreen(bool enable);

    // The presentation's targets ("fx:*", kScreen).
    [[nodiscard]] O5MPersistentTargets& targets(void) { return m_targets; }
    [[nodiscard]] const O5MPresentationDesc& desc(void) const { return m_desc; }

private:
    friend class O5MApplication;

    struct Effect {
        std::string name;
        bool compute = false;
        std::vector<O5MEffectBinding> bindings;
        std::array<uint32_t, 3> groupSize{1, 1, 1};   // compute: thread group size
        std::unique_ptr<O5MPipeline> pipeline;
        DescriptorSetLayoutHandle layout{};
        std::vector<DescriptorSet> sets;              // one per slot
    };

    // Stage 3, after the active renderer declared its passes. Declares the
    // effects and the final pass, and writes this slot's sets.
    void buildGraph(O5MRendergraph& graph, O5MRenderFrame& frame, O5MSceneRenderer& renderer);
    // Stage 4.
    void syncLayouts(const O5MRendergraph& graph) { m_targets.syncLayouts(graph); }
    // The active renderer changed (between frames): rebuilds what depends on
    // its list bindings and drops a debug view it cannot show.
    void onActiveRenderer(O5MSceneRenderer* renderer);
    // After a swapchain rebuild: reallocate the swapchain-sized targets and
    // the per-slot dispatch sizes.
    void onResize(vk::Extent2D extent);

    // The target a binding names, imported into this frame's graph.
    ResourceInfo& resolve(O5MRendergraph& graph, const std::string& resource);
    O5MPersistentTarget* find(const std::string& resource);
    // Allocates a target the presentation owns on demand.
    O5MPersistentTarget& ensureEffectTarget(const std::string& name, vk::Format format);
    void createEffectPipeline(Effect& effect, const std::string& shaderPath);
    void createFinalPipelines(void);
    // Debug layout / pipeline / per-slot sets depend on the active
    // renderer's list bindings; rebuilt when those change.
    void ensureDebugPipeline(void);
    void writeEffectSet(Effect& effect, uint32_t slot);
    void writeDebugSet(uint32_t slot);
    void writeFinalSet(uint32_t slot);
    void addFinalPass(O5MRendergraph& graph, const O5MRenderFrame& frame, O5MSceneRenderer& renderer);

    O5MRenderKit& m_kit;
    O5MPersistentTargets& m_appTargets;
    O5MPresentationDesc m_desc;
    vk::Extent2D m_extent;
    O5MPersistentTargets m_targets;
    vk::raii::Sampler m_sampler = nullptr;
    std::vector<Effect> m_effects;

    O5MSceneRenderer* m_renderer = nullptr;
    O5MDebugView m_debugView = O5MDebugView::Off;
    std::vector<O5MDebugView> m_debugViews;
    O5MDebugSources m_debugSources;

    DescriptorSetLayoutHandle m_debugLayout{};
    std::vector<BindingDesc> m_debugListBindings;   // what m_debugLayout was built for
    std::vector<DescriptorSet> m_debugSets;
    DescriptorSetLayoutHandle m_singleImageLayout{};
    std::vector<DescriptorSet> m_finalSets;         // tonemap input, per slot
    std::vector<DescriptorSet> m_copySets;          // copy input, per slot
    std::unique_ptr<O5MPipeline> m_debugPipeline;
    std::unique_ptr<O5MPipeline> m_tonemapPipeline;
    std::unique_ptr<O5MPipeline> m_copyPipeline;
    bool m_captureScreen = false;
};

#endif // !O5M_PRESENTATION_H
