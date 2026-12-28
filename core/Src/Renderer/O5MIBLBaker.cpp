#include "Renderer/O5MIBLBaker.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

#include <stb_image.h>

#include "RHI/O5MDevice.h"
#include "RHI/O5MPipeline.h"
#include "RenderGraph/O5MRendergraph.h"
#include "Renderer/O5MShaderLibrary.h"

namespace {

using Texture = O5MIblSet::Texture;

constexpr vk::Format kIblFormat = vk::Format::eR16G16B16A16Sfloat;
constexpr vk::Format kLutFormat = vk::Format::eR16G16Sfloat;   // x = scale, y = bias
const char* const kTextureNames[] = {"skyCube", "irradianceCube", "prefilteredCube",
                                     "brdfLUT"};
constexpr uint32_t kComputeGroupSize = 32;   // local_size of the bake compute shaders

// IEEE-754 float -> half, round to nearest (used for the HDRI equirect upload).
uint16_t floatToHalf(const float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u;
    int32_t exponent = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127 + 15;
    uint32_t mantissa = bits & 0x7FFFFFu;
    if (exponent <= 0) {
        if (exponent < -10)
            return static_cast<uint16_t>(sign);
        mantissa = (mantissa | 0x800000u) >> (1 - exponent);
        return static_cast<uint16_t>(sign | ((mantissa + 0x1000u) >> 13));
    }
    if (exponent >= 31)
        return static_cast<uint16_t>(sign | 0x7C00u);   // Inf / NaN
    uint32_t rounded = mantissa + 0x1000u;
    if (rounded & 0x800000u) {
        rounded = 0;
        ++exponent;
    }
    if (exponent >= 31)
        return static_cast<uint16_t>(sign | 0x7C00u);
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exponent) << 10) |
                                 (rounded >> 13));
}

vk::SamplerCreateInfo linearClampSamplerInfo(void) {
    vk::SamplerCreateInfo info;
    info.setMagFilter(vk::Filter::eLinear)
        .setMinFilter(vk::Filter::eLinear)
        .setMipmapMode(vk::SamplerMipmapMode::eLinear)
        .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeW(vk::SamplerAddressMode::eClampToEdge)
        .setMinLod(0.0f)
        .setMaxLod(0.0f);
    return info;
}

} // namespace

// ---------------------------------------------------------------------------
// O5MIblSet
// ---------------------------------------------------------------------------

vk::Extent2D O5MIblSet::extent(const Texture which) const {
    return m_images[static_cast<size_t>(which)].extent;
}

vk::Format O5MIblSet::format(const Texture which) const {
    return m_images[static_cast<size_t>(which)].format;
}

vk::ImageView O5MIblSet::view(const Texture which) const {
    return *m_images[static_cast<size_t>(which)].view;
}

vk::ImageView O5MIblSet::prefilteredMipView(const uint32_t mip) const {
    if (mip >= m_prefilteredMipViews.size())
        throw std::out_of_range("O5MIblSet::prefilteredMipView: mip " + std::to_string(mip));
    return *m_prefilteredMipViews[mip];
}

void O5MIblSet::writeFrameSet(O5MDescriptorAllocator& descriptors, const DescriptorSet set,
                              const uint32_t irradianceBinding,
                              const uint32_t prefilteredBinding,
                              const uint32_t brdfLutBinding) const {
    const vk::DescriptorType kImage = vk::DescriptorType::eCombinedImageSampler;
    descriptors.writeImage(set, irradianceBinding, kImage, view(Texture::Irradiance),
                           *m_linearSampler);
    descriptors.writeImage(set, prefilteredBinding, kImage, view(Texture::Prefiltered),
                           *m_prefilteredSampler);
    descriptors.writeImage(set, brdfLutBinding, kImage, view(Texture::BrdfLut),
                           *m_linearSampler);
}

ResourceInfo O5MIblSet::import(O5MRendergraph& graph, const Texture which) {
    Image& image = m_images[static_cast<size_t>(which)];
    std::string debugName = image.name;   // ResourceInfo interns a non-const lvalue
    image.frameInfo.emplace(debugName, image.extent, image.format, ResourceSource::Imported);
    graph.importTexture(image.name, *image.image, *image.view, image.format, image.extent,
                        image.usage, image.layout);
    return *image.frameInfo;
}

