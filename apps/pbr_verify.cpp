#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>


#include <glm/glm.hpp>

#include "Events/O5MKeyboardEvent.h"
#include "Events/O5MMouseEvent.h"
#include "Platform/O5MWindow.h"
#include "RHI/O5MDescriptorAllocator.h"
#include "RHI/O5MDevice.h"
#include "RHI/O5MPipeline.h"
#include "RHI/O5MSwapchain.h"
#include "RenderGraph/O5MRendergraph.h"
#include "Renderer/O5MCullingSystem.h"
#include "Renderer/O5MDrawItem.h"
#include "Resources/O5MMaterialResource.h"
#include "Resources/O5MMeshResource.h"
#include "Resources/O5MModelAsset.h"
#include "Resources/O5MResourceManager.h"
#include "Resources/O5MShaderResource.h"
#include "Scene/O5MCameraComponent.h"
#include "Scene/O5MMeshComponent.h"
#include "Scene/O5MTransformComponent.h"
#include "Scene/O5MWorld.h"


#ifndef O5M_SHADER_DIR
#define O5M_SHADER_DIR "shaders"
#endif

#ifndef O5M_ASSET_DIR
#define O5M_ASSET_DIR "assets"
#endif

struct CameraUBO {
    glm::mat4 view;
    glm::mat4 proj;
    glm::vec4 camPos;
    glm::vec4 params;
};

// Mirrors common/light.glsl (std140): sun at 0, pointCount at 32.
struct DirLightGpu {
    glm::vec4 direct;          // xyz: direction the light travels, w: unused
    glm::vec4 colorIntensity;  // rgb: color, a: intensity
};

// Mirrors PointLight in common/light.glsl (std430): three vec4, 48 bytes.
struct PointLightGpu {
    glm::vec4 positionRadius;  // xyz: position, w: sphere-light radius (0 = point light)
    glm::vec4 colorIntensity;  // rgb: color, a: intensity
    glm::vec4 cullParams;      // x: influence range (culling + attenuation), yzw: unused
};

struct LightsUBO {
    DirLightGpu sun;
    int32_t pointCount;
    int32_t padding[3];        // std140 rounds the block up to 16 bytes
};
static_assert(sizeof(LightsUBO) == 48, "LightsUBO must match the std140 layout of common/light.glsl");
static_assert(sizeof(PointLightGpu) == 48, "PointLightGpu must match the std430 layout of common/light.glsl");

// Light culling grid. Keep in sync with shaders/culling/tile_common.glsl.
constexpr uint32_t kTileSize = 16;
constexpr uint32_t kMaxLightsPerTile = 32;
// Capacity of the punctual light storage buffers.
constexpr uint32_t kMaxPointLights = 256;

struct Attachment {
    vk::raii::Image image = nullptr;
    vk::raii::DeviceMemory memory = nullptr;
    vk::raii::ImageView view = nullptr;
    vk::Format format = vk::Format::eUndefined;
};


bool tryReadFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

bool fileExists(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return static_cast<bool>(in);
}

std::string readTextFile(const std::string& path) {
    std::string out;
    if (!tryReadFile(path, out)) {
        throw std::runtime_error("cannot open shader file: " + path);
    }
    return out;
}

Attachment createAttachment(O5MDevice& device, vk::Format format, vk::Extent2D extent,
                            vk::ImageUsageFlags usage) {
    auto [image, memory] = device.createImage2D(
        format, extent, 1, vk::ImageTiling::eOptimal, usage,
        vk::MemoryPropertyFlagBits::eDeviceLocal);
    vk::raii::ImageView view = device.createImageView2D(*image, format);
    return Attachment{std::move(image), std::move(memory), std::move(view), format};
}

// IBL baking outputs are cube maps with an optional mip chain (prefiltered).
Attachment createCubeAttachment(O5MDevice& device, vk::Format format, uint32_t extent,
                                uint32_t mipLevels, vk::ImageUsageFlags usage) {
    auto [image, memory] = device.createImageCube(
        format, extent, mipLevels, vk::ImageTiling::eOptimal, usage,
        vk::MemoryPropertyFlagBits::eDeviceLocal);
    vk::raii::ImageView view = device.createImageViewCube(*image, format, mipLevels);
    return Attachment{std::move(image), std::move(memory), std::move(view), format};
}

vk::Format pickDepthFormat(const vk::raii::PhysicalDevice& physicalDevice) {
    const vk::FormatFeatureFlags required =
        vk::FormatFeatureFlagBits::eDepthStencilAttachment |
        vk::FormatFeatureFlagBits::eSampledImage;
    const std::array<vk::Format, 2> candidates = {
        vk::Format::eD32SfloatS8Uint,
        vk::Format::eD24UnormS8Uint,
    };
    for (vk::Format format : candidates) {
        const vk::FormatProperties properties = physicalDevice.getFormatProperties(format);
        if ((properties.optimalTilingFeatures & required) == required) {
            return format;
        }
    }
    throw std::runtime_error("no sampled depth-stencil format available");
}

vk::StencilOpState makeStencilState(vk::CompareOp compareOp, vk::StencilOp passOp,
                                    uint32_t writeMask, uint32_t reference) {
    vk::StencilOpState state{};
    state.failOp = vk::StencilOp::eKeep;
    state.passOp = passOp;
    state.depthFailOp = vk::StencilOp::eKeep;
    state.compareOp = compareOp;
    state.compareMask = 0xFF;
    state.writeMask = writeMask;
    state.reference = reference;
    return state;
}

std::vector<uint8_t> readBinaryFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open file: " + path);
    }
    in.seekg(0, std::ios::end);
    const std::streamsize size = in.tellg();
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> data(static_cast<size_t>(size));
    if (!in.read(reinterpret_cast<char*>(data.data()), size)) {
        throw std::runtime_error("cannot read file: " + path);
    }
    return data;
}

std::string dirName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    std::string name = slash == std::string::npos
        ? path
        : path.substr(slash + 1);
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) {
        name.resize(dot);
    }
    return name.empty() ? std::string("model") : name;
}

