#include "Renderer/O5MForwardPlusRenderer.h"

#include <array>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "RHI/O5MPipeline.h"
#include "Renderer/O5MDrawListRecorder.h"
#include "Renderer/O5MIBLBaker.h"
#include "Renderer/O5MMeshVertexInput.h"
#include "Renderer/O5MRendererUtil.h"
#include "Renderer/O5MTileLightCulling.h"

namespace {

constexpr vk::DescriptorType kImage = vk::DescriptorType::eCombinedImageSampler;
constexpr auto kFragmentStage = vk::ShaderStageFlagBits::eFragment;

} // namespace

O5MForwardPlusRenderer::O5MForwardPlusRenderer(O5MRenderKit& kit,
                                               O5MForwardPlusRendererDesc desc)
    : m_kit(kit), m_desc(std::move(desc)), m_extent(kit.swapchainExtent),
      m_targets(kit.device, kit.swapchainExtent) {
    if (m_desc.depthFormat == vk::Format::eUndefined)
        m_desc.depthFormat =
            O5MPersistentTargets::pickDepthFormat(kit.device.getPhysicalDevice());

    createTargets();
    m_sampler = O5MMakeLinearSampler(kit.device);
    createCulling();
    createDescriptorSets();   // merges the strategy's list bindings
    createPipelines();

    // Rewritten in place whenever the targets are recreated (queue idle).
    // The strategy goes first: updateInputs() may reallocate the list
    // buffers, and the opaque set binds them.
    m_targets.addResizeHook([this] { updateCullingInputs(); });
    m_targets.addResizeHook([this] { writeOpaqueSet(); });
    m_targets.addResizeHook([this] { writeSkySet(); });
    updateCullingInputs();
    writeOpaqueSet();
    writeSkySet();

    std::cout << "[ok] forward+ renderer: depth " << vk::to_string(m_desc.depthFormat)
              << ", opaque set 3 = depth b" << kDepthBinding << " + " << m_culling->name()
              << " lists";
    for (const BindingDesc& b : m_culling->lightListBindings())
        std::cout << " b" << b.binding;
    std::cout << "\n";
}

O5MForwardPlusRenderer::~O5MForwardPlusRenderer(void) = default;

void O5MForwardPlusRenderer::createTargets(void) {
    m_targets.add(O5MPersistentTargetDesc::depth(kDepth, m_desc.depthFormat));
    for (const char* name : {kHdrColor, kHdrFinal}) {
        O5MPersistentTargetDesc desc = O5MPersistentTargetDesc::color(name, m_kit.hdrFormat);
        desc.usage |= m_desc.colorTargetExtraUsage;
        m_targets.add(std::move(desc));
    }
}

void O5MForwardPlusRenderer::createCulling(void) {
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
        throw std::runtime_error("O5MForwardPlusRenderer: makeCulling returned null");
}

void O5MForwardPlusRenderer::createDescriptorSets(void) {
    auto& descriptors = m_kit.descriptors;

    // set 3 of forward-opaque: the prepass depth plus whatever lists the
    // strategy produces, in one set.
    std::vector<BindingDesc> opaqueBindings;
    opaqueBindings.push_back(BindingDesc{kDepthBinding, kImage, kFragmentStage});
    for (const BindingDesc& list : m_culling->lightListBindings()) {
        O5MCheckBindingFree(opaqueBindings, list.binding);
        opaqueBindings.push_back(list);
    }
    for (const BindingDesc& lut : m_culling->areaLutBindings()) {
        O5MCheckBindingFree(opaqueBindings, lut.binding);
        opaqueBindings.push_back(lut);
    }
    m_opaqueLayout = descriptors.createLayout(O5MMakeLayoutDesc(opaqueBindings));
    m_opaqueSet = descriptors.allocate(m_opaqueLayout, 1)[0];

    // set 1 of sky: b0 hdrColor, b1 depth, b2 sky cube (once baked).
    std::vector<BindingDesc> skyBindings;
    skyBindings.push_back(BindingDesc{0, kImage, kFragmentStage});
    skyBindings.push_back(BindingDesc{1, kImage, kFragmentStage});
    if (m_kit.ibl != nullptr)
        skyBindings.push_back(BindingDesc{2, kImage, kFragmentStage});
    m_skyLayout = descriptors.createLayout(O5MMakeLayoutDesc(skyBindings));
    m_skySet = descriptors.allocate(m_skyLayout, 1)[0];
}