void O5MIblSet::syncLayouts(const O5MRendergraph& graph) {
    // Only images imported since the last sync belong to `graph`; asking it
    // about a stale handle would throw.
    for (auto& image : m_images) {
        if (!image.frameInfo)
            continue;
        image.layout = graph.finalLayout(image.frameInfo->handle);
        image.frameInfo.reset();
    }
}

// ---------------------------------------------------------------------------
// O5MIBLBaker
// ---------------------------------------------------------------------------

namespace {

// Mirrors the push_constant blocks of the bake shaders.
struct PrefilterParams {
    float roughness;      // mip / (mips - 1)
    uint32_t sampleCount; // GGX importance samples per texel
};
static_assert(sizeof(PrefilterParams) == 8, "must match prefilter_convolve.glsl");
struct BrdfLutParams {
    uint32_t tableSize;
    uint32_t sampleCount;
};
static_assert(sizeof(BrdfLutParams) == 8, "must match brdf_lut.frag");
// Mirrors the push_constant block of equirect_to_cube.glsl.
struct EquirectCubeParams {
    float yaw;
    float pad0, pad1, pad2;
};
static_assert(sizeof(EquirectCubeParams) == 16, "must match equirect_to_cube.glsl");

vk::PushConstantRange pushRange(const vk::ShaderStageFlagBits stage, const size_t bytes) {
    return vk::PushConstantRange(vk::ShaderStageFlags(stage), 0, static_cast<uint32_t>(bytes));
}

} // namespace

