#ifndef O5M_RENDERER_UTIL_H
#define O5M_RENDERER_UTIL_H

#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <vulkan/vulkan.hpp>
#include <vulkan/vulkan_raii.hpp>

#include "RHI/O5MDescriptorAllocator.h"
#include "RHI/O5MDevice.h"

// Small helpers the renderers share.

// clamp-to-edge linear sampler: the one every G-buffer / HDR set samples with.
inline vk::raii::Sampler O5MMakeLinearSampler(O5MDevice& device) {
    vk::SamplerCreateInfo samplerInfo;
    samplerInfo.setMagFilter(vk::Filter::eLinear)
        .setMinFilter(vk::Filter::eLinear)
        .setMipmapMode(vk::SamplerMipmapMode::eLinear)
        .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeW(vk::SamplerAddressMode::eClampToEdge)
        .setMinLod(0.0f)
        .setMaxLod(0.0f);
    return vk::raii::Sampler(device.getDevice(), samplerInfo);
}

// DescriptorSetLayoutDesc only takes a braced list; this turns a runtime list
// of up to 16 entries into one.
template <std::size_t N>
DescriptorSetLayoutDesc O5MLayoutOf(const std::vector<BindingDesc>& bindings) {
    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return DescriptorSetLayoutDesc{bindings[I]...};
    }(std::make_index_sequence<N>{});
}

inline DescriptorSetLayoutDesc O5MMakeLayoutDesc(const std::vector<BindingDesc>& bindings) {
    constexpr size_t kMaxLayoutBindings = 16;
    if (bindings.empty() || bindings.size() > kMaxLayoutBindings)
        throw std::invalid_argument("O5MMakeLayoutDesc: 1.." +
                                    std::to_string(kMaxLayoutBindings) +
                                    " bindings supported, got " +
                                    std::to_string(bindings.size()));
    static constexpr DescriptorSetLayoutDesc (*const kBuilders[kMaxLayoutBindings])(
        const std::vector<BindingDesc>&) = {
        O5MLayoutOf<1>,  O5MLayoutOf<2>,  O5MLayoutOf<3>,  O5MLayoutOf<4>,
        O5MLayoutOf<5>,  O5MLayoutOf<6>,  O5MLayoutOf<7>,  O5MLayoutOf<8>,
        O5MLayoutOf<9>,  O5MLayoutOf<10>, O5MLayoutOf<11>, O5MLayoutOf<12>,
        O5MLayoutOf<13>, O5MLayoutOf<14>, O5MLayoutOf<15>, O5MLayoutOf<16>,
    };
    return kBuilders[bindings.size() - 1](bindings);
}

// Throws when `bindings` already has that number: a pass's own inputs and a
// culling strategy's list bindings share one set, so numbers must not collide.
inline void O5MCheckBindingFree(const std::vector<BindingDesc>& bindings, uint32_t binding) {
    for (const BindingDesc& b : bindings) {
        if (b.binding == binding)
            throw std::invalid_argument("descriptor binding " + std::to_string(binding) +
                                        " is used twice in one set");
    }
}

#endif // !O5M_RENDERER_UTIL_H
