#include "App/O5MApplication.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace {

using Clock = std::chrono::high_resolution_clock;

uint32_t findGraphicsQueueFamily(const vk::raii::PhysicalDevice& physicalDevice) {
    const auto properties = physicalDevice.getQueueFamilyProperties();
    for (uint32_t i = 0; i < properties.size(); ++i) {
        if (properties[i].queueFlags & vk::QueueFlagBits::eGraphics)
            return i;
    }
    throw std::runtime_error("no queue family with graphics support");
}

vk::raii::PhysicalDevice pickPhysicalDevice(const vk::raii::Instance& instance) {
    vk::raii::PhysicalDevices physicalDevices(instance);
    if (physicalDevices.empty())
        throw std::runtime_error("no Vulkan physical device");
    return std::move(physicalDevices.front());
}

vk::raii::Instance createInstance(const vk::raii::Context& context, const bool wantValidation) {
    vk::ApplicationInfo appInfo;
    appInfo.setApiVersion(VK_API_VERSION_1_2)
        .setPApplicationName("o5m")
        .setApplicationVersion(1)
        .setPEngineName("O5M")
        .setEngineVersion(1);

    std::vector<const char*> validationLayers;
    if (wantValidation) {
        for (const auto& layer : context.enumerateInstanceLayerProperties()) {
            if (std::string_view(layer.layerName) == "VK_LAYER_KHRONOS_validation") {
                validationLayers.push_back("VK_LAYER_KHRONOS_validation");
                break;
            }
        }
    }
    const bool useValidation = !validationLayers.empty();

    auto extensions = O5MWindow::getRequiredInstanceExtensions();
#ifdef __APPLE__
    extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
#endif

    vk::InstanceCreateInfo instanceInfo;
    instanceInfo.setPApplicationInfo(&appInfo)
        .setPEnabledLayerNames(validationLayers)
        .setPEnabledExtensionNames(extensions);
#ifdef __APPLE__
    instanceInfo.setFlags(vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR);
#endif

    if (!useValidation)
        return vk::raii::Instance(context, instanceInfo);

    // Synchronization validation rides on a pNext chain that has to outlive
    // the constructor call below.
    const vk::ValidationFeatureEnableEXT enables[] = {
        vk::ValidationFeatureEnableEXT::eSynchronizationValidation,
    };
    vk::ValidationFeaturesEXT validationFeatures;
    validationFeatures.setEnabledValidationFeatures(enables);
    instanceInfo.setPNext(&validationFeatures);
    std::cout << "[ok] validation layer enabled (synchronization validation on)\n";
    return vk::raii::Instance(context, instanceInfo);
}

vk::raii::Device createDevice(const vk::raii::PhysicalDevice& physicalDevice,
                              const uint32_t queueFamily) {
    const float queuePriority = 1.0f;
    vk::DeviceQueueCreateInfo queueInfo;
    queueInfo.setQueueFamilyIndex(queueFamily)
        .setQueueCount(1)
        .setPQueuePriorities(&queuePriority);

    vk::PhysicalDeviceDynamicRenderingFeatures dynamicRendering;
    dynamicRendering.setDynamicRendering(true);

    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME,
    };
#ifdef __APPLE__
    deviceExtensions.push_back("VK_KHR_portability_subset");
#endif

    vk::DeviceCreateInfo deviceInfo;
    deviceInfo.setQueueCreateInfos(queueInfo)
        .setPEnabledExtensionNames(deviceExtensions)
        .setPNext(&dynamicRendering);
    return vk::raii::Device(physicalDevice, deviceInfo);
}

} // namespace

