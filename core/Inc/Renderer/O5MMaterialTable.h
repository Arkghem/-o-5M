#ifndef O5M_MATERIAL_TABLE_H
#define O5M_MATERIAL_TABLE_H

#include <array>
#include <memory>
#include <vector>
#include <unordered_map>

#include "Resources/O5MMaterialResource.h"
#include "RHI/O5MDescriptorAllocator.h"
#include "RHI/O5MDevice.h"

class O5MMaterialTable {
public:
    // 128 slots (8 KB UBO): room for the showcase scene's many imported and
    // runtime materials. Must match kMaterialTableCapacity in
    // shaders/common/material.glsl.
    static constexpr uint32_t kCapacity = 128u;
    [[nodiscard]] size_t size(void) const { return m_materials.size(); }

    O5MMaterialTable(
        O5MDevice&,
        O5MDescriptorAllocator&,
        uint32_t frameInFlight
    );

    // Registers a material at the next free index and writes its texture set.
    // Throws std::out_of_range when the table is full (kCapacity, matching
    // kMaterialTableCapacity in common/material.glsl) and std::invalid_argument
    // on a null or already registered material.
    void add(O5MMaterialResource* resource);//not handle because this table is not part of user
    [[nodiscard]] bool contains(const O5MMaterialResource* resource) const;
    uint32_t indexOf(const O5MMaterialResource* handle) const;   // throws std::out_of_range when absent

    // Copies every registered material's CURRENT parameters into the frame
    // slot's UBO. Call once per frame before submitting on that slot: the GPU
    // may still be reading slot N while the CPU fills slot N+1. A
    // setMaterialParams() done by the app shows up on the next frame.
    void upload(uint32_t frameSlot);
                                     
    vk::DescriptorSet paramSet(uint32_t frameSlot) const;
    DescriptorSet textureSet(uint32_t index) const;

    DescriptorSetLayoutHandle paramsLayout(void) const;
    DescriptorSetLayoutHandle textureLayout(void) const;
private: 
    struct O5MMaterialTableDummy {                                   // 1x1 stand-in for a missing texture
        vk::raii::Image  m_image  = nullptr;
        vk::raii::DeviceMemory m_memory = nullptr;
        vk::raii::ImageView m_view = nullptr;
    };
    static std::unique_ptr<O5MMaterialTableDummy> makeDummy(O5MDevice&, const std::array<uint8_t, 4>& rgba);

    std::array<O5MMaterialResource::MaterialParamsGLSL, kCapacity>      m_params;   // staging copy filled by upload()
    std::vector<const O5MMaterialResource*>                             m_materials;
    std::unordered_map<uint64_t, uint32_t>                              m_idToIndex;
    std::vector<std::pair<vk::raii::Buffer, vk::raii::DeviceMemory>>    m_paramBuffers;
    std::vector<DescriptorSet>                                          m_paramSets;
    std::vector<DescriptorSet>                                          m_textureSets;

    vk::raii::Sampler m_sampler = nullptr;
    // P4 decision 2: a missing texture binds a 1x1 dummy instead of a null
    // descriptor (core validation rejects null image views unless the
    // nullDescriptor feature is on). White is the neutral value for the
    // factor-multiplied slots (baseColor, metallicRoughness, occlusion,
    // emissive); (0.5, 0.5, 1) decodes to the +Z tangent-space normal.
    std::unique_ptr<O5MMaterialTableDummy> m_whiteDummy;
    std::unique_ptr<O5MMaterialTableDummy> m_normalDummy;

    O5MDevice& m_device;
    O5MDescriptorAllocator& m_descAllocator;

    DescriptorSetLayoutHandle m_paramsLayout;
    DescriptorSetLayoutHandle m_textureLayout;

    const uint32_t frameInFlight;
};

#endif  // !O5M_MATERIAL_TABLE_H
