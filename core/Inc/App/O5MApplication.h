#ifndef O5M_APPLICATION_H
#define O5M_APPLICATION_H

#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <type_traits>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>
#include <glm/glm.hpp>

#include "App/O5MFrameRing.h"
#include "App/O5MInput.h"
#include "Platform/O5MWindow.h"
#include "RHI/O5MDescriptorAllocator.h"
#include "RHI/O5MDevice.h"
#include "RHI/O5MSwapchain.h"
#include "Renderer/O5MFrameGlobals.h"
#include "Renderer/O5MIBLBaker.h"
#include "Renderer/O5MMaterialLibrary.h"
#include "Renderer/O5MMaterialTable.h"
#include "Renderer/O5MDebugView.h"
#include "Renderer/O5MModelLibrary.h"
#include "Renderer/O5MPresentation.h"
#include "Renderer/O5MPersistentTargets.h"
#include "Renderer/O5MRenderFrame.h"
#include "Renderer/O5MSceneCollector.h"
#include "Renderer/O5MSceneRenderer.h"
#include "Renderer/O5MShaderLibrary.h"
#include "RenderGraph/O5MRendergraph.h"
#include "Scene/O5MCameraComponent.h"
#include "Scene/O5MEntityHandle.h"
#include "Scene/O5MWorld.h"

#ifndef O5M_SHADER_DIR
#define O5M_SHADER_DIR "shaders"
#endif

#ifndef O5M_ASSET_DIR
#define O5M_ASSET_DIR "assets"
#endif

struct O5MAppConfig {
    std::string title = "o5m";
    uint32_t width = 1280;
    uint32_t height = 720;
    uint32_t framesInFlight = 2;
    // Enables VK_LAYER_KHRONOS_validation with synchronization validation
    // when the layer is installed; every run then doubles as a sync check.
    bool validation = true;
    bool logFps = true;
    uint32_t smokeFrames = 0;   // > 0: exit after N rendered frames (unattended runs)
    // > 0: force a swapchain rebuild every N frames. Resize cannot be driven
    // unattended, so this is how the rebuild path gets a sync check in a
    // smoke run.
    uint32_t rebuildEvery = 0;
    // Run stage 2 every frame: O5MSceneCollector walks the ECS, culls and
    // fills O5MRenderFrame::draws / meshBuffers, and the material table is
    // uploaded per slot. Off = no ECS walk at all (fullscreen-only apps).
    bool collectScene = false;
    bool logDrawStats = false;  // print "[draw] visible/candidates" every 120 frames
    // Print the compiled graph (graph.dump(): execution order, barriers) of
    // frame dumpGraphFrame. Development tool; compares against the design
    // docs' pass tables. Frame 0 starts from the imported layouts; a later
    // frame shows the steady state.
    bool dumpGraph = false;
    uint32_t dumpGraphFrame = 0;
    // "HDR -> screen": tonemap / debug shader paths. Shaders are the user's.
    O5MPresentationDesc presentation;
    // Start on this debug view (O5MDebugViewName; empty = tonemap).
    std::string debugView;
    // > 0: cycle the active renderer's debug views every N frames (smoke runs
    // cannot press Tab).
    uint32_t cycleDebugEvery = 0;
    std::string shaderRoot = O5M_SHADER_DIR;
    std::string assetRoot = O5M_ASSET_DIR;
};

// Applies the flags every app understands to `config`:
//   --frames N   exit after N rendered frames
// Returns false on an unknown flag (and prints the usage line).
bool O5MParseCommonArgs(int argc, char** argv, O5MAppConfig& config);

// Everything one frame hands to whoever declares the graph (stage 3) is
// O5MRenderFrame (Renderer/O5MRenderFrame.h): the renderer and onBuildGraph
// both receive it.

