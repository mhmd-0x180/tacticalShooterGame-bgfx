#pragma once

#include <volk.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include <vk_mem_alloc.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <cstdint>

namespace client::renderer {

/// Uploads 32-bit RGBA pixel data to a device-local Vulkan image and creates its 2D image view.
/// Stages via a host-visible VMA buffer, transitions UNDEFINED -> TRANSFER_DST -> SHADER_READ_ONLY_OPTIMAL,
/// and executes a one-time command on the provided queue.
bool UploadTextureRGBA8(
    VkDevice device,
    VmaAllocator allocator,
    VkCommandPool cmdPool,
    VkQueue queue,
    const void* pixelData,
    uint32_t width,
    uint32_t height,
    VkImage& outImage,
    VmaAllocation& outAllocation,
    VkImageView& outImageView
) noexcept;

/// Creates a persistent 1x1 default white (255, 255, 255, 255) texture resource for fallback sampling.
bool CreateDefaultWhiteTexture(
    VkDevice device,
    VmaAllocator allocator,
    VkCommandPool cmdPool,
    VkQueue queue,
    VkImage& outImage,
    VmaAllocation& outAllocation,
    VkImageView& outImageView
) noexcept;

/// Creates a persistent 1x1 default flat normal (128, 128, 255, 255) texture resource for fallback sampling.
bool CreateDefaultFlatNormalTexture(
    VkDevice device,
    VmaAllocator allocator,
    VkCommandPool cmdPool,
    VkQueue queue,
    VkImage& outImage,
    VmaAllocation& outAllocation,
    VkImageView& outImageView
) noexcept;

/// Creates a standard linear filtering sampler for material albedo textures.
VkSampler CreateBilinearSampler(
    VkDevice device,
    VkSamplerAddressMode addressMode = VK_SAMPLER_ADDRESS_MODE_REPEAT
) noexcept;

/// Creates and updates a single Descriptor Set 2 (Material Set) containing binding 0: uAlbedoMap, binding 1: uNormalMap.
VkDescriptorSet CreateMaterialDescriptorSet(
    VkDevice device,
    VkDescriptorPool descriptorPool,
    VkDescriptorSetLayout materialSetLayout,
    VkImageView albedoImageView,
    VkImageView normalImageView,
    VkSampler sampler
) noexcept;

/// Overload for backward compatibility / diffuse-only callers (binds albedo to binding 0 and normal to binding 1).
VkDescriptorSet CreateMaterialDescriptorSet(
    VkDevice device,
    VkDescriptorPool descriptorPool,
    VkDescriptorSetLayout materialSetLayout,
    VkImageView albedoImageView,
    VkSampler sampler
) noexcept;

} // namespace client::renderer
