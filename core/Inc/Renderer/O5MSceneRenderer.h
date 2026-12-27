#ifndef O5M_SCENE_RENDERER_H
#define O5M_SCENE_RENDERER_H

#include <cstdint>
#include <string_view>
#include <vector>

#include <vulkan/vulkan.hpp>

#include "RenderGraph/O5MRendergraph.h"
#include "Renderer/O5MDebugView.h"
#include "Renderer/O5MRenderFrame.h"

class O5MLightCullingAlgorithm;

class O5MPersistentTarget;

// What a renderer offers to the debug pass of O5MPresentation: the persistent
// targets behind each view and, for the tile lists, its culling strategy.
// Anything left null is a view the renderer cannot show.
struct O5MDebugSources {
    const O5MPersistentTarget* albedo = nullptr;
    const O5MPersistentTarget* normal = nullptr;
    const O5MPersistentTarget* material = nullptr;
    const O5MPersistentTarget* emissive = nullptr;
    const O5MPersistentTarget* depth = nullptr;
    O5MLightCullingAlgorithm* culling = nullptr;   // writeLightListSet() rewrites descriptors
};

// Base of the renderers that turn a frame's draw list into an HDR image
// ("scene -> HDR"). O5MPresentation turns that image into pixels on the
// backbuffer ("HDR -> screen": effects, debug views, tonemap), so a renderer's
// last pass writes its output target and never the backbuffer.
// A renderer owns its targets, layouts, sets and pipelines and only does pass
// orchestration; the shaders (what a pass computes) are the app's / user's.
// O5MApplication owns the renderers and calls:
//   constructor (load time, queue idle) -> buildGraph() every frame
//   -> syncLayouts() after compile -> onResize() whenever the swapchain was
//   rebuilt (queue idle).
class O5MSceneRenderer {
public:
    virtual ~O5MSceneRenderer(void) = default;

    [[nodiscard]] virtual std::string_view name(void) const = 0;

    // The renderer's persistent targets, by name: what effects bind as inputs.
    [[nodiscard]] virtual O5MPersistentTargets& targets(void) = 0;
    // The HDR image the renderer ends with: what effects and tonemap read.
    [[nodiscard]] virtual const O5MPersistentTarget& output(void) const = 0;

    // Swapchain-sized targets must follow the new extent. The queue is idle.
    virtual void onResize(vk::Extent2D extent) = 0;

    // Stage 3: declare this frame's passes on `graph`. `frame` carries the
    // backbuffer (already imported; the presentation writes it), set 0, the
    // draw list and the mesh buffers. Record lambdas run during the same
    // frame, so capturing `this` is safe.
    virtual void buildGraph(O5MRendergraph& graph, O5MRenderFrame& frame) = 0;

    // Stage 4, after compile(): reads back the layouts the graph left this
    // renderer's persistent targets in, so the next frame's import tells the
    // truth. Called for the renderer that declared the frame. The default
    // does nothing.
    virtual void syncLayouts(const O5MRendergraph& graph) { (void)graph; }

    // The debug views this renderer can show, in cycling order, and the
    // sources behind them. Defaults: none.
    [[nodiscard]] virtual std::vector<O5MDebugView> debugViews(void) const { return {}; }
    virtual void collectDebugSources(O5MDebugSources& out) const { (void)out; }

protected:
    O5MSceneRenderer(void) = default;
};

#endif // !O5M_SCENE_RENDERER_H
