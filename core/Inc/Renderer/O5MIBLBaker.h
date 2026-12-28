#ifndef O5M_IBL_BAKER_H
#define O5M_IBL_BAKER_H

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDescriptorAllocator.h"
#include "RenderGraph/O5MRendergraphType.h"

using namespace O5MRendergraphNS;

class O5MDevice;
class O5MDescriptorAllocator;
class O5MShaderLibrary;
class O5MRendergraph;

// The baked environment of split-sum IBL: sky cube (what the background
// shows), irradiance cube (diffuse), prefiltered cube with a mip chain by
// roughness (specular) and the BRDF LUT. Everything outlives frames, so the
// runtime graph imports it; O5MIblSet tracks the layout each image is in.
class O5MIblSet {
public:
    enum class Texture : uint8_t { Sky, Irradiance, Prefiltered, BrdfLut, Count };

    [[nodiscard]] vk::Extent2D extent(Texture which) const;
    [[nodiscard]] vk::Format format(Texture which) const;
    [[nodiscard]] uint32_t prefilteredMips(void) const { return static_cast<uint32_t>(m_prefilteredMipViews.size()); }
    // Whole-image views (every mip of the prefiltered cube).
    [[nodiscard]] vk::ImageView view(Texture which) const;
    // Single-mip view of the prefiltered cube: imageStore cannot pick a mip.
    [[nodiscard]] vk::ImageView prefilteredMipView(uint32_t mip) const;

    // clamp-to-edge linear samplers: one for single-mip inputs, one exposing
    // the whole prefiltered chain (textureLod picks the mip by roughness).
    [[nodiscard]] vk::Sampler linearSampler(void) const { return *m_linearSampler; }
    [[nodiscard]] vk::Sampler prefilteredSampler(void) const { return *m_prefilteredSampler; }

    // Writes the three IBL bindings of one frame set (set 0 b3 / b4 / b5 of
    // O5MFrameGlobals). The images never change after the bake, so once per
    // set is enough.
    void writeFrameSet(O5MDescriptorAllocator& descriptors, DescriptorSet set,
                       uint32_t irradianceBinding, uint32_t prefilteredBinding,
                       uint32_t brdfLutBinding) const;

    // Stage 3: declares + imports one baked image with the layout it is in.
    ResourceInfo import(O5MRendergraph& graph, Texture which);
    // Stage 4, after compile(): reads back the layouts the graph left them in.
    void syncLayouts(const O5MRendergraph& graph);

private:
    friend class O5MIBLBaker;
    struct Image {
        std::string name;
        vk::Extent2D extent{};
        vk::Format format = vk::Format::eUndefined;
        vk::ImageUsageFlags usage;
        vk::raii::Image image = nullptr;
        vk::raii::DeviceMemory memory = nullptr;
        vk::raii::ImageView view = nullptr;
        vk::ImageLayout layout = vk::ImageLayout::eUndefined;
        std::optional<ResourceInfo> frameInfo;
    };

    O5MIblSet(void) = default;

    std::array<Image, static_cast<size_t>(Texture::Count)> m_images;
    std::vector<vk::raii::ImageView> m_prefilteredMipViews;
    vk::raii::Sampler m_linearSampler = nullptr;
    vk::raii::Sampler m_prefilteredSampler = nullptr;
};

// One-shot bake graph (load time, swapchain-free):
//   equirect-sky (compute) -> equirect-to-cube (compute) -> irradiance-convolve
//   (compute) -> prefilter-convolve (compute, one dispatch per mip) -> brdf-lut
//   (fullscreen triangle). Lifted from apps/pbr_verify.cpp.
class O5MIBLBaker {
public:
    // Mirrors the push_constant block of shaders/fullscreen/equirect_sky.glsl.
    struct SkyParams {
        glm::vec4 sunColorIntensity{0.0f};   // rgb color, a: sun disk intensity (0 = off)
        glm::vec4 sunDirection{0.0f};        // xyz: towards the sun
        glm::vec4 zenithColor{0.20f, 0.45f, 0.90f, 1.0f};
        glm::vec4 horizonColor{0.75f, 0.82f, 0.92f, 1.0f};
        glm::vec4 groundColor{0.16f, 0.14f, 0.12f, 1.0f};
    };
    struct Config {
        SkyParams sky;
        // Optional HDRI source: when non-empty, the sky cube is converted from
        // this equirectangular Radiance .hdr file instead of the procedural
        // sky above. The path is absolute.
        std::string equirectHdrPath;
        // Exposure normalisation applied to the HDRI's linear radiance.
        float equirectScale = 1.0f;
        // Clamps radiance after scaling (<= 0 disables the clamp). Keeps the
        // sun disk white while preventing IBL fireflies.
        float equirectMaxRadiance = 0.0f;
        // Rotates the environment around +Y (radians). The equirect -> cube
        // pass adds this to the sampled azimuth: a sun at image azimuth phi
        // appears in world space at phi - skyYaw.
        float skyYaw = 0.0f;
        vk::Extent2D skyCubeExtent{2048, 2048};
        vk::Extent2D irradianceCubeExtent{64, 64};
        vk::Extent2D prefilteredCubeExtent{128, 128};
        uint32_t prefilteredMips = 5;
        vk::Extent2D brdfLutExtent{512, 512};
        uint32_t prefilterSamples = 1024;
        uint32_t brdfLutSamples = 1024;
    };

    // Builds and runs the bake once and blocks until the GPU is idle. The
    // shaders are loaded through `shaders`. `queueFamily` selects the command
    // pool of the one-shot submit. `dumpGraph` prints the compiled bake graph.
    static std::unique_ptr<O5MIblSet> bake(O5MDevice& device,
                                           O5MDescriptorAllocator& descriptors,
                                           O5MShaderLibrary& shaders, uint32_t queueFamily,
                                           const Config& config, bool dumpGraph = false);
};

#endif // !O5M_IBL_BAKER_H
