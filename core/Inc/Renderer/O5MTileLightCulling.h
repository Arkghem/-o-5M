#ifndef O5M_TILE_LIGHT_CULLING_H
#define O5M_TILE_LIGHT_CULLING_H

#include <memory>
#include <string>
#include <string_view>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "Renderer/O5MLightCulling.h"
#include "RHI/O5MPipeline.h"

// Tile-based punctual/area-light culling: a depth-bounds pass, a tile-culling
// pass and the fullscreen shading pass. Grid constants match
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

    struct Texture {
        vk::raii::Image image = nullptr;
        vk::raii::DeviceMemory memory = nullptr;
        vk::raii::ImageView view = nullptr;
    };

    StorageBuffer createStorageBuffer(vk::DeviceSize size);
    Texture loadLtcLut(const std::string& path);
    void createPipelines(vk::DescriptorSetLayout globalSetLayout,
                         vk::Format hdrFormat);

    O5MDevice& m_device;
    O5MDescriptorAllocator& m_descriptors;
    std::string m_shaderRoot;
    std::string m_assetRoot;

    DescriptorSetLayoutHandle m_pointLightsInputsLayout{};
    DescriptorSetLayoutHandle m_tileDepthLayout{};
    DescriptorSetLayoutHandle m_tileCullLayout{};

    DescriptorSet m_pointLightsInputsSet{};
    DescriptorSet m_tileDepthSet{};
    DescriptorSet m_tileCullSet{};

    vk::raii::Sampler m_sampler = nullptr;
    Texture m_ltcLut1;
    Texture m_ltcLut2;
    std::unique_ptr<O5MPipeline> m_pointLightsPipeline;
    std::unique_ptr<O5MPipeline> m_tileDepthPipeline;
    std::unique_ptr<O5MPipeline> m_tileCullPipeline;

    vk::Extent2D m_extent{};
    vk::Extent2D m_tileCount{};
    uint32_t m_tileTotal = 0;
    StorageBuffer m_tileDepthBounds;
    StorageBuffer m_tileLightCount;
    StorageBuffer m_tileLightList;
    StorageBuffer m_tileAreaLightCount;
    StorageBuffer m_tileAreaLightList;
};

#endif // O5M_TILE_LIGHT_CULLING_H
