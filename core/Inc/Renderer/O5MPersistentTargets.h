#ifndef O5M_PERSISTENT_TARGETS_H
#define O5M_PERSISTENT_TARGETS_H

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDevice.h"
#include "RenderGraph/O5MRendergraph.h"

// What one persistent 2D attachment is. The render graph is rebuilt every
// frame and its Created resources die with it, so everything that outlives a
// frame lives in O5MPersistentTargets and is imported into each frame's graph.
struct O5MPersistentTargetDesc {
    std::string name;              // stable across frames: interned as the resource handle
    vk::Format format = vk::Format::eUndefined;
    vk::ImageUsageFlags usage;     // must cover every read a pass declares on it
    bool swapchainSized = true;    // follow the swapchain extent on rebuild
    vk::Extent2D extent{};         // only read when swapchainSized == false
    // Non-empty: allocate a second view holding only these aspects, for
    // sampling an attachment whose aspects must not be sampled together (the
    // depth of a depth/stencil target). Descriptors use that view.
    vk::ImageAspectFlags sampleAspect = {};
    vk::ClearValue clear =
        vk::ClearValue(vk::ClearColorValue(std::array<float, 4>{0.f, 0.f, 0.f, 1.f}));

    // A color attachment that can also be sampled (G-buffer channel, HDR target).
    static O5MPersistentTargetDesc color(std::string name, vk::Format format);
    // A depth/stencil attachment with a depth-only sample view, cleared to 1.0.
    static O5MPersistentTargetDesc depth(std::string name, vk::Format format);
};

class O5MPersistentTarget {
public:
    [[nodiscard]] const std::string& name(void) const { return m_desc.name; }
    [[nodiscard]] vk::Format format(void) const { return m_desc.format; }
    [[nodiscard]] vk::Extent2D extent(void) const { return m_extent; }
    [[nodiscard]] const vk::ClearValue& clear(void) const { return m_desc.clear; }
    [[nodiscard]] vk::Image image(void) const { return *m_image; }
    // View for descriptor writes: the sample-aspect view when the target has one.
    [[nodiscard]] vk::ImageView sampleView(void) const;
    // The layout the image is in right now; what the next import must claim.
    [[nodiscard]] vk::ImageLayout layout(void) const { return m_layout; }

    // This frame's declaration of the target. Refreshed by
    // O5MPersistentTargets::import(); valid until the next frame's import.
    [[nodiscard]] ResourceInfo& frameInfo(void);
    [[nodiscard]] bool importedThisFrame(void) const { return m_frameInfo.has_value(); }

private:
    friend class O5MPersistentTargets;
    explicit O5MPersistentTarget(O5MPersistentTargetDesc desc);

    void allocate(O5MDevice& device, vk::Extent2D swapchainExtent);

    O5MPersistentTargetDesc m_desc;
    vk::Extent2D m_extent{};
    vk::raii::Image m_image = nullptr;
    vk::raii::DeviceMemory m_memory = nullptr;
    vk::raii::ImageView m_view = nullptr;          // attachment view
    vk::raii::ImageView m_sampleView = nullptr;    // only when desc.sampleAspect is non-empty
    vk::ImageLayout m_layout = vk::ImageLayout::eUndefined;
    std::optional<ResourceInfo> m_frameInfo;
};

// Owns every attachment that outlives a frame, tracks the layout the graph
// leaves each one in, and recreates the swapchain-sized ones on resize.
class O5MPersistentTargets {
public:
    // swapchainExtent is what swapchain-sized targets are allocated at until
    // the first recreate(); pass the initial swapchain extent.
    explicit O5MPersistentTargets(O5MDevice& device, vk::Extent2D swapchainExtent);

    // Allocates immediately (load time only). Throws on a duplicate name.
    O5MPersistentTarget& add(O5MPersistentTargetDesc desc);
    O5MPersistentTarget& at(const std::string& name);     // throws std::out_of_range
    O5MPersistentTarget* find(const std::string& name);
    [[nodiscard]] const O5MPersistentTarget& at(const std::string& name) const;
    [[nodiscard]] const O5MPersistentTarget* find(const std::string& name) const;
    [[nodiscard]] size_t size(void) const { return m_targets.size(); }

    // Hooks run, in registration order, after every target has been
    // reallocated. The queue must be idle when recreate() runs (callers only
    // rebuild after swapchain.rebuild(), which waits): hooks rewrite
    // long-lived descriptor sets and refresh strategies such as
    // O5MLightCullingAlgorithm::updateInputs.
    void addResizeHook(std::function<void()> hook);
    void recreate(vk::Extent2D swapchainExtent);
    [[nodiscard]] vk::Extent2D swapchainExtent(void) const { return m_swapchainExtent; }

    // Stage 3: declares + imports the target into this frame's graph with the
    // layout it is really in. Call once per frame per target.
    ResourceInfo& import(O5MRendergraph& graph, const std::string& name);
    // Stage 4, after compile(): reads back the layout each imported target
    // ends the frame in, so the next frame's import tells the truth.
    void syncLayouts(const O5MRendergraph& graph);

    // Depth format query: D32S8, then D24S8, then D32 (macOS/MoltenVK order).
    static vk::Format pickDepthFormat(const vk::raii::PhysicalDevice& physicalDevice);

private:
    O5MDevice& m_device;
    vk::Extent2D m_swapchainExtent{};
    std::unordered_map<std::string, std::unique_ptr<O5MPersistentTarget>> m_targets;
    std::vector<std::function<void()>> m_resizeHooks;
};

#endif // !O5M_PERSISTENT_TARGETS_H
