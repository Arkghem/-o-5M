#include "Renderer/O5MDeferredRenderer.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "RHI/O5MPipeline.h"
#include "Renderer/O5MIBLBaker.h"
#include "Renderer/O5MMaterialTable.h"
#include "Renderer/O5MDrawListRecorder.h"
#include "Renderer/O5MMeshVertexInput.h"
#include "Renderer/O5MRendererUtil.h"
#include "Renderer/O5MTileLightCulling.h"

O5MGBufferLayout O5MGBufferLayout::standard(void) {
    O5MGBufferLayout layout;
    layout.channels = {
        {"gAlbedo", vk::Format::eR16G16B16A16Sfloat, 0},
        {"gNormal", vk::Format::eR8G8B8A8Unorm, 1},
        {"gMaterial", vk::Format::eR8G8B8A8Unorm, 4},
        {"gEmissive", vk::Format::eR16G16B16A16Sfloat, 5},
    };
    return layout;
}

std::vector<vk::Format> O5MGBufferLayout::colorFormats(void) const {
    std::vector<vk::Format> formats;
    formats.reserve(channels.size());
    for (const Channel& channel : channels)
        formats.push_back(channel.format);
    return formats;
}

O5MDeferredRenderer::O5MDeferredRenderer(O5MRenderKit& kit, O5MDeferredRendererDesc desc)
    : m_kit(kit), m_desc(std::move(desc)), m_extent(kit.swapchainExtent),
      m_targets(kit.device, kit.swapchainExtent) {
    if (m_desc.gbuffer.channels.size() < 2)
        throw std::invalid_argument(
            "O5MDeferredRenderer: the G-buffer needs at least two channels, albedo and "
            "normal: the light culling strategy samples both");
    if (m_desc.gbuffer.depthFormat == vk::Format::eUndefined)
        m_desc.gbuffer.depthFormat =
            O5MPersistentTargets::pickDepthFormat(kit.device.getPhysicalDevice());

    createTargets();
    m_sampler = O5MMakeLinearSampler(kit.device);
    createDescriptorSets();
    createPipelines();
    createCulling();

    // Rewritten in place whenever the targets are recreated (the queue is idle
    // then): the sets hold raw image views, and the strategy rewrites its own
    // in updateInputs.
    m_targets.addResizeHook([this] { writeLightingSet(); });
    m_targets.addResizeHook([this] { updateCullingInputs(); });
    writeLightingSet();
    updateCullingInputs();

    std::cout << "[ok] deferred renderer: G-buffer ";
    for (size_t i = 0; i < m_desc.gbuffer.channels.size(); ++i)
        std::cout << (i == 0 ? "" : ", ") << m_desc.gbuffer.channels[i].name << " "
                  << vk::to_string(m_desc.gbuffer.channels[i].format);
    std::cout << ", depth " << vk::to_string(m_desc.gbuffer.depthFormat) << "; culling "
              << m_culling->name() << "\n";
}

O5MDeferredRenderer::~O5MDeferredRenderer(void) = default;

void O5MDeferredRenderer::createTargets(void) {
    const auto addColor = [this](const char* name, const vk::Format format) {
        O5MPersistentTargetDesc desc = O5MPersistentTargetDesc::color(name, format);
        desc.usage |= m_desc.colorTargetExtraUsage;
        m_targets.add(std::move(desc));
    };
    for (const O5MGBufferLayout::Channel& channel : m_desc.gbuffer.channels)
        addColor(channel.name.c_str(), channel.format);
    m_targets.add(O5MPersistentTargetDesc::depth(kDepth, m_desc.gbuffer.depthFormat));
    addColor(kHdrColor, m_kit.hdrFormat);
    addColor(kHdrFinal, m_kit.hdrFormat);
}

