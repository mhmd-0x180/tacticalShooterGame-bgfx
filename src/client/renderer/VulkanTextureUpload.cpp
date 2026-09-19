#include "VulkanTextureUpload.hpp"

#include <cstring>
#include <iostream>

namespace client::renderer {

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
) noexcept {
    if (device == VK_NULL_HANDLE || allocator == VK_NULL_HANDLE ||
        cmdPool == VK_NULL_HANDLE || queue == VK_NULL_HANDLE ||
        width == 0 || height == 0 || !pixelData) {
        return false;
    }

    const VkDeviceSize imageSize = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height) * 4;

    // 1. Host-visible staging buffer
    VkBufferCreateInfo stagingBufInfo{};
    stagingBufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingBufInfo.size  = imageSize;
    stagingBufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
    stagingAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo stagingResult{};

    if (vmaCreateBuffer(allocator, &stagingBufInfo, &stagingAllocInfo, &stagingBuffer, &stagingAlloc, &stagingResult) != VK_SUCCESS || !stagingResult.pMappedData) {
        std::cerr << "[VulkanTextureUpload] Failed to allocate staging buffer." << std::endl;
        return false;
    }

    std::memcpy(stagingResult.pMappedData, pixelData, static_cast<size_t>(imageSize));
    vmaFlushAllocation(allocator, stagingAlloc, 0, imageSize);

    // 2. Allocate Device-Local Texture Image
    VkImageCreateInfo imgInfo{};
    imgInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType     = VK_IMAGE_TYPE_2D;
    imgInfo.format        = VK_FORMAT_R8G8B8A8_UNORM;
    imgInfo.extent.width  = width;
    imgInfo.extent.height = height;
    imgInfo.extent.depth  = 1;
    imgInfo.mipLevels     = 1;
    imgInfo.arrayLayers   = 1;
    imgInfo.samples       = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo devAllocInfo{};
    devAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    if (vmaCreateImage(allocator, &imgInfo, &devAllocInfo, &outImage, &outAllocation, nullptr) != VK_SUCCESS) {
        std::cerr << "[VulkanTextureUpload] Failed to allocate device-local VkImage." << std::endl;
        vmaDestroyBuffer(allocator, stagingBuffer, stagingAlloc);
        return false;
    }

    // 3. Command Buffer for Layout Transition & Copy
    VkCommandBufferAllocateInfo cmdAlloc{};
    cmdAlloc.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdAlloc.commandPool        = cmdPool;
    cmdAlloc.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdAlloc.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(device, &cmdAlloc, &cmd) != VK_SUCCESS) {
        vmaDestroyImage(allocator, outImage, outAllocation);
        vmaDestroyBuffer(allocator, stagingBuffer, stagingAlloc);
        return false;
    }

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &beginInfo);

    // Transition Undefined -> Transfer Dst
    VkImageMemoryBarrier barrier{};
    barrier.sType                           = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout                       = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout                       = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcAccessMask                   = 0;
    barrier.dstAccessMask                   = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.image                           = outImage;
    barrier.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel   = 0;
    barrier.subresourceRange.levelCount     = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount     = 1;

    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    VkBufferImageCopy copyRegion{};
    copyRegion.bufferOffset                = 0;
    copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copyRegion.imageSubresource.layerCount = 1;
    copyRegion.imageExtent                 = { width, height, 1 };

    vkCmdCopyBufferToImage(cmd, stagingBuffer, outImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

    // Transition Transfer Dst -> Shader Read Optimal
    barrier.oldLayout     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout     = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    vkEndCommandBuffer(cmd);

    VkSubmitInfo submitInfo{};
    submitInfo.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers    = &cmd;

    vkQueueSubmit(queue, 1, &submitInfo, VK_NULL_HANDLE);
    vkQueueWaitIdle(queue);

    vkFreeCommandBuffers(device, cmdPool, 1, &cmd);
    vmaDestroyBuffer(allocator, stagingBuffer, stagingAlloc);

    // 4. Create 2D Image View
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image                           = outImage;
    viewInfo.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format                          = VK_FORMAT_R8G8B8A8_UNORM;
    viewInfo.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel   = 0;
    viewInfo.subresourceRange.levelCount     = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount     = 1;

    if (vkCreateImageView(device, &viewInfo, nullptr, &outImageView) != VK_SUCCESS) {
        std::cerr << "[VulkanTextureUpload] Failed to create VkImageView." << std::endl;
        vmaDestroyImage(allocator, outImage, outAllocation);
        outImage = VK_NULL_HANDLE;
        outAllocation = VK_NULL_HANDLE;
        return false;
    }

    return true;
}

