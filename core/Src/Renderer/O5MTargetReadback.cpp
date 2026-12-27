#include "Renderer/O5MTargetReadback.h"

#include <cstring>
#include <stdexcept>
#include <utility>

namespace {

uint32_t texelBytes(const vk::Format format) {
    switch (format) {
        case vk::Format::eR8G8B8A8Unorm:
        case vk::Format::eR8G8B8A8Srgb:
        case vk::Format::eB8G8R8A8Srgb:
        case vk::Format::eB8G8R8A8Unorm:
            return 4;
        case vk::Format::eR16G16B16A16Sfloat:
            return 8;
        case vk::Format::eR32G32B32A32Sfloat:
            return 16;
        default:
            throw std::invalid_argument("O5MTargetReadback: unsupported target format " +
                                        vk::to_string(format));
    }
}

} // namespace

O5MTargetReadback::O5MTargetReadback(O5MDevice& device, O5MPersistentTargets& targets,
                                     std::string targetName)
    : m_device(device), m_targets(targets), m_targetName(std::move(targetName)),
      m_bufferName("readback-" + m_targetName) {}

vk::Format O5MTargetReadback::format(void) const {
    return m_targets.at(m_targetName).format();
}

void O5MTargetReadback::ensureBuffer(const vk::Extent2D extent) {
    if (m_hasBuffer && m_extent.width == extent.width && m_extent.height == extent.height)
        return;
    m_staging = {nullptr, nullptr};
    m_hasBuffer = false;
    m_extent = extent;
    const vk::DeviceSize bytes =
        vk::DeviceSize(extent.width) * extent.height * texelBytes(format());
    m_staging = m_device.createBuffer(
        bytes, vk::BufferUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    m_hasBuffer = true;
}

bool O5MTargetReadback::addPass(O5MRendergraph& graph) {
    if (!m_requested)
        return false;
    m_requested = false;

    O5MPersistentTarget& target = m_targets.at(m_targetName);
    // Reuse the declaration when the frame already imported the target.
    ResourceInfo source = target.importedThisFrame() ? target.frameInfo()
                                                     : m_targets.import(graph, m_targetName);
    ensureBuffer(std::get<ImageInfo>(source.info).extent);

    const vk::DeviceSize bytes =
        vk::DeviceSize(m_extent.width) * m_extent.height * texelBytes(format());
    std::string bufferName = m_bufferName;
    ResourceInfo destination(bufferName, bytes, ResourceSource::Imported);
    graph.importBuffer(bufferName, *m_staging.first, bytes, vk::BufferUsageFlagBits::eTransferDst);
    // Nothing downstream reads the staging buffer: without this root the
    // copy pass is culled as dead and the read-back returns stale memory.
    graph.markOutput(destination.handle);

    const vk::Extent2D extent = m_extent;
    graph.addGraphicPass(
        "readback",
        [source, destination](O5MPassBuilder& builder) mutable {
            builder.read(source, TexRead::TransferSrc);
            builder.write(destination, BufWrite::TransferDst);
        },
        [source, destination, extent](O5MRenderContext& context,
                                      vk::raii::CommandBuffer& cmd) {
            vk::BufferImageCopy region;
            region.setBufferOffset(0)
                .setBufferRowLength(0)
                .setBufferImageHeight(0)
                .setImageSubresource(vk::ImageSubresourceLayers(
                    vk::ImageAspectFlagBits::eColor, 0, 0, 1))
                .setImageOffset(vk::Offset3D{0, 0, 0})
                .setImageExtent(vk::Extent3D{extent.width, extent.height, 1});
            // eTransferSrcOptimal is guaranteed here: compile() baked the barrier.
            cmd.copyImageToBuffer(context.getImage(source.handle),
                                  vk::ImageLayout::eTransferSrcOptimal,
                                  context.getBuffer(destination.handle), region);
        });
    return true;
}

std::vector<uint8_t> O5MTargetReadback::readTexels(void) const {
    if (!m_hasBuffer)
        return {};
    const vk::DeviceSize bytes =
        vk::DeviceSize(m_extent.width) * m_extent.height * texelBytes(format());
    std::vector<uint8_t> texels(static_cast<size_t>(bytes));
    const void* mapped = m_staging.second.mapMemory(0, vk::WholeSize);
    std::memcpy(texels.data(), mapped, static_cast<size_t>(bytes));
    m_staging.second.unmapMemory();
    return texels;
}
