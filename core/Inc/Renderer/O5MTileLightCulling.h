#ifndef O5M_TILE_LIGHT_CULLING_H
#define O5M_TILE_LIGHT_CULLING_H

#include <memory>
#include <string>
#include <string_view>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "Renderer/O5MLightCulling.h"
#include "RHI/O5MPipeline.h"

// Tile-based punctual-light culling: a depth-bounds pass, a tile-culling pass
// and the fullscreen point-light shading pass. Grid constants match
// shaders/culling/tile_common.glsl.
class O5MTileLightCulling final : public O5MLightCullingAlgorithm {
public:
    explicit O5MTileLightCulling(O5MLightCullingInit init);

    std::string_view name() const noexcept override { return "tile"; }

    void updateInputs(const O5MLightCullingInputViews& inputs) override;

    void addPasses(O5MRendergraph& graph,
                   const O5MLightCullingFrame& frame) override;

private:
    struct StorageBuffer {
        vk::raii::Buffer buffer = nullptr;
        vk::raii::DeviceMemory memory = nullptr;
    };

    StorageBuffer createStorageBuffer(vk::DeviceSize size);
    void createPipelines(vk::DescriptorSetLayout globalSetLayout,
                         vk::Format hdrFormat);

    O5MDevice& m_device;
    O5MDescriptorAllocator& m_descriptors;
    std::string m_shaderRoot;

    DescriptorSetLayoutHandle m_pointLightsInputsLayout{};
    DescriptorSetLayoutHandle m_tileDepthLayout{};
    DescriptorSetLayoutHandle m_tileCullLayout{};

    DescriptorSet m_pointLightsInputsSet{};
    DescriptorSet m_tileDepthSet{};
    DescriptorSet m_tileCullSet{};

    vk::raii::Sampler m_sampler = nullptr;
    std::unique_ptr<O5MPipeline> m_pointLightsPipeline;
    std::unique_ptr<O5MPipeline> m_tileDepthPipeline;
    std::unique_ptr<O5MPipeline> m_tileCullPipeline;

    vk::Extent2D m_extent{};
    vk::Extent2D m_tileCount{};
    uint32_t m_tileTotal = 0;
    StorageBuffer m_tileDepthBounds;
    StorageBuffer m_tileLightCount;
    StorageBuffer m_tileLightList;
};

#endif // O5M_TILE_LIGHT_CULLING_H
