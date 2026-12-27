#include "Renderer/O5MTileLightCulling.h"

#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

#include "Resources/O5MShaderResource.h"
#include "Resources/O5MShaderSource.h"

namespace {

// Keep in sync with shaders/culling/tile_common.glsl.
constexpr uint32_t kTileSize = 16;
constexpr uint32_t kMaxLightsPerTile = 32;
// LTC LUT layout: 64x64 RGBA16F raw texels, see assets/ltc/README.md.
constexpr uint32_t kLtcLutSize = 64;
constexpr vk::DeviceSize kLtcLutBytes =
    vk::DeviceSize(kLtcLutSize) * kLtcLutSize * 4u * sizeof(uint16_t);

} // namespace

O5MTileLightCulling::O5MTileLightCulling(O5MLightCullingInit init)
    : m_device(init.device),
      m_descriptors(init.descriptors),
      m_shaderRoot(std::move(init.shaderRoot)),
      m_assetRoot(std::move(init.assetRoot)) {
    if (init.globalSetLayout == nullptr) {
        throw std::invalid_argument("O5MTileLightCulling: null global set layout");
    }
    if (init.hdrFormat == vk::Format::eUndefined) {
        throw std::invalid_argument("O5MTileLightCulling: undefined HDR format");
    }
    if (m_assetRoot.empty()) {
        throw std::invalid_argument("O5MTileLightCulling: empty asset root");
    }

    m_pointLightsInputsLayout = m_descriptors.createLayout(
        DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {1, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {2, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {3, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {4, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eFragment},
            {5, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eFragment},
            {6, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eFragment},
            {7, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eFragment},
            {8, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {9, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
        });
    m_tileDepthLayout = m_descriptors.createLayout(
        DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eCompute},
            {1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
        });
    m_tileCullLayout = m_descriptors.createLayout(
        DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
            {1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
            {2, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
            {3, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eCompute},
            {4, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
            {5, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
        });

    m_pointLightsInputsSet = m_descriptors.allocate(m_pointLightsInputsLayout, 1)[0];
    m_tileDepthSet = m_descriptors.allocate(m_tileDepthLayout, 1)[0];
    m_tileCullSet = m_descriptors.allocate(m_tileCullLayout, 1)[0];

    vk::SamplerCreateInfo samplerInfo;
    samplerInfo.setMagFilter(vk::Filter::eLinear)
        .setMinFilter(vk::Filter::eLinear)
        .setMipmapMode(vk::SamplerMipmapMode::eLinear)
        .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeW(vk::SamplerAddressMode::eClampToEdge)
        .setMinLod(0.0f)
        .setMaxLod(0.0f);
    m_sampler = vk::raii::Sampler(m_device.getDevice(), samplerInfo);

    m_ltcLut1 = loadLtcLut(m_assetRoot + "/ltc/ltc1.bin");
    m_ltcLut2 = loadLtcLut(m_assetRoot + "/ltc/ltc2.bin");

    createPipelines(init.globalSetLayout, init.hdrFormat);
}

void O5MTileLightCulling::createPipelines(
    vk::DescriptorSetLayout globalSetLayout, vk::Format hdrFormat) {
    m_pointLightsPipeline = std::make_unique<O5MPipeline>(m_device, O5MPipelineSpec{
        .colorFormats = { hdrFormat },
        .setLayouts = {
            globalSetLayout,
            m_descriptors.getLayout(m_pointLightsInputsLayout),
        },
    });
    m_tileDepthPipeline = std::make_unique<O5MPipeline>(m_device, O5MPipelineSpec{
        .setLayouts = {
            globalSetLayout,
            m_descriptors.getLayout(m_tileDepthLayout),
        },
    });
    m_tileCullPipeline = std::make_unique<O5MPipeline>(m_device, O5MPipelineSpec{
        .setLayouts = {
            globalSetLayout,
            m_descriptors.getLayout(m_tileCullLayout),
        },
    });

    auto loadShader = [&](O5MShaderResource& shader, const char* file) {
        const std::string path = m_shaderRoot + "/" + file;
        std::string source = O5MReadShaderSource(path, m_shaderRoot);
        shader.setData(source.data(), source.size());
        shader.load();
    };

    O5MShaderResource fullscreenVert("quad.vert", vk::ShaderStageFlagBits::eVertex, m_device);
    O5MShaderResource pointLightsFrag("pbr_point_lights.frag", vk::ShaderStageFlagBits::eFragment, m_device);
    O5MShaderResource tileDepthComp("tile_depth.glsl", vk::ShaderStageFlagBits::eCompute, m_device);
    O5MShaderResource tileCullComp("tile_light_cull.glsl", vk::ShaderStageFlagBits::eCompute, m_device);
    loadShader(fullscreenVert, "fullscreen/quad.vert");
    loadShader(pointLightsFrag, "pbr/pbr_point_lights.frag");
    loadShader(tileDepthComp, "culling/tile_depth.glsl");
    loadShader(tileCullComp, "culling/tile_light_cull.glsl");

    m_pointLightsPipeline->createPipeline(
        fullscreenVert.getShaderModule(), pointLightsFrag.getShaderModule());
    m_tileDepthPipeline->createComputePipeline(tileDepthComp.getShaderModule());
    m_tileCullPipeline->createComputePipeline(tileCullComp.getShaderModule());
}

O5MTileLightCulling::StorageBuffer O5MTileLightCulling::createStorageBuffer(
    vk::DeviceSize size) {
    auto [buffer, memory] = m_device.createBuffer(
        size, vk::BufferUsageFlagBits::eStorageBuffer,
        vk::MemoryPropertyFlagBits::eDeviceLocal);
    return StorageBuffer{ std::move(buffer), std::move(memory) };
}

O5MTileLightCulling::Texture O5MTileLightCulling::loadLtcLut(
    const std::string& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        throw std::runtime_error("O5MTileLightCulling: cannot open LTC LUT " + path);
    }
    const std::streamsize size = in.tellg();
    if (size != static_cast<std::streamsize>(kLtcLutBytes)) {
        throw std::runtime_error(
            "O5MTileLightCulling: LTC LUT " + path + " has unexpected size " +
            std::to_string(size) + " (expected " +
            std::to_string(kLtcLutBytes) + ")");
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> data(static_cast<size_t>(size));
    if (!in.read(reinterpret_cast<char*>(data.data()), size)) {
        throw std::runtime_error("O5MTileLightCulling: cannot read LTC LUT " + path);
    }

    const vk::Format format = vk::Format::eR16G16B16A16Sfloat;
    const vk::Extent2D extent{ kLtcLutSize, kLtcLutSize };
    auto [image, memory] = m_device.createImage2D(
        format, extent, 1, vk::ImageTiling::eOptimal,
        vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
        vk::MemoryPropertyFlagBits::eDeviceLocal);
    auto [staging, stagingMemory] = m_device.createBuffer(
        kLtcLutBytes, vk::BufferUsageFlagBits::eTransferSrc,
        vk::MemoryPropertyFlagBits::eHostVisible |
            vk::MemoryPropertyFlagBits::eHostCoherent);
    void* mapped = stagingMemory.mapMemory(0, kLtcLutBytes);
    std::memcpy(mapped, data.data(), data.size());
    stagingMemory.unmapMemory();
    m_device.copyBufferToImage(staging, image, format, extent);

    vk::raii::ImageView view = m_device.createImageView2D(*image, format);
    return Texture{ std::move(image), std::move(memory), std::move(view) };
}

void O5MTileLightCulling::updateInputs(const O5MLightCullingInputViews& inputs) {
    if (inputs.extent.width == 0 || inputs.extent.height == 0) {
        throw std::invalid_argument("O5MTileLightCulling: zero extent");
    }
    if (!inputs.sceneColor || !inputs.normal || !inputs.depth || !inputs.hdrInput) {
        throw std::invalid_argument("O5MTileLightCulling: null input view");
    }

    if (m_tileTotal == 0 || inputs.extent != m_extent) {
        m_extent = inputs.extent;
        m_tileCount = vk::Extent2D{
            (inputs.extent.width + kTileSize - 1) / kTileSize,
            (inputs.extent.height + kTileSize - 1) / kTileSize,
        };
        m_tileTotal = m_tileCount.width * m_tileCount.height;
        m_tileDepthBounds = createStorageBuffer(
            vk::DeviceSize(m_tileTotal) * sizeof(glm::vec2));
        m_tileLightCount = createStorageBuffer(
            vk::DeviceSize(m_tileTotal) * sizeof(uint32_t));
        m_tileLightList = createStorageBuffer(
            vk::DeviceSize(m_tileTotal) * kMaxLightsPerTile * sizeof(uint32_t));
        m_tileAreaLightCount = createStorageBuffer(
            vk::DeviceSize(m_tileTotal) * sizeof(uint32_t));
        m_tileAreaLightList = createStorageBuffer(
            vk::DeviceSize(m_tileTotal) * kMaxLightsPerTile * sizeof(uint32_t));
    }

    const vk::DescriptorType kImage = vk::DescriptorType::eCombinedImageSampler;
    const vk::DescriptorType kStorage = vk::DescriptorType::eStorageBuffer;
    const vk::DeviceSize kBoundsBytes =
        vk::DeviceSize(m_tileTotal) * sizeof(glm::vec2);
    const vk::DeviceSize kCountBytes =
        vk::DeviceSize(m_tileTotal) * sizeof(uint32_t);

    // lighting-points, set 1
    m_descriptors.writeImage(m_pointLightsInputsSet, 0, kImage, inputs.sceneColor, m_sampler);
    m_descriptors.writeImage(m_pointLightsInputsSet, 1, kImage, inputs.normal, m_sampler);
    m_descriptors.writeImage(m_pointLightsInputsSet, 2, kImage, inputs.depth, m_sampler);
    m_descriptors.writeImage(m_pointLightsInputsSet, 3, kImage, inputs.hdrInput, m_sampler);
    m_descriptors.writeBuffer(m_pointLightsInputsSet, 4, kStorage,
        { *m_tileLightCount.buffer, 0, kCountBytes });
    m_descriptors.writeBuffer(m_pointLightsInputsSet, 5, kStorage,
        { *m_tileLightList.buffer, 0, vk::WholeSize });
    m_descriptors.writeBuffer(m_pointLightsInputsSet, 6, kStorage,
        { *m_tileAreaLightCount.buffer, 0, kCountBytes });
    m_descriptors.writeBuffer(m_pointLightsInputsSet, 7, kStorage,
        { *m_tileAreaLightList.buffer, 0, vk::WholeSize });
    m_descriptors.writeImage(m_pointLightsInputsSet, 8, kImage,
        *m_ltcLut1.view, m_sampler);
    m_descriptors.writeImage(m_pointLightsInputsSet, 9, kImage,
        *m_ltcLut2.view, m_sampler);

    // tile-depth, set 1
    m_descriptors.writeImage(m_tileDepthSet, 0, kImage, inputs.depth, m_sampler);
    m_descriptors.writeBuffer(m_tileDepthSet, 1, kStorage,
        { *m_tileDepthBounds.buffer, 0, kBoundsBytes });

    // tile-cull, set 1
    m_descriptors.writeBuffer(m_tileCullSet, 0, kStorage,
        { *m_tileDepthBounds.buffer, 0, vk::WholeSize });
    m_descriptors.writeBuffer(m_tileCullSet, 1, kStorage,
        { *m_tileLightCount.buffer, 0, vk::WholeSize });
    m_descriptors.writeBuffer(m_tileCullSet, 2, kStorage,
        { *m_tileLightList.buffer, 0, vk::WholeSize });
    m_descriptors.writeImage(m_tileCullSet, 3, kImage, inputs.depth, m_sampler);
    m_descriptors.writeBuffer(m_tileCullSet, 4, kStorage,
        { *m_tileAreaLightCount.buffer, 0, vk::WholeSize });
    m_descriptors.writeBuffer(m_tileCullSet, 5, kStorage,
        { *m_tileAreaLightList.buffer, 0, vk::WholeSize });
}

void O5MTileLightCulling::addPasses(O5MRendergraph& graph,
                                    const O5MLightCullingFrame& frame) {
    if (m_tileTotal == 0) {
        throw std::runtime_error(
            "O5MTileLightCulling: updateInputs must be called before addPasses");
    }

    const vk::DeviceSize boundsBytes =
        vk::DeviceSize(m_tileTotal) * sizeof(glm::vec2);
    const vk::DeviceSize countBytes =
        vk::DeviceSize(m_tileTotal) * sizeof(uint32_t);
    const vk::DeviceSize listBytes =
        vk::DeviceSize(m_tileTotal) * kMaxLightsPerTile * sizeof(uint32_t);
    const vk::DeviceSize areaCountBytes =
        vk::DeviceSize(m_tileTotal) * sizeof(uint32_t);
    const vk::DeviceSize areaListBytes =
        vk::DeviceSize(m_tileTotal) * kMaxLightsPerTile * sizeof(uint32_t);

    std::string boundsName = "tileDepthBounds";
    ResourceInfo tileDepthBoundsInfo(
        boundsName, boundsBytes, ResourceSource::Imported);
    graph.importBuffer(boundsName, *m_tileDepthBounds.buffer, boundsBytes,
                       vk::BufferUsageFlagBits::eStorageBuffer);

    std::string countName = "tileLightCount";
    ResourceInfo tileLightCountInfo(
        countName, countBytes, ResourceSource::Imported);
    graph.importBuffer(countName, *m_tileLightCount.buffer, countBytes,
                       vk::BufferUsageFlagBits::eStorageBuffer);

    std::string listName = "tileLightList";
    ResourceInfo tileLightListInfo(
        listName, listBytes, ResourceSource::Imported);
    graph.importBuffer(listName, *m_tileLightList.buffer, listBytes,
                       vk::BufferUsageFlagBits::eStorageBuffer);

    std::string areaCountName = "tileAreaLightCount";
    ResourceInfo tileAreaLightCountInfo(
        areaCountName, areaCountBytes, ResourceSource::Imported);
    graph.importBuffer(areaCountName, *m_tileAreaLightCount.buffer,
                       areaCountBytes, vk::BufferUsageFlagBits::eStorageBuffer);

    std::string areaListName = "tileAreaLightList";
    ResourceInfo tileAreaLightListInfo(
        areaListName, areaListBytes, ResourceSource::Imported);
    graph.importBuffer(areaListName, *m_tileAreaLightList.buffer,
                       areaListBytes, vk::BufferUsageFlagBits::eStorageBuffer);

    ResourceInfo cameraInfo = frame.camera;
    ResourceInfo lightsInfo = frame.lights;
    ResourceInfo pointLightsInfo = frame.pointLightsBuffer;
    ResourceInfo areaLightsInfo = frame.areaLightsBuffer;
    ResourceInfo sceneColorInfo = frame.sceneColor;
    ResourceInfo normalInfo = frame.normal;
    ResourceInfo depthInfo = frame.depth;
    ResourceInfo hdrInputInfo = frame.hdrInput;
    ResourceInfo hdrOutputInfo = frame.hdrOutput;

    const vk::DescriptorSet set0 = frame.globalSet;
    const vk::Extent2D tileCount = m_tileCount;
    const vk::Extent2D extent = m_extent;

    // 1. tile-depth (compute): one 16x16 thread group per screen tile,
    //    reduces the tile's depth to a (min, max) pair.
    graph.addComputePass("tile-depth",
        [depthInfo, cameraInfo, tileDepthBoundsInfo](
            O5MPassBuilder& builder) mutable {
            builder.read(depthInfo, TexRead::Sampled);
            builder.read(cameraInfo, BufRead::Uniform);
            builder.write(tileDepthBoundsInfo, BufWrite::Storage);
        },
        [pipeline = m_tileDepthPipeline.get(), set0,
         set1 = m_tileDepthSet, tileCount](
            O5MRenderContext&, vk::raii::CommandBuffer& cmd) {
            pipeline->bindPipeline(cmd);
            pipeline->bindDescriptorSets(
                cmd, 0, std::array<vk::DescriptorSet, 2>{ set0, set1.set });
            // local_size is 16x16 (tile_depth.glsl): one group per tile.
            cmd.dispatch(tileCount.width, tileCount.height, 1);
        });

    // 2. tile-cull (compute): one thread group per tile, tests every
    //    punctual and area light against the tile's frustum and lists the
    //    survivors in their respective tables.
    graph.addComputePass("tile-cull",
        [tileDepthBoundsInfo, depthInfo, cameraInfo, lightsInfo, pointLightsInfo,
         areaLightsInfo, tileLightCountInfo, tileLightListInfo,
         tileAreaLightCountInfo, tileAreaLightListInfo](
            O5MPassBuilder& builder) mutable {
            builder.read(tileDepthBoundsInfo, BufRead::Storage);
            builder.read(depthInfo, TexRead::Sampled);
            builder.read(cameraInfo, BufRead::Uniform);
            builder.read(lightsInfo, BufRead::Uniform);
            builder.read(pointLightsInfo, BufRead::Storage);
            builder.read(areaLightsInfo, BufRead::Storage);
            builder.write(tileLightCountInfo, BufWrite::Storage);
            builder.write(tileLightListInfo, BufWrite::Storage);
            builder.write(tileAreaLightCountInfo, BufWrite::Storage);
            builder.write(tileAreaLightListInfo, BufWrite::Storage);
        },
        [pipeline = m_tileCullPipeline.get(), set0,
         set1 = m_tileCullSet, tileCount](
            O5MRenderContext&, vk::raii::CommandBuffer& cmd) {
            pipeline->bindPipeline(cmd);
            pipeline->bindDescriptorSets(
                cmd, 0, std::array<vk::DescriptorSet, 2>{ set0, set1.set });
            // local_size is 64 (tile_light_cull.glsl): one group per tile.
            cmd.dispatch(tileCount.width, tileCount.height, 1);
        });

    // 3. lighting-points: the culled punctual and LTC area lights, added on
    //    top of the global lighting result. Reads hdrInput and writes hdrOutput.
    graph.addGraphicPass("lighting-points",
        [sceneColorInfo, normalInfo, depthInfo, hdrInputInfo, cameraInfo,
         pointLightsInfo, areaLightsInfo, tileLightCountInfo, tileLightListInfo,
         tileAreaLightCountInfo, tileAreaLightListInfo,
         hdrOutputInfo](O5MPassBuilder& builder) mutable {
            builder.read(sceneColorInfo, TexRead::Sampled);
            builder.read(normalInfo, TexRead::Sampled);
            builder.read(depthInfo, TexRead::Sampled);
            builder.read(hdrInputInfo, TexRead::Sampled);
            builder.read(cameraInfo, BufRead::Uniform);
            builder.read(pointLightsInfo, BufRead::Storage);
            builder.read(areaLightsInfo, BufRead::Storage);
            builder.read(tileLightCountInfo, BufRead::Storage);
            builder.read(tileLightListInfo, BufRead::Storage);
            builder.read(tileAreaLightCountInfo, BufRead::Storage);
            builder.read(tileAreaLightListInfo, BufRead::Storage);
            builder.write(hdrOutputInfo, TexWrite::ColorStore);
        },
        [pipeline = m_pointLightsPipeline.get(), set0,
         set1 = m_pointLightsInputsSet, hdrOutputInfo, extent](
            O5MRenderContext& context, vk::raii::CommandBuffer& cmd) {
            O5MBeginInfo beginInfo{};
            beginInfo.colorViews = {
                context.getImageView(hdrOutputInfo.handle)
            };
            beginInfo.extent = extent;
            // Every pixel is written, the previous content is not needed.
            beginInfo.colorLoadOp = vk::AttachmentLoadOp::eDontCare;
            O5MPipeline::begin(cmd, beginInfo);
            pipeline->bindPipeline(cmd);
            pipeline->bindDescriptorSets(
                cmd, 0, std::array<vk::DescriptorSet, 2>{ set0, set1.set });
            cmd.draw(3, 1, 0, 0); // fullscreen triangle
            O5MPipeline::end(cmd);
        });
}
