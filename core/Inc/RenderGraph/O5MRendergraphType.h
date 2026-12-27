#ifndef O5M_RENDERGRAPH_TYPE_H
#define O5M_RENDERGRAPH_TYPE_H

#include <array>
#include <vector>
#include <string>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <stdexcept>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

class O5MRenderContext;
class O5MPassBuilder;

namespace O5MRendergraphNS {
    enum class TexRead  { Sampled, Storage, TransferSrc};
    // Present: render into the attachment, then LEAVE it in ePresentSrcKHR
    // after the pass (swapchain backbuffer output; generates an exit barrier)
    enum class TexWrite { ColorClear, ColorStore, Depth, Storage, TransferDst, Present }; //mind the difference with Color
    enum class TexRW    { Storage }; //Host or Device
    enum class BufRead  { Uniform, Storage, VertexIndex, Indirect, TransferSrc };
    enum class BufWrite { Storage, TransferDst, Uniform };

    enum class PassKind { Graphic, Compute };
    enum class ResourceKind { Buffer, Image };
    enum class ResourceSource { Created, Imported };
    
    //using TexHandle = std::uint32_t;
    //using BufHandle = std::uint32_t;

    // Note: keep these non-const, otherwise std::hash / unordered_map keys break.
    using ResourceHandle = std::uint32_t;
    using UseID = std::uint32_t;

    // Instance slots: hasHistory resources get TWO image/view instances
    // (ping-pong; current = frameIndex % 2, history = the other one).
    // Plain resources have one instance -- slot() maps every index to it,
    // so callers never need to branch on hasHistory.
    struct PhysicalResource {
        struct OwnedResource{
            std::array<vk::raii::Image, 2> image = { nullptr, nullptr };
            std::array<vk::raii::Buffer, 2> buffer = { nullptr, nullptr };
            std::array<vk::raii::ImageView, 2> view = { nullptr, nullptr };
            std::array<vk::raii::DeviceMemory, 2> memory = { nullptr, nullptr };
        };

        struct ImportedResource {
            // raw handles: the graph references but never owns them
            std::array<vk::Image, 2> image = { nullptr, nullptr };
            std::array<vk::ImageView, 2> view = { nullptr, nullptr };
            std::array<vk::Buffer, 2> buffer = { nullptr, nullptr };
        };

        bool hasHistory = false;

        ResourceKind kind;
        ResourceSource source;
        std::variant<OwnedResource, ImportedResource> resource;

        uint32_t slot(uint32_t instance) const {
            return hasHistory ? instance % 2 : 0;
        }

        vk::Image getImage(uint32_t instance = 0) {
            const uint32_t i = slot(instance);
            return source == ResourceSource::Imported
                ? std::get<ImportedResource>(resource).image[i]
                : std::get<OwnedResource>(resource).image[i];
        }

        vk::Buffer getBuffer(uint32_t instance = 0) {
            const uint32_t i = slot(instance);
            return source == ResourceSource::Imported
                ? std::get<ImportedResource>(resource).buffer[i]
                : std::get<OwnedResource>(resource).buffer[i];
        }

        vk::ImageView getView(uint32_t instance = 0) {
            const uint32_t i = slot(instance);
            return source == ResourceSource::Imported
                ? std::get<ImportedResource>(resource).view[i]
                : std::get<OwnedResource>(resource).view[i];
        }

        vk::DeviceMemory getMemory(void) {
            if (source == ResourceSource::Imported)
                 throw std::runtime_error("Imported resource does not own device memory.");
             return std::get<OwnedResource>(resource).memory[0];
        }
    };

    //Minimal handle auto-allocation: name interning.
    inline ResourceHandle internResourceName(const std::string& name) {
        static std::unordered_map<std::string, ResourceHandle> table; //name -> handle
        static uint32_t nextHandle = 0;

        auto [it, inserted] = table.try_emplace(name, nextHandle);
        if (inserted) ++nextHandle;
        return it->second;
    }

    inline UseID allocateUseID(void) {
        static uint32_t nextID = 0;
        return ++nextID;
    };

    struct BufferInfo {
        vk::DeviceSize size;
        vk::BufferUsageFlags usage;
    };

    struct ImageInfo {
        vk::Extent2D extent;
        vk::Format format;
        vk::ImageUsageFlags usage;
        vk::ImageLayout initalLayout = vk::ImageLayout::eUndefined;
        // Stage scope of whatever last touched an IMPORTED image outside this
        // graph; the first barrier baked for it starts from here. eTopOfPipe
        // (default) means "nothing to synchronize with", which is right for
        // images only this application's own submissions touch. A swapchain
        // image must name the acquire semaphore's wait stage instead: the
        // presentation engine's access is ordered only by that wait.
        vk::PipelineStageFlags initalStages = vk::PipelineStageFlagBits::eTopOfPipe;
    };

