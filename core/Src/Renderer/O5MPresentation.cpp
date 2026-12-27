#include "Renderer/O5MPresentation.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <utility>

#include "RHI/O5MPipeline.h"
#include "Renderer/O5MLightCulling.h"
#include "Renderer/O5MRendererUtil.h"
#include "Renderer/O5MSceneRenderer.h"

namespace {

constexpr vk::DescriptorType kImage = vk::DescriptorType::eCombinedImageSampler;
constexpr vk::DescriptorType kStorageImage = vk::DescriptorType::eStorageImage;
constexpr auto kFragment = vk::ShaderStageFlagBits::eFragment;
constexpr auto kCompute = vk::ShaderStageFlagBits::eCompute;

// Push constant of the debug shader.
struct O5MDebugPush {
    uint32_t mode = 0;
};

vk::Extent2D dispatchFor(vk::Extent2D extent, const std::array<uint32_t, 3>& groupSize) {
    return vk::Extent2D{
        (extent.width + groupSize[0] - 1) / groupSize[0],
        (extent.height + groupSize[1] - 1) / groupSize[1],
    };
}

} // namespace

std::string_view O5MDebugViewName(const O5MDebugView view) {
    switch (view) {
        case O5MDebugView::Off: return "off";
        case O5MDebugView::Depth: return "depth";
        case O5MDebugView::Normal: return "normal";
        case O5MDebugView::Albedo: return "albedo";
        case O5MDebugView::Material: return "material";
        case O5MDebugView::Emissive: return "emissive";
        case O5MDebugView::TileLights: return "tile-lights";
    }
    return "?";
}