bool O5MParseCommonArgs(const int argc, char** argv, O5MAppConfig& config) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--frames" && i + 1 < argc) {
            config.smokeFrames = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (arg == "--rebuild-every" && i + 1 < argc) {
            config.rebuildEvery = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (arg == "--no-validation") {
            config.validation = false;
        } else if (arg == "--dump-graph") {
            config.dumpGraph = true;
        } else if (arg == "--dump-graph-frame" && i + 1 < argc) {
            config.dumpGraph = true;
            config.dumpGraphFrame = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (arg == "--debug" && i + 1 < argc) {
            config.debugView = argv[++i];
        } else if (arg == "--cycle-debug" && i + 1 < argc) {
            config.cycleDebugEvery = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else {
            std::cerr << "unknown argument: " << arg << "\n"
                      << "  --frames N         exit after N rendered frames\n"
                      << "  --rebuild-every N  force a swapchain rebuild every N frames\n"
                      << "  --no-validation    run without the validation layer\n"
                      << "  --dump-graph       print the compiled graph of the first frame\n"
                      << "  --dump-graph-frame N   ... of frame N (steady state from frame 1 on)\n"
                      << "  --debug NAME      start on a debug view (off / depth / normal / albedo / material /\n"
                      << "                    emissive / tile-lights) instead of the tonemapped frame\n"
                      << "  --cycle-debug N   cycle the active renderer's debug views every N frames\n";
            return false;
        }
    }
    return true;
}

O5MApplication::O5MApplication(O5MAppConfig config)
    : m_config(std::move(config)),
      m_window(m_config.title, m_config.width, m_config.height),
      m_context(),
      m_instance(createInstance(m_context, m_config.validation)),
      m_queueFamily(findGraphicsQueueFamily(pickPhysicalDevice(m_instance))),
      m_device(pickPhysicalDevice(m_instance),
               createDevice(pickPhysicalDevice(m_instance), m_queueFamily), m_queueFamily),
      m_surface(m_window.createSurface(m_instance)),
      m_swapchain(m_device, m_surface, [&] {
          const auto [w, h] = m_window.getFramebufferSize();
          return vk::Extent2D{std::max(1u, w), std::max(1u, h)};
      }()),
      m_frames(m_device, m_swapchain, m_queueFamily, m_config.framesInFlight),
      m_input(m_window),
      m_descriptors(m_device),
      m_shaders(m_device, m_config.shaderRoot),
      m_targets(m_device, m_swapchain.getExtent()),
      m_materialTable(m_device, m_descriptors, m_config.framesInFlight),
      m_globals(m_device, m_descriptors, m_config.framesInFlight),
      m_materials(m_materialTable),
      m_collector(m_materialTable),
      m_models(m_device, m_config.assetRoot, m_world, m_materials),
      m_kit(O5MRenderKit{
          .device = m_device,
          .descriptors = m_descriptors,
          .shaders = m_shaders,
          .globals = m_globals,
          .materials = m_materialTable,
          .ibl = nullptr,
          .assetRoot = m_config.assetRoot,
          .framesInFlight = m_config.framesInFlight,
          .swapchainFormat = m_swapchain.getFormat(),
          .swapchainExtent = m_swapchain.getExtent(),
          .hdrFormat = vk::Format::eR16G16B16A16Sfloat,
          .appTargets = &m_targets,
      }) {
    std::cout << "[ok] device: " << m_device.getPhysicalDevice().getProperties().deviceName
              << "\n";
    std::cout << "[ok] swapchain " << m_swapchain.getExtent().width << "x"
              << m_swapchain.getExtent().height << " "
              << vk::to_string(m_swapchain.getFormat()) << "\n";

    m_backbufferLayouts.assign(m_swapchain.getImageCount(), vk::ImageLayout::eUndefined);

    m_cameraEntity = m_world.createEntity("camera");
    m_camera = m_world.getEntity(m_cameraEntity)->addComponent<O5MCameraComponent>();
    m_input.attachCamera(m_camera);

    m_presentation = std::make_unique<O5MPresentation>(m_kit, m_targets, m_config.presentation);
}

O5MApplication::~O5MApplication(void) = default;

void O5MApplication::bakeIBL(const O5MIBLBaker::Config& config, const bool dumpGraph) {
    m_ibl = O5MIBLBaker::bake(m_device, m_descriptors, m_shaders, m_queueFamily, config, dumpGraph);
    m_globals.bindIBL(*m_ibl);
    m_kit.ibl = m_ibl.get();   // renderers created from now on see the bake
}

void O5MApplication::useRenderer(const size_t index) {
    if (index >= m_renderers.size())
        throw std::out_of_range("O5MApplication::useRenderer: " + std::to_string(index) +
                                " (have " + std::to_string(m_renderers.size()) + ")");
    m_activeRenderer = index;
    m_presentation->onActiveRenderer(activeRenderer());
}

O5MSceneRenderer* O5MApplication::activeRenderer(void) {
    return m_activeRenderer < m_renderers.size() ? m_renderers[m_activeRenderer].get() : nullptr;
}

int O5MApplication::run(void) {
    try {
        runLoop();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] " << e.what() << "\n";
        // Let in-flight GPU work finish before the members are torn down. Only
        // the queue is drained: a fence that was reset for a frame that never
        // got submitted would never signal.
        try {
            m_device.getQueue().waitIdle();
        } catch (const std::exception& drainError) {
            std::cerr << "[FAIL] while draining the GPU: " << drainError.what() << "\n";
        }
        return 1;
    }
}