    //maybe we need to expose an api to create 'ResourceInfo' for user.
    struct ResourceInfo {
        bool hasHistory = false;

        std::string debugName;
        ResourceHandle handle;

        ResourceKind kind;
        ResourceSource source;
        uint32_t firstUse = UINT32_MAX;
        uint32_t lastUse = 0;

        std::variant<ImageInfo, BufferInfo> info;

        ResourceInfo(const ResourceInfo& other)
            : debugName(other.debugName),
              handle(other.handle),
              kind(other.kind),
              source(other.source),
              hasHistory(other.hasHistory),
              firstUse(other.firstUse),
              lastUse(other.lastUse),
              info(other.info) {}

        ResourceInfo(
            std::string& debugName,
            vk::Extent2D extent,
            vk::Format format,
            ResourceSource source = ResourceSource::Created
        )
            :debugName(debugName),
            handle(internResourceName(debugName)),
            kind(ResourceKind::Image), 
            source(source),
            info(ImageInfo{ extent, format, {},}) {}

        ResourceInfo(
            std::string& debugName,
            vk::DeviceSize size,
            ResourceSource source = ResourceSource::Created
        )
            : debugName(debugName),
            handle(internResourceName(debugName)), 
            kind(ResourceKind::Buffer), 
            source(source),
            info(BufferInfo{size, {},}) {}
    };