void O5MDeferredRenderer::createDescriptorSets(void) {
    // set 1 of lighting-global: one combined image sampler per binding of the
    // G-buffer table, plus depth and (once baked) the sky cube.
    std::vector<BindingDesc> bindings;
    const auto addBinding = [&bindings](const uint32_t binding) {
        const bool duplicate = std::any_of(
            bindings.begin(), bindings.end(),
            [binding](const BindingDesc& b) { return b.binding == binding; });
        if (duplicate)
            throw std::invalid_argument(
                "O5MDeferredRenderer: lighting-global set 1 binding " +
                std::to_string(binding) + " is used twice; check the G-buffer table");
        bindings.push_back(
            BindingDesc{binding, vk::DescriptorType::eCombinedImageSampler,
                        vk::ShaderStageFlagBits::eFragment});
    };
    for (const O5MGBufferLayout::Channel& channel : m_desc.gbuffer.channels)
        addBinding(channel.lightingBinding);
    addBinding(m_desc.gbuffer.depthLightingBinding);
    if (m_kit.ibl != nullptr)
        addBinding(m_desc.gbuffer.skyLightingBinding);

    m_lightingLayout = m_kit.descriptors.createLayout(O5MMakeLayoutDesc(bindings));
    m_lightingSet = m_kit.descriptors.allocate(m_lightingLayout, 1)[0];
}

void O5MDeferredRenderer::createPipelines(void) {
    auto& shaders = m_kit.shaders;
    const auto& descriptors = m_kit.descriptors;

    // G-buffer: the P4 object pipeline state (back-face culling, depth test +
    // write). No stencil test yet: the outline pass is not ported. set 0 is
    // the frame globals, set 1 the material params of the slot, set 2 the
    // per-material textures.
    O5MPipelineSpec gbufferSpec{};
    O5MMeshVertexInput().apply(gbufferSpec);
    gbufferSpec.colorFormats = m_desc.gbuffer.colorFormats();
    gbufferSpec.depthStencilFormat = m_desc.gbuffer.depthFormat;
    gbufferSpec.cullMode = vk::CullModeFlagBits::eBack;
    gbufferSpec.frontFace = vk::FrontFace::eCounterClockwise;
    gbufferSpec.depthTestEnable = true;
    gbufferSpec.depthWriteEnable = true;
    gbufferSpec.depthCompareOp = vk::CompareOp::eLess;
    gbufferSpec.setLayouts = {m_kit.globals.layout(),
                              descriptors.getLayout(m_kit.materials.paramsLayout()),
                              descriptors.getLayout(m_kit.materials.textureLayout())};
    gbufferSpec.pushConstants = {
        {vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
         static_cast<uint32_t>(sizeof(O5MModelPushConstant))},
    };
    m_gbufferPipeline = std::make_unique<O5MPipeline>(m_kit.device, gbufferSpec);
    m_gbufferPipeline->createPipeline(shaders.load(m_desc.gbufferVert).getShaderModule(),
                                      shaders.load(m_desc.gbufferFrag).getShaderModule());

    m_lightingPipeline = std::make_unique<O5MPipeline>(
        m_kit.device,
        O5MPipelineSpec{
            .colorFormats = {m_kit.hdrFormat},
            .setLayouts = {m_kit.globals.layout(), descriptors.getLayout(m_lightingLayout)},
        });
    m_lightingPipeline->createPipeline(
        shaders.load(m_desc.fullscreenVert).getShaderModule(),
        shaders.load(m_desc.lightingFrag).getShaderModule());
}

void O5MDeferredRenderer::createCulling(void) {
    const O5MLightCullingInit init{
        .device = m_kit.device,
        .descriptors = m_kit.descriptors,
        .globalSetLayout = m_kit.globals.layout(),
        .hdrFormat = m_kit.hdrFormat,
        .frameInFlight = m_kit.framesInFlight,
        .shaderRoot = m_kit.shaders.shaderRoot(),
        .assetRoot = m_kit.assetRoot,
    };
    m_culling = m_desc.makeCulling ? m_desc.makeCulling(init)
                                   : std::make_unique<O5MTileLightCulling>(init);
    if (!m_culling)
        throw std::runtime_error("O5MDeferredRenderer: makeCulling returned null");
}

void O5MDeferredRenderer::writeLightingSet(void) {
    constexpr vk::DescriptorType kImage = vk::DescriptorType::eCombinedImageSampler;
    const auto write = [this](const uint32_t binding, const vk::ImageView view) {
        m_kit.descriptors.writeImage(m_lightingSet, binding, kImage, view, m_sampler);
    };
    for (const O5MGBufferLayout::Channel& channel : m_desc.gbuffer.channels)
        write(channel.lightingBinding, m_targets.at(channel.name).sampleView());
    write(m_desc.gbuffer.depthLightingBinding, m_targets.at(kDepth).sampleView());
    if (m_kit.ibl != nullptr)
        write(m_desc.gbuffer.skyLightingBinding,
              m_kit.ibl->view(O5MIblSet::Texture::Sky));
}