// The composition root: window, instance, device, swapchain, the frames-in-
// flight ring, input, the ECS world, the shared renderer kit and the
// renderers. run() is the frame loop of the seven-stage model (README "Frame
// pipeline"); the app only supplies the stage-1 and stage-3 hooks and picks a
// renderer.
class O5MApplication {
public:
    // Stage 3, after the active renderer declared its passes (when there is
    // one): the place for read-back or passes that consume the renderer's
    // targets. It must not write the backbuffer: the renderer's last pass
    // owns it. Without a renderer this hook is the whole frame (fullscreen
    // apps), and it owns the backbuffer.
    using BuildGraphFn = std::function<void(O5MRendergraph& graph, O5MRenderFrame& frame)>;

    // Stage 1 hook, runs right before world().update(dt).
    std::function<void(float dt)> onUpdate;
    // Runs after a swapchain rebuild, once every swapchain-sized target of the
    // application and of every renderer has been recreated. The queue is idle
    // here.
    std::function<void(vk::Extent2D extent)> onResize;
    BuildGraphFn onBuildGraph;

    explicit O5MApplication(O5MAppConfig config);
    ~O5MApplication(void);

    O5MApplication(const O5MApplication&) = delete;
    O5MApplication& operator=(const O5MApplication&) = delete;

    // Frame loop until the window closes or smokeFrames was reached.
    // Returns 0 on a clean exit, 1 on an exception.
    int run(void);

    [[nodiscard]] const O5MAppConfig& config(void) const { return m_config; }

    [[nodiscard]] O5MWorld& world(void) { return m_world; }
    [[nodiscard]] O5MEntityHandle cameraEntity(void) const { return m_cameraEntity; }
    [[nodiscard]] O5MCameraComponent* camera(void) { return m_camera; }
    [[nodiscard]] O5MInput& input(void) { return m_input; }
    [[nodiscard]] O5MWindow& window(void) { return m_window; }
    // The frames-in-flight ring: exposed for development tools that must wait
    // for a submitted frame (e.g. O5MTargetReadback) before reading it back.
    [[nodiscard]] O5MFrameRing& frames(void) { return m_frames; }

    // --- renderers -----------------------------------------------------------
    // Load time: T(kit, args...) is appended to the list and becomes the
    // active renderer if there was none. Scene collection switches on:
    // renderers draw the ECS. bakeIBL() first if the renderer wants a sky: the
    // kit hands it the IBL set as it is now.
    template <typename T, typename... Args>
        requires std::is_base_of_v<O5MSceneRenderer, T> &&
                 std::is_constructible_v<T, O5MRenderKit&, Args&&...>
    T& addRenderer(Args&&... args) {
        auto renderer = std::make_unique<T>(m_kit, std::forward<Args>(args)...);
        T& reference = *renderer;
        m_renderers.push_back(std::move(renderer));
        m_presentation->onActiveRenderer(activeRenderer());
        if (m_config.collectScene == false) {
            m_config.collectScene = true;
            std::cout << "[ok] scene collection on (renderer present)\n";
        }
        return reference;
    }
    // Which renderer builds the graph. The first one added is active by
    // default. Switching between frames is safe; each renderer tracks the
    // layouts of its own targets.
    void useRenderer(size_t index);
    // --- "HDR -> screen": fullscreen / compute effects, debug views, tonemap
    [[nodiscard]] O5MPresentation& effects(void) { return *m_presentation; }
    [[nodiscard]] O5MDebugView debugView(void) const { return m_presentation->debugView(); }
    [[nodiscard]] const std::vector<O5MDebugView>& debugViews(void) const {
        return m_presentation->debugViews();
    }
    void setDebugView(O5MDebugView view) { m_presentation->setDebugView(view); }
    // What Tab does: Off -> first -> ... -> Off over the active renderer's views.
    void cycleDebugView(void) {
        m_presentation->cycleDebugView();
        std::cout << "[ok] debug view: " << O5MDebugViewName(m_presentation->debugView()) << "\n";
    }
    [[nodiscard]] size_t rendererCount(void) const { return m_renderers.size(); }
    // nullptr without renderers.
    [[nodiscard]] O5MSceneRenderer* activeRenderer(void);
    // nullptr when the index is out of range or the type differs.
    template <typename T>
    [[nodiscard]] T* renderer(size_t index) {
        return index < m_renderers.size() ? dynamic_cast<T*>(m_renderers[index].get()) : nullptr;
    }