    inline ResourceKind declareKind(std::variant<TexRead, TexWrite, TexRW, BufRead, BufWrite> use) {
        return std::visit([](auto&& arg) -> ResourceKind {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<T, TexRead> || std::is_same_v<T, TexWrite> || std::is_same_v<T, TexRW>) {
                return ResourceKind::Image;
            } else {
                return ResourceKind::Buffer;
            }
        }, use);
    }

    //barrier got use this, wondering how
    struct SyncScope {
        vk::PipelineStageFlags stages;
        vk::AccessFlags access;
        vk::ImageLayout layout;
    };

    //bug: alot alot of bugs here, tired of write this, so do it later
    inline SyncScope fromUseToSyncScope(PassKind kind, std::variant<TexRead, TexWrite, TexRW, BufRead, BufWrite> use) {
        return std::visit([kind](auto&& arg) -> SyncScope {
            using T = std::decay_t<decltype(arg)>;
            if (kind == PassKind::Graphic) { 
                if constexpr (std::is_same_v<T, TexRead>) {
                    switch (arg) {
                    case TexRead::Sampled: return { vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eVertexShader, vk::AccessFlagBits::eShaderRead, vk::ImageLayout::eShaderReadOnlyOptimal };
                    case TexRead::Storage: return { vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eVertexShader, vk::AccessFlagBits::eShaderRead, vk::ImageLayout::eGeneral };
                    case TexRead::TransferSrc: return { vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferRead, vk::ImageLayout::eTransferSrcOptimal };
                    }
                } else if constexpr (std::is_same_v<T, TexWrite>) {
                    switch (arg) {
                    case TexWrite::ColorClear: return { vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite, vk::ImageLayout::eColorAttachmentOptimal };
                    case TexWrite::ColorStore: return { vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite, vk::ImageLayout::eColorAttachmentOptimal };
                    case TexWrite::Depth: return { vk::PipelineStageFlagBits::eEarlyFragmentTests | vk::PipelineStageFlagBits::eLateFragmentTests, vk::AccessFlagBits::eDepthStencilAttachmentRead | vk::AccessFlagBits::eDepthStencilAttachmentWrite, vk::ImageLayout::eDepthStencilAttachmentOptimal };
                    case TexWrite::Storage: return { vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eVertexShader, vk::AccessFlagBits::eShaderWrite, vk::ImageLayout::eGeneral };
                    case TexWrite::TransferDst: return { vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferWrite, vk::ImageLayout::eTransferDstOptimal };
                    // during the pass it is a normal color attachment; the
                    // transition to ePresentSrcKHR is an EXIT barrier added
                    // by compile() after the pass
                    case TexWrite::Present: return { vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite, vk::ImageLayout::eColorAttachmentOptimal };
                    }
                } else if constexpr (std::is_same_v<T, TexRW>) {
                    switch (arg) {
                    case TexRW::Storage: return { vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eVertexShader, vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite, vk::ImageLayout::eGeneral };
                    }
                } else if constexpr (std::is_same_v<T, BufRead>) {
                    switch (arg) {
                    case BufRead::Uniform: return { vk::PipelineStageFlagBits::eVertexShader | vk::PipelineStageFlagBits::eFragmentShader, vk::AccessFlagBits::eShaderRead, vk::ImageLayout::eUndefined };
                    case BufRead::Storage: return { vk::PipelineStageFlagBits::eVertexShader | vk::PipelineStageFlagBits::eFragmentShader, vk::AccessFlagBits::eShaderRead, vk::ImageLayout::eUndefined };
                    case BufRead::VertexIndex: return { vk::PipelineStageFlagBits::eVertexInput, vk::AccessFlagBits::eIndexRead | vk::AccessFlagBits::eVertexAttributeRead, vk::ImageLayout::eUndefined };
                    case BufRead::Indirect: return { vk::PipelineStageFlagBits::eDrawIndirect, vk::AccessFlagBits::eIndirectCommandRead, vk::ImageLayout::eUndefined };
                    case BufRead::TransferSrc: return { vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferRead, vk::ImageLayout::eUndefined };
                    }
                } else if constexpr (std::is_same_v<T, BufWrite>) {
                    switch (arg) {
                    case BufWrite::Storage: return { vk::PipelineStageFlagBits::eVertexShader | vk::PipelineStageFlagBits::eFragmentShader, vk::AccessFlagBits::eShaderWrite, vk::ImageLayout::eUndefined };
                    case BufWrite::TransferDst: return { vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferWrite, vk::ImageLayout::eUndefined };
                    case BufWrite::Uniform: throw std::runtime_error("Graphic pass should not write UBO.");
                    }
                }
            } else if (kind == PassKind::Compute) { 
                if constexpr (std::is_same_v<T, TexRead>) {
                    switch (arg) {
                    case TexRead::Sampled: return { vk::PipelineStageFlagBits::eComputeShader, vk::AccessFlagBits::eShaderRead, vk::ImageLayout::eShaderReadOnlyOptimal };
                    case TexRead::Storage: return { vk::PipelineStageFlagBits::eComputeShader, vk::AccessFlagBits::eShaderRead, vk::ImageLayout::eGeneral };
                    case TexRead::TransferSrc: return { vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferRead, vk::ImageLayout::eTransferSrcOptimal };
                    }
                } else if constexpr (std::is_same_v<T, TexWrite>) {
                    switch (arg) {
                    case TexWrite::ColorClear: return { vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::AccessFlagBits::eColorAttachmentWrite | vk::AccessFlagBits::eColorAttachmentRead, vk::ImageLayout::eColorAttachmentOptimal };
                    case TexWrite::ColorStore: return { vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::AccessFlagBits::eColorAttachmentWrite | vk::AccessFlagBits::eColorAttachmentRead, vk::ImageLayout::eColorAttachmentOptimal };
                    case TexWrite::Depth: return { vk::PipelineStageFlagBits::eEarlyFragmentTests | vk::PipelineStageFlagBits::eLateFragmentTests, vk::AccessFlagBits::eDepthStencilAttachmentWrite, vk::ImageLayout::eDepthStencilAttachmentOptimal };
                    case TexWrite::Storage: return { vk::PipelineStageFlagBits::eComputeShader, vk::AccessFlagBits::eShaderWrite, vk::ImageLayout::eGeneral };
                    case TexWrite::TransferDst: return { vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferWrite, vk::ImageLayout::eTransferDstOptimal };
                    }
                } else if constexpr (std::is_same_v<T, TexRW>) {
                    switch (arg) {
                    case TexRW::Storage: return {vk::PipelineStageFlagBits::eComputeShader, vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite, vk::ImageLayout::eGeneral };
                    }
                } else if constexpr (std::is_same_v<T, BufRead>) {
                    switch (arg) {
                    case BufRead::Storage: return { vk::PipelineStageFlagBits::eComputeShader, vk::AccessFlagBits::eShaderRead, vk::ImageLayout::eUndefined };
                    case BufRead::Indirect: return { vk::PipelineStageFlagBits::eDrawIndirect, vk::AccessFlagBits::eIndirectCommandRead, vk::ImageLayout::eUndefined };
                    case BufRead::TransferSrc: return { vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferRead, vk::ImageLayout::eUndefined };
                    case BufRead::Uniform: return { vk::PipelineStageFlagBits::eComputeShader, vk::AccessFlagBits::eShaderRead, vk::ImageLayout::eUndefined };
                    case BufRead::VertexIndex: throw std::runtime_error("Compute pass cannot use vertex/index buffer.");
                    }
                } else if constexpr (std::is_same_v<T, BufWrite>) {
                    switch (arg) {
                    case BufWrite::Storage: return { vk::PipelineStageFlagBits::eComputeShader, vk::AccessFlagBits::eShaderWrite, vk::ImageLayout::eUndefined };
                    case BufWrite::Uniform: throw std::runtime_error("Compute pass cannot write UBO.");
                    case BufWrite::TransferDst: return { vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferWrite, vk::ImageLayout::eUndefined };
                    }
                }
            }
        }, use);
    }

    
    //I though maybe I can encode this in handle, 
    //but it's public interface so we better expose error in compile time.
    //anyway, we go with variant
    struct UseDecl {
        UseID id;

        ResourceHandle handle; 
        //auto-allocated from debugName, don't fill it by hand
        std::variant<TexRead, TexWrite, TexRW, BufRead, BufWrite> use;

        //e.g. builder.read({"sceneColor", TexRead::Sampled})
        UseDecl(ResourceInfo resourceHandle,
                std::variant<TexRead, TexWrite, TexRW, BufRead, BufWrite> u):
            handle(resourceHandle.handle), use(std::move(u)), id(allocateUseID()){
                //store the resourceUse Info
            }
    };

    //bug: now if we input Buf.. won't throw an error
    inline vk::ImageUsageFlags toImageUsage(std::variant<TexRead, TexWrite, TexRW, BufRead, BufWrite> use) {
        return std::visit([](auto&& arg) -> vk::ImageUsageFlags {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<T, TexRead>) {
                switch (arg) {
                    case TexRead::Sampled: return vk::ImageUsageFlagBits::eSampled;
                    case TexRead::Storage: return vk::ImageUsageFlagBits::eStorage;
                    case TexRead::TransferSrc: return vk::ImageUsageFlagBits::eTransferSrc;
                }
            } else if constexpr (std::is_same_v<T, TexWrite>) {
                switch (arg) {
                case TexWrite::ColorClear: return vk::ImageUsageFlagBits::eColorAttachment;
                case TexWrite::ColorStore: return vk::ImageUsageFlagBits::eColorAttachment;
                case TexWrite::Depth: return vk::ImageUsageFlagBits::eDepthStencilAttachment;
                case TexWrite::Storage: return vk::ImageUsageFlagBits::eStorage;
                case TexWrite::TransferDst: return vk::ImageUsageFlagBits::eTransferDst;
                case TexWrite::Present: return vk::ImageUsageFlagBits::eColorAttachment;
                }
            } else {
                return vk::ImageUsageFlagBits::eStorage;
            }
        }, use);
    }

    //bug: now if we input Tex.. won't throw an error
    inline vk::BufferUsageFlags toBufferUsage (std::variant<TexRead, TexWrite, TexRW, BufRead, BufWrite> use) {
        return std::visit([](auto&& arg) -> vk::BufferUsageFlags {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<T, BufRead>) {
                switch (arg) {
                    case BufRead::Uniform: return vk::BufferUsageFlagBits::eUniformBuffer;
                    case BufRead::Storage: return vk::BufferUsageFlagBits::eStorageBuffer;
                    case BufRead::VertexIndex: return vk::BufferUsageFlagBits::eVertexBuffer | vk::BufferUsageFlagBits::eIndexBuffer;
                    case BufRead::Indirect: return vk::BufferUsageFlagBits::eIndirectBuffer;
                    case BufRead::TransferSrc: return vk::BufferUsageFlagBits::eTransferSrc;
                }
            } else if constexpr (std::is_same_v<T, BufWrite>) {
                switch (arg) {
                    case BufWrite::Storage: return vk::BufferUsageFlagBits::eStorageBuffer;
                    case BufWrite::TransferDst: return vk::BufferUsageFlagBits::eTransferDst;
                    case BufWrite::Uniform: return vk::BufferUsageFlagBits::eUniformBuffer;
                }
            }
        }, use);
    }

    struct BarrierState {
        ResourceHandle handle;

        SyncScope from;
        SyncScope to;

        // true: this barrier targets the OTHER ping-pong instance, i.e. the
        // one the PREVIOUS frame produced (a history read)
        bool historySide = false;
    };

    struct PassDesc {
        struct Compiled {
            // Two plans baked by compile() from a two-round simulation:
            //   round 0: cold start from initial states  -> firstFrameBarrier
            //   round 1: continues round 0's end states  -> steadyBarrier
            // execute(frameIndex) replays firstFrameBarrier for frame 0 and
            // steadyBarrier for every later frame; steady state repeats.
            std::vector<BarrierState> firstFrameBarrier;
            std::vector<BarrierState> steadyBarrier;
            // barriers emitted AFTER the pass body (currently only Present:
            // color attachment -> ePresentSrcKHR)
            std::vector<BarrierState> firstFrameExitBarrier;
            std::vector<BarrierState> steadyExitBarrier;
        } compiled; //this will be filled after "compile"

        const std::string debugName;

        PassKind kind;
        std::vector<UseDecl> reads;
        std::vector<UseDecl> writes;
        std::vector<UseDecl> readWrites;
        //for readHistory function, won't interfere with current resource dependency graph
        std::vector<UseDecl> readHistorys;
        std::function<void(O5MRenderContext&, vk::raii::CommandBuffer&)> executeFunc;
    };
};

#endif // !O5M_RENDERGRAPH_TYPE_H