void O5MForwardPlusRenderer::createPipelines(void) {
    auto& shaders = m_kit.shaders;
    auto& descriptors = m_kit.descriptors;
    const auto geometrySets = [&] {
        return std::vector<vk::DescriptorSetLayout>{
            m_kit.globals.layout(),
            descriptors.getLayout(m_kit.materials.paramsLayout()),
            descriptors.getLayout(m_kit.materials.textureLayout()),
        };
    };
    const std::vector<vk::PushConstantRange> pushConstants{
        {vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0,
         static_cast<uint32_t>(sizeof(O5MModelPushConstant))},
    };

    // Depth prepass: depth-only pipeline, same raster state as the G-buffer.
    O5MPipelineSpec prepassSpec{};
    O5MMeshVertexInput().apply(prepassSpec);
    prepassSpec.depthStencilFormat = m_desc.depthFormat;
    prepassSpec.cullMode = vk::CullModeFlagBits::eBack;
    prepassSpec.frontFace = vk::FrontFace::eCounterClockwise;
    prepassSpec.depthTestEnable = true;
    prepassSpec.depthWriteEnable = true;
    prepassSpec.depthCompareOp = vk::CompareOp::eLess;
    prepassSpec.setLayouts = geometrySets();
    prepassSpec.pushConstants = pushConstants;
    m_prepassPipeline = std::make_unique<O5MPipeline>(m_kit.device, prepassSpec);
    m_prepassPipeline->createPipeline(shaders.load(m_desc.geometryVert).getShaderModule(),
                                      shaders.load(m_desc.depthOnlyFrag).getShaderModule());

    // Opaque pass: no depth attachment; the shader tests against the sampled
    // prepass depth (see the class comment).
    O5MPipelineSpec opaqueSpec{};
    O5MMeshVertexInput().apply(opaqueSpec);
    opaqueSpec.colorFormats = {m_kit.hdrFormat};
    opaqueSpec.cullMode = vk::CullModeFlagBits::eBack;
    opaqueSpec.frontFace = vk::FrontFace::eCounterClockwise;
    opaqueSpec.setLayouts = geometrySets();
    opaqueSpec.setLayouts.push_back(descriptors.getLayout(m_opaqueLayout));
    opaqueSpec.pushConstants = pushConstants;
    m_opaquePipeline = std::make_unique<O5MPipeline>(m_kit.device, opaqueSpec);
    m_opaquePipeline->createPipeline(shaders.load(m_desc.geometryVert).getShaderModule(),
                                     shaders.load(m_desc.forwardFrag).getShaderModule());

    m_skyPipeline = std::make_unique<O5MPipeline>(
        m_kit.device,
        O5MPipelineSpec{
            .colorFormats = {m_kit.hdrFormat},
            .setLayouts = {m_kit.globals.layout(), descriptors.getLayout(m_skyLayout)},
        });
    m_skyPipeline->createPipeline(shaders.load(m_desc.fullscreenVert).getShaderModule(),
                                  shaders.load(m_desc.skyFrag).getShaderModule());
}

void O5MForwardPlusRenderer::updateCullingInputs(void) {
    // No G-buffer here: the three deferred-lighting views stay null, and the
    // strategy's lighting pass is never declared.
    m_culling->updateInputs(O5MLightCullingInputViews{
        .extent = m_extent,
        .sceneColor = nullptr,
        .normal = nullptr,
        .depth = m_targets.at(kDepth).sampleView(),
        .hdrInput = nullptr,
    });
}

void O5MForwardPlusRenderer::writeOpaqueSet(void) {
    m_kit.descriptors.writeImage(m_opaqueSet, kDepthBinding, kImage,
                                 m_targets.at(kDepth).sampleView(), m_sampler);
    m_culling->writeLightListSet(m_opaqueSet);
    m_culling->writeAreaLutSet(m_opaqueSet);
}