std::optional<O5MDebugView> O5MDebugViewFromName(const std::string_view name) {
    struct Entry {
        std::string_view name;
        O5MDebugView view;
    };
    static constexpr Entry kTable[] = {
        {"off", O5MDebugView::Off},         {"depth", O5MDebugView::Depth},
        {"normal", O5MDebugView::Normal},   {"albedo", O5MDebugView::Albedo},
        {"material", O5MDebugView::Material}, {"emissive", O5MDebugView::Emissive},
        {"tile-lights", O5MDebugView::TileLights},
    };
    std::string key;
    for (const char c : name) {
        if (c == '_')
            key.push_back('-');
        else
            key.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    for (const Entry& entry : kTable) {
        if (entry.name == key)
            return entry.view;
    }
    return std::nullopt;
}

O5MPresentation::O5MPresentation(O5MRenderKit& kit, O5MPersistentTargets& appTargets,
                                 O5MPresentationDesc desc)
    : m_kit(kit), m_appTargets(appTargets), m_desc(std::move(desc)),
      m_extent(kit.swapchainExtent), m_targets(kit.device, kit.swapchainExtent) {
    m_sampler = O5MMakeLinearSampler(kit.device);
    m_singleImageLayout = m_kit.descriptors.createLayout(DescriptorSetLayoutDesc{
        {0, kImage, kFragment},
    });
    m_finalSets = m_kit.descriptors.allocate(m_singleImageLayout, m_kit.framesInFlight);
    m_copySets = m_kit.descriptors.allocate(m_singleImageLayout, m_kit.framesInFlight);
    createFinalPipelines();
}

O5MPresentation::~O5MPresentation(void) = default;

void O5MPresentation::createFinalPipelines(void) {
    auto& shaders = m_kit.shaders;
    const auto make = [&](const std::string& frag) {
        auto pipeline = std::make_unique<O5MPipeline>(
            m_kit.device,
            O5MPipelineSpec{
                .colorFormats = {m_kit.swapchainFormat},
                .setLayouts = {m_kit.descriptors.getLayout(m_singleImageLayout)},
            });
        pipeline->createPipeline(shaders.load(m_desc.fullscreenVert).getShaderModule(),
                                 shaders.load(frag).getShaderModule());
        return pipeline;
    };
    m_tonemapPipeline = make(m_desc.tonemapFrag);
    m_copyPipeline = make(m_desc.copyFrag);
}

void O5MPresentation::setCaptureScreen(const bool enable) {
    if (enable == m_captureScreen)
        return;
    m_captureScreen = enable;
    if (!enable)
        return;
    // Load time only (the queue is idle): same format as the backbuffer, so
    // the copy is exact; TransferSrc for O5MTargetReadback.
    O5MPersistentTargetDesc desc =
        O5MPersistentTargetDesc::color(kScreen, m_kit.swapchainFormat);
    desc.usage |= vk::ImageUsageFlagBits::eTransferSrc;
    m_targets.add(std::move(desc));
}

// --- effects -----------------------------------------------------------------

O5MPersistentTarget& O5MPresentation::ensureEffectTarget(const std::string& name,
                                                          const vk::Format format) {
    if (O5MPersistentTarget* existing = m_targets.find(name)) {
        if (existing->format() != format)
            throw std::invalid_argument("effect target '" + name +
                                        "' is declared with two formats");
        return *existing;
    }
    O5MPersistentTargetDesc desc = O5MPersistentTargetDesc::color(name, format);
    desc.usage |= vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferSrc;
    return m_targets.add(std::move(desc));
}

void O5MPresentation::createEffectPipeline(Effect& effect, const std::string& shaderPath) {
    const auto stage = effect.compute ? kCompute : kFragment;
    std::vector<BindingDesc> layout;
    for (const O5MEffectBinding& b : effect.bindings) {
        O5MCheckBindingFree(layout, b.binding);
        layout.push_back(BindingDesc{
            b.binding, b.access == O5MEffectAccess::Sampled ? kImage : kStorageImage, stage});
    }
    effect.layout = m_kit.descriptors.createLayout(O5MMakeLayoutDesc(layout));
    effect.sets = m_kit.descriptors.allocate(effect.layout, m_kit.framesInFlight);

    O5MPipelineSpec spec{};
    if (!effect.compute)
        spec.colorFormats = {m_desc.hdrFormat};
    spec.setLayouts = {m_kit.descriptors.getLayout(effect.layout)};
    effect.pipeline = std::make_unique<O5MPipeline>(m_kit.device, spec);
    auto& shaders = m_kit.shaders;
    if (effect.compute) {
        effect.pipeline->createComputePipeline(shaders.load(shaderPath).getShaderModule());
    } else {
        effect.pipeline->createPipeline(shaders.load(m_desc.fullscreenVert).getShaderModule(),
                                        shaders.load(shaderPath).getShaderModule());
    }
}

void O5MPresentation::addFullscreen(const std::string& name, const std::string& fragPath,
                                    std::vector<O5MEffectBinding> bindings) {
    // The output lives under the "fx:" prefix so it never shares a name with
    // a renderer target (names are interned process-wide).
    const std::string output = std::string(kEffectPrefix) + name;
    ensureEffectTarget(output, m_desc.hdrFormat);

    Effect effect;
    effect.name = name;
    effect.bindings = std::move(bindings);
    createEffectPipeline(effect, fragPath);
    std::cout << "[ok] fullscreen effect '" << name << "' -> " << output << " (" << fragPath
              << ", " << effect.bindings.size() << " inputs)\n";
    m_effects.push_back(std::move(effect));
}

void O5MPresentation::addCompute(const std::string& name, const std::string& compPath,
                                 const std::array<uint32_t, 3> threadGroupSize,
                                 std::vector<O5MEffectBinding> bindings) {
    if (threadGroupSize[0] == 0 || threadGroupSize[1] == 0 || threadGroupSize[2] == 0)
        throw std::invalid_argument("compute effect '" + name + "': zero thread group size");
    for (const O5MEffectBinding& b : bindings) {
        if (b.access != O5MEffectAccess::StorageWrite)
            continue;
        if (b.resource.rfind(kEffectPrefix, 0) != 0)
            throw std::invalid_argument(
                "compute effect '" + name + "': a StorageWrite binding must name an fx: target "
                "(" + b.resource + "); renderer targets are written by the renderer only");
        ensureEffectTarget(b.resource, b.format);
    }

    Effect effect;
    effect.name = name;
    effect.compute = true;
    effect.bindings = std::move(bindings);
    effect.groupSize = threadGroupSize;
    createEffectPipeline(effect, compPath);
    std::cout << "[ok] compute effect '" << name << "' (" << compPath << ", "
              << threadGroupSize[0] << "x" << threadGroupSize[1] << "x" << threadGroupSize[2]
              << " threads per group)\n";
    m_effects.push_back(std::move(effect));
}

std::string O5MPresentation::finalSource(void) const {
    for (auto it = m_effects.rbegin(); it != m_effects.rend(); ++it) {
        if (!it->compute)
            return std::string(kEffectPrefix) + it->name;
    }
    return m_renderer ? m_renderer->output().name() : std::string();
}

// --- debug views ----------------------------------------------------------------

void O5MPresentation::setDebugView(const O5MDebugView view) {
    if (view != O5MDebugView::Off &&
        std::find(m_debugViews.begin(), m_debugViews.end(), view) == m_debugViews.end()) {
        std::string offered;
        for (const O5MDebugView v : m_debugViews)
            offered += (offered.empty() ? "" : ", ") + std::string(O5MDebugViewName(v));
        throw std::invalid_argument(
            "debug view '" + std::string(O5MDebugViewName(view)) + "' needs sources the active " +
            "renderer does not have (it offers: " + (offered.empty() ? "none" : offered) + ")");
    }
    m_debugView = view;
}

void O5MPresentation::cycleDebugView(void) {
    if (m_debugViews.empty()) {
        m_debugView = O5MDebugView::Off;
        return;
    }
    // Off -> views[0] -> ... -> views[n-1] -> Off
    size_t next = 0;
    const auto current = std::find(m_debugViews.begin(), m_debugViews.end(), m_debugView);
    if (current != m_debugViews.end())
        next = static_cast<size_t>(current - m_debugViews.begin()) + 1;
    m_debugView = next < m_debugViews.size() ? m_debugViews[next] : O5MDebugView::Off;
}

void O5MPresentation::onActiveRenderer(O5MSceneRenderer* const renderer) {
    m_renderer = renderer;
    m_debugViews = renderer ? renderer->debugViews() : std::vector<O5MDebugView>{};
    m_debugSources = O5MDebugSources{};
    if (renderer)
        renderer->collectDebugSources(m_debugSources);
    if (m_debugView != O5MDebugView::Off &&
        std::find(m_debugViews.begin(), m_debugViews.end(), m_debugView) == m_debugViews.end())
        m_debugView = O5MDebugView::Off;
}

void O5MPresentation::ensureDebugPipeline(void) {
    if (!m_renderer)
        throw std::runtime_error("O5MPresentation: debug pass without an active renderer");
    const bool hasImage = m_debugSources.albedo || m_debugSources.normal ||
                          m_debugSources.material || m_debugSources.emissive ||
                          m_debugSources.depth;
    if (!hasImage)
        throw std::runtime_error("O5MPresentation: the active renderer offers no debug sources");

    // The list bindings come from the renderer's strategy; rebuild only when
    // they change (switching between two renderers with the same strategy
    // reuses everything).
    const std::vector<BindingDesc> lists =
        m_debugSources.culling ? m_debugSources.culling->lightListBindings()
                               : std::vector<BindingDesc>{};
    if (m_debugPipeline && lists == m_debugListBindings)
        return;

    std::vector<BindingDesc> layout;
    for (uint32_t b = 0; b < 4; ++b)
        layout.push_back(BindingDesc{b, kImage, kFragment});
    O5MCheckBindingFree(layout, kDepthBinding);
    for (const BindingDesc& list : lists) {
        O5MCheckBindingFree(layout, list.binding);
        layout.push_back(list);
    }
    layout.push_back(BindingDesc{kDepthBinding, kImage, kFragment});

    m_debugListBindings = lists;
    m_debugLayout = m_kit.descriptors.createLayout(O5MMakeLayoutDesc(layout));
    m_debugSets = m_kit.descriptors.allocate(m_debugLayout, m_kit.framesInFlight);
    m_debugPipeline = std::make_unique<O5MPipeline>(
        m_kit.device,
        O5MPipelineSpec{
            .colorFormats = {m_kit.swapchainFormat},
            .setLayouts = {m_kit.globals.layout(), m_kit.descriptors.getLayout(m_debugLayout)},
            .pushConstants = {{kFragment, 0, static_cast<uint32_t>(sizeof(O5MDebugPush))}},
        });
    m_debugPipeline->createPipeline(
        m_kit.shaders.load(m_desc.fullscreenVert).getShaderModule(),
        m_kit.shaders.load(m_desc.debugFrag).getShaderModule());
}

void O5MPresentation::onResize(const vk::Extent2D extent) {
    m_extent = extent;
    m_targets.recreate(extent);   // the per-frame set writes pick up the new views
}

// --- per-frame -------------------------------------------------------------------

O5MPersistentTarget* O5MPresentation::find(const std::string& resource) {
    if (O5MPersistentTarget* own = m_targets.find(resource))
        return own;
    if (m_renderer != nullptr) {
        if (O5MPersistentTarget* own = m_renderer->targets().find(resource))
            return own;
    }
    return m_appTargets.find(resource);
}

ResourceInfo& O5MPresentation::resolve(O5MRendergraph& graph, const std::string& resource) {
    if (m_targets.find(resource))
        return m_targets.import(graph, resource);
    if (m_renderer != nullptr && m_renderer->targets().find(resource))
        return m_renderer->targets().import(graph, resource);
    if (m_appTargets.find(resource))
        return m_appTargets.import(graph, resource);
    throw std::out_of_range(
        "effect resource '" + resource +
        "' is no target of the presentation (fx:*), the active renderer or the application");
}

void O5MPresentation::writeEffectSet(Effect& effect, const uint32_t slot) {
    for (const O5MEffectBinding& b : effect.bindings) {
        const O5MPersistentTarget* target = find(b.resource);
        if (!target)
            throw std::out_of_range("effect '" + effect.name + "': unknown resource '" +
                                    b.resource + "'");
        if (b.access == O5MEffectAccess::Sampled) {
            m_kit.descriptors.writeImage(effect.sets[slot], b.binding, kImage,
                                         target->sampleView(), m_sampler);
        } else {
            m_kit.descriptors.writeImage(effect.sets[slot], b.binding, kStorageImage,
                                         target->sampleView(), vk::Sampler(nullptr),
                                         vk::ImageLayout::eGeneral);
        }
    }
}

void O5MPresentation::writeDebugSet(const uint32_t slot) {
    // A view the renderer lacks binds any of its other views: the shader only
    // samples it under a mode the renderer does not offer.
    const O5MPersistentTarget* standIn = m_debugSources.depth;
    for (const O5MPersistentTarget* t :
         {m_debugSources.albedo, m_debugSources.normal, m_debugSources.material,
          m_debugSources.emissive}) {
        if (standIn == nullptr && t != nullptr)
            standIn = t;
    }
    const auto view = [standIn](const O5MPersistentTarget* t) {
        return (t ? t : standIn)->sampleView();
    };
    const DescriptorSet set = m_debugSets[slot];
    m_kit.descriptors.writeImage(set, 0, kImage, view(m_debugSources.albedo), m_sampler);
    m_kit.descriptors.writeImage(set, 1, kImage, view(m_debugSources.normal), m_sampler);
    m_kit.descriptors.writeImage(set, 2, kImage, view(m_debugSources.material), m_sampler);
    m_kit.descriptors.writeImage(set, 3, kImage, view(m_debugSources.emissive), m_sampler);
    m_kit.descriptors.writeImage(set, kDepthBinding, kImage, view(m_debugSources.depth), m_sampler);
    if (m_debugSources.culling)
        m_debugSources.culling->writeLightListSet(set);
}

void O5MPresentation::writeFinalSet(const uint32_t slot) {
    const O5MPersistentTarget* source = find(finalSource());
    if (!source)
        throw std::out_of_range("tonemap source '" + finalSource() + "' is no target");
    m_kit.descriptors.writeImage(m_finalSets[slot], 0, kImage, source->sampleView(), m_sampler);
}

void O5MPresentation::buildGraph(O5MRendergraph& graph, O5MRenderFrame& frame,
                                 O5MSceneRenderer& renderer) {
    const uint32_t slot = frame.slot;
    const vk::Extent2D extent = frame.extent;

    // --- compute effects: first, so their outputs exist for every later pass
    for (Effect& effect : m_effects) {
        if (!effect.compute)
            continue;
        std::vector<ResourceInfo> inputs;
        inputs.reserve(effect.bindings.size());
        for (const O5MEffectBinding& b : effect.bindings)
            inputs.push_back(resolve(graph, b.resource));
        writeEffectSet(effect, slot);
        const vk::Extent2D groups = dispatchFor(extent, effect.groupSize);

        graph.addComputePass(
            effect.name,
            [inputs, bindings = effect.bindings](O5MPassBuilder& builder) mutable {
                for (size_t i = 0; i < bindings.size(); ++i) {
                    switch (bindings[i].access) {
                        case O5MEffectAccess::Sampled:
                            builder.read(inputs[i], TexRead::Sampled);
                            break;
                        case O5MEffectAccess::StorageRead:
                            builder.read(inputs[i], TexRead::Storage);
                            break;
                        case O5MEffectAccess::StorageWrite:
                            builder.write(inputs[i], TexWrite::Storage);
                            break;
                    }
                }
            },
            [pipeline = effect.pipeline.get(), set = effect.sets[slot], groups](
                O5MRenderContext&, vk::raii::CommandBuffer& cmd) {
                pipeline->bindPipeline(cmd);
                pipeline->bindDescriptorSet(cmd, set.set);
                cmd.dispatch(groups.width, groups.height, 1);
            });
    }

    // --- fullscreen effects, in registration order
    for (Effect& effect : m_effects) {
        if (effect.compute)
            continue;
        ResourceInfo output = m_targets.import(graph, std::string(kEffectPrefix) + effect.name);
        std::vector<ResourceInfo> inputs;
        inputs.reserve(effect.bindings.size());
        for (const O5MEffectBinding& b : effect.bindings)
            inputs.push_back(resolve(graph, b.resource));
        writeEffectSet(effect, slot);

        graph.addGraphicPass(
            effect.name,
            [inputs, bindings = effect.bindings, output](O5MPassBuilder& builder) mutable {
                for (size_t i = 0; i < bindings.size(); ++i) {
                    switch (bindings[i].access) {
                        case O5MEffectAccess::Sampled:
                            builder.read(inputs[i], TexRead::Sampled);
                            break;
                        case O5MEffectAccess::StorageRead:
                            builder.read(inputs[i], TexRead::Storage);
                            break;
                        case O5MEffectAccess::StorageWrite:
                            builder.write(inputs[i], TexWrite::Storage);
                            break;
                    }
                }
                builder.write(output, TexWrite::ColorClear);
            },
            [pipeline = effect.pipeline.get(), set = effect.sets[slot], output, extent](
                O5MRenderContext& context, vk::raii::CommandBuffer& cmd) {
                O5MBeginInfo beginInfo{};
                beginInfo.colorViews = {context.getImageView(output.handle)};
                beginInfo.extent = extent;
                O5MPipeline::begin(cmd, beginInfo);
                pipeline->bindPipeline(cmd);
                pipeline->bindDescriptorSet(cmd, set.set);
                cmd.draw(3, 1, 0, 0);   // fullscreen triangle
                O5MPipeline::end(cmd);
            });
    }

    addFinalPass(graph, frame, renderer);
}

void O5MPresentation::addFinalPass(O5MRendergraph& graph, const O5MRenderFrame& frame,
                                   O5MSceneRenderer& renderer) {
    const uint32_t slot = frame.slot;
    const vk::Extent2D extent = frame.extent;
    ResourceInfo backbuffer = frame.backbuffer;
    graph.markOutput(backbuffer.handle);

    // Where the final pass renders: the backbuffer, or the LDR "screen" target
    // when it is being captured (a copy then writes the backbuffer).
    std::optional<ResourceInfo> screen;
    if (m_captureScreen)
        screen = m_targets.import(graph, kScreen);
    ResourceInfo sink = screen ? *screen : backbuffer;
    const auto sinkUse = screen ? TexWrite::ColorClear : TexWrite::Present;

    if (m_debugView != O5MDebugView::Off) {
        ensureDebugPipeline();
        // Declared reads of everything the debug set binds: the renderer's
        // source targets and the strategy's lists.
        std::vector<ResourceInfo> sources;
        const auto addSource = [&](const O5MPersistentTarget* target) {
            if (target == nullptr)
                return;
            ResourceInfo info = renderer.targets().import(graph, target->name());
            for (const ResourceInfo& existing : sources) {
                if (existing.handle == info.handle)
                    return;
            }
            sources.push_back(info);
        };
        addSource(m_debugSources.albedo);
        addSource(m_debugSources.normal);
        addSource(m_debugSources.material);
        addSource(m_debugSources.emissive);
        addSource(m_debugSources.depth);
        writeDebugSet(slot);
        const O5MDebugView view = m_debugView;

        graph.addGraphicPass(
            "debug-view",
            [sources, sink, sinkUse, culling = m_debugSources.culling](
                O5MPassBuilder& builder) mutable {
                for (ResourceInfo& source : sources)
                    builder.read(source, TexRead::Sampled);
                if (culling)
                    culling->declareLightListReads(builder);
                builder.write(sink, sinkUse);
            },
            [this, sink, extent, slot, set0 = m_kit.globals.set(slot), view](
                O5MRenderContext& context, vk::raii::CommandBuffer& cmd) {
                O5MBeginInfo beginInfo{};
                beginInfo.colorViews = {context.getImageView(sink.handle)};
                beginInfo.extent = extent;
                O5MPipeline::begin(cmd, beginInfo);
                m_debugPipeline->bindPipeline(cmd);
                m_debugPipeline->bindDescriptorSets(
                    cmd, 0, std::array<vk::DescriptorSet, 2>{set0, m_debugSets[slot].set});
                const O5MDebugPush push{static_cast<uint32_t>(view)};
                m_debugPipeline->pushConstant(cmd, kFragment, push);
                cmd.draw(3, 1, 0, 0);   // fullscreen triangle
                O5MPipeline::end(cmd);
            });
    } else {
        ResourceInfo source = resolve(graph, finalSource());
        writeFinalSet(slot);

        graph.addGraphicPass(
            "tonemap",
            [source, sink, sinkUse](O5MPassBuilder& builder) mutable {
                builder.read(source, TexRead::Sampled);
                builder.write(sink, sinkUse);
            },
            [this, sink, extent, slot](O5MRenderContext& context,
                                       vk::raii::CommandBuffer& cmd) {
                O5MBeginInfo beginInfo{};
                beginInfo.colorViews = {context.getImageView(sink.handle)};
                beginInfo.extent = extent;
                O5MPipeline::begin(cmd, beginInfo);
                m_tonemapPipeline->bindPipeline(cmd);
                m_tonemapPipeline->bindDescriptorSet(cmd, m_finalSets[slot].set);
                cmd.draw(3, 1, 0, 0);   // fullscreen triangle
                O5MPipeline::end(cmd);
            });
    }

    if (screen) {
        m_kit.descriptors.writeImage(m_copySets[slot], 0, kImage,
                                     m_targets.at(kScreen).sampleView(), m_sampler);
        graph.addGraphicPass(
            "screen-copy",
            [screen = *screen, backbuffer](O5MPassBuilder& builder) mutable {
                builder.read(screen, TexRead::Sampled);
                builder.write(backbuffer, TexWrite::Present);
            },
            [this, backbuffer, extent, slot](O5MRenderContext& context,
                                             vk::raii::CommandBuffer& cmd) {
                O5MBeginInfo beginInfo{};
                beginInfo.colorViews = {context.getImageView(backbuffer.handle)};
                beginInfo.extent = extent;
                O5MPipeline::begin(cmd, beginInfo);
                m_copyPipeline->bindPipeline(cmd);
                m_copyPipeline->bindDescriptorSet(cmd, m_copySets[slot].set);
                cmd.draw(3, 1, 0, 0);   // fullscreen triangle
                O5MPipeline::end(cmd);
            });
    }
}