bool CreateDefaultWhiteTexture(
    VkDevice device,
    VmaAllocator allocator,
    VkCommandPool cmdPool,
    VkQueue queue,
    VkImage& outImage,
    VmaAllocation& outAllocation,
    VkImageView& outImageView
) noexcept {
    const uint32_t whitePixel = 0xFFFFFFFFu;
    return UploadTextureRGBA8(
        device,
        allocator,
        cmdPool,
        queue,
        &whitePixel,
        1,
        1,
        outImage,
        outAllocation,
        outImageView
    );
}

bool CreateDefaultFlatNormalTexture(
    VkDevice device,
    VmaAllocator allocator,
    VkCommandPool cmdPool,
    VkQueue queue,
    VkImage& outImage,
    VmaAllocation& outAllocation,
    VkImageView& outImageView
) noexcept {
    // 128, 128, 255, 255 = (0, 0, 1) flat surface normal in tangent space
    const uint32_t flatNormalPixel = 0xFFFF8080u; // Little-endian: R=128, G=128, B=255, A=255
    return UploadTextureRGBA8(
        device,
        allocator,
        cmdPool,
        queue,
        &flatNormalPixel,
        1,
        1,
        outImage,
        outAllocation,
        outImageView
    );
}

VkSampler CreateBilinearSampler(
    VkDevice device,
    VkSamplerAddressMode addressMode
) noexcept {
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType            = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter        = VK_FILTER_LINEAR;
    samplerInfo.minFilter        = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode       = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU     = addressMode;
    samplerInfo.addressModeV     = addressMode;
    samplerInfo.addressModeW     = addressMode;
    samplerInfo.mipLodBias       = 0.0f;
    samplerInfo.anisotropyEnable = VK_FALSE;
    samplerInfo.maxAnisotropy    = 1.0f;
    samplerInfo.compareEnable    = VK_FALSE;
    samplerInfo.minLod           = 0.0f;
    samplerInfo.maxLod           = 1.0f;
    samplerInfo.borderColor      = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;

    VkSampler sampler = VK_NULL_HANDLE;
    if (vkCreateSampler(device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS) {
        std::cerr << "[VulkanTextureUpload] Failed to create VkSampler." << std::endl;
        return VK_NULL_HANDLE;
    }
    return sampler;
}

VkDescriptorSet CreateMaterialDescriptorSet(
    VkDevice device,
    VkDescriptorPool descriptorPool,
    VkDescriptorSetLayout materialSetLayout,
    VkImageView albedoImageView,
    VkImageView normalImageView,
    VkSampler sampler
) noexcept {
    if (device == VK_NULL_HANDLE || descriptorPool == VK_NULL_HANDLE ||
        materialSetLayout == VK_NULL_HANDLE || albedoImageView == VK_NULL_HANDLE ||
        sampler == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }

    const VkImageView actualNormalView = (normalImageView != VK_NULL_HANDLE) ? normalImageView : albedoImageView;

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool     = descriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts        = &materialSetLayout;

    VkDescriptorSet descSet = VK_NULL_HANDLE;
    if (vkAllocateDescriptorSets(device, &allocInfo, &descSet) != VK_SUCCESS) {
        std::cerr << "[VulkanTextureUpload] Failed to allocate material descriptor set." << std::endl;
        return VK_NULL_HANDLE;
    }

    VkDescriptorImageInfo albedoInfo{};
    albedoInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    albedoInfo.imageView   = albedoImageView;
    albedoInfo.sampler     = sampler;

    VkDescriptorImageInfo normalInfo{};
    normalInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    normalInfo.imageView   = actualNormalView;
    normalInfo.sampler     = sampler;

    const VkWriteDescriptorSet writes[2] = {
        {
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            nullptr,
            descSet,
            0, // binding 0: uAlbedoMap
            0,
            1,
            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            &albedoInfo,
            nullptr,
            nullptr
        },
        {
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            nullptr,
            descSet,
            1, // binding 1: uNormalMap
            0,
            1,
            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            &normalInfo,
            nullptr,
            nullptr
        }
    };

    vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
    return descSet;
}

VkDescriptorSet CreateMaterialDescriptorSet(
    VkDevice device,
    VkDescriptorPool descriptorPool,
    VkDescriptorSetLayout materialSetLayout,
    VkImageView albedoImageView,
    VkSampler sampler
) noexcept {
    return CreateMaterialDescriptorSet(device, descriptorPool, materialSetLayout, albedoImageView, albedoImageView, sampler);
}

} // namespace client::renderer