void O5MForwardPlusRenderer::writeSkySet(void) {
    m_kit.descriptors.writeImage(m_skySet, 0, kImage, m_targets.at(kHdrColor).sampleView(),
                                 m_sampler);
    m_kit.descriptors.writeImage(m_skySet, 1, kImage, m_targets.at(kDepth).sampleView(),
                                 m_sampler);
    if (m_kit.ibl != nullptr)
        m_kit.descriptors.writeImage(m_skySet, 2, kImage,
                                     m_kit.ibl->view(O5MIblSet::Texture::Sky), m_sampler);
}

std::vector<O5MDebugView> O5MForwardPlusRenderer::debugViews(void) const {
    return {O5MDebugView::Depth, O5MDebugView::TileLights};
}

void O5MForwardPlusRenderer::collectDebugSources(O5MDebugSources& out) const {
    out.depth = &m_targets.at(kDepth);
    out.culling = m_culling.get();
}

void O5MForwardPlusRenderer::syncLayouts(const O5MRendergraph& graph) {
    m_targets.syncLayouts(graph);
}

void O5MForwardPlusRenderer::onResize(const vk::Extent2D extent) {
    m_extent = extent;
    m_targets.recreate(extent);   // runs the hooks above
}

void O5MForwardPlusRenderer::buildGraph(O5MRendergraph& graph, O5MRenderFrame& frame) {
    const vk::Extent2D extent = frame.extent;

    // --- imports: everything the frame's passes touch ------------------------
    // PassBuilder takes ResourceInfo by non-const reference, so these per-frame
    // copies are what the declaration lambdas capture.
    ResourceInfo depth = m_targets.import(graph, kDepth);
    ResourceInfo hdrColor = m_targets.import(graph, kHdrColor);
    ResourceInfo hdrFinal = m_targets.import(graph, kHdrFinal);
    ResourceInfo camera = frame.globals.camera;
    ResourceInfo lights = frame.globals.lights;
    ResourceInfo pointLights = frame.globals.pointLights;
    ResourceInfo areaLights = frame.globals.areaLights;

    std::optional<ResourceInfo> skyCube, irradiance, prefiltered, brdfLut;
    if (m_kit.ibl != nullptr) {
        skyCube = m_kit.ibl->import(graph, O5MIblSet::Texture::Sky);
        // The forward shader evaluates split-sum IBL from these three, so
        // they have to be imported/declared here too (otherwise the baked
        // images never leave their bake-time GENERAL layout).
        irradiance = m_kit.ibl->import(graph, O5MIblSet::Texture::Irradiance);
        prefiltered = m_kit.ibl->import(graph, O5MIblSet::Texture::Prefiltered);
        brdfLut = m_kit.ibl->import(graph, O5MIblSet::Texture::BrdfLut);
    }
    std::optional<ResourceInfo> shadow;
    if (!m_desc.shadowTarget.empty() && m_kit.appTargets != nullptr)
        shadow = m_kit.appTargets->import(graph, m_desc.shadowTarget);

    std::vector<ResourceInfo> vertexBuffers, indexBuffers;
    O5MImportMeshBuffers(graph, frame.meshBuffers, vertexBuffers, indexBuffers);

    const bool hasStencil = static_cast<bool>(
        O5MDevice::aspectFromFormat(m_desc.depthFormat) & vk::ImageAspectFlagBits::eStencil);

    // 1. Depth prepass: the opaque geometry's depth, and nothing else.
    graph.addGraphicPass(
        "depth-prepass",
        [depth, camera, vertexBuffers, indexBuffers](O5MPassBuilder& builder) mutable {
            builder.write(depth, TexWrite::Depth);
            builder.read(camera, BufRead::Uniform);
            for (ResourceInfo& buffer : vertexBuffers)
                builder.read(buffer, BufRead::VertexIndex);
            for (ResourceInfo& buffer : indexBuffers)
                builder.read(buffer, BufRead::VertexIndex);
        },
        [this, &frame, depth, extent, hasStencil](O5MRenderContext& context,
                                                  vk::raii::CommandBuffer& cmd) {
            O5MBeginInfo beginInfo{};
            beginInfo.depthView = context.getImageView(depth.handle);
            if (hasStencil)
                beginInfo.stencilView = beginInfo.depthView;
            beginInfo.extent = extent;
            O5MPipeline::begin(cmd, beginInfo);
            O5MRecordDrawList(*m_prepassPipeline, cmd, frame, m_kit.globals, m_kit.materials);
            O5MPipeline::end(cmd);
        });

    // 2. The strategy's culling passes: tile-depth, tile-cull. The HDR
    //    ResourceInfos it carries are only read by a deferred lighting pass,
    //    which is not declared here.
    const vk::DescriptorSet set0 = m_kit.globals.set(frame.slot);
    O5MLightCullingFrame lightFrame{
        .frameSlot = frame.slot,
        .globalSet = set0,
        .viewProj = frame.viewProj,
        .pointLights = m_kit.globals.lights().points,
        .areaLights = m_kit.globals.lights().areas,
        .camera = camera,
        .lights = lights,
        .pointLightsBuffer = pointLights,
        .areaLightsBuffer = areaLights,
        .sceneColor = hdrColor,
        .normal = hdrColor,
        .depth = depth,
        .hdrInput = hdrColor,
        .hdrOutput = hdrFinal,
    };
    m_culling->prepare(lightFrame);
    m_culling->addCullingPasses(graph, lightFrame);

    // 3. Opaque pass: every draw item again, shaded with this tile's lights.
    graph.addGraphicPass(
        "forward-opaque",
        [this, depth, hdrColor, camera, lights, pointLights, areaLights, vertexBuffers,
         indexBuffers, shadow, irradiance, prefiltered, brdfLut](
            O5MPassBuilder& builder) mutable {
            builder.read(depth, TexRead::Sampled);
            builder.read(camera, BufRead::Uniform);
            builder.read(lights, BufRead::Uniform);
            builder.read(pointLights, BufRead::Storage);
            builder.read(areaLights, BufRead::Storage);
            // The lists this pass binds as set 3: declared here, or the graph
            // culls the culling passes as dead.
            m_culling->declareLightListReads(builder);
            if (shadow)
                builder.read(*shadow, TexRead::Sampled);
            if (irradiance) {
                builder.read(*irradiance, TexRead::Sampled);
                builder.read(*prefiltered, TexRead::Sampled);
                builder.read(*brdfLut, TexRead::Sampled);
            }
            for (ResourceInfo& buffer : vertexBuffers)
                builder.read(buffer, BufRead::VertexIndex);
            for (ResourceInfo& buffer : indexBuffers)
                builder.read(buffer, BufRead::VertexIndex);
            builder.write(hdrColor, TexWrite::ColorClear);
        },
        [this, &frame, hdrColor, extent](O5MRenderContext& context,
                                         vk::raii::CommandBuffer& cmd) {
            O5MBeginInfo beginInfo{};
            beginInfo.colorViews = {context.getImageView(hdrColor.handle)};
            beginInfo.extent = extent;
            O5MPipeline::begin(cmd, beginInfo);
            // set 3 first: O5MRecordDrawList binds sets 0..2.
            m_opaquePipeline->bindDescriptorSets(
                cmd, 3, std::array<vk::DescriptorSet, 1>{m_opaqueSet.set});
            O5MRecordDrawList(*m_opaquePipeline, cmd, frame, m_kit.globals, m_kit.materials);
            O5MPipeline::end(cmd);
        });

    // 4. Sky: the global color where something was drawn, the sky cube where
    //    the depth prepass left the far plane.
    graph.addGraphicPass(
        "sky",
        [hdrColor, depth, hdrFinal, camera, skyCube](O5MPassBuilder& builder) mutable {
            builder.read(hdrColor, TexRead::Sampled);
            builder.read(depth, TexRead::Sampled);
            builder.read(camera, BufRead::Uniform);
            if (skyCube)
                builder.read(*skyCube, TexRead::Sampled);
            builder.write(hdrFinal, TexWrite::ColorClear);
        },
        [this, hdrFinal, extent, set0](O5MRenderContext& context,
                                       vk::raii::CommandBuffer& cmd) {
            O5MBeginInfo beginInfo{};
            beginInfo.colorViews = {context.getImageView(hdrFinal.handle)};
            beginInfo.extent = extent;
            O5MPipeline::begin(cmd, beginInfo);
            m_skyPipeline->bindPipeline(cmd);
            m_skyPipeline->bindDescriptorSets(
                cmd, 0, std::array<vk::DescriptorSet, 2>{set0, m_skySet.set});
            cmd.draw(3, 1, 0, 0);   // fullscreen triangle
            O5MPipeline::end(cmd);
        });
}
