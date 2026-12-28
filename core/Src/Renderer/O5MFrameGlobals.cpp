#include "Renderer/O5MFrameGlobals.h"

#include <cstring>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "Renderer/O5MIBLBaker.h"

O5MFrameGlobals::O5MFrameGlobals(O5MDevice& device, O5MDescriptorAllocator& descriptors,
                                 const uint32_t framesInFlight)
    : m_device(device), m_descriptors(descriptors) {
    if (framesInFlight == 0)
        throw std::invalid_argument("O5MFrameGlobals: at least one frame slot is required");

    // Every lighting and culling pass binds this set, so the buffers are
    // visible to fragment AND compute; the camera also to the vertex stage.
    const vk::ShaderStageFlags kGlobalStages =
        vk::ShaderStageFlagBits::eFragment | vk::ShaderStageFlagBits::eCompute;
    const vk::ShaderStageFlags kFragment = vk::ShaderStageFlagBits::eFragment;
    m_layout = m_descriptors.createLayout(DescriptorSetLayoutDesc{
        {Camera, vk::DescriptorType::eUniformBuffer,
         kGlobalStages | vk::ShaderStageFlagBits::eVertex},
        {Lights, vk::DescriptorType::eUniformBuffer, kGlobalStages},
        {ShadowMap, vk::DescriptorType::eCombinedImageSampler, kFragment},
        {Irradiance, vk::DescriptorType::eCombinedImageSampler, kFragment},
        {Prefiltered, vk::DescriptorType::eCombinedImageSampler, kFragment},
        {BrdfLut, vk::DescriptorType::eCombinedImageSampler, kFragment},
        {PointLights, vk::DescriptorType::eStorageBuffer, kGlobalStages},
        {AreaLights, vk::DescriptorType::eStorageBuffer, kGlobalStages},
    });

    const std::vector<DescriptorSet> sets = m_descriptors.allocate(m_layout, framesInFlight);

    // b2 default: a sampled 1x1 white image (shadow factor 1) until the app
    // binds a real shadow map with bindShadowMap().
    {
        vk::SamplerCreateInfo samplerInfo;
        samplerInfo.setMagFilter(vk::Filter::eLinear)
            .setMinFilter(vk::Filter::eLinear)
            .setMipmapMode(vk::SamplerMipmapMode::eNearest)
            .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
            .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
            .setAddressModeW(vk::SamplerAddressMode::eClampToEdge);
        m_shadowSampler = vk::raii::Sampler(m_device.getDevice(), samplerInfo);

        auto [staging, stagingMemory] = m_device.createBuffer(
            1, vk::BufferUsageFlagBits::eTransferSrc,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
        const uint8_t white = 255;
        void* mapped = stagingMemory.mapMemory(0, 1);
        std::memcpy(mapped, &white, 1);
        stagingMemory.unmapMemory();
        const vk::Format dummyFormat = vk::Format::eR8Unorm;
        std::tie(m_dummyShadowImage, m_dummyShadowMemory) = m_device.createImage2D(
            dummyFormat, vk::Extent2D{1, 1}, 1, vk::ImageTiling::eOptimal,
            vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
            vk::MemoryPropertyFlagBits::eDeviceLocal);
        m_device.copyBufferToImage(staging, m_dummyShadowImage, dummyFormat, vk::Extent2D{1, 1});
        m_dummyShadowView = m_device.createImageView2D(*m_dummyShadowImage, dummyFormat);
    }

    m_slots.reserve(framesInFlight);
    for (uint32_t i = 0; i < framesInFlight; ++i) {
        Slot slot;
        slot.camera = makeBuffer(sizeof(O5MCameraData), vk::BufferUsageFlagBits::eUniformBuffer);
        slot.lights = makeBuffer(sizeof(O5MLightsHeader), vk::BufferUsageFlagBits::eUniformBuffer);
        slot.points = makeBuffer(vk::DeviceSize(kMaxPointLights) * sizeof(O5MPointLight),
                                 vk::BufferUsageFlagBits::eStorageBuffer);
        slot.areas = makeBuffer(vk::DeviceSize(kMaxAreaLights) * sizeof(O5MAreaLight),
                                vk::BufferUsageFlagBits::eStorageBuffer);
        slot.set = sets[i];

        // b3 / b4 / b5 need the baked IBL and are written by bindIBL().
        m_descriptors.writeBuffer(slot.set, Camera, vk::DescriptorType::eUniformBuffer,
                                  {*slot.camera.buffer.first, 0, sizeof(O5MCameraData)});
        m_descriptors.writeBuffer(slot.set, Lights, vk::DescriptorType::eUniformBuffer,
                                  {*slot.lights.buffer.first, 0, sizeof(O5MLightsHeader)});
        m_descriptors.writeBuffer(slot.set, PointLights, vk::DescriptorType::eStorageBuffer,
                                  {*slot.points.buffer.first, 0, slot.points.capacity});
        m_descriptors.writeBuffer(slot.set, AreaLights, vk::DescriptorType::eStorageBuffer,
                                  {*slot.areas.buffer.first, 0, slot.areas.capacity});
        m_descriptors.writeImage(slot.set, ShadowMap, vk::DescriptorType::eCombinedImageSampler,
                                 *m_dummyShadowView, *m_shadowSampler);
        m_slots.push_back(std::move(slot));
    }
}

vk::DescriptorSetLayout O5MFrameGlobals::layout(void) const {
    return m_descriptors.getLayout(m_layout);
}

O5MFrameGlobals::HostBuffer O5MFrameGlobals::makeBuffer(const vk::DeviceSize capacity,
                                                        const vk::BufferUsageFlags usage) const {
    HostBuffer host;
    host.buffer = m_device.createBuffer(
        capacity, usage,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    host.capacity = capacity;
    return host;
}

void O5MFrameGlobals::write(const HostBuffer& target, const void* data, const size_t bytes) {
    if (bytes == 0)
        return;
    void* mapped = target.buffer.second.mapMemory(0, vk::WholeSize);
    std::memcpy(mapped, data, bytes);
    target.buffer.second.unmapMemory();
}

void O5MFrameGlobals::upload(const uint32_t slot, const O5MCameraData& camera) {
    Slot& target = m_slots.at(slot);
    if (m_lightSet.points.size() > kMaxPointLights)
        throw std::out_of_range("O5MFrameGlobals: " + std::to_string(m_lightSet.points.size()) +
                                " point lights, the SSBO holds " + std::to_string(kMaxPointLights));
    if (m_lightSet.areas.size() > kMaxAreaLights)
        throw std::out_of_range("O5MFrameGlobals: " + std::to_string(m_lightSet.areas.size()) +
                                " area lights, the SSBO holds " + std::to_string(kMaxAreaLights));

    write(target.camera, &camera, sizeof(camera));

    const O5MLightsHeader header{
        m_lightSet.sun,
        static_cast<int32_t>(m_lightSet.points.size()),
        static_cast<int32_t>(m_lightSet.areas.size()),
        {0, 0},
    };
    write(target.lights, &header, sizeof(header));
    write(target.points, m_lightSet.points.data(),
          m_lightSet.points.size() * sizeof(O5MPointLight));
    write(target.areas, m_lightSet.areas.data(), m_lightSet.areas.size() * sizeof(O5MAreaLight));
}

void O5MFrameGlobals::bindIBL(const O5MIblSet& ibl) {
    for (const Slot& slot : m_slots)
        ibl.writeFrameSet(m_descriptors, slot.set, Irradiance, Prefiltered, BrdfLut);
}

void O5MFrameGlobals::bindShadowMap(const vk::ImageView sampleView) {
    if (sampleView == nullptr)
        throw std::invalid_argument("O5MFrameGlobals::bindShadowMap: null view");
    for (const Slot& slot : m_slots)
        m_descriptors.writeImage(slot.set, ShadowMap,
                                 vk::DescriptorType::eCombinedImageSampler, sampleView,
                                 *m_shadowSampler);
}

O5MFrameGlobals::FrameResources O5MFrameGlobals::import(O5MRendergraph& graph,
                                                        const uint32_t slot) {
    Slot& source = m_slots.at(slot);

    const auto importBuffer = [&graph](std::string name, const HostBuffer& buffer,
                                       const vk::BufferUsageFlags usage) {
        ResourceInfo info(name, buffer.capacity, ResourceSource::Imported);
        graph.importBuffer(name, *buffer.buffer.first, buffer.capacity, usage);
        return info;
    };
    // Names are stable across frames: the graph interns them process-wide.
    return FrameResources(
        importBuffer("camera", source.camera, vk::BufferUsageFlagBits::eUniformBuffer),
        importBuffer("lights", source.lights, vk::BufferUsageFlagBits::eUniformBuffer),
        importBuffer("pointLights", source.points, vk::BufferUsageFlagBits::eStorageBuffer),
        importBuffer("areaLights", source.areas, vk::BufferUsageFlagBits::eStorageBuffer));
}
