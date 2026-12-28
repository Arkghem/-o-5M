#define VULKAN_HPP_NO_STRUCT_CONSTRUCTORS

#include "Resources/O5MTextureResource.h"
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <tuple>
#include <vector>

namespace {

float srgbChannelToLinear(const uint8_t value) {
    const float c = static_cast<float>(value) / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

uint8_t linearToSrgbChannel(const float linear) {
    const float l = std::clamp(linear, 0.0f, 1.0f);
    const float c = l <= 0.0031308f ? l * 12.92f
                                    : 1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::lround(c * 255.0f));
}

// Box-filter downsample of one RGBA8 level. sRGB base color is averaged in
// linear light so distant mips keep the right brightness.
void downsampleLevel(const uint8_t* src, uint32_t srcW, uint32_t srcH, uint8_t* dst,
                     uint32_t dstW, uint32_t dstH, bool srgb) {
    for (uint32_t y = 0; y < dstH; ++y) {
        const uint32_t y0 = std::min(2 * y, srcH - 1);
        const uint32_t y1 = std::min(2 * y + 1, srcH - 1);
        for (uint32_t x = 0; x < dstW; ++x) {
            const uint32_t x0 = std::min(2 * x, srcW - 1);
            const uint32_t x1 = std::min(2 * x + 1, srcW - 1);
            for (uint32_t c = 0; c < 4; ++c) {
                if (srgb && c < 3) {
                    float sum = 0.0f;
                    for (uint32_t sy : {y0, y1})
                        for (uint32_t sx : {x0, x1})
                            sum += srgbChannelToLinear(src[(sy * srcW + sx) * 4 + c]);
                    dst[(y * dstW + x) * 4 + c] = linearToSrgbChannel(sum * 0.25f);
                } else {
                    uint32_t sum = 0;
                    for (uint32_t sy : {y0, y1})
                        for (uint32_t sx : {x0, x1})
                            sum += src[(sy * srcW + sx) * 4 + c];
                    dst[(y * dstW + x) * 4 + c] = static_cast<uint8_t>((sum + 2) / 4);
                }
            }
        }
    }
}

} // namespace

bool O5MTextureResource::doLoad(void) {
    if (getData() == nullptr || getSize() == 0 ||
        getSize() > static_cast<size_t>(std::numeric_limits<int>::max())) {
        return false;
    }

    int width = 0, height = 0, channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(
        static_cast<const stbi_uc*>(getData()),
        static_cast<int>(getSize()),
        &width, &height, &channels, STBI_rgb_alpha);

    if (!pixels) {
        return false;
    }

    m_width = static_cast<uint32_t>(width);
    m_height = static_cast<uint32_t>(height);
    m_channels = static_cast<uint32_t>(channels);

    const vk::Format format = getFormat();
    // Full mip chain: CPU box filter (after upload the texture is sampled with
    // a linear-mipmap sampler, so distant surfaces stay stable and clean).
    uint32_t mipLevels = 1;
    for (uint32_t size = std::max(m_width, m_height); size > 1; size >>= 1)
        ++mipLevels;

    std::vector<uint8_t> mipData;
    std::vector<vk::DeviceSize> mipOffsets;
    mipOffsets.reserve(mipLevels);
    mipData.reserve(static_cast<size_t>(m_width) * m_height * 4 * 4 / 3 + 16);
    mipOffsets.push_back(0);
    mipData.insert(mipData.end(), pixels, pixels + static_cast<size_t>(m_width) * m_height * 4);
    stbi_image_free(pixels);

    const bool srgb = m_colorSpace == O5MTextureColorSpace::Srgb;
    uint32_t levelW = m_width;
    uint32_t levelH = m_height;
    for (uint32_t level = 1; level < mipLevels; ++level) {
        const uint32_t nextW = std::max(1u, levelW >> 1);
        const uint32_t nextH = std::max(1u, levelH >> 1);
        const size_t prevOffset = static_cast<size_t>(mipOffsets[level - 1]);
        const size_t nextOffset = mipData.size();
        mipData.resize(nextOffset + static_cast<size_t>(nextW) * nextH * 4);
        downsampleLevel(mipData.data() + prevOffset, levelW, levelH, mipData.data() + nextOffset,
                        nextW, nextH, srgb);
        mipOffsets.push_back(static_cast<vk::DeviceSize>(nextOffset));
        levelW = nextW;
        levelH = nextH;
    }

    auto [stagingBuffer, stagingMemory] = m_device.createBuffer(
        mipData.size(), vk::BufferUsageFlagBits::eTransferSrc,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    void* dataStaging = stagingMemory.mapMemory(0, mipData.size());
    memcpy(dataStaging, mipData.data(), mipData.size());
    stagingMemory.unmapMemory();

    m_data = std::make_unique<TextureData>();
    std::tie(m_data->m_image, m_data->m_deviceMemory) = 
        m_device.createImage2D(
            format,
            {m_width, m_height},
            mipLevels,
            vk::ImageTiling::eOptimal,
            vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eSampled,
            vk::MemoryPropertyFlagBits::eDeviceLocal
        );
    m_device.copyBufferToImageMips(stagingBuffer, m_data->m_image, format, {m_width, m_height},
                                   mipLevels, mipOffsets);

    vk::ImageViewCreateInfo imageViewInfo {
        .image = *m_data->m_image,
        .viewType = vk::ImageViewType::e2D,
        .format = format,
        .subresourceRange = {
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .baseMipLevel = 0,
            .levelCount = mipLevels,
            .baseArrayLayer = 0,
            .layerCount = 1
        }
    };

    m_data->m_imageView = vk::raii::ImageView(m_device.getDevice(), imageViewInfo);

    return true;
}

void O5MTextureResource::doUnload(void) {
    if (isloaded()) {
        m_data.reset();
    }
}