void O5MApplication::runLoop(void) {
    m_world.init();

    if (!m_config.debugView.empty()) {
        const std::optional<O5MDebugView> view = O5MDebugViewFromName(m_config.debugView);
        if (!view)
            throw std::invalid_argument("unknown debug view '" + m_config.debugView + "'");
        setDebugView(*view);
        std::cout << "[ok] debug view: " << m_config.debugView << "\n";
    }

    if (m_config.smokeFrames == 0)
        std::cout << "[ok] " << m_config.title << " running (frames-in-flight="
                  << m_frames.slotCount() << ") -- ESC to quit\n";

    auto lastTime = Clock::now();
    auto fpsWindowStart = lastTime;
    uint32_t fpsCounter = 0;
    uint64_t renderedFrames = 0;
    uint64_t rebuildSweep = 0;
    float elapsedSeconds = 0.f;
    bool rebuildQueued = false;

    while (!m_window.shouldClose() &&
           (m_config.smokeFrames == 0 || renderedFrames < m_config.smokeFrames)) {
        m_window.pollEvents();
        m_input.beginFrame();

        // Minimized (zero-sized framebuffer): keep pumping events, draw nothing.
        const auto [fbWidth, fbHeight] = m_window.getFramebufferSize();
        if (fbWidth == 0 || fbHeight == 0) {
            m_input.endFrame();
            continue;
        }

        const auto now = Clock::now();
        const float deltaTime = std::chrono::duration<float>(now - lastTime).count();
        lastTime = now;

        const vk::Extent2D extent = m_swapchain.getExtent();
        const float aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
        m_camera->setAspectRatio(aspect);

        // Stage 1: update.
        if (onUpdate)
            onUpdate(deltaTime);
        m_world.update(deltaTime);
        if (m_config.cycleDebugEvery != 0 && renderedFrames % m_config.cycleDebugEvery == 0)
            cycleDebugView();

        // Camera matrices are a frame snapshot too: taken once, after the update.
        elapsedSeconds += deltaTime;
        const glm::mat4 view = m_camera->getViewMatrix();
        const glm::mat4 proj = m_camera->getProjectionMatrix();
        O5MCameraData cameraData;
        cameraData.view = view;
        cameraData.proj = proj;
        cameraData.camPos = glm::vec4(glm::vec3(glm::inverse(view)[3]), 1.0f);
        cameraData.params = {elapsedSeconds, aspect, m_camera->getNearPlane(),
                             m_camera->getFarPlane()};

        // Stage 2: collect. The only place in a frame where handles resolve.
        if (m_config.collectScene) {
            m_collector.collect(m_world, proj * view, m_meshBuffers);
            if (m_config.logDrawStats && renderedFrames % 120 == 0) {
                const O5MSceneCollector::Stats& stats = m_collector.stats();
                std::cout << "[draw] " << stats.visible << "/" << stats.candidates
                          << " (set2 binds " << stats.textureSetBinds << ", no material "
                          << stats.withoutMaterial << ", " << m_meshBuffers.vertexBuffers.size()
                          << " meshes)\n";
            }
        }

        // Resize takes priority over everything else in the loop.
        ++rebuildSweep;
        if (rebuildQueued || m_window.takeResizeFlag() ||
            (m_config.rebuildEvery != 0 && rebuildSweep % m_config.rebuildEvery == 0)) {
            rebuildQueued = false;
            rebuildSwapchain();
            m_input.endFrame();
            continue;
        }

        // Stage 6/7 entry: fence wait + acquire.
        const O5MFrameRing::Ticket ticket = m_frames.beginFrame();
        if (ticket.needsRebuild) {
            rebuildSwapchain();
            m_input.endFrame();
            continue;
        }

        // Per-slot CPU writes: the slot's previous frame is done (fence waited).
        m_globals.upload(ticket.slot, cameraData);
        if (m_config.collectScene)
            m_materialTable.upload(ticket.slot);

        {
            O5MRendergraph graph(m_device);
            importBackbuffer(graph, ticket.imageIndex);
            O5MRenderFrame frame{
                .slot = ticket.slot,
                .imageIndex = ticket.imageIndex,
                .extent = extent,
                .timeSeconds = elapsedSeconds,
                .deltaTime = deltaTime,
                .camera = cameraData,
                .viewProj = proj * view,
                .draws = m_config.collectScene ? &m_collector.lastDrawList() : nullptr,
                .meshBuffers = m_config.collectScene ? &m_meshBuffers : nullptr,
                .globals = m_globals.import(graph, ticket.slot),
                .backbuffer = *m_backbufferInfo,
            };
            // Stage 3: declare. The active renderer first (its last pass owns
            // the backbuffer), then the app's hook for what consumes its
            // targets -- or, without a renderer, the app's whole frame.
            // Stage 4: compile + read back persistent layouts.
            if (O5MSceneRenderer* renderer = activeRenderer()) {
                renderer->buildGraph(graph, frame);
                m_presentation->buildGraph(graph, frame, *renderer);
            }
            if (onBuildGraph)
                onBuildGraph(graph, frame);
            graph.compile();
            if (m_config.dumpGraph && renderedFrames == m_config.dumpGraphFrame)
                graph.dump();
            syncBackbufferLayout(graph, ticket.imageIndex);
            m_targets.syncLayouts(graph);
            // Only the renderer that declared this frame: a target name is
            // interned process-wide, so two renderers' "hdrColor" share one
            // handle, and an inactive renderer's ledger must not learn the
            // layout of the active one's image.
            if (O5MSceneRenderer* renderer = activeRenderer()) {
                renderer->syncLayouts(graph);
                m_presentation->syncLayouts(graph);
            }
            if (m_ibl)
                m_ibl->syncLayouts(graph);
            // Stage 5/6/7: record, submit, present.
            if (!m_frames.endFrame(graph))
                rebuildQueued = true;
        }
        m_input.endFrame();

        ++renderedFrames;
        ++fpsCounter;
        if (m_config.logFps &&
            std::chrono::duration<float>(now - fpsWindowStart).count() >= 1.0f) {
            std::cout << "[fps] " << fpsCounter << " (" << (1000.0f / std::max(1u, fpsCounter))
                      << " ms/frame)\n";
            fpsCounter = 0;
            fpsWindowStart = now;
        }
    }

    m_frames.waitAllIdle();
    m_device.getQueue().waitIdle();
    std::cout << "[ok] " << renderedFrames << " frames rendered, clean exit\n";
}