std::unique_ptr<O5MIblSet> O5MIBLBaker::bake(O5MDevice& device,
                                             O5MDescriptorAllocator& descriptors,
                                             O5MShaderLibrary& shaders, const uint32_t queueFamily,
                                             const Config& config, const bool dumpGraph) {
    if (config.prefilteredMips == 0)
        throw std::invalid_argument("O5MIBLBaker: prefilteredMips must be at least 1");
    const uint32_t skySize = config.skyCubeExtent.width;
    if (config.skyCubeExtent.width != config.skyCubeExtent.height || skySize % kComputeGroupSize != 0 ||
        skySize % 2 != 0) {
        throw std::invalid_argument("O5MIBLBaker: the sky cube must be square, a multiple of "
                                    "32 (compute local_size) and even (equirect = width x width/2)");
    }
    const uint32_t mips = config.prefilteredMips;

    // Optional HDRI source: load the equirectangular .hdr, convert it to an
    // RGBA16F texture (scale / clamp / half conversion on the CPU) and import
    // it into the bake graph; the procedural equirect-sky pass is skipped.
    const bool useEquirect = !config.equirectHdrPath.empty();
    vk::raii::Image equirectImage = nullptr;
    vk::raii::DeviceMemory equirectMemory = nullptr;
    vk::raii::ImageView equirectView = nullptr;
    vk::Extent2D equirectSourceExtent{};
    if (useEquirect) {
        int width = 0, height = 0, components = 0;
        float* pixels = stbi_loadf(config.equirectHdrPath.c_str(), &width, &height, &components, 3);
        if (pixels == nullptr || width <= 0 || height <= 0) {
            throw std::runtime_error("O5MIBLBaker: cannot load HDRI '" +
                                     config.equirectHdrPath + "'");
        }
        equirectSourceExtent = vk::Extent2D{static_cast<uint32_t>(width),
                                            static_cast<uint32_t>(height)};
        const size_t texelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
        std::vector<uint16_t> halfData(texelCount * 4);
        for (size_t i = 0; i < texelCount; ++i) {
            for (int c = 0; c < 3; ++c) {
                float value = pixels[i * 3 + static_cast<size_t>(c)] * config.equirectScale;
                if (!std::isfinite(value))
                    value = 0.0f;
                if (config.equirectMaxRadiance > 0.0f)
                    value = std::clamp(value, 0.0f, config.equirectMaxRadiance);
                halfData[i * 4 + static_cast<size_t>(c)] = floatToHalf(value);
            }
            halfData[i * 4 + 3] = floatToHalf(1.0f);
        }
        stbi_image_free(pixels);

        const vk::DeviceSize bytes = halfData.size() * sizeof(uint16_t);
        auto [staging, stagingMemory] = device.createBuffer(
            bytes, vk::BufferUsageFlagBits::eTransferSrc,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
        void* mapped = stagingMemory.mapMemory(0, bytes);
        std::memcpy(mapped, halfData.data(), bytes);
        stagingMemory.unmapMemory();
        const vk::Format equirectFormat = kIblFormat;
        const vk::ImageUsageFlags equirectUsage =
            vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled;
        std::tie(equirectImage, equirectMemory) = device.createImage2D(
            equirectFormat, equirectSourceExtent, 1, vk::ImageTiling::eOptimal, equirectUsage,
            vk::MemoryPropertyFlagBits::eDeviceLocal);
        device.copyBufferToImage(staging, equirectImage, equirectFormat, equirectSourceExtent);
        equirectView = device.createImageView2D(*equirectImage, equirectFormat);
        std::cout << "[ok] IBL HDRI source: " << std::filesystem::path(config.equirectHdrPath).filename().string()
                  << " " << width << "x" << height << " (scale " << config.equirectScale
                  << ", skyYaw " << config.skyYaw << " rad)\n";
    }

    // Persisted outputs: allocated here, imported so the bake graph writes
    // through handles it does not own and they survive the graph.
    std::unique_ptr<O5MIblSet> set(new O5MIblSet());
    const vk::ImageUsageFlags cubeUsage =
        vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage;
    const auto allocateCube = [&device, &cubeUsage](O5MIblSet::Image& image, const char* name,
                                                    const vk::Extent2D extent,
                                                    const uint32_t mipLevels) {
        image.name = name;
        image.extent = extent;
        image.format = kIblFormat;
        image.usage = cubeUsage;
        auto [allocated, memory] = device.createImageCube(kIblFormat, extent.width, mipLevels,
                                                          vk::ImageTiling::eOptimal, cubeUsage,
                                                          vk::MemoryPropertyFlagBits::eDeviceLocal);
        image.image = std::move(allocated);
        image.memory = std::move(memory);
        image.view = device.createImageViewCube(*image.image, kIblFormat, mipLevels, 0);
    };
    allocateCube(set->m_images[static_cast<size_t>(Texture::Sky)], kTextureNames[0],
                 config.skyCubeExtent, 1);
    allocateCube(set->m_images[static_cast<size_t>(Texture::Irradiance)], kTextureNames[1],
                 config.irradianceCubeExtent, 1);
    allocateCube(set->m_images[static_cast<size_t>(Texture::Prefiltered)], kTextureNames[2],
                 config.prefilteredCubeExtent, mips);
    {
        O5MIblSet::Image& lut = set->m_images[static_cast<size_t>(Texture::BrdfLut)];
        lut.name = kTextureNames[3];
        lut.extent = config.brdfLutExtent;
        lut.format = kLutFormat;
        lut.usage = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled;
        auto [allocated, memory] = device.createImage2D(kLutFormat, lut.extent, 1,
                                                        vk::ImageTiling::eOptimal, lut.usage,
                                                        vk::MemoryPropertyFlagBits::eDeviceLocal);
        lut.image = std::move(allocated);
        lut.memory = std::move(memory);
        lut.view = device.createImageView2D(*lut.image, kLutFormat);
    }
    // One single-level cube view per prefilter mip: imageStore cannot pick a
    // mip level, so each dispatch binds the view of the level it writes.
    set->m_prefilteredMipViews.reserve(mips);
    for (uint32_t mip = 0; mip < mips; ++mip) {
        set->m_prefilteredMipViews.push_back(device.createImageViewCube(
            *set->m_images[static_cast<size_t>(Texture::Prefiltered)].image, kIblFormat, 1, mip));
    }
    set->m_linearSampler = vk::raii::Sampler(device.getDevice(), linearClampSamplerInfo());
    // textureLod picks the mip by roughness, so this sampler sees the whole chain.
    vk::SamplerCreateInfo prefilterSamplerInfo = linearClampSamplerInfo();
    prefilterSamplerInfo.setMaxLod(static_cast<float>(mips - 1));
    set->m_prefilteredSampler = vk::raii::Sampler(device.getDevice(), prefilterSamplerInfo);
    const vk::Sampler sampler = set->linearSampler();

    // --- one-shot descriptor layouts and sets ------------------------------------
    const vk::ShaderStageFlags kCompute = vk::ShaderStageFlagBits::eCompute;
    const DescriptorSetLayoutHandle skyLayout = descriptors.createLayout(DescriptorSetLayoutDesc{
        {0, vk::DescriptorType::eStorageImage, kCompute},
    });
    const DescriptorSetLayoutHandle convolveLayout = descriptors.createLayout(
        DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eCombinedImageSampler, kCompute},
            {1, vk::DescriptorType::eStorageImage, kCompute},
        });

    const DescriptorSet skySet = descriptors.allocate(skyLayout, 1)[0];
    const DescriptorSet cubeSet = descriptors.allocate(convolveLayout, 1)[0];
    const DescriptorSet irradianceSet = descriptors.allocate(convolveLayout, 1)[0];
    const std::vector<DescriptorSet> prefilterSets = descriptors.allocate(convolveLayout, mips);

    // Binding 0 of skySet (the Created equirect image) is only known after
    // compile(): it is written in the record lambda.
    descriptors.writeImage(cubeSet, 1, vk::DescriptorType::eStorageImage, set->view(Texture::Sky),
                           nullptr, vk::ImageLayout::eGeneral);
    descriptors.writeImage(irradianceSet, 0, vk::DescriptorType::eCombinedImageSampler,
                           set->view(Texture::Sky), sampler);
    descriptors.writeImage(irradianceSet, 1, vk::DescriptorType::eStorageImage,
                           set->view(Texture::Irradiance), nullptr, vk::ImageLayout::eGeneral);
    for (uint32_t mip = 0; mip < mips; ++mip) {
        // Same sky cube for every mip; only the output view changes.
        descriptors.writeImage(prefilterSets[mip], 0, vk::DescriptorType::eCombinedImageSampler,
                               set->view(Texture::Sky), sampler);
        descriptors.writeImage(prefilterSets[mip], 1, vk::DescriptorType::eStorageImage,
                               set->prefilteredMipView(mip), nullptr, vk::ImageLayout::eGeneral);
    }

    // --- one-shot pipelines (kept alive by the graph's record lambdas) ----------
    auto skyPipeline = std::make_shared<O5MPipeline>(
        device, O5MPipelineSpec{
                    .setLayouts = {descriptors.getLayout(skyLayout)},
                    .pushConstants = {pushRange(vk::ShaderStageFlagBits::eCompute, sizeof(SkyParams))},
                });
    skyPipeline->createComputePipeline(
        shaders.loadAs("fullscreen/equirect_sky.glsl", vk::ShaderStageFlagBits::eCompute)
            .getShaderModule());
    auto cubePipeline = std::make_shared<O5MPipeline>(
        device, O5MPipelineSpec{
                    .setLayouts = {descriptors.getLayout(convolveLayout)},
                    .pushConstants = {pushRange(vk::ShaderStageFlagBits::eCompute,
                                                sizeof(EquirectCubeParams))},
                });
    cubePipeline->createComputePipeline(
        shaders.loadAs("fullscreen/equirect_to_cube.glsl", vk::ShaderStageFlagBits::eCompute)
            .getShaderModule());
    auto irradiancePipeline = std::make_shared<O5MPipeline>(
        device, O5MPipelineSpec{.setLayouts = {descriptors.getLayout(convolveLayout)}});
    irradiancePipeline->createComputePipeline(
        shaders.loadAs("fullscreen/irradiance_convolve.glsl", vk::ShaderStageFlagBits::eCompute)
            .getShaderModule());
    auto prefilterPipeline = std::make_shared<O5MPipeline>(
        device, O5MPipelineSpec{
                    .setLayouts = {descriptors.getLayout(convolveLayout)},
                    .pushConstants = {pushRange(vk::ShaderStageFlagBits::eCompute,
                                                sizeof(PrefilterParams))},
                });
    prefilterPipeline->createComputePipeline(
        shaders.loadAs("fullscreen/prefilter_convolve.glsl", vk::ShaderStageFlagBits::eCompute)
            .getShaderModule());
    // Split-sum second term: a fullscreen triangle integrating the BRDF over
    // (NdotV, roughness). No descriptors, no vertex buffer.
    auto brdfLutPipeline = std::make_shared<O5MPipeline>(
        device, O5MPipelineSpec{
                    .colorFormats = {kLutFormat},
                    .pushConstants = {pushRange(vk::ShaderStageFlagBits::eFragment,
                                                sizeof(BrdfLutParams))},
                });
    brdfLutPipeline->createPipeline(
        shaders.load("fullscreen/quad.vert").getShaderModule(),
        shaders.load("fullscreen/brdf_lut.frag").getShaderModule());

    // --- the bake graph ----------------------------------------------------------
    O5MRendergraph graph(device);

    // The only graph-owned resource: consumed by the conversion pass, then
    // forgotten with the graph.
    const vk::Extent2D equirectExtent =
        useEquirect ? equirectSourceExtent
                    : vk::Extent2D{config.skyCubeExtent.width, config.skyCubeExtent.width / 2};
    std::string equirectName = "skyEquirect";
    ResourceInfo equirectInfo = [&]() {
        if (!useEquirect)
            return ResourceInfo(equirectName, equirectExtent, kIblFormat, ResourceSource::Created);
        graph.importTexture(equirectName, *equirectImage, *equirectView, kIblFormat,
                            equirectExtent, vk::ImageUsageFlagBits::eSampled,
                            vk::ImageLayout::eShaderReadOnlyOptimal);
        ResourceInfo info(equirectName, equirectExtent, kIblFormat, ResourceSource::Imported);
        std::get<ImageInfo>(info.info).usage = vk::ImageUsageFlagBits::eSampled;
        std::get<ImageInfo>(info.info).initalLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        return info;
    }();

    ResourceInfo skyCubeInfo = set->import(graph, Texture::Sky);
    ResourceInfo irradianceInfo = set->import(graph, Texture::Irradiance);
    ResourceInfo prefilteredInfo = set->import(graph, Texture::Prefiltered);
    ResourceInfo brdfLutInfo = set->import(graph, Texture::BrdfLut);

    const SkyParams skyParams = config.sky;

    if (!useEquirect) {
        graph.addComputePass("equirect-sky",
                             [equirectInfo](O5MPassBuilder& builder) mutable {
                                 builder.write(equirectInfo, TexWrite::Storage);
                             },
                             [skyPipeline, skySet, skyParams, equirectInfo, equirectExtent,
                              &descriptors](O5MRenderContext& ctx, vk::raii::CommandBuffer& cmd) {
                                 descriptors.writeImage(skySet, 0, vk::DescriptorType::eStorageImage,
                                                        ctx.getImageView(equirectInfo.handle), nullptr,
                                                        vk::ImageLayout::eGeneral);
                                 skyPipeline->bindPipeline(cmd);
                                 skyPipeline->bindDescriptorSet(cmd, skySet.set);
                                 skyPipeline->pushConstant(cmd, vk::ShaderStageFlagBits::eCompute,
                                                           skyParams, 0);
                                 cmd.dispatch(equirectExtent.width / kComputeGroupSize,
                                               equirectExtent.height / kComputeGroupSize, 1);
                             });
    }

    graph.addComputePass("equirect-to-cube",
                         [equirectInfo, skyCubeInfo](O5MPassBuilder& builder) mutable {
                             builder.read(equirectInfo, TexRead::Sampled);
                             builder.write(skyCubeInfo, TexWrite::Storage);
                         },
                         [cubePipeline, cubeSet, equirectInfo, &descriptors, sampler,
                          skySize, skyYaw = config.skyYaw](
                             O5MRenderContext& ctx, vk::raii::CommandBuffer& cmd) {
                             descriptors.writeImage(
                                 cubeSet, 0, vk::DescriptorType::eCombinedImageSampler,
                                 ctx.getImageView(equirectInfo.handle), sampler,
                                 vk::ImageLayout::eShaderReadOnlyOptimal);
                             cubePipeline->bindPipeline(cmd);
                             cubePipeline->bindDescriptorSet(cmd, cubeSet.set);
                             cubePipeline->pushConstant(
                                 cmd, vk::ShaderStageFlagBits::eCompute,
                                 EquirectCubeParams{skyYaw, 0.0f, 0.0f, 0.0f}, 0);
                             // one z work group per cube face
                             cmd.dispatch(skySize / kComputeGroupSize,
                                           skySize / kComputeGroupSize, 6);
                         });

    graph.addComputePass("irradiance-convolve",
                         [skyCubeInfo, irradianceInfo](O5MPassBuilder& builder) mutable {
                             builder.read(skyCubeInfo, TexRead::Sampled);
                             builder.write(irradianceInfo, TexWrite::Storage);
                         },
                         [irradiancePipeline, irradianceSet,
                          irradianceSize = config.irradianceCubeExtent.width](
                             O5MRenderContext&, vk::raii::CommandBuffer& cmd) {
                             irradiancePipeline->bindPipeline(cmd);
                             irradiancePipeline->bindDescriptorSet(cmd, irradianceSet.set);
                             // local_size 32x32
                             cmd.dispatch(irradianceSize / kComputeGroupSize,
                                          irradianceSize / kComputeGroupSize, 6);
                         });

    // Specular prefilter: GGX importance sampling, mip = roughness.
    graph.addComputePass("prefilter-convolve",
                         [skyCubeInfo, prefilteredInfo](O5MPassBuilder& builder) mutable {
                             builder.read(skyCubeInfo, TexRead::Sampled);
                             builder.write(prefilteredInfo, TexWrite::Storage);
                         },
                         [prefilterPipeline, prefilterSets, mips,
                          faceSize0 = config.prefilteredCubeExtent.width,
                          samples = config.prefilterSamples](O5MRenderContext&,
                                                             vk::raii::CommandBuffer& cmd) {
                             prefilterPipeline->bindPipeline(cmd);
                             for (uint32_t mip = 0; mip < mips; ++mip) {
                                 // roughness 0 = untouched sky, last mip = fully blurred.
                                 const float roughness =
                                     static_cast<float>(mip) / static_cast<float>(mips - 1);
                                 const uint32_t faceSize = std::max(1u, faceSize0 >> mip);
                                 const uint32_t groups = (faceSize + kComputeGroupSize - 1u) /
                                                         kComputeGroupSize;
                                 prefilterPipeline->bindDescriptorSet(cmd, prefilterSets[mip].set);
                                 prefilterPipeline->pushConstant(
                                     cmd, vk::ShaderStageFlagBits::eCompute,
                                     PrefilterParams{roughness, samples}, 0);
                                 cmd.dispatch(groups, groups, 6);
                             }
                         });

    graph.addGraphicPass("brdf-lut",
                         [brdfLutInfo](O5MPassBuilder& builder) mutable {
                             builder.write(brdfLutInfo, TexWrite::ColorStore);
                         },
                         [brdfLutPipeline, brdfLutInfo, extent = config.brdfLutExtent,
                          samples = config.brdfLutSamples](O5MRenderContext& context,
                                                           vk::raii::CommandBuffer& cmd) {
                             O5MBeginInfo beginInfo{};
                             beginInfo.colorViews = {context.getImageView(brdfLutInfo.handle)};
                             beginInfo.extent = extent;
                             O5MPipeline::begin(cmd, beginInfo);
                             brdfLutPipeline->bindPipeline(cmd);
                             brdfLutPipeline->pushConstant(
                                 cmd, vk::ShaderStageFlagBits::eFragment,
                                 BrdfLutParams{extent.width, samples}, 0);
                             cmd.draw(3, 1, 0, 0);   // fullscreen triangle
                             O5MPipeline::end(cmd);
                         });

    graph.markOutput(skyCubeInfo.handle);
    graph.markOutput(irradianceInfo.handle);
    graph.markOutput(prefilteredInfo.handle);
    graph.markOutput(brdfLutInfo.handle);
    graph.compile();
    if (dumpGraph)
        graph.dump();

    // One-shot load: submit, block until the GPU is done, then let the graph
    // (and its Created equirect image) die. The outputs are imports and survive.
    {
        vk::CommandPoolCreateInfo poolInfo;
        poolInfo.setFlags(vk::CommandPoolCreateFlagBits::eTransient)
            .setQueueFamilyIndex(queueFamily);
        vk::raii::CommandPool pool(device.getDevice(), poolInfo);
        vk::CommandBufferAllocateInfo allocInfo;
        allocInfo.setCommandPool(*pool)
            .setLevel(vk::CommandBufferLevel::ePrimary)
            .setCommandBufferCount(1);
        vk::raii::CommandBuffers commands(device.getDevice(), allocInfo);
        graph.execute(commands.front(), *device.getQueue(), nullptr, 0, nullptr, nullptr);
        device.getQueue().waitIdle();
    }

    // Truth for the runtime graph's first import of each baked image.
    set->syncLayouts(graph);
    std::cout << "[ok] IBL bake done: sky " << config.skyCubeExtent.width << ", irradiance "
              << config.irradianceCubeExtent.width << ", prefiltered "
              << config.prefilteredCubeExtent.width << " x" << mips << " mips, BRDF LUT "
              << config.brdfLutExtent.width << "\n";
    return set;
}
