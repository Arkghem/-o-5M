#define VULKAN_HPP_NO_STRUCT_CONSTRUCTORS

#include "Renderer/O5MMaterialTable.h"

#include <cstring>
#include <stdexcept>
#include <string>

O5MMaterialTable::O5MMaterialTable(
    O5MDevice& device,
    O5MDescriptorAllocator& descAllocator,
    uint32_t frameInFlight
): m_device(device), m_descAllocator(descAllocator), frameInFlight(frameInFlight) {
    m_paramsLayout = m_descAllocator.createLayout(
        DescriptorSetLayoutDesc {
        { {0, vk::DescriptorType::eUniformBuffer, vk::ShaderStageFlagBits::eFragment}, }
    });

    m_textureLayout = m_descAllocator.createLayout(
        DescriptorSetLayoutDesc {
            {
                {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
                {1, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
                {2, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
                {3, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
                {4, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment}
            }
        }
    );

    const vk::DeviceSize paramBytes = 
        static_cast<vk::DeviceSize>(kCapacity) * 
        sizeof(O5MMaterialResource::MaterialParamsGLSL);

    m_paramBuffers.reserve(frameInFlight);
    for (uint32_t i = 0; i< frameInFlight; ++i) {
        m_paramBuffers.push_back(m_device.createBuffer(
            paramBytes,
            vk::BufferUsageFlagBits::eUniformBuffer,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent
        )); 
    }

    m_paramSets = m_descAllocator.allocate(m_paramsLayout, frameInFlight);
    for (uint32_t i = 0; i < frameInFlight; ++i) {
        m_descAllocator.writeBuffer(
            m_paramSets[i],
            0,
            vk::DescriptorType::eUniformBuffer,
            { m_paramBuffers[i].first }
        );
    }

    m_textureSets = m_descAllocator.allocate(m_textureLayout, kCapacity);

     vk::SamplerCreateInfo samplerInfo{
         .magFilter = vk::Filter::eLinear,
         .minFilter = vk::Filter::eLinear,
         .mipmapMode = vk::SamplerMipmapMode::eLinear,
         .addressModeU = vk::SamplerAddressMode::eRepeat,
         .addressModeV = vk::SamplerAddressMode::eRepeat,
         .addressModeW = vk::SamplerAddressMode::eRepeat,
         .maxLod = vk::LodClampNone,
     };

     m_sampler = std::move(vk::raii::Sampler(m_device.getDevice(), samplerInfo));

     m_whiteDummy = makeDummy(m_device, {255, 255, 255, 255});
     m_normalDummy = makeDummy(m_device, {128, 128, 255, 255});
}

void O5MMaterialTable::add(O5MMaterialResource *resource) {
    // assert() would be compiled out in Release and the overflow below is UB.
    if (resource == nullptr) {
        throw std::invalid_argument("O5MMaterialTable::add: null material");
    }
    if (contains(resource)) {
        throw std::invalid_argument("O5MMaterialTable::add: material '" + resource->getName() +
                                    "' is already in the table");
    }
    if (m_materials.size() >= kCapacity) {
        throw std::out_of_range("O5MMaterialTable: more than " + std::to_string(kCapacity) +
                                " materials (kMaterialTableCapacity in common/material.glsl)");
    }

    const uint32_t index = static_cast<uint32_t>(m_materials.size());

    m_materials.push_back(resource);
    m_idToIndex[resource->getResourceId()] = index;

    auto& textures = resource->getTextures();
    auto baseColorView = textures.baseColor ? textures.baseColor->getImageView() : nullptr;
    auto metallicRoughnessView = textures.metallicRoughness ? textures.metallicRoughness->getImageView() : nullptr;
    auto normalView = textures.normal ? textures.normal->getImageView() : nullptr;
    auto occlusionView = textures.occlusion ? textures.occlusion->getImageView() : nullptr;
    auto emissiveView = textures.emissive ? textures.emissive->getImageView() : nullptr;

    auto writeTex = [&](uint32_t binding, vk::ImageView& view, const O5MMaterialTableDummy& dummy) {
        // A missing texture binds its 1x1 neutral dummy (P4 decision 2), never
        // a null view: core validation rejects those without nullDescriptor.
        m_descAllocator.writeImage(
            m_textureSets[index],
            binding,
            vk::DescriptorType::eCombinedImageSampler,
            view != nullptr ? view : *dummy.m_view,
            m_sampler
        );
    };

    writeTex(0, baseColorView, *m_whiteDummy);
    writeTex(1, metallicRoughnessView, *m_whiteDummy);   // factors multiply the texel: white is neutral
    writeTex(2, normalView, *m_normalDummy);             // (0.5, 0.5, 1) = +Z in tangent space
    writeTex(3, occlusionView, *m_whiteDummy);
    writeTex(4, emissiveView, *m_whiteDummy);
}

std::unique_ptr<O5MMaterialTable::O5MMaterialTableDummy> O5MMaterialTable::makeDummy(
    O5MDevice& device, const std::array<uint8_t, 4>& rgba) {
    // Upload path is the same one O5MTextureResource uses: staging copy, then
    // a one-time copyBufferToImage (which leaves the image ShaderReadOnly).
    const vk::Format format = vk::Format::eR8G8B8A8Unorm;
    auto dummy = std::make_unique<O5MMaterialTableDummy>();

    auto [staging, stagingMemory] = device.createBuffer(
        rgba.size(),
        vk::BufferUsageFlagBits::eTransferSrc,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent
    );
    void* mapped = stagingMemory.mapMemory(0, vk::WholeSize);
    std::memcpy(mapped, rgba.data(), rgba.size());
    stagingMemory.unmapMemory();

    auto [image, memory] = device.createImage2D(
        format,
        vk::Extent2D{1u, 1u},
        1,
        vk::ImageTiling::eOptimal,
        vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
        vk::MemoryPropertyFlagBits::eDeviceLocal
    );
    device.copyBufferToImage(staging, image, format, vk::Extent2D{1u, 1u});

    dummy->m_view = device.createImageView2D(*image, format);
    dummy->m_image = std::move(image);
    dummy->m_memory = std::move(memory);
    return dummy;
}

bool O5MMaterialTable::contains(const O5MMaterialResource *handle) const {
    return handle != nullptr && m_idToIndex.contains(handle->getResourceId());
}

uint32_t O5MMaterialTable::indexOf(const O5MMaterialResource *handle) const {
    if (!contains(handle)) {
        throw std::out_of_range("Material not found in table");
    }
    return m_idToIndex.find(handle->getResourceId())->second;
}

void O5MMaterialTable::upload(uint32_t frameSlot) {
    // Re-read every frame: the app may call setMaterialParams() at any time.
    for (size_t i = 0; i < m_materials.size(); ++i) {
        m_params[i] = m_materials[i]->getMaterialParams();
    }
    void* data = m_paramBuffers[frameSlot].second.mapMemory(0, vk::WholeSize);
    memcpy(data, m_params.data(), sizeof(O5MMaterialResource::MaterialParamsGLSL) * kCapacity);
    m_paramBuffers[frameSlot].second.unmapMemory();
}

vk::DescriptorSet O5MMaterialTable::paramSet(uint32_t frameSlot) const {
    return m_paramSets[frameSlot].set;
}

DescriptorSet O5MMaterialTable::textureSet(uint32_t index) const {
    return m_textureSets[index];
}


DescriptorSetLayoutHandle O5MMaterialTable::paramsLayout(void) const {
    return m_paramsLayout;
}

DescriptorSetLayoutHandle O5MMaterialTable::textureLayout(void) const {
    return m_textureLayout;
}
