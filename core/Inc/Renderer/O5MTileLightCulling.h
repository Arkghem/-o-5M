#ifndef O5M_TILE_LIGHT_CULLING_H
#define O5M_TILE_LIGHT_CULLING_H

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "Renderer/O5MLightCulling.h"
#include "RHI/O5MPipeline.h"

class O5MTileLightCulling final : public O5MLightCullingAlgorithm {
public:
    explicit O5MTileLightCulling(O5MLightCullingInit init);

    std::string_view name() const noexcept override { return "tile"; }

    void updateInputs(const O5MLightCullingInputViews& inputs) override;

    // tile-depth + tile-cull: builds the four list buffers.
    void addCullingPasses(O5MRendergraph& graph,
                          const O5MLightCullingFrame& frame) override;
    // lighting-points: hdrColor + the culled lights -> hdrFinal. Needs the
    // sceneColor / normal / hdrInput views of updateInputs().
    void addLightingPass(O5MRendergraph& graph,
                         const O5MLightCullingFrame& frame) override;

    // Bindings 4..7, the same numbers as in lighting-points' set 1, so a
    // forward shader can declare the four blocks once for both passes.
    [[nodiscard]] std::vector<BindingDesc> lightListBindings() const override;
    void writeLightListSet(DescriptorSet set) override;
    void declareLightListReads(O5MPassBuilder& builder) const override;
    [[nodiscard]] std::vector<BindingDesc> areaLutBindings() const override;
    void writeAreaLutSet(DescriptorSet set) override;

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

    // The four list buffers + the depth bounds, as this frame's imports.
    struct TileResources {
        ResourceInfo depthBounds;
        ResourceInfo lightCount;
        ResourceInfo lightList;
        ResourceInfo areaLightCount;
        ResourceInfo areaLightList;
    };

    StorageBuffer createStorageBuffer(vk::DeviceSize size);
    Texture loadLtcLut(const std::string& path);
    void createPipelines(vk::DescriptorSetLayout globalSetLayout,
                         vk::Format hdrFormat);
    // The five buffers as ResourceInfos. Names are stable (interned process
    // wide), so every caller resolves to the same handles: whichever runs
    // second finds the physical resources already in the graph.
    [[nodiscard]] TileResources tileResources(void) const;
    TileResources importTileResources(O5MRendergraph& graph) const;

    O5MDevice& m_device;
    O5MDescriptorAllocator& m_descriptors;
    std::string m_shaderRoot;
    std::string m_assetRoot;
    std::string m_lightingFrag;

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

    // Set by updateInputs(): whether the three G-buffer / HDR views were
    // given, i.e. whether lighting-points can be declared.
    bool m_hasLightingInputs = false;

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