std::string expandIncludes(const std::string& source,
                           const std::string& sourceDir,
                           const std::vector<std::string>& includeDirs,
                           std::vector<std::string>& includeStack,
                           uint32_t depth) {
    constexpr uint32_t kMaxIncludeDepth = 16;
    if (depth > kMaxIncludeDepth) {
        throw std::runtime_error("shader #include nested too deeply");
    }

    std::string out;
    size_t pos = 0;
    uint32_t lineNo = 0;

    while (pos < source.size()) {
        size_t eol = source.find('\n', pos);
        if (eol == std::string::npos) {
            eol = source.size();
        }
        const std::string line = source.substr(pos, eol - pos);
        pos = eol + 1;
        ++lineNo;

        bool isInclude = false;
        bool angled = false;
        std::string name;
        size_t p = line.find_first_not_of(" \t");
        if (p != std::string::npos && line[p] == '#') {
            p = line.find_first_not_of(" \t", p + 1);
            if (p != std::string::npos && line.compare(p, 7, "include") == 0) {
                p = line.find_first_not_of(" \t", p + 7);
                if (p != std::string::npos && (line[p] == '"' || line[p] == '<')) {
                    angled = (line[p] == '<');
                    const size_t close = line.find(angled ? '>' : '"', p + 1);
                    if (close == std::string::npos) {
                        throw std::runtime_error("malformed #include: " + line);
                    }
                    name = line.substr(p + 1, close - p - 1);
                    isInclude = true;
                }
            }
        }

        if (!isInclude) {
            out += line;
            out += '\n';
            continue;
        }

        std::string resolved;
        bool found = false;
        if (!angled) {
            const std::string candidate = sourceDir + "/" + name;
            if (fileExists(candidate)) {
                resolved = candidate;
                found = true;
            }
        }
        if (!found) {
            for (const std::string& dir : includeDirs) {
                const std::string candidate = dir + "/" + name;
                if (fileExists(candidate)) {
                    resolved = candidate;
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            throw std::runtime_error("shader #include not found: \"" + name +
                                     "\" (from " + sourceDir + ", line " +
                                     std::to_string(lineNo) + ")");
        }

        if (std::find(includeStack.begin(), includeStack.end(), resolved) !=
            includeStack.end()) {
            throw std::runtime_error("circular shader #include: " + resolved);
        }

        includeStack.push_back(resolved);
        out += "#line 1\n";
        out += expandIncludes(readTextFile(resolved), dirName(resolved),
                              includeDirs, includeStack, depth + 1);
        includeStack.pop_back();
        out += "#line " + std::to_string(lineNo + 1) + "\n";
    }

    return out;
}

// Reads a GLSL file and resolves its #include lines: relative to the file
// first, then the shader root. Shaders without includes work too.
std::string readShaderSource(const std::string& path) {
    std::vector<std::string> includeStack;
    return expandIncludes(readTextFile(path), dirName(path), { O5M_SHADER_DIR },
                          includeStack, 0);
}

// Placeholder punctual lights: a 4x4 grid of coloured lights above the origin.
// The Scene layer has no light component yet, so this array is the "light
// collection stage" for now.
std::vector<PointLightGpu> makeTestPointLights() {
    const glm::vec3 palette[4] = {
        glm::vec3(1.0f, 0.35f, 0.2f),
        glm::vec3(0.2f, 1.0f, 0.45f),
        glm::vec3(0.25f, 0.5f, 1.0f),
        glm::vec3(1.0f, 0.85f, 0.3f),
    };
    std::vector<PointLightGpu> lights;
    for (uint32_t z = 0; z < 4; ++z) {
        for (uint32_t x = 0; x < 4; ++x) {
            PointLightGpu light{};
            light.positionRadius = glm::vec4(
                (float)x * 3.0f - 4.5f, 1.5f, (float)z * 3.0f - 4.5f, 0.0f);
            light.colorIntensity = glm::vec4(palette[(x + z) % 4], 12.0f);
            light.cullParams = glm::vec4(6.0f, 0.0f, 0.0f, 0.0f);
            lights.push_back(light);
        }
    }
    return lights;
}

void uploadLights(std::pair<vk::raii::Buffer, vk::raii::DeviceMemory>& buffer,
                  const std::vector<PointLightGpu>& lights) {
    void* mapped = buffer.second.mapMemory(0, vk::WholeSize);
    std::memcpy(mapped, lights.data(), lights.size() * sizeof(PointLightGpu));
    buffer.second.unmapMemory();
}

uint32_t findGraphicsQueueFamily(const vk::raii::PhysicalDevice& physicalDevice) {
    const auto properties = physicalDevice.getQueueFamilyProperties();
    for (uint32_t i = 0; i < properties.size(); ++i) {
        if (properties[i].queueFlags & vk::QueueFlagBits::eGraphics) {
            return i;
        }
    }
    throw std::runtime_error("no graphics queue family found");
}


int main(int argc, char** argv) {
    O5MWindow window("pbr verify", 1280, 720);
    vk::raii::Context context;
    vk::ApplicationInfo appInfo("pbr", 1, "O5M", 1, VK_API_VERSION_1_2);

    std::vector<const char*> validationLayers;
    for (const auto& layer : context.enumerateInstanceLayerProperties()) {
        if (std::string_view(layer.layerName) == "VK_LAYER_KHRONOS_validation") {
            validationLayers.push_back("VK_LAYER_KHRONOS_validation");
            std::cout << "[ok] validation layer enabled\n";
            break;
        }
    }

    const bool useValidation = !validationLayers.empty();
    vk::ValidationFeatureEnableEXT syncFeature = vk::ValidationFeatureEnableEXT::eSynchronizationValidation;
    vk::ValidationFeaturesEXT validationFeatures(1, &syncFeature, 0, nullptr);
    vk::StructureChain<vk::InstanceCreateInfo, vk::ValidationFeaturesEXT> chain;

    auto glfwExtensions = O5MWindow::getRequiredInstanceExtensions();
    vk::InstanceCreateInfo instanceInfo;

#ifdef __APPLE__
    instanceInfo.setFlags(vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR);
    std::vector<const char*> extensions = glfwExtensions;
    extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    instanceInfo.setPEnabledExtensionNames(extensions);
#else
    instanceInfo.setPEnabledExtensionNames(glfwExtensions);
#endif
    instanceInfo.setPApplicationInfo(&appInfo)
                .setPEnabledLayerNames(validationLayers);

    if (useValidation) {
        chain.get<vk::InstanceCreateInfo>() = instanceInfo;
        chain.get<vk::ValidationFeaturesEXT>() = validationFeatures;
    }
    vk::raii::Instance instance(context, useValidation ? chain.get<vk::InstanceCreateInfo>() : instanceInfo);

    vk::raii::PhysicalDevices physicalDevices(instance);
    const vk::raii::PhysicalDevice& physicalDevice = physicalDevices.front();

    const uint32_t graphicFamily = findGraphicsQueueFamily(physicalDevice);
    float queuePriority = 1.0f;
    vk::DeviceQueueCreateInfo queueInfo{{}, graphicFamily, 1, &queuePriority};
    vk::DeviceCreateInfo deviceInfo;
    vk::PhysicalDeviceDynamicRenderingFeatures dynamicRenderingFeatures(true);

    
    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME
    };
#ifdef __APPLE__
    deviceExtensions.push_back("VK_KHR_portability_subset");
#endif
    deviceExtensions.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
    deviceInfo.setQueueCreateInfos(queueInfo)
              .setPEnabledExtensionNames(deviceExtensions)
              .setPNext(&dynamicRenderingFeatures);

    O5MDevice device(physicalDevice, vk::raii::Device(physicalDevice, deviceInfo),
                     graphicFamily);
    std::cout << "[ok] device: " << physicalDevice.getProperties().deviceName << "\n";

    auto [framebufferWidth, framebufferHeight] = window.getFramebufferSize();
    vk::raii::SurfaceKHR surface = window.createSurface(instance);
    O5MSwapchain swapchain(device, surface,
                           vk::Extent2D{framebufferWidth, framebufferHeight});
    std::cout << "[ok] swapchain " << swapchain.getExtent().width << "x"
              << swapchain.getExtent().height << " "
              << vk::to_string(swapchain.getFormat()) << "\n";

    vk::raii::CommandPool commandPool(
        device.getDevice(),
        { vk::CommandPoolCreateFlagBits::eResetCommandBuffer, graphicFamily });
    constexpr uint32_t kInFlight = 2;

    vk::raii::CommandBuffers commandBuffers(
        device.getDevice(),
        { *commandPool, vk::CommandBufferLevel::ePrimary, kInFlight });

    std::array<vk::raii::Fence, kInFlight> frameFences = {
        vk::raii::Fence(device.getDevice(),
            vk::FenceCreateInfo{ vk::FenceCreateFlagBits::eSignaled }),
        vk::raii::Fence(device.getDevice(),
            vk::FenceCreateInfo{ vk::FenceCreateFlagBits::eSignaled }),
    };

    const vk::SemaphoreCreateInfo semaphoreInfo;
    std::array<vk::raii::Semaphore, kInFlight> imageAvailable = {
        vk::raii::Semaphore(device.getDevice(), semaphoreInfo),
        vk::raii::Semaphore(device.getDevice(), semaphoreInfo),
    };
    auto makeRenderFinished = [&]() {
        std::vector<vk::raii::Semaphore> pool;
        pool.reserve(swapchain.getImageCount());
        for (uint32_t i = 0; i < swapchain.getImageCount(); ++i) {
            pool.emplace_back(device.getDevice(), semaphoreInfo);
        }
        return pool;
    };
    auto renderFinishedPool = makeRenderFinished();

    // Sun and sky. kSunDirection is the single source of truth for the light:
    // it points from the surface towards the sun. The sky bake uses it as is,
    // and the lights UBO flips it (see DirLightGpu::direct).
    const glm::vec3 kSunDirection = glm::normalize(glm::vec3(0.45f, 0.75f, -0.35f));
    const glm::vec3 kSunColor(1.0f, 0.95f, 0.85f);
    constexpr float kSunIntensity = 4.0f;

    std::vector<std::pair<vk::raii::Buffer, vk::raii::DeviceMemory>> cameraUBO;
    cameraUBO.reserve(kInFlight);
    for (uint32_t i = 0; i < kInFlight; ++i) {
        cameraUBO.push_back(device.createBuffer(
                    sizeof(CameraUBO), vk::BufferUsageFlagBits::eUniformBuffer,
                    vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent));
    }

    // The punctual lights. Static for now; see makeTestPointLights().
    const std::vector<PointLightGpu> pointLightsData = makeTestPointLights();

    // Static for now: one sun plus the punctual light count.
    auto lightsUbo = device.createBuffer(
        sizeof(LightsUBO), vk::BufferUsageFlagBits::eUniformBuffer,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    {
        LightsUBO lights{};
        lights.sun.direct = glm::vec4(-kSunDirection, 0.0f);
        lights.sun.colorIntensity = glm::vec4(kSunColor, kSunIntensity);
        lights.pointCount = static_cast<int32_t>(pointLightsData.size());
        void* mapped = lightsUbo.second.mapMemory(0, vk::WholeSize);
        std::memcpy(mapped, &lights, sizeof(lights));
        lightsUbo.second.unmapMemory();
    }

    // CPU-written every frame, so one storage buffer per frame slot: the GPU
    // may still be reading slot N while the CPU fills slot N+1. Same lifetime
    // rule as cameraUBO (a frame snapshot).
    std::vector<std::pair<vk::raii::Buffer, vk::raii::DeviceMemory>> pointLightsSsbo;
    pointLightsSsbo.reserve(kInFlight);
    for (uint32_t i = 0; i < kInFlight; ++i) {
        pointLightsSsbo.push_back(device.createBuffer(
            vk::DeviceSize(kMaxPointLights) * sizeof(PointLightGpu),
            vk::BufferUsageFlagBits::eStorageBuffer,
            vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent));
        uploadLights(pointLightsSsbo.back(), pointLightsData);
    }

    const vk::Format colorFormat = vk::Format::eR16G16B16A16Sfloat; // HDR
    const vk::Format depthFormat = pickDepthFormat(physicalDevice);
    const vk::Format normalFormat = vk::Format::eR8G8B8A8Unorm;
    vk::Extent2D renderExtent = swapchain.getExtent();

    O5MDescriptorAllocator descriptorAllocator(device);
    // set 0 is the global frame set, bound by every lighting and culling pass:
    // b0 camera, b1 lights, b2 the shadow comparison sampler (M3, not declared
    // yet), b3 irradiance cube, b4 prefiltered cube, b5 BRDF LUT, b6 punctual
    // lights. The culling passes read b0, b1 and b6 from compute shaders too,
    // hence eCompute on those three. The handle name predates the extras.
    const vk::ShaderStageFlags kGlobalStages =
        vk::ShaderStageFlagBits::eFragment | vk::ShaderStageFlagBits::eCompute;
    const DescriptorSetLayoutHandle cameraLayoutHandle = 
        descriptorAllocator.createLayout(DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eUniformBuffer, kGlobalStages | vk::ShaderStageFlagBits::eVertex},
            {1, vk::DescriptorType::eUniformBuffer, kGlobalStages},
            {3, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {4, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {5, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {6, vk::DescriptorType::eStorageBuffer, kGlobalStages},
        });

    // lighting-global, set 1: the G-buffer plus the sky cube for the background.
    const DescriptorSetLayoutHandle lightingInputsLayoutHandle =
        descriptorAllocator.createLayout(DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {1, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {2, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {3, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
        });

    // lighting-points, set 1: the G-buffer, the global lighting result and the
    // two culling outputs.
    const DescriptorSetLayoutHandle pointLightsInputsLayoutHandle =
        descriptorAllocator.createLayout(DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {1, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {2, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {3, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
            {4, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eFragment},
            {5, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eFragment},
        });

    // tile-depth, set 1: the depth attachment and the bounds it writes.
    const DescriptorSetLayoutHandle tileDepthLayoutHandle =
        descriptorAllocator.createLayout(DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eCompute},
            {1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
        });

    // tile-cull, set 1: the three culling buffers.
    const DescriptorSetLayoutHandle tileCullLayoutHandle =
        descriptorAllocator.createLayout(DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
            {1, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
            {2, vk::DescriptorType::eStorageBuffer, vk::ShaderStageFlagBits::eCompute},
        });

    // Tonemap pass, set 0: the final HDR image.
    const DescriptorSetLayoutHandle tonemapLayoutHandle =
        descriptorAllocator.createLayout(DescriptorSetLayoutDesc{
            {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eFragment},
        });

    const vk::DescriptorSetLayout cameralayout = 
        descriptorAllocator.getLayout(cameraLayoutHandle); 
    std::vector<DescriptorSet> cameraSets = descriptorAllocator.allocate(cameraLayoutHandle, kInFlight);

    // b0 / b1 / b6 hold per-slot buffers. b3 / b4 / b5 need the baked cubes and
    // are written further down, after the bake.
    for (uint32_t i = 0; i < kInFlight; ++i) {
        descriptorAllocator.writeBuffer(
            cameraSets[i], 0, vk::DescriptorType::eUniformBuffer,
                {*cameraUBO[i].first, 0, sizeof(CameraUBO)});
        descriptorAllocator.writeBuffer(
            cameraSets[i], 1, vk::DescriptorType::eUniformBuffer,
                {*lightsUbo.first, 0, sizeof(LightsUBO)});
        descriptorAllocator.writeBuffer(
            cameraSets[i], 6, vk::DescriptorType::eStorageBuffer,
                {*pointLightsSsbo[i].first, 0,
                 vk::DeviceSize(kMaxPointLights) * sizeof(PointLightGpu)});
    }

    // Single instances: nothing in them is per-slot. They are rewritten on
    // every swapchain rebuild (see writeAttachmentSets).
    DescriptorSet lightingInputsSet = descriptorAllocator.allocate(lightingInputsLayoutHandle, 1)[0];
    DescriptorSet pointLightsInputsSet = descriptorAllocator.allocate(pointLightsInputsLayoutHandle, 1)[0];
    DescriptorSet tileDepthSet = descriptorAllocator.allocate(tileDepthLayoutHandle, 1)[0];
    DescriptorSet tileCullSet = descriptorAllocator.allocate(tileCullLayoutHandle, 1)[0];
    DescriptorSet tonemapSet = descriptorAllocator.allocate(tonemapLayoutHandle, 1)[0];

    vk::SamplerCreateInfo samplerInfo;
    samplerInfo.setMagFilter(vk::Filter::eLinear)
        .setMinFilter(vk::Filter::eLinear)
        .setMipmapMode(vk::SamplerMipmapMode::eLinear)
        .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeW(vk::SamplerAddressMode::eClampToEdge)
        .setMinLod(0.0f)
        .setMaxLod(0.0f);
    vk::raii::Sampler sampler(device.getDevice(), samplerInfo);

    vk::VertexInputBindingDescription vertexBinding(0, sizeof(O5MMeshResource::Vertex), vk::VertexInputRate::eVertex);
    std::vector<vk::VertexInputAttributeDescription> vertexAttributes = {
        {0, 0, vk::Format::eR32G32B32A32Sfloat, static_cast<uint32_t>(offsetof(O5MMeshResource::Vertex, m_pos))},
        {1, 0, vk::Format::eR32G32B32A32Sfloat, static_cast<uint32_t>(offsetof(O5MMeshResource::Vertex, m_norm))},
        {2, 0, vk::Format::eR32G32B32A32Sfloat, static_cast<uint32_t>(offsetof(O5MMeshResource::Vertex, m_tangent))},
        {3, 0, vk::Format::eR32G32Sfloat, static_cast<uint32_t>(offsetof(O5MMeshResource::Vertex, m_texCoord))}
    };

    const vk::StencilOpState baseStencil =
        makeStencilState(vk::CompareOp::eAlways, vk::StencilOp::eReplace, 0xFF, 1);
    const vk::StencilOpState outlineStencil =
        makeStencilState(vk::CompareOp::eNotEqual, vk::StencilOp::eKeep, 0x00, 1);

    // TODO(M1d): object pipeline creation lives here. It is deliberately
    // absent while the object shaders are being rewritten and the gbuffer pass
    // body is still empty -- the graph skeleton must stay runnable. Restore it
    // with: colorFormats {colorFormat, normalFormat}, depth/stencil =
    // depthFormat, camera set = set0, material table = set1, textures = set2,
    // push constant { model, materialIndex }.

    Attachment sceneColor = createAttachment(
        device, colorFormat, swapchain.getExtent(),
        vk::ImageUsageFlagBits::eColorAttachment |
            vk::ImageUsageFlagBits::eSampled);
    Attachment normalBuffer = createAttachment(
        device, normalFormat, swapchain.getExtent(),
        vk::ImageUsageFlagBits::eColorAttachment |
            vk::ImageUsageFlagBits::eSampled);
    Attachment depthBuffer = createAttachment(
        device, depthFormat, swapchain.getExtent(),
        vk::ImageUsageFlagBits::eDepthStencilAttachment |
            vk::ImageUsageFlagBits::eSampled);
    // Lighting renders into HDR, tonemap is the only pass that touches the
    // backbuffer: that keeps tonemap out of the G-buffer pass and gives M5's
    // debug views an HDR scene to read.
    Attachment hdrColor = createAttachment(
        device, colorFormat, swapchain.getExtent(),
        vk::ImageUsageFlagBits::eColorAttachment |
            vk::ImageUsageFlagBits::eSampled);
    // Second HDR target. The graph is single-writer and there is no blending,
    // so lighting-points cannot add its lights to hdrColor: it reads hdrColor
    // and writes hdrFinal = hdrColor + punctual lights. Tonemap reads hdrFinal.
    Attachment hdrFinal = createAttachment(
        device, colorFormat, swapchain.getExtent(),
        vk::ImageUsageFlagBits::eColorAttachment |
            vk::ImageUsageFlagBits::eSampled);
    vk::raii::ImageView depthSampleView = device.createImageView2D(
        *depthBuffer.image, depthFormat, vk::ImageAspectFlagBits::eDepth);
    // Layout is per-image state that outlives a single graph. The runtime graph
    // is rebuilt every frame, so it must import each persistent image with the
    // layout the previous frame left it in -- otherwise the very first barrier
    // starts from a lie (validation will say "oldLayout != current layout").
    // eUndefined means "never touched yet" (frame 0 and right after a resize).
    vk::ImageLayout sceneColorLayout = vk::ImageLayout::eUndefined;
    vk::ImageLayout normalLayout = vk::ImageLayout::eUndefined;
    vk::ImageLayout depthLayout = vk::ImageLayout::eUndefined;
    vk::ImageLayout hdrColorLayout = vk::ImageLayout::eUndefined;
    vk::ImageLayout hdrFinalLayout = vk::ImageLayout::eUndefined;
    std::vector<vk::ImageLayout> backbufferLayouts(
        swapchain.getImageCount(), vk::ImageLayout::eUndefined);
    // Descriptor sets that reference the attachments or the culling buffers
    // hold raw handles, so they must be rewritten whenever those are
    // recreated. The writer is defined further down, once the sets and the
    // baked inputs exist.
    std::function<void()> refreshAttachmentSets;

    // A buffer with its dedicated memory: the buffer counterpart of Attachment.
    struct GpuBuffer {
        vk::raii::Buffer buffer = nullptr;
        vk::raii::DeviceMemory memory = nullptr;
    };
    auto createStorageBuffer = [&](vk::DeviceSize size) {
        auto [buffer, memory] = device.createBuffer(
            size, vk::BufferUsageFlagBits::eStorageBuffer,
            vk::MemoryPropertyFlagBits::eDeviceLocal);
        return GpuBuffer{ std::move(buffer), std::move(memory) };
    };

    // The light culling grid. App-owned and imported, like the attachments:
    // the runtime graph is rebuilt every frame, so a Created buffer would be
    // allocated every frame along with it.
    struct CullingBuffers {
        vk::Extent2D tileCount{};   // tiles per axis
        uint32_t tileTotal = 0;
        GpuBuffer tileDepthBounds;  // vec2 per tile: linear depth min / max
        GpuBuffer tileLightCount;   // uint per tile: lights in the tile's list
        GpuBuffer tileLightList;    // uint per list slot: kMaxLightsPerTile per tile
    };
    auto tilesPerAxis = [](uint32_t pixels) { return (pixels + kTileSize - 1) / kTileSize; };
    auto createCullingBuffers = [&](vk::Extent2D extent) {
        CullingBuffers buffers;
        buffers.tileCount = vk::Extent2D{ tilesPerAxis(extent.width), tilesPerAxis(extent.height) };
        buffers.tileTotal = buffers.tileCount.width * buffers.tileCount.height;
        buffers.tileDepthBounds = createStorageBuffer(
            vk::DeviceSize(buffers.tileTotal) * sizeof(glm::vec2));
        buffers.tileLightCount = createStorageBuffer(
            vk::DeviceSize(buffers.tileTotal) * sizeof(uint32_t));
        buffers.tileLightList = createStorageBuffer(
            vk::DeviceSize(buffers.tileTotal) * kMaxLightsPerTile * sizeof(uint32_t));
        return buffers;
    };
    CullingBuffers cullingBuffers = createCullingBuffers(swapchain.getExtent());

    auto recreateAttachments = [&]() {
        const vk::Extent2D extent = swapchain.getExtent();
        sceneColor = createAttachment(
            device, colorFormat, extent,
            vk::ImageUsageFlagBits::eColorAttachment |
                vk::ImageUsageFlagBits::eSampled);
        normalBuffer = createAttachment(
            device, normalFormat, extent,
            vk::ImageUsageFlagBits::eColorAttachment |
                vk::ImageUsageFlagBits::eSampled);
        depthBuffer = createAttachment(
            device, depthFormat, extent,
            vk::ImageUsageFlagBits::eDepthStencilAttachment |
                vk::ImageUsageFlagBits::eSampled);
        hdrColor = createAttachment(
            device, colorFormat, extent,
            vk::ImageUsageFlagBits::eColorAttachment |
                vk::ImageUsageFlagBits::eSampled);
        hdrFinal = createAttachment(
            device, colorFormat, extent,
            vk::ImageUsageFlagBits::eColorAttachment |
                vk::ImageUsageFlagBits::eSampled);
        depthSampleView = device.createImageView2D(
            *depthBuffer.image, depthFormat, vk::ImageAspectFlagBits::eDepth);

        sceneColorLayout = vk::ImageLayout::eUndefined;
        normalLayout = vk::ImageLayout::eUndefined;
        depthLayout = vk::ImageLayout::eUndefined;
        hdrColorLayout = vk::ImageLayout::eUndefined;
        hdrFinalLayout = vk::ImageLayout::eUndefined;
        backbufferLayouts.assign(swapchain.getImageCount(),
                                 vk::ImageLayout::eUndefined);

        // The tile grid follows the new extent.
        cullingBuffers = createCullingBuffers(extent);

        if (refreshAttachmentSets) {
            refreshAttachmentSets();
        }
    };

    //confusing

    O5MWorld world;
    const O5MEntityHandle cameraEntity = world.createEntity("camera");
    O5MCameraComponent* camera = 
        world.getEntity(cameraEntity)->addComponent<O5MCameraComponent>();
    // TODO: import model assets and initiliaize here

    world.init();

    O5MEventBus& eventBus = window.getEventBus();
    eventBus.addEvent<O5MKeyboardEvent>([&window](const O5MEvent& event){
        const auto& key = static_cast<const O5MKeyboardEvent&>(event);
        if (key.getKey() == O5MKeyboardEvent::Key_Escape && 
            key.getEventType() == O5MKeyboardEvent::Pressed) {
            window.requestClose();
        }
    });

    const O5MEventBus::Token camKeyToken = eventBus.addEvent<O5MKeyboardEvent>(
        [camera](const O5MEvent& event) {
            const auto& key = static_cast<const O5MKeyboardEvent&>(event);
            camera->processKey(key.getKey(),
                               key.getEventType() == O5MKeyboardEvent::Pressed);
        });
    const O5MEventBus::Token camMoveToken = eventBus.addEvent<O5MMouseMovedEvent>(
        [camera](const O5MEvent& event) {
            const auto& moved = static_cast<const O5MMouseMovedEvent&>(event);
            camera->processMouseMovement(moved.getX(), moved.getY());
        });
    const O5MEventBus::Token camScrollToken = eventBus.addEvent<O5MMouseScrolledEvent>(
        [camera](const O5MEvent& event) {
            const auto& scrolled = static_cast<const O5MMouseScrolledEvent&>(event);
            camera->processMouseScroll(scrolled.getYOffset());
        });

    //I remeber I write something to support this but I simply forget where
    auto rebuildSwapchain = [&]() {
        auto [width, height] = window.getFramebufferSize();
        const vk::Extent2D extent = (width == 0 || height == 0)
            ? swapchain.getExtent()
            : vk::Extent2D{ width, height };
        swapchain.rebuild(extent);
        renderFinishedPool = makeRenderFinished();
        for (auto& semaphore : imageAvailable) {
            semaphore = vk::raii::Semaphore(device.getDevice(), semaphoreInfo);
        }
        recreateAttachments();
        std::cout << "[ok] swapchain rebuilt " << extent.width << "x"
                  << extent.height << "\n";
    };

    // ------------------------------------------------------------------------
    //  In pbr renderer we will use two rendergraph.
    //  There will be a baking graph and a runtime graph.
    //  Baking graph will only be sumbit once during the loading period. 
    //  And It will not related to swapchian.
    //  The output of backing graph will be stored permently for the runtime graph to use, 
    //  thus the runtime graph will only need to sample it from a texture.
    //  markOuput: skyCUbe / irradianceCube / prefilteredCube/ brdLUT
    //  holycrap my comment looks like a pro~~~
    // ------------------------------------------------------------------------
    
    // A graph is a FRAME graph: its Created resources are transient and die
    // with the object. So everything that outlives one frame (the four IBL
    // outputs, the G-buffer, the HDR target) is allocated here by the app and
    // Imported into whichever graph needs it. Only the equirect sky is
    // Created -- it is consumed inside the bake and then forgotten.
    const vk::Format iblFormat = vk::Format::eR16G16B16A16Sfloat;
    const vk::Format lutFormat = vk::Format::eR16G16Sfloat;
    const vk::Extent2D skyCubeExtent{ 2048, 2048 };
    const vk::Extent2D irradianceCubeExtent{ 64, 64 };
    const vk::Extent2D prefilteredCubeExtent{ 128, 128 };
    const vk::Extent2D brdfLutExtent{ 512, 512 };
    constexpr uint32_t kPrefilteredMipLevels = 5;

    struct BakedEnvironment {
        Attachment skyCube;
        Attachment irradianceCube;
        Attachment prefilteredCube;
        // One single-level cube view per prefilter mip. imageStore cannot pick a
        // mip level, so the pass binds the view of the level it writes. They are
        // kept here (not inside the bake lambda) because the descriptor sets
        // store the view handle and are read while the graph executes.
        std::vector<vk::raii::ImageView> prefilteredMipViews;
        Attachment brdfLUT;
    };
    BakedEnvironment bakedEnvironment;
    bakedEnvironment.skyCube = createCubeAttachment(
        device, iblFormat, skyCubeExtent.width, 1,
        vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage);
    bakedEnvironment.irradianceCube = createCubeAttachment(
        device, iblFormat, irradianceCubeExtent.width, 1,
        vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage);
    bakedEnvironment.prefilteredCube = createCubeAttachment(
        device, iblFormat, prefilteredCubeExtent.width, kPrefilteredMipLevels,
        vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage);
    bakedEnvironment.prefilteredMipViews.reserve(kPrefilteredMipLevels);
    for (uint32_t mip = 0; mip < kPrefilteredMipLevels; ++mip) {
        bakedEnvironment.prefilteredMipViews.emplace_back(device.createImageViewCube(
            *bakedEnvironment.prefilteredCube.image, iblFormat, /*mipLevels=*/1, mip));
    }
    bakedEnvironment.brdfLUT = createAttachment(
        device, lutFormat, brdfLutExtent,
        vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled);

    // The prefiltered cube is sampled by roughness (textureLod picks the mip),
    // so its sampler must expose the whole chain. The default sampler is
    // clamped to mip 0 and stays right for every single-mip input.
    vk::SamplerCreateInfo prefilterSamplerInfo = samplerInfo;
    prefilterSamplerInfo.setMaxLod(static_cast<float>(kPrefilteredMipLevels - 1));
    vk::raii::Sampler prefilterSampler(device.getDevice(), prefilterSamplerInfo);


    // --- baking graph: built once, executed once, swapchain-free ------------
    auto buildBakingGraph = [&]() {
        auto graph = std::make_unique<O5MRendergraph>(device);

        // The only graph-owned resource. It is read by the conversion pass and
        // never needed again, so its lifetime is the graph's lifetime. Nobody
        // outside the graph may hold a handle to it: its image/view only exist
        // after compile(), and they are gone with the graph. The descriptor
        // sets therefore take the view from the RenderContext, never from a
        // locally created attachment.
        std::string equirectName = "skyEquirect";

        const vk::Extent2D equirectExtent{ skyCubeExtent.width,
                                           skyCubeExtent.width / 2 };

        ResourceInfo equirectInfo(equirectName, equirectExtent, iblFormat,
                                  ResourceSource::Created);
        O5MShaderResource equirectShader("equirect_sky_generator", vk::ShaderStageFlagBits::eCompute, device);
        auto equirectShaderData = readTextFile(O5M_SHADER_DIR + std::string("/fullscreen/") + "equirect_sky.glsl");
        equirectShader.setData(equirectShaderData.data(), equirectShaderData.size());
        equirectShader.load();

        struct SkyParamsUBO {
            glm::vec4 sunColorIntensity;
            glm::vec4 sunDirection;
            glm::vec4 zenithColor;
            glm::vec4 horizonColor;
            glm::vec4 groundColor;
        };

        // Placeholder values, tune freely. The sun disk in the sky is off by
        // default: the directional light already accounts for the sun, so a
        // disk in the IBL would count it twice (and being tiny, it would
        // speckle in the convolutions).
        SkyParamsUBO skyParamsData = {};
        skyParamsData.sunColorIntensity = glm::vec4(kSunColor, 0.0f);
        skyParamsData.sunDirection      = glm::vec4(kSunDirection, 0.0f);
        skyParamsData.zenithColor       = glm::vec4(0.20f, 0.45f, 0.90f, 1.0f);
        skyParamsData.horizonColor      = glm::vec4(0.75f, 0.82f, 0.92f, 1.0f);
        skyParamsData.groundColor       = glm::vec4(0.16f, 0.14f, 0.12f, 1.0f);

        const auto skyLayout = descriptorAllocator.createLayout(
            DescriptorSetLayoutDesc{
                {0, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute},
            });
        auto skySets = descriptorAllocator.allocate(skyLayout, 1);

        // Binding 0 (the Created equirect image) is written in the record lambda
        // below: only the graph knows that image, and only after compile().
        O5MPipelineSpec skySpec{
            .setLayouts = {descriptorAllocator.getLayout(skyLayout)},
            .pushConstants = {{{vk::ShaderStageFlagBits::eCompute}, 0, sizeof(SkyParamsUBO)}}
        };
        // The record lambda below is stored in the graph and only runs from
        // execute(), i.e. after this function has returned and its locals are
        // gone. A reference capture would dangle, so the pipeline is shared:
        // the value capture keeps it alive for as long as the graph lives.
        auto skyPipeline = std::make_shared<O5MPipeline>(device, skySpec);
        skyPipeline->createComputePipeline(equirectShader.getShaderModule(), "main");

        // skyCube resources declared below.
        O5MShaderResource toCubeShader("equirect_to_cube.glsl", vk::ShaderStageFlagBits::eCompute, device);
        auto toCubeShaderData = readTextFile(O5M_SHADER_DIR + std::string("/fullscreen/") + "equirect_to_cube.glsl");
        toCubeShader.setData(toCubeShaderData.data(), toCubeShaderData.size());
        toCubeShader.load();

        const auto cubeLayout = descriptorAllocator.createLayout(
                DescriptorSetLayoutDesc{
                    {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eCompute},
                    {1, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute},
                });
        auto cubeSets = descriptorAllocator.allocate(cubeLayout, 1);

        // Binding 0 (the same Created image, now sampled) is written in the
        // record lambda below.
        descriptorAllocator.writeImage(cubeSets[0], 1, vk::DescriptorType::eStorageImage, *bakedEnvironment.skyCube.view, nullptr, vk::ImageLayout::eGeneral);

        O5MPipelineSpec cubeSpec{
            .setLayouts = {descriptorAllocator.getLayout(cubeLayout)}
        };
        
        auto cubePipeline = std::make_shared<O5MPipeline>(device, cubeSpec);
        cubePipeline->createComputePipeline(toCubeShader.getShaderModule(), "main");

        // irradianceCube resources declared below.
        O5MShaderResource irradianceCubeShader("irradiance_convolve.glsl", vk::ShaderStageFlagBits::eCompute, device);
        auto irradianceShaderData = readTextFile(O5M_SHADER_DIR + std::string("/fullscreen/") + "irradiance_convolve.glsl");
        irradianceCubeShader.setData(irradianceShaderData.data(), irradianceShaderData.size());
        irradianceCubeShader.load();

        const auto irradianceLayout = descriptorAllocator.createLayout(
                DescriptorSetLayoutDesc {
                    {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eCompute},
                    {1, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute}
                });

        auto irradianceSets = descriptorAllocator.allocate(irradianceLayout, 1);

        descriptorAllocator.writeImage(irradianceSets[0], 0, vk::DescriptorType::eCombinedImageSampler, *bakedEnvironment.skyCube.view, sampler);
        descriptorAllocator.writeImage(irradianceSets[0], 1, vk::DescriptorType::eStorageImage, *bakedEnvironment.irradianceCube.view, nullptr, vk::ImageLayout::eGeneral);

        O5MPipelineSpec irradianceSpec {
            .setLayouts = { descriptorAllocator.getLayout(irradianceLayout) }
        };

        auto irradiancePipeline = std::make_shared<O5MPipeline>(device, irradianceSpec);
        irradiancePipeline->createComputePipeline(irradianceCubeShader.getShaderModule(), "main");

        // prefilteredCube resources declared below.
        O5MShaderResource prefilterShader("prefilter_convolve.glsl", vk::ShaderStageFlagBits::eCompute, device);
        auto prefilterShaderData = readTextFile(O5M_SHADER_DIR + std::string("/fullscreen/") + "prefilter_convolve.glsl");
        prefilterShader.setData(prefilterShaderData.data(), prefilterShaderData.size());
        prefilterShader.load();

        const auto prefilterLayout = descriptorAllocator.createLayout(
                DescriptorSetLayoutDesc {
                    {0, vk::DescriptorType::eCombinedImageSampler, vk::ShaderStageFlagBits::eCompute},
                    {1, vk::DescriptorType::eStorageImage, vk::ShaderStageFlagBits::eCompute}
                });

        // Mirrors the push_constant block of prefilter_convolve.glsl.
        struct PrefilterParams {
            float roughness;      // mip / (kPrefilteredMipLevels - 1)
            uint32_t sampleCount; // GGX importance samples per texel
        };
        constexpr uint32_t kPrefilterSamples = 1024;

        auto prefilterSets = descriptorAllocator.allocate(prefilterLayout, kPrefilteredMipLevels);
        for (uint32_t mip = 0; mip < kPrefilteredMipLevels; ++mip) {
            // Same sky cube for every mip; only the output view changes.
            descriptorAllocator.writeImage(
                prefilterSets[mip], 0, vk::DescriptorType::eCombinedImageSampler,
                *bakedEnvironment.skyCube.view, sampler);
            descriptorAllocator.writeImage(
                prefilterSets[mip], 1, vk::DescriptorType::eStorageImage,
                *bakedEnvironment.prefilteredMipViews[mip], nullptr,
                vk::ImageLayout::eGeneral);
        }

        O5MPipelineSpec prefilterSpec {
            .setLayouts = { descriptorAllocator.getLayout(prefilterLayout) },
            .pushConstants = {{{vk::ShaderStageFlagBits::eCompute}, 0, sizeof(PrefilterParams)}}
        };

        auto prefilterPipeline = std::make_shared<O5MPipeline>(device, prefilterSpec);
        prefilterPipeline->createComputePipeline(prefilterShader.getShaderModule(), "main");

        // brdfLUT resources declared below.
        // Split-sum second term: a fullscreen triangle integrating the BRDF over
        // (NdotV, roughness) analytically. No descriptors and no vertex buffer,
        // so the whole resource set is the shader pair plus the pipeline.
        O5MShaderResource brdfLutShader("brdf_lut.frag", vk::ShaderStageFlagBits::eFragment, device);
        auto brdfLutShaderData = readTextFile(O5M_SHADER_DIR + std::string("/fullscreen/") + "brdf_lut.frag");
        brdfLutShader.setData(brdfLutShaderData.data(), brdfLutShaderData.size());
        brdfLutShader.load();

        O5MShaderResource fullscreenVertShader("quad.vert", vk::ShaderStageFlagBits::eVertex, device);
        auto fullscreenVertData = readTextFile(O5M_SHADER_DIR + std::string("/fullscreen/") + "quad.vert");
        fullscreenVertShader.setData(fullscreenVertData.data(), fullscreenVertData.size());
        fullscreenVertShader.load();

        // Mirrors the push_constant block of brdf_lut.frag.
        struct BrdfLutParams {
            uint32_t tableSize;    // brdfLutExtent.width
            uint32_t sampleCount;  // importance samples per texel
        };
        constexpr uint32_t kBrdfLutSamples = 1024;

        O5MPipelineSpec brdfLutSpec {
            .colorFormats = { lutFormat },  // RG16F: x = scale, y = bias
            .pushConstants = {{{vk::ShaderStageFlagBits::eFragment}, 0, sizeof(BrdfLutParams)}}
        };

        auto brdfLutPipeline = std::make_shared<O5MPipeline>(device, brdfLutSpec);
        brdfLutPipeline->createPipeline(fullscreenVertShader.getShaderModule(),
                                        brdfLutShader.getShaderModule());

        // Persisted outputs: allocated above, imported so the graph writes
        // through a handle it does not own. `compiled` still tracks layouts
        // for them; only the memory ownership stays outside.
        std::string skyCubeName = "skyCube";
        ResourceInfo skyCubeInfo(skyCubeName, skyCubeExtent, iblFormat,
                                 ResourceSource::Imported);
        graph->importTexture(
            skyCubeName, *bakedEnvironment.skyCube.image,
            *bakedEnvironment.skyCube.view, iblFormat, skyCubeExtent,
            vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage,
            vk::ImageLayout::eUndefined);

        std::string irradianceName = "irradianceCube";
        ResourceInfo irradianceInfo(irradianceName, irradianceCubeExtent,
                                    iblFormat, ResourceSource::Imported);
        graph->importTexture(
            irradianceName, *bakedEnvironment.irradianceCube.image,
            *bakedEnvironment.irradianceCube.view, iblFormat,
            irradianceCubeExtent,
            vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage,
            vk::ImageLayout::eUndefined);

        std::string prefilteredName = "prefilteredCube";
        ResourceInfo prefilteredInfo(prefilteredName, prefilteredCubeExtent,
                                     iblFormat, ResourceSource::Imported);
        graph->importTexture(
            prefilteredName, *bakedEnvironment.prefilteredCube.image,
            *bakedEnvironment.prefilteredCube.view, iblFormat,
            prefilteredCubeExtent,
            vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage,
            vk::ImageLayout::eUndefined);

        std::string brdfLutName = "brdfLUT";
        ResourceInfo brdfLutInfo(brdfLutName, brdfLutExtent, lutFormat,
                                 ResourceSource::Imported);
        graph->importTexture(
            brdfLutName, *bakedEnvironment.brdfLUT.image,
            *bakedEnvironment.brdfLUT.view, lutFormat, brdfLutExtent,
            vk::ImageUsageFlagBits::eColorAttachment |
                vk::ImageUsageFlagBits::eSampled,
            vk::ImageLayout::eUndefined);

        graph->addComputePass("equirect-sky",
            [equirectInfo](O5MPassBuilder& builder) mutable {
                builder.write(equirectInfo, TexWrite::Storage);
            },
            [skyPipeline, skySet = skySets[0], skyParamsData, equirectInfo,
             equirectExtent, &descriptorAllocator](O5MRenderContext& ctx, vk::raii::CommandBuffer& cmd) {
                descriptorAllocator.writeImage(
                    skySet, 0, vk::DescriptorType::eStorageImage,
                    ctx.getImageView(equirectInfo.handle), nullptr,
                    vk::ImageLayout::eGeneral);
                skyPipeline->bindPipeline(cmd);
                skyPipeline->bindDescriptorSet(cmd, skySet.set);
                skyPipeline->pushConstant(cmd, vk::ShaderStageFlagBits::eCompute, skyParamsData, 0);
                // local_size is 32x32 (equirect_sky.glsl).
                cmd.dispatch(equirectExtent.width / 32, equirectExtent.height / 32, 1);
            });

        graph->addComputePass("equirect-to-cube",
            [equirectInfo, skyCubeInfo](O5MPassBuilder& builder) mutable {
                builder.read(equirectInfo, TexRead::Sampled);
                builder.write(skyCubeInfo, TexWrite::Storage);
            },
            [cubePipeline, cubeSet = cubeSets[0], equirectInfo, &descriptorAllocator,
             &sampler, skyCubeExtent](O5MRenderContext& ctx, vk::raii::CommandBuffer& cmd) {
                descriptorAllocator.writeImage(
                    cubeSet, 0, vk::DescriptorType::eCombinedImageSampler,
                    ctx.getImageView(equirectInfo.handle), sampler,
                    vk::ImageLayout::eShaderReadOnlyOptimal);
                cubePipeline->bindPipeline(cmd);
                cubePipeline->bindDescriptorSet(cmd, cubeSet.set);
                // local_size is 32x32 (equirect_to_cube.glsl); one z work group per face.
                cmd.dispatch(skyCubeExtent.width / 32, skyCubeExtent.width / 32, 6);
            });

        graph->addComputePass("irradiance-convolve",
            [skyCubeInfo, irradianceInfo](O5MPassBuilder& builder) mutable {
                builder.read(skyCubeInfo, TexRead::Sampled);
                builder.write(irradianceInfo, TexWrite::Storage);
            },
            [irradiancePipeline, irradianceSet = irradianceSets[0]](O5MRenderContext& ctx, vk::raii::CommandBuffer& cmd) {
                irradiancePipeline->bindPipeline(cmd);
                irradiancePipeline->bindDescriptorSet(cmd, irradianceSet.set);
                cmd.dispatch(2, 2, 6);
            });

        // 4. specular prefilter: GGX importance sampling, mip = roughness.
        graph->addComputePass("prefilter-convolve",
            [skyCubeInfo, prefilteredInfo](O5MPassBuilder& builder) mutable {
                builder.read(skyCubeInfo, TexRead::Sampled);
                builder.write(prefilteredInfo, TexWrite::Storage);
            },
            [prefilterPipeline, prefilterSets = std::move(prefilterSets),
             prefilteredCubeExtent](O5MRenderContext&, vk::raii::CommandBuffer& cmd) {
                prefilterPipeline->bindPipeline(cmd);
                for (uint32_t mip = 0; mip < kPrefilteredMipLevels; ++mip) {
                    // roughness 0 = untouched sky, last mip = fully blurred.
                    const float roughness = static_cast<float>(mip) /
                        static_cast<float>(kPrefilteredMipLevels - 1);
                    const uint32_t faceSize = std::max(1u, prefilteredCubeExtent.width >> mip);
                    const uint32_t groups = (faceSize + 31u) / 32u;

                    prefilterPipeline->bindDescriptorSet(cmd, prefilterSets[mip].set);
                    prefilterPipeline->pushConstant(
                        cmd, vk::ShaderStageFlagBits::eCompute,
                        PrefilterParams{ roughness, kPrefilterSamples }, 0);
                    cmd.dispatch(groups, groups, 6);
                }
            });

        // 5. BRDF LUT: RG16F, x = scale, y = bias (split-sum second term).
        graph->addGraphicPass("brdf-lut",
            [brdfLutInfo](O5MPassBuilder& builder) mutable {
                builder.write(brdfLutInfo, TexWrite::ColorStore);
            },
            [brdfLutPipeline, brdfLutInfo, brdfLutExtent](
                O5MRenderContext& context, vk::raii::CommandBuffer& cmd) {
                O5MBeginInfo beginInfo{};
                beginInfo.colorViews = { context.getImageView(brdfLutInfo.handle) };
                beginInfo.extent = brdfLutExtent;
                O5MPipeline::begin(cmd, beginInfo);
                brdfLutPipeline->bindPipeline(cmd);
                brdfLutPipeline->pushConstant(
                    cmd, vk::ShaderStageFlagBits::eFragment,
                    BrdfLutParams{ brdfLutExtent.width, kBrdfLutSamples }, 0);
                cmd.draw(3, 1, 0, 0);  // fullscreen triangle, positions from gl_VertexIndex
                O5MPipeline::end(cmd);
            });

        graph->markOutput(skyCubeInfo.handle);
        graph->markOutput(irradianceInfo.handle);
        graph->markOutput(prefilteredInfo.handle);
        graph->markOutput(brdfLutInfo.handle);
        graph->compile();
        return graph;
    };

    {
        auto bakingGraph = buildBakingGraph();
        bakingGraph->dump();  // print bake order + barriers once at startup
        vk::raii::CommandBuffers bakingCommands(
            device.getDevice(),
            { *commandPool, vk::CommandBufferLevel::ePrimary, 1 });
        bakingGraph->execute(bakingCommands.front(), *device.getQueue(),
                             nullptr, 0, nullptr, nullptr);
        // One-shot load: block until the GPU is done, then let the graph (and
        // its Created equirect image) die. The baked outputs are imports and
        // therefore survive this scope.
        device.getQueue().waitIdle();
        std::cout << "[ok] IBL bake done (sky, irradiance, prefiltered, BRDF LUT)\n";
    }

    // Layout each baked image is left in by the bake graph -- the last
    // declared use wins. The runtime graph imports with exactly these so its
    // first barrier starts from the truth. Keep in sync with the pass list
    // above (skyCube is re-read by the prefilter pass, hence ShaderReadOnly).
    //
    // These are NOT constants: after the first runtime frame the lighting pass
    // has sampled all four, so the next frame must import them as
    // ShaderReadOnly. Forgetting this line is exactly the kind of cross-graph
    // layout lie sync validation reports on frame 2.
    vk::ImageLayout skyCubeLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    vk::ImageLayout irradianceCubeLayout = vk::ImageLayout::eGeneral;
    vk::ImageLayout prefilteredCubeLayout = vk::ImageLayout::eGeneral;
    vk::ImageLayout brdfLutLayout = vk::ImageLayout::eColorAttachmentOptimal;

    // --- runtime sets: fill in what only exists after the bake ---------------
    // set 0 b3 / b4 / b5 are the baked cubes. b0, b1 and b6 were written when
    // the sets were allocated. Static for now: written once, never touched again.
    for (uint32_t i = 0; i < kInFlight; ++i) {
        descriptorAllocator.writeImage(
            cameraSets[i], 3, vk::DescriptorType::eCombinedImageSampler,
            *bakedEnvironment.irradianceCube.view, sampler);
        descriptorAllocator.writeImage(
            cameraSets[i], 4, vk::DescriptorType::eCombinedImageSampler,
            *bakedEnvironment.prefilteredCube.view, prefilterSampler);
        descriptorAllocator.writeImage(
            cameraSets[i], 5, vk::DescriptorType::eCombinedImageSampler,
            *bakedEnvironment.brdfLUT.view, sampler);
    }

    // Every set that holds raw handles of the attachments or of the culling
    // buffers, i.e. everything but the per-slot set 0. A swapchain rebuild
    // recreates all of them, so it must rewrite these sets. Rewriting in place
    // is safe: the rebuild only runs with the queue idle (O5MSwapchain::rebuild).
    auto writeAttachmentSets = [&]() {
        const vk::DescriptorType kImage = vk::DescriptorType::eCombinedImageSampler;
        const vk::DescriptorType kStorage = vk::DescriptorType::eStorageBuffer;
        const vk::DeviceSize kCountBytes =
            vk::DeviceSize(cullingBuffers.tileTotal) * sizeof(uint32_t);

        // lighting-global, set 1
        descriptorAllocator.writeImage(lightingInputsSet, 0, kImage, *sceneColor.view, sampler);
        descriptorAllocator.writeImage(lightingInputsSet, 1, kImage, *normalBuffer.view, sampler);
        descriptorAllocator.writeImage(lightingInputsSet, 2, kImage, *depthSampleView, sampler);
        descriptorAllocator.writeImage(lightingInputsSet, 3, kImage, *bakedEnvironment.skyCube.view, sampler);

        // lighting-points, set 1
        descriptorAllocator.writeImage(pointLightsInputsSet, 0, kImage, *sceneColor.view, sampler);
        descriptorAllocator.writeImage(pointLightsInputsSet, 1, kImage, *normalBuffer.view, sampler);
        descriptorAllocator.writeImage(pointLightsInputsSet, 2, kImage, *depthSampleView, sampler);
        descriptorAllocator.writeImage(pointLightsInputsSet, 3, kImage, *hdrColor.view, sampler);
        descriptorAllocator.writeBuffer(pointLightsInputsSet, 4, kStorage,
            { *cullingBuffers.tileLightCount.buffer, 0, kCountBytes });
        descriptorAllocator.writeBuffer(pointLightsInputsSet, 5, kStorage,
            { *cullingBuffers.tileLightList.buffer, 0, vk::WholeSize });

        // tile-depth, set 1
        descriptorAllocator.writeImage(tileDepthSet, 0, kImage, *depthSampleView, sampler);
        descriptorAllocator.writeBuffer(tileDepthSet, 1, kStorage,
            { *cullingBuffers.tileDepthBounds.buffer, 0,
              vk::DeviceSize(cullingBuffers.tileTotal) * sizeof(glm::vec2) });

        // tile-cull, set 1
        descriptorAllocator.writeBuffer(tileCullSet, 0, kStorage,
            { *cullingBuffers.tileDepthBounds.buffer, 0, vk::WholeSize });
        descriptorAllocator.writeBuffer(tileCullSet, 1, kStorage,
            { *cullingBuffers.tileLightCount.buffer, 0, vk::WholeSize });
        descriptorAllocator.writeBuffer(tileCullSet, 2, kStorage,
            { *cullingBuffers.tileLightList.buffer, 0, vk::WholeSize });

        // tonemap, set 0
        descriptorAllocator.writeImage(tonemapSet, 0, kImage, *hdrFinal.view, sampler);
    };
    writeAttachmentSets();
    refreshAttachmentSets = writeAttachmentSets;

    // --- runtime pipelines --------------------------------------------------
    // Every pipeline here is fixed for the process: the fullscreen passes
    // render into formats that never change (HDR target / swapchain format)
    // and the compute passes have no attachments at all. Each one binds set 0
    // (the global frame set) plus its own private set 1, except tonemap which
    // needs nothing but its input. The shader modules are only needed until
    // the pipelines exist, so they die with the scope below.
    const auto layoutOf = [&](DescriptorSetLayoutHandle handle) {
        return descriptorAllocator.getLayout(handle);
    };
    auto lightingPipeline = std::make_unique<O5MPipeline>(device, O5MPipelineSpec{
        .colorFormats = { colorFormat },
        .setLayouts = { layoutOf(cameraLayoutHandle), layoutOf(lightingInputsLayoutHandle) },
    });
    auto pointLightsPipeline = std::make_unique<O5MPipeline>(device, O5MPipelineSpec{
        .colorFormats = { colorFormat },
        .setLayouts = { layoutOf(cameraLayoutHandle), layoutOf(pointLightsInputsLayoutHandle) },
    });
    auto tonemapPipeline = std::make_unique<O5MPipeline>(device, O5MPipelineSpec{
        .colorFormats = { swapchain.getFormat() },
        .setLayouts = { layoutOf(tonemapLayoutHandle) },
    });
    auto tileDepthPipeline = std::make_unique<O5MPipeline>(device, O5MPipelineSpec{
        .setLayouts = { layoutOf(cameraLayoutHandle), layoutOf(tileDepthLayoutHandle) },
    });
    auto tileCullPipeline = std::make_unique<O5MPipeline>(device, O5MPipelineSpec{
        .setLayouts = { layoutOf(cameraLayoutHandle), layoutOf(tileCullLayoutHandle) },
    });
    {
        auto loadShader = [&](O5MShaderResource& shader, const char* file) {
            std::string source = readShaderSource(O5M_SHADER_DIR + std::string("/") + file);
            shader.setData(source.data(), source.size());
            shader.load();
        };
        O5MShaderResource fullscreenVert("quad.vert", vk::ShaderStageFlagBits::eVertex, device);
        O5MShaderResource lightingFrag("pbr_lighting.frag", vk::ShaderStageFlagBits::eFragment, device);
        O5MShaderResource pointLightsFrag("pbr_point_lights.frag", vk::ShaderStageFlagBits::eFragment, device);
        O5MShaderResource tonemapFrag("tonemap.frag", vk::ShaderStageFlagBits::eFragment, device);
        O5MShaderResource tileDepthComp("tile_depth.glsl", vk::ShaderStageFlagBits::eCompute, device);
        O5MShaderResource tileCullComp("tile_light_cull.glsl", vk::ShaderStageFlagBits::eCompute, device);
        loadShader(fullscreenVert, "fullscreen/quad.vert");
        loadShader(lightingFrag, "pbr/pbr_lighting.frag");
        loadShader(pointLightsFrag, "pbr/pbr_point_lights.frag");
        loadShader(tonemapFrag, "fullscreen/tonemap.frag");
        loadShader(tileDepthComp, "culling/tile_depth.glsl");
        loadShader(tileCullComp, "culling/tile_light_cull.glsl");
        lightingPipeline->createPipeline(
            fullscreenVert.getShaderModule(), lightingFrag.getShaderModule());
        pointLightsPipeline->createPipeline(
            fullscreenVert.getShaderModule(), pointLightsFrag.getShaderModule());
        tonemapPipeline->createPipeline(
            fullscreenVert.getShaderModule(), tonemapFrag.getShaderModule());
        tileDepthPipeline->createComputePipeline(tileDepthComp.getShaderModule());
        tileCullPipeline->createComputePipeline(tileCullComp.getShaderModule());
    }

    std::cout << "[ok] light culling: " << cullingBuffers.tileCount.width << "x"
              << cullingBuffers.tileCount.height << " tiles of " << kTileSize << "px, "
              << pointLightsData.size() << " punctual lights (max " << kMaxPointLights
              << ", " << kMaxLightsPerTile << " per tile)\n";

    bool runtimeGraphDumped = false;

    auto buildGraph = [&](uint32_t imageIndex, uint32_t frame, const O5MDrawList& visible) {
        auto graph = std::make_unique<O5MRendergraph>(device);
        const vk::Extent2D extent = swapchain.getExtent();

        std::string backbufferName = "backbuffer";
        ResourceInfo backbufferInfo(
            backbufferName,
            extent,
            swapchain.getFormat(),
            ResourceSource::Imported
        );

        graph->importTexture(
            backbufferName,
            swapchain.getImages()[imageIndex],
            *swapchain.getViews()[imageIndex],
            swapchain.getFormat(),
            extent,
            vk::ImageUsageFlagBits::eColorAttachment,
            backbufferLayouts[imageIndex]
        );

        std::string sceneColorName = "sceneColor";
        ResourceInfo sceneColorInfo(
            sceneColorName,
            extent,
            sceneColor.format,
            ResourceSource::Imported
        );

        graph->importTexture(
            sceneColorName,
            *sceneColor.image,
            *sceneColor.view,
            sceneColor.format,
            extent,
            vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled,
            sceneColorLayout
        );

        std::string normalName = "normalBuffer";
        ResourceInfo normalInfo(
            normalName,
            extent,
            normalFormat,
            ResourceSource::Imported
        );

        graph->importTexture(
            normalName,
            *normalBuffer.image,
            *normalBuffer.view,
            normalFormat,
            extent,
            vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled,
            normalLayout
        );

        std::string depthName = "depthBuffer";
        ResourceInfo depthInfo(
            depthName,
            extent,
            depthFormat,
            ResourceSource::Imported
        );

        graph->importTexture(
            depthName,
            *depthBuffer.image,
            *depthBuffer.view,
            depthFormat,
            extent,
            vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled,
            depthLayout
        );

        std::string cameraName = "camera";
        ResourceInfo cameraInfo(
            cameraName, 
            static_cast<vk::DeviceSize>(sizeof(CameraUBO)),
            ResourceSource::Imported
        );

        graph->importBuffer(
            cameraName,
            *cameraUBO[frame].first,
            sizeof(CameraUBO),
            vk::BufferUsageFlagBits::eUniformBuffer
        );

        // Same pattern as the camera UBO: static data, imported every frame
        // because the graph is rebuilt every frame.
        std::string lightsName = "lights";
        ResourceInfo lightsInfo(
            lightsName,
            static_cast<vk::DeviceSize>(sizeof(LightsUBO)),
            ResourceSource::Imported
        );
        graph->importBuffer(
            lightsName,
            *lightsUbo.first,
            sizeof(LightsUBO),
            vk::BufferUsageFlagBits::eUniformBuffer
        );

        // The punctual lights are a frame snapshot like the camera UBO: the
        // buffer of this frame's slot, filled before the graph is built.
        std::string pointLightsName = "pointLights";
        const vk::DeviceSize pointLightsBytes =
            vk::DeviceSize(kMaxPointLights) * sizeof(PointLightGpu);
        ResourceInfo pointLightsInfo(
            pointLightsName, pointLightsBytes, ResourceSource::Imported);
        graph->importBuffer(
            pointLightsName,
            *pointLightsSsbo[frame].first,
            pointLightsBytes,
            vk::BufferUsageFlagBits::eStorageBuffer
        );

        std::string hdrColorName = "hdrColor";
        ResourceInfo hdrColorInfo(hdrColorName, extent, hdrColor.format,
                                  ResourceSource::Imported);
        graph->importTexture(
            hdrColorName,
            *hdrColor.image,
            *hdrColor.view,
            hdrColor.format,
            extent,
            vk::ImageUsageFlagBits::eColorAttachment |
                vk::ImageUsageFlagBits::eSampled,
            hdrColorLayout
        );

        std::string hdrFinalName = "hdrFinal";
        ResourceInfo hdrFinalInfo(hdrFinalName, extent, hdrFinal.format,
                                  ResourceSource::Imported);
        graph->importTexture(
            hdrFinalName,
            *hdrFinal.image,
            *hdrFinal.view,
            hdrFinal.format,
            extent,
            vk::ImageUsageFlagBits::eColorAttachment |
                vk::ImageUsageFlagBits::eSampled,
            hdrFinalLayout
        );

        // Baked IBL inputs. They are imported, not owned: the runtime graph
        // only samples them, the bake graph is already gone.
        std::string skyCubeName = "skyCube";
        ResourceInfo skyCubeInfo(skyCubeName, skyCubeExtent, iblFormat,
                                 ResourceSource::Imported);
        graph->importTexture(
            skyCubeName, *bakedEnvironment.skyCube.image,
            *bakedEnvironment.skyCube.view, iblFormat, skyCubeExtent,
            vk::ImageUsageFlagBits::eSampled, skyCubeLayout);

        std::string irradianceName = "irradianceCube";
        ResourceInfo irradianceInfo(irradianceName, irradianceCubeExtent,
                                    iblFormat, ResourceSource::Imported);
        graph->importTexture(
            irradianceName, *bakedEnvironment.irradianceCube.image,
            *bakedEnvironment.irradianceCube.view, iblFormat,
            irradianceCubeExtent,
            vk::ImageUsageFlagBits::eSampled, irradianceCubeLayout);

        std::string prefilteredName = "prefilteredCube";
        ResourceInfo prefilteredInfo(prefilteredName, prefilteredCubeExtent,
                                     iblFormat, ResourceSource::Imported);
        graph->importTexture(
            prefilteredName, *bakedEnvironment.prefilteredCube.image,
            *bakedEnvironment.prefilteredCube.view, iblFormat,
            prefilteredCubeExtent,
            vk::ImageUsageFlagBits::eSampled, prefilteredCubeLayout);

        std::string brdfLutName = "brdfLUT";
        ResourceInfo brdfLutInfo(brdfLutName, brdfLutExtent, lutFormat,
                                 ResourceSource::Imported);
        graph->importTexture(
            brdfLutName, *bakedEnvironment.brdfLUT.image,
            *bakedEnvironment.brdfLUT.view, lutFormat, brdfLutExtent,
            vk::ImageUsageFlagBits::eSampled, brdfLutLayout);

        // Light culling buffers. App-owned and imported; the graph only checks
        // that an imported resource supports the use a pass declares.
        std::string tileDepthBoundsName = "tileDepthBounds";
        const vk::DeviceSize tileDepthBoundsBytes =
            vk::DeviceSize(cullingBuffers.tileTotal) * sizeof(glm::vec2);
        ResourceInfo tileDepthBoundsInfo(
            tileDepthBoundsName, tileDepthBoundsBytes, ResourceSource::Imported);
        graph->importBuffer(
            tileDepthBoundsName,
            *cullingBuffers.tileDepthBounds.buffer,
            tileDepthBoundsBytes,
            vk::BufferUsageFlagBits::eStorageBuffer
        );

        std::string tileLightCountName = "tileLightCount";
        const vk::DeviceSize tileLightCountBytes =
            vk::DeviceSize(cullingBuffers.tileTotal) * sizeof(uint32_t);
        ResourceInfo tileLightCountInfo(
            tileLightCountName, tileLightCountBytes, ResourceSource::Imported);
        graph->importBuffer(
            tileLightCountName,
            *cullingBuffers.tileLightCount.buffer,
            tileLightCountBytes,
            vk::BufferUsageFlagBits::eStorageBuffer
        );

        std::string tileLightListName = "tileLightList";
        const vk::DeviceSize tileLightListBytes =
            vk::DeviceSize(cullingBuffers.tileTotal) * kMaxLightsPerTile * sizeof(uint32_t);
        ResourceInfo tileLightListInfo(
            tileLightListName, tileLightListBytes, ResourceSource::Imported);
        graph->importBuffer(
            tileLightListName,
            *cullingBuffers.tileLightList.buffer,
            tileLightListBytes,
            vk::BufferUsageFlagBits::eStorageBuffer
        );

        (void)visible;  // TODO(M1c): fill the collection stage + VB/IB imports

        graph->markOutput(backbufferInfo.handle);

        // 1. G-buffer: HDR base color + world normal + depth (+ stencil once
        //    the outline pass is ported here).
        graph->addGraphicPass("gbuffer",
            [sceneColorInfo, normalInfo, depthInfo, cameraInfo](
                O5MPassBuilder& builder) mutable {
                builder.write(sceneColorInfo, TexWrite::ColorClear);
                builder.write(normalInfo, TexWrite::ColorClear);
                builder.write(depthInfo, TexWrite::Depth);
                builder.read(cameraInfo, BufRead::Uniform);
            },
            [sceneColorInfo, normalInfo, depthInfo, extent](
                O5MRenderContext& context, vk::raii::CommandBuffer& cmd) {
                O5MBeginInfo beginInfo{};
                beginInfo.colorViews = {
                    context.getImageView(sceneColorInfo.handle),
                    context.getImageView(normalInfo.handle),
                };
                beginInfo.depthView = context.getImageView(depthInfo.handle);
                beginInfo.stencilView = beginInfo.depthView;
                beginInfo.extent = extent;
                O5MPipeline::begin(cmd, beginInfo);

                // TODO(M1d/M2): restore pipeline creation (see the note
                //   above), bind objectPipeline + camera set (later the
                //   material table), then draw every O5MDrawItem in `visible`.

                O5MPipeline::end(cmd);
            });

        // 2. tile-depth (compute): one 16x16 thread group per screen tile,
        //    reduces the tile's depth to a (min, max) pair.
        graph->addComputePass("tile-depth",
            [depthInfo, cameraInfo, tileDepthBoundsInfo](O5MPassBuilder& builder) mutable {
                builder.read(depthInfo, TexRead::Sampled);
                builder.read(cameraInfo, BufRead::Uniform);
                builder.write(tileDepthBoundsInfo, BufWrite::Storage);
            },
            [tileDepthPipeline = tileDepthPipeline.get(), set0 = cameraSets[frame],
             set1 = tileDepthSet, tileCount = cullingBuffers.tileCount](
                O5MRenderContext&, vk::raii::CommandBuffer& cmd) {
                tileDepthPipeline->bindPipeline(cmd);
                tileDepthPipeline->bindDescriptorSets(
                    cmd, 0, std::array<vk::DescriptorSet, 2>{ set0.set, set1.set });
                // local_size is 16x16 (tile_depth.glsl): one group per tile.
                cmd.dispatch(tileCount.width, tileCount.height, 1);
            });

        // 3. tile-cull (compute): one thread group per tile, tests every
        //    punctual light against the tile's frustum and lists the survivors.
        graph->addComputePass("tile-cull",
            [tileDepthBoundsInfo, cameraInfo, lightsInfo, pointLightsInfo,
             tileLightCountInfo, tileLightListInfo](O5MPassBuilder& builder) mutable {
                builder.read(tileDepthBoundsInfo, BufRead::Storage);
                builder.read(cameraInfo, BufRead::Uniform);
                builder.read(lightsInfo, BufRead::Uniform);
                builder.read(pointLightsInfo, BufRead::Storage);
                builder.write(tileLightCountInfo, BufWrite::Storage);
                builder.write(tileLightListInfo, BufWrite::Storage);
            },
            [tileCullPipeline = tileCullPipeline.get(), set0 = cameraSets[frame],
             set1 = tileCullSet, tileCount = cullingBuffers.tileCount](
                O5MRenderContext&, vk::raii::CommandBuffer& cmd) {
                tileCullPipeline->bindPipeline(cmd);
                tileCullPipeline->bindDescriptorSets(
                    cmd, 0, std::array<vk::DescriptorSet, 2>{ set0.set, set1.set });
                // local_size is 64 (tile_light_cull.glsl): one group per tile.
                cmd.dispatch(tileCount.width, tileCount.height, 1);
            });

        // 4. lighting-global: the lights that need no culling -- sun (shadowed
        //    from M3 on) + IBL -- plus the sky where nothing was drawn. Writes
        //    HDR into hdrColor. The skybox is folded in here on purpose: the
        //    graph is single-writer, so a separate skybox pass could not also
        //    write hdrColor.
        graph->addGraphicPass("lighting-global",
            [sceneColorInfo, normalInfo, depthInfo, hdrColorInfo, cameraInfo,
             lightsInfo, skyCubeInfo, irradianceInfo, prefilteredInfo, brdfLutInfo](
                O5MPassBuilder& builder) mutable {
                builder.read(sceneColorInfo, TexRead::Sampled);
                builder.read(normalInfo, TexRead::Sampled);
                builder.read(depthInfo, TexRead::Sampled);
                builder.read(cameraInfo, BufRead::Uniform);
                builder.read(lightsInfo, BufRead::Uniform);
                builder.read(skyCubeInfo, TexRead::Sampled);
                builder.read(irradianceInfo, TexRead::Sampled);
                builder.read(prefilteredInfo, TexRead::Sampled);
                builder.read(brdfLutInfo, TexRead::Sampled);
                builder.write(hdrColorInfo, TexWrite::ColorClear);
            },
            [hdrColorInfo, extent, lightingPipeline = lightingPipeline.get(),
             set0 = cameraSets[frame], set1 = lightingInputsSet](
                O5MRenderContext& context, vk::raii::CommandBuffer& cmd) {
                O5MBeginInfo beginInfo{};
                beginInfo.colorViews = {
                    context.getImageView(hdrColorInfo.handle)
                };
                beginInfo.extent = extent;
                O5MPipeline::begin(cmd, beginInfo);

                // set 0: camera + lights + IBL. set 1: G-buffer + sky cube.
                // The pipelines outlive the frame loop, so the raw pointers in
                // the record lambdas are valid for as long as they can run.
                lightingPipeline->bindPipeline(cmd);
                lightingPipeline->bindDescriptorSets(
                    cmd, 0, std::array<vk::DescriptorSet, 2>{ set0.set, set1.set });
                cmd.draw(3, 1, 0, 0);  // fullscreen triangle

                O5MPipeline::end(cmd);
            });

        // 5. lighting-points: the culled punctual lights, added on top of
        //    lighting-global. hdrColor cannot be written by two passes
        //    (single-writer graph) and there is no blending, so this pass reads
        //    hdrColor and writes the sum into a second HDR target.
        graph->addGraphicPass("lighting-points",
            [sceneColorInfo, normalInfo, depthInfo, hdrColorInfo, hdrFinalInfo,
             cameraInfo, pointLightsInfo, tileLightCountInfo, tileLightListInfo](
                O5MPassBuilder& builder) mutable {
                builder.read(sceneColorInfo, TexRead::Sampled);
                builder.read(normalInfo, TexRead::Sampled);
                builder.read(depthInfo, TexRead::Sampled);
                builder.read(hdrColorInfo, TexRead::Sampled);
                builder.read(cameraInfo, BufRead::Uniform);
                builder.read(pointLightsInfo, BufRead::Storage);
                builder.read(tileLightCountInfo, BufRead::Storage);
                builder.read(tileLightListInfo, BufRead::Storage);
                builder.write(hdrFinalInfo, TexWrite::ColorStore);
            },
            [hdrFinalInfo, extent, pointLightsPipeline = pointLightsPipeline.get(),
             set0 = cameraSets[frame], set1 = pointLightsInputsSet](
                O5MRenderContext& context, vk::raii::CommandBuffer& cmd) {
                O5MBeginInfo beginInfo{};
                beginInfo.colorViews = {
                    context.getImageView(hdrFinalInfo.handle)
                };
                beginInfo.extent = extent;
                // Every pixel is written, the previous content is not needed.
                beginInfo.colorLoadOp = vk::AttachmentLoadOp::eDontCare;
                O5MPipeline::begin(cmd, beginInfo);

                pointLightsPipeline->bindPipeline(cmd);
                pointLightsPipeline->bindDescriptorSets(
                    cmd, 0, std::array<vk::DescriptorSet, 2>{ set0.set, set1.set });
                cmd.draw(3, 1, 0, 0);  // fullscreen triangle

                O5MPipeline::end(cmd);
            });

        // 6. Tonemap: hdrFinal -> swapchain. This is also where M5's debug
        //    views are picked (data views before, scene views after tonemap).
        graph->addGraphicPass("tonemap",
            [hdrFinalInfo, backbufferInfo](O5MPassBuilder& builder) mutable {
                builder.read(hdrFinalInfo, TexRead::Sampled);
                builder.write(backbufferInfo, TexWrite::Present);
            },
            [backbufferInfo, extent, tonemapPipeline = tonemapPipeline.get(),
             set = tonemapSet](O5MRenderContext& context,
                               vk::raii::CommandBuffer& cmd) {
                O5MBeginInfo beginInfo{};
                beginInfo.colorViews = {
                    context.getImageView(backbufferInfo.handle)
                };
                beginInfo.extent = extent;
                O5MPipeline::begin(cmd, beginInfo);
                tonemapPipeline->bindPipeline(cmd);
                tonemapPipeline->bindDescriptorSet(cmd, set.set);
                cmd.draw(3, 1, 0, 0);  // fullscreen triangle
                O5MPipeline::end(cmd);
            });

        graph->compile();
        if (!runtimeGraphDumped) {
            graph->dump();
            runtimeGraphDumped = true;
        }
        return graph;
    };

    O5MDrawList visible;  // TODO(M1c): collection stage (see o5m_viewer)
    uint64_t frameCounter = 0;
    float elapsedSeconds = 0.0f;
    auto lastTime = std::chrono::high_resolution_clock::now();

    std::cout << "[ok] pbr_verify running (frames-in-flight=" << kInFlight
              << ") -- ESC to quit\n";

    while (!window.shouldClose()) {
        window.pollEvents();

        const auto now = std::chrono::high_resolution_clock::now();
        const float deltaTime =
            std::chrono::duration<float>(now - lastTime).count();
        lastTime = now;
        elapsedSeconds += deltaTime;

        if (window.takeResizeFlag()) {
            rebuildSwapchain();
            continue;
        }

        const uint32_t frame = static_cast<uint32_t>(frameCounter % kInFlight);
        (void)device.getDevice().waitForFences(*frameFences[frame], true,
                                              UINT64_MAX);

        auto [imageIndex, needsRebuild] = swapchain.acquire(imageAvailable[frame]);
        if (needsRebuild) {
            rebuildSwapchain();
            continue;
        }
        device.getDevice().resetFences(*frameFences[frame]);

        const float aspect = static_cast<float>(swapchain.getExtent().width) /
                             static_cast<float>(swapchain.getExtent().height);
        camera->setAspectRatio(aspect);
        world.update(deltaTime);

        {
            const glm::mat4 view = camera->getViewMatrix();
            const glm::mat4 projection = camera->getProjectionMatrix();
            const CameraUBO ubo{
                .view = view,
                .proj = projection,
                .camPos = glm::vec4(glm::vec3(glm::inverse(view)[3]), 1.0f),
                .params = { elapsedSeconds, aspect, camera->getNearPlane(),
                            camera->getFarPlane() },
            };
            void* mapped = cameraUBO[frame].second.mapMemory(0, vk::WholeSize);
            std::memcpy(mapped, &ubo, sizeof(ubo));
            cameraUBO[frame].second.unmapMemory();
        }

        auto graph = buildGraph(imageIndex, frame, visible);
        graph->execute(commandBuffers[frame], *device.getQueue(),
                       &frameFences[frame], 0,
                       &imageAvailable[frame],
                       &renderFinishedPool[imageIndex]);

        // Last use of each persistent image in the runtime graph (mirror of
        // the pass declarations above). The next frame imports from here.
        sceneColorLayout = vk::ImageLayout::eShaderReadOnlyOptimal;   // lighting-points
        normalLayout = vk::ImageLayout::eShaderReadOnlyOptimal;       // lighting-points
        depthLayout = vk::ImageLayout::eShaderReadOnlyOptimal;        // lighting-points
        hdrColorLayout = vk::ImageLayout::eShaderReadOnlyOptimal;     // lighting-points
        hdrFinalLayout = vk::ImageLayout::eShaderReadOnlyOptimal;     // tonemap
        backbufferLayouts[imageIndex] = vk::ImageLayout::ePresentSrcKHR;  // exit

        // Baked inputs were only "General"/"ColorAttachment" right after the
        // bake; from the first runtime frame on the lighting pass samples
        // them, so they stay ShaderReadOnly.
        skyCubeLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        irradianceCubeLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        prefilteredCubeLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        brdfLutLayout = vk::ImageLayout::eShaderReadOnlyOptimal;

        if (!swapchain.present(*device.getQueue(), imageIndex,
                               renderFinishedPool[imageIndex])) {
            rebuildSwapchain();
        }

        ++frameCounter;
    }

    for (uint32_t i = 0; i < kInFlight; ++i) {
        (void)device.getDevice().waitForFences(*frameFences[i], true,
                                              UINT64_MAX);
    }
    device.getQueue().waitIdle();

    eventBus.removeEvent<O5MKeyboardEvent>(camKeyToken);
    eventBus.removeEvent<O5MMouseMovedEvent>(camMoveToken);
    eventBus.removeEvent<O5MMouseScrolledEvent>(camScrollToken);

    std::cout << "[ok] " << frameCounter << " frames rendered, clean exit\n";
    return 0;
}