void O5MDeferredRenderer::updateCullingInputs(void) {
    // Channels 0 / 1 are the albedo / normal the strategy samples.
    m_culling->updateInputs(O5MLightCullingInputViews{
        .extent = m_extent,
        .sceneColor = m_targets.at(m_desc.gbuffer.channels[0].name).sampleView(),
        .normal = m_targets.at(m_desc.gbuffer.channels[1].name).sampleView(),
        .depth = m_targets.at(kDepth).sampleView(),
        .hdrInput = m_targets.at(kHdrColor).sampleView(),
        .material = m_desc.gbuffer.channels.size() > 2
                        ? m_targets.at(m_desc.gbuffer.channels[2].name).sampleView()
                        : nullptr,
    });
}

std::vector<O5MDebugView> O5MDeferredRenderer::debugViews(void) const {
    std::vector<O5MDebugView> views{O5MDebugView::Depth};
    for (size_t i = 0; i < m_desc.gbuffer.channels.size() && i < 4; ++i) {
        static constexpr O5MDebugView kChannelViews[4] = {
            O5MDebugView::Albedo, O5MDebugView::Normal, O5MDebugView::Material, O5MDebugView::Emissive};
        views.push_back(kChannelViews[i]);
    }
    views.push_back(O5MDebugView::TileLights);
    return views;
}

void O5MDeferredRenderer::collectDebugSources(O5MDebugSources& out) const {
    const auto channel = [this](const size_t i) -> const O5MPersistentTarget* {
        return i < m_desc.gbuffer.channels.size() ? &m_targets.at(m_desc.gbuffer.channels[i].name)
                                                   : nullptr;
    };
    out.albedo = channel(0);
    out.normal = channel(1);
    out.material = channel(2);
    out.emissive = channel(3);
    out.depth = &m_targets.at(kDepth);
    out.culling = m_culling.get();
}

void O5MDeferredRenderer::syncLayouts(const O5MRendergraph& graph) {
    m_targets.syncLayouts(graph);
}

void O5MDeferredRenderer::onResize(const vk::Extent2D extent) {
    m_extent = extent;
    m_targets.recreate(extent);   // runs the three hooks above
}

