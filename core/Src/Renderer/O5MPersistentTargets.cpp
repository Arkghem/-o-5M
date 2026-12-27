#include "Renderer/O5MPersistentTargets.h"

#include <stdexcept>
#include <utility>

O5MPersistentTargetDesc O5MPersistentTargetDesc::color(std::string name, vk::Format format) {
    O5MPersistentTargetDesc desc;
    desc.name = std::move(name);
    desc.format = format;
    desc.usage = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled;
    return desc;
}

O5MPersistentTargetDesc O5MPersistentTargetDesc::depth(std::string name, vk::Format format) {
    O5MPersistentTargetDesc desc;
    desc.name = std::move(name);
    desc.format = format;
    desc.usage = vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled;
    desc.sampleAspect = vk::ImageAspectFlagBits::eDepth;
    desc.clear = vk::ClearValue(vk::ClearDepthStencilValue{1.0f, 0u});
    return desc;
}

O5MPersistentTarget::O5MPersistentTarget(O5MPersistentTargetDesc desc)
    : m_desc(std::move(desc)) {
    if (m_desc.name.empty())
        throw std::invalid_argument("O5MPersistentTarget: name must not be empty");
    if (m_desc.format == vk::Format::eUndefined)
        throw std::invalid_argument("O5MPersistentTarget '" + m_desc.name + "': format is undefined");
}

void O5MPersistentTarget::allocate(O5MDevice& device, vk::Extent2D swapchainExtent) {
    // Teardown order matters for RAII handles: views, then image, then memory.
    m_frameInfo.reset();
    m_sampleView = nullptr;
    m_view = nullptr;
    m_image = nullptr;
    m_memory = nullptr;

    m_extent = m_desc.swapchainSized ? swapchainExtent : m_desc.extent;
    if (m_extent.width == 0 || m_extent.height == 0)
        throw std::invalid_argument("O5MPersistentTarget '" + m_desc.name +
                                    "': zero-sized extent");

    auto [image, memory] = device.createImage2D(
        m_desc.format, m_extent, 1, vk::ImageTiling::eOptimal, m_desc.usage,
        vk::MemoryPropertyFlagBits::eDeviceLocal);
    m_image = std::move(image);
    m_memory = std::move(memory);
    m_view = device.createImageView2D(*m_image, m_desc.format);
    if (m_desc.sampleAspect) {
        m_sampleView = device.createImageView2D(*m_image, m_desc.format, m_desc.sampleAspect);
    }
    // A fresh image has never been touched: its first barrier starts from eUndefined.
    m_layout = vk::ImageLayout::eUndefined;
}

vk::ImageView O5MPersistentTarget::sampleView(void) const {
    // The desc decides whether a sample view exists, so it is the truth to test.
    return m_desc.sampleAspect ? vk::ImageView(*m_sampleView) : vk::ImageView(*m_view);
}

ResourceInfo& O5MPersistentTarget::frameInfo(void) {
    if (!m_frameInfo)
        throw std::logic_error("O5MPersistentTarget '" + m_desc.name +
                               "': not imported into a graph this frame");
    return *m_frameInfo;
}

O5MPersistentTargets::O5MPersistentTargets(O5MDevice& device, vk::Extent2D swapchainExtent)
    : m_device(device), m_swapchainExtent(swapchainExtent) {}

O5MPersistentTarget& O5MPersistentTargets::add(O5MPersistentTargetDesc desc) {
    if (m_targets.contains(desc.name))
        throw std::invalid_argument("O5MPersistentTargets: duplicate target '" + desc.name + "'");

    // Build and allocate first so a failure leaves nothing half-registered.
    // (new, not make_unique: the constructor is private to this class.)
    std::unique_ptr<O5MPersistentTarget> target(new O5MPersistentTarget(std::move(desc)));
    target->allocate(m_device, m_swapchainExtent);
    const std::string& name = target->name();
    auto [it, inserted] = m_targets.try_emplace(name, std::move(target));
    if (!inserted)
        throw std::invalid_argument("O5MPersistentTargets: duplicate target '" + name + "'");
    return *it->second;
}

O5MPersistentTarget& O5MPersistentTargets::at(const std::string& name) {
    const auto it = m_targets.find(name);
    if (it == m_targets.end())
        throw std::out_of_range("O5MPersistentTargets: no target named '" + name + "'");
    return *it->second;
}

O5MPersistentTarget* O5MPersistentTargets::find(const std::string& name) {
    const auto it = m_targets.find(name);
    return it == m_targets.end() ? nullptr : it->second.get();
}

const O5MPersistentTarget& O5MPersistentTargets::at(const std::string& name) const {
    return const_cast<O5MPersistentTargets*>(this)->at(name);
}

const O5MPersistentTarget* O5MPersistentTargets::find(const std::string& name) const {
    return const_cast<O5MPersistentTargets*>(this)->find(name);
}

void O5MPersistentTargets::addResizeHook(std::function<void()> hook) {
    if (!hook)
        throw std::invalid_argument("O5MPersistentTargets: null resize hook");
    m_resizeHooks.push_back(std::move(hook));
}

void O5MPersistentTargets::recreate(vk::Extent2D swapchainExtent) {
    m_swapchainExtent = swapchainExtent;
    // Every target is reallocated before any hook runs: hooks may reference
    // several targets (descriptor sets binding a whole G-buffer).
    for (auto& [name, target] : m_targets) {
        if (target->m_desc.swapchainSized)
            target->allocate(m_device, swapchainExtent);
    }
    for (const auto& hook : m_resizeHooks)
        hook();
}

ResourceInfo& O5MPersistentTargets::import(O5MRendergraph& graph, const std::string& name) {
    O5MPersistentTarget& target = at(name);
    std::string debugName = target.m_desc.name;   // ResourceInfo interns a non-const lvalue
    target.m_frameInfo.emplace(debugName, target.m_extent, target.m_desc.format,
                               ResourceSource::Imported);
    graph.importTexture(target.m_desc.name, *target.m_image, *target.m_view,
                        target.m_desc.format, target.m_extent, target.m_desc.usage,
                        target.m_layout);
    return *target.m_frameInfo;
}

void O5MPersistentTargets::syncLayouts(const O5MRendergraph& graph) {
    // Consumes this frame's declarations: a target that was not imported into
    // `graph` keeps its layout (nothing touched it) and must not be asked for.
    for (auto& [name, target] : m_targets) {
        if (!target->m_frameInfo)
            continue;
        target->m_layout = graph.finalLayout(target->m_frameInfo->handle);
        target->m_frameInfo.reset();
    }
}

vk::Format O5MPersistentTargets::pickDepthFormat(const vk::raii::PhysicalDevice& physicalDevice) {
    const vk::Format candidates[] = {
        vk::Format::eD32SfloatS8Uint,
        vk::Format::eD24UnormS8Uint,
        vk::Format::eD32Sfloat,
    };
    const vk::FormatFeatureFlags required =
        vk::FormatFeatureFlagBits::eDepthStencilAttachment | vk::FormatFeatureFlagBits::eSampledImage;
    for (const vk::Format format : candidates) {
        if (physicalDevice.getFormatProperties(format).optimalTilingFeatures & required)
            return format;
    }
    throw std::runtime_error("no depth/stencil format supports both attachment and sampled use");
}
