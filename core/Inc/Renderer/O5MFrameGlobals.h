#ifndef O5M_FRAME_GLOBALS_H
#define O5M_FRAME_GLOBALS_H

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDescriptorAllocator.h"
#include "RHI/O5MDevice.h"
#include "RenderGraph/O5MRendergraph.h"
#include "Renderer/O5MLightTypes.h"

using namespace O5MRendergraphNS;

class O5MIblSet;

// Host mirror of the std140 Camera block in shaders/common/camera.glsl.
struct O5MCameraData {
    glm::mat4 view{1.0f};
    glm::mat4 proj{1.0f};
    glm::vec4 camPos{0.0f, 0.0f, 0.0f, 1.0f};
    glm::vec4 params{0.0f};   // x: time (s), y: aspect, z/w: near / far
};
static_assert(sizeof(O5MCameraData) == 160, "O5MCameraData must match common/camera.glsl");

// The lights of one frame. The app edits this at any time (stage 1);
// O5MFrameGlobals::upload() snapshots it into the frame slot.
struct O5MLightSet {
    O5MDirLight sun{};
    std::vector<O5MPointLight> points;
    std::vector<O5MAreaLight> areas;

    // `toSun` points from a surface towards the sun. The UBO stores the
    // direction the light travels (O5MDirLight::direct), i.e. the opposite, so
    // the same vector can drive the procedural sky of the IBL bake.
    void setSun(const glm::vec3& toSun, const glm::vec3& color, float intensity) {
        sun.direct = glm::vec4(-glm::normalize(toSun), 0.0f);
        sun.colorIntensity = glm::vec4(color, intensity);
    }

    // The direction towards the sun, for the IBL bake.
    [[nodiscard]] glm::vec3 toSun(void) const {
        return -glm::normalize(glm::vec3(sun.direct));
    }
};

// set 0 of every lighting / culling pass: the global frame set. Bindings
// mirror shaders/common/camera.glsl and light.glsl:
//   b0 camera UBO, b1 lights UBO, b2 shadow map (sampled depth texture; a
//   neutral 1x1 dummy white texture until the app binds a real one),
//   b3/b4/b5 IBL, b6 point lights SSBO, b7 area lights SSBO.
class O5MFrameGlobals {
public:
    static constexpr uint32_t kMaxPointLights = 256;
    static constexpr uint32_t kMaxAreaLights = 64;
    enum Binding : uint32_t {
        Camera = 0,
        Lights = 1,
        ShadowMap = 2,       // sampled depth map of the sun shadow pass
        Irradiance = 3,
        Prefiltered = 4,
        BrdfLut = 5,
        PointLights = 6,
        AreaLights = 7,
    };

    // One frame's declarations of the four per-slot buffers (stage 3). The
    // copies are what pass declarations capture; they stay valid for the frame.
    struct FrameResources {
        ResourceInfo camera;
        ResourceInfo lights;
        ResourceInfo pointLights;
        ResourceInfo areaLights;
        FrameResources(ResourceInfo camera_, ResourceInfo lights_, ResourceInfo pointLights_,
                       ResourceInfo areaLights_)
            : camera(camera_), lights(lights_), pointLights(pointLights_),
              areaLights(areaLights_) {}
    };

    O5MFrameGlobals(O5MDevice& device, O5MDescriptorAllocator& descriptors, uint32_t framesInFlight);

    // App-facing: edit every frame if you like.
    [[nodiscard]] O5MLightSet& lights(void) { return m_lightSet; }

    // For pipeline specs and O5MLightCullingInit::globalSetLayout.
    [[nodiscard]] vk::DescriptorSetLayout layout(void) const;
    [[nodiscard]] vk::DescriptorSet set(uint32_t slot) const { return m_slots[slot].set.set; }
    [[nodiscard]] uint32_t slotCount(void) const { return static_cast<uint32_t>(m_slots.size()); }

    // Stage 1 -> 3: writes the camera UBO, the lights UBO and both light SSBOs
    // of `slot` (host-visible memcpy; a frame snapshot). Throws std::out_of_range
    // when there are more lights than the SSBOs hold.
    void upload(uint32_t slot, const O5MCameraData& camera);

    // After the IBL bake: writes b3 / b4 / b5 of every slot.
    void bindIBL(const O5MIblSet& ibl);

    // Load time / queue idle only: binds `sampleView` (a sampled depth view,
    // e.g. O5MPersistentTarget::sampleView() of a depth target) to b2 of every
    // slot, using the comparison-free linear clamp sampler. The view must stay
    // valid while any frame using it is in flight. Without a call, b2 holds a
    // 1x1 white dummy (shadow factor 1 everywhere).
    void bindShadowMap(vk::ImageView sampleView);

    // Stage 3: declares + imports the four buffers of `slot` into the graph.
    FrameResources import(O5MRendergraph& graph, uint32_t slot);

private:
    struct HostBuffer {
        std::pair<vk::raii::Buffer, vk::raii::DeviceMemory> buffer{nullptr, nullptr};
        vk::DeviceSize capacity = 0;
    };
    struct Slot {
        HostBuffer camera;
        HostBuffer lights;
        HostBuffer points;
        HostBuffer areas;
        DescriptorSet set;
    };

    HostBuffer makeBuffer(vk::DeviceSize capacity, vk::BufferUsageFlags usage) const;
    static void write(const HostBuffer& target, const void* data, size_t bytes);

    O5MDevice& m_device;
    O5MDescriptorAllocator& m_descriptors;
    DescriptorSetLayoutHandle m_layout;
    O5MLightSet m_lightSet;
    std::vector<Slot> m_slots;
    vk::raii::Sampler m_shadowSampler = nullptr;
    vk::raii::Image m_dummyShadowImage = nullptr;
    vk::raii::DeviceMemory m_dummyShadowMemory = nullptr;
    vk::raii::ImageView m_dummyShadowView = nullptr;
};

#endif // !O5M_FRAME_GLOBALS_H