    // Shared renderer kit: one of each, used by every renderer.
    [[nodiscard]] O5MDevice& device(void) { return m_device; }
    [[nodiscard]] O5MSwapchain& swapchain(void) { return m_swapchain; }
    [[nodiscard]] uint32_t queueFamily(void) const { return m_queueFamily; }
    [[nodiscard]] O5MDescriptorAllocator& descriptors(void) { return m_descriptors; }
    [[nodiscard]] O5MShaderLibrary& shaders(void) { return m_shaders; }
    [[nodiscard]] O5MPersistentTargets& targets(void) { return m_targets; }
    [[nodiscard]] O5MFrameGlobals& globals(void) { return m_globals; }
    [[nodiscard]] O5MMaterialTable& materialTable(void) { return m_materialTable; }

    // --- app-facing scene services -----------------------------------------
    // The lights of the frame; edit any time, uploaded per frame slot.
    [[nodiscard]] O5MLightSet& lights(void) { return m_globals.lights(); }
    // materials().create() registers in the GPU table (set 1 / set 2).
    [[nodiscard]] O5MMaterialLibrary& materials(void) { return m_materials; }
    // models().load("models/x.glb") imports, registers materials, spawns entities.
    [[nodiscard]] O5MModelLibrary& models(void) { return m_models; }
    [[nodiscard]] O5MSceneCollector& collector(void) { return m_collector; }

    // Load-time: runs the split-sum IBL bake once (blocks until the GPU is
    // idle) and binds b3 / b4 / b5 of every frame set. Call before run(), or
    // at least with nothing in flight. Replacing an earlier bake is allowed.
    void bakeIBL(const O5MIBLBaker::Config& config, bool dumpGraph = false);
    // nullptr until bakeIBL().
    [[nodiscard]] const O5MIblSet* ibl(void) const { return m_ibl.get(); }

private:
    void runLoop(void);
    void rebuildSwapchain(void);
    void importBackbuffer(O5MRendergraph& graph, uint32_t imageIndex);
    void syncBackbufferLayout(const O5MRendergraph& graph, uint32_t imageIndex);

    O5MAppConfig m_config;

    // Declaration order is construction AND destruction order: the window
    // owns the event bus and the surface, the swapchain needs the device, the
    // ring needs the swapchain, and everything GPU-side must be gone before
    // the device and instance are. The scene services release their GPU
    // resources (models first: meshes before materials and textures) before
    // the allocator's pools go.
    O5MWindow m_window;
    vk::raii::Context m_context;
    vk::raii::Instance m_instance;
    const uint32_t m_queueFamily;
    O5MDevice m_device;
    vk::raii::SurfaceKHR m_surface;
    O5MSwapchain m_swapchain;
    O5MFrameRing m_frames;
    O5MInput m_input;
    O5MWorld m_world;
    O5MEntityHandle m_cameraEntity;
    O5MCameraComponent* m_camera = nullptr;   // owned by the camera entity
    O5MDescriptorAllocator m_descriptors;
    O5MShaderLibrary m_shaders;
    O5MPersistentTargets m_targets;
    O5MMaterialTable m_materialTable;
    O5MFrameGlobals m_globals;
    O5MMaterialLibrary m_materials;
    O5MSceneCollector m_collector;
    O5MModelLibrary m_models;
    O5MMeshBufferSet m_meshBuffers;           // stage-2 output, lives for the frame
    std::unique_ptr<O5MIblSet> m_ibl;
    // What the renderers get: the kit services by reference, the swapchain
    // facts and the IBL set (set by bakeIBL).
    O5MRenderKit m_kit;
    std::unique_ptr<O5MPresentation> m_presentation;
    // After the kit services they use, so they are gone before those are.
    std::vector<std::unique_ptr<O5MSceneRenderer>> m_renderers;
    size_t m_activeRenderer = 0;

    std::string m_backbufferName = "backbuffer";
    std::optional<ResourceInfo> m_backbufferInfo;
    std::vector<vk::ImageLayout> m_backbufferLayouts;   // one per swapchain image
};

#endif // !O5M_APPLICATION_H