void O5MApplication::rebuildSwapchain(void) {
    // A zero-sized framebuffer (minimized) keeps the previous extent.
    const auto [w, h] = m_window.getFramebufferSize();
    const vk::Extent2D extent =
        (w == 0 || h == 0) ? m_swapchain.getExtent() : vk::Extent2D{w, h};

    m_frames.rebuild(extent);   // swapchain + semaphore pools, blocks until idle
    m_backbufferLayouts.assign(m_swapchain.getImageCount(), vk::ImageLayout::eUndefined);
    m_targets.recreate(m_swapchain.getExtent());
    for (const auto& renderer : m_renderers)
        renderer->onResize(m_swapchain.getExtent());
    m_presentation->onResize(m_swapchain.getExtent());
    if (onResize)
        onResize(m_swapchain.getExtent());
    std::cout << "[ok] swapchain rebuilt " << m_swapchain.getExtent().width << "x"
              << m_swapchain.getExtent().height << "\n";
}

void O5MApplication::importBackbuffer(O5MRendergraph& graph, const uint32_t imageIndex) {
    m_backbufferInfo.emplace(m_backbufferName, m_swapchain.getExtent(), m_swapchain.getFormat(),
                             ResourceSource::Imported);
    // The swapchain image was last touched by the presentation engine and the
    // acquire; the only thing ordering our first barrier after that is the
    // acquire semaphore wait, which happens at kAcquireWaitStage. Declaring
    // that stage here is what makes the first barrier a real execution
    // dependency on the wait (sync validation: WRITE_AFTER_READ on the image
    // otherwise, one per frame).
    graph.importTexture(m_backbufferName, m_swapchain.getImages()[imageIndex],
                        *m_swapchain.getViews()[imageIndex], m_swapchain.getFormat(),
                        m_swapchain.getExtent(), vk::ImageUsageFlagBits::eColorAttachment,
                        m_backbufferLayouts[imageIndex], O5MFrameRing::kAcquireWaitStage);
}

void O5MApplication::syncBackbufferLayout(const O5MRendergraph& graph,
                                          const uint32_t imageIndex) {
    m_backbufferLayouts[imageIndex] = graph.finalLayout(m_backbufferInfo->handle);
}