void O5MDeferredRenderer::buildGraph(O5MRendergraph& graph, O5MRenderFrame& frame) {
    const vk::Extent2D extent = frame.extent;

    // --- imports: everything the frame's passes touch ------------------------
    // PassBuilder takes ResourceInfo by non-const reference, so these per-frame
    // copies are what the declaration lambdas capture.
    std::vector<ResourceInfo> channels;
    channels.reserve(m_desc.gbuffer.channels.size());
    for (const O5MGBufferLayout::Channel& channel : m_desc.gbuffer.channels)
        channels.push_back(m_targets.import(graph, channel.name));
    ResourceInfo depth = m_targets.import(graph, kDepth);
    ResourceInfo hdrColor = m_targets.import(graph, kHdrColor);
    ResourceInfo hdrFinal = m_targets.import(graph, kHdrFinal);
    ResourceInfo camera = frame.globals.camera;
    ResourceInfo lights = frame.globals.lights;

    std::optional<ResourceInfo> sky, irradiance, prefiltered, brdfLut;
    if (m_kit.ibl != nullptr) {
        sky = m_kit.ibl->import(graph, O5MIblSet::Texture::Sky);
        irradiance = m_kit.ibl->import(graph, O5MIblSet::Texture::Irradiance);
        prefiltered = m_kit.ibl->import(graph, O5MIblSet::Texture::Prefiltered);
        brdfLut = m_kit.ibl->import(graph, O5MIblSet::Texture::BrdfLut);
    }
    std::optional<ResourceInfo> shadow;
    if (!m_desc.shadowTarget.empty() && m_kit.appTargets != nullptr)
        shadow = m_kit.appTargets->import(graph, m_desc.shadowTarget);

    std::vector<ResourceInfo> vertexBuffers, indexBuffers;
    O5MImportMeshBuffers(graph, frame.meshBuffers, vertexBuffers, indexBuffers);

    // 1. G-buffer. Every channel and depth are cleared, so a frame without
    //    draws still leaves valid attachments for the lighting passes.
    graph.addGraphicPass(
        "gbuffer",
        [channels, depth, camera, vertexBuffers, indexBuffers](O5MPassBuilder& builder) mutable {
            for (ResourceInfo& channel : channels)
                builder.write(channel, TexWrite::ColorClear);
            builder.write(depth, TexWrite::Depth);
            builder.read(camera, BufRead::Uniform);
            for (ResourceInfo& buffer : vertexBuffers)
                builder.read(buffer, BufRead::VertexIndex);
            for (ResourceInfo& buffer : indexBuffers)
                builder.read(buffer, BufRead::VertexIndex);
        },
        [this, &frame, channels, depth, extent](O5MRenderContext& context,
                                                vk::raii::CommandBuffer& cmd) {
            O5MBeginInfo beginInfo{};
            beginInfo.colorViews.reserve(channels.size());
            for (const ResourceInfo& channel : channels)
                beginInfo.colorViews.push_back(context.getImageView(channel.handle));
            beginInfo.depthView = context.getImageView(depth.handle);
            if (O5MDevice::aspectFromFormat(m_desc.gbuffer.depthFormat) &
                vk::ImageAspectFlagBits::eStencil)
                beginInfo.stencilView = beginInfo.depthView;
            beginInfo.extent = extent;
            O5MPipeline::begin(cmd, beginInfo);

            O5MRecordDrawList(*m_gbufferPipeline, cmd, frame, m_kit.globals, m_kit.materials);
            O5MPipeline::end(cmd);
        });

    // 2. lighting-global: sun + IBL, and the sky where nothing was drawn.
    const vk::DescriptorSet set0 = m_kit.globals.set(frame.slot);
    graph.addGraphicPass(
        "lighting-global",
        [channels, depth, hdrColor, camera, lights, sky, irradiance, prefiltered,
         brdfLut, shadow](O5MPassBuilder& builder) mutable {
            for (ResourceInfo& channel : channels)
                builder.read(channel, TexRead::Sampled);
            builder.read(depth, TexRead::Sampled);
            builder.read(camera, BufRead::Uniform);
            builder.read(lights, BufRead::Uniform);
            if (sky) {
                builder.read(*sky, TexRead::Sampled);
                builder.read(*irradiance, TexRead::Sampled);
                builder.read(*prefiltered, TexRead::Sampled);
                builder.read(*brdfLut, TexRead::Sampled);
            }
            if (shadow)
                builder.read(*shadow, TexRead::Sampled);
            builder.write(hdrColor, TexWrite::ColorClear);
        },
        [this, hdrColor, extent, set0](O5MRenderContext& context,
                                       vk::raii::CommandBuffer& cmd) {
            O5MBeginInfo beginInfo{};
            beginInfo.colorViews = {context.getImageView(hdrColor.handle)};
            beginInfo.extent = extent;
            O5MPipeline::begin(cmd, beginInfo);
            m_lightingPipeline->bindPipeline(cmd);
            m_lightingPipeline->bindDescriptorSets(
                cmd, 0, std::array<vk::DescriptorSet, 2>{set0, m_lightingSet.set});
            cmd.draw(3, 1, 0, 0);   // fullscreen triangle
            O5MPipeline::end(cmd);
        });

    // 3. The strategy's passes: tile-depth, tile-cull, then the culled point
    //    and area lights added on top of hdrColor, into hdrFinal.
    O5MLightCullingFrame lightFrame{
        .frameSlot = frame.slot,
        .globalSet = set0,
        .viewProj = frame.viewProj,
        .pointLights = m_kit.globals.lights().points,
        .areaLights = m_kit.globals.lights().areas,
        .camera = camera,
        .lights = lights,
        .pointLightsBuffer = frame.globals.pointLights,
        .areaLightsBuffer = frame.globals.areaLights,
        .sceneColor = channels[0],
        .normal = channels[1],
        .depth = depth,
        .hdrInput = hdrColor,
        .hdrOutput = hdrFinal,
    };
    m_culling->prepare(lightFrame);
    m_culling->addPasses(graph, lightFrame);
}
