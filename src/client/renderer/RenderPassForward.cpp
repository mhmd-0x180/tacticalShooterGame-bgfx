#include "RenderPassForward.hpp"
#include <iostream>
#include <array>

namespace client::renderer {

RenderPassForward::~RenderPassForward() noexcept {
    Shutdown();
}

bool RenderPassForward::Initialize(
    VkDevice device,
    VkFormat colorFormat,
    VkFormat depthFormat
) noexcept {
    m_device = device;

    // -------------------------------------------------------------------------
    // Attachment 0: Multisampled 4x Color (TRANSIENT, STORE_OP_DONT_CARE)
    // Lives strictly in high-speed tile / cache memory, resolved to swapchain.
    // -------------------------------------------------------------------------
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format         = colorFormat;
    colorAttachment.samples        = VK_SAMPLE_COUNT_4_BIT;
    colorAttachment.loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp        = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout    = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    // -------------------------------------------------------------------------
    // Attachment 1: Multisampled 4x Depth (TRANSIENT, STORE_OP_DONT_CARE)
    // -------------------------------------------------------------------------
    VkAttachmentDescription depthAttachment{};
    depthAttachment.format         = depthFormat;
    depthAttachment.samples        = VK_SAMPLE_COUNT_4_BIT;
    depthAttachment.loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp        = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout    = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    // -------------------------------------------------------------------------
    // Attachment 2: Resolve Color Target (VK_SAMPLE_COUNT_1_BIT)
    // Resolves 4x MSAA color samples directly into the 1x Swapchain present target.
    // -------------------------------------------------------------------------
    VkAttachmentDescription resolveAttachment{};
    resolveAttachment.format         = colorFormat;
    resolveAttachment.samples        = VK_SAMPLE_COUNT_1_BIT;
    resolveAttachment.loadOp         = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    resolveAttachment.storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
    resolveAttachment.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    resolveAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    resolveAttachment.initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    resolveAttachment.finalLayout    = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    // References
    VkAttachmentReference colorAttachmentRef{};
    colorAttachmentRef.attachment = 0;
    colorAttachmentRef.layout     = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference depthAttachmentRef{};
    depthAttachmentRef.attachment = 1;
    depthAttachmentRef.layout     = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference resolveAttachmentRef{};
    resolveAttachmentRef.attachment = 2;
    resolveAttachmentRef.layout     = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    // Subpass
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount    = 1;
    subpass.pColorAttachments       = &colorAttachmentRef;
    subpass.pDepthStencilAttachment = &depthAttachmentRef;
    subpass.pResolveAttachments     = &resolveAttachmentRef; // Direct subpass resolve

    // Subpass Synchronization Dependency
    VkSubpassDependency dependency{};
    dependency.srcSubpass    = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass    = 0;
    dependency.srcStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                               VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                               VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.srcAccessMask = 0;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                               VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    const std::array<VkAttachmentDescription, 3> attachments = {
        colorAttachment,
        depthAttachment,
        resolveAttachment
    };

    VkRenderPassCreateInfo renderPassInfo{};
    renderPassInfo.sType           = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
    renderPassInfo.pAttachments    = attachments.data();
    renderPassInfo.subpassCount    = 1;
    renderPassInfo.pSubpasses      = &subpass;
    renderPassInfo.dependencyCount = 1;
    renderPassInfo.pDependencies   = &dependency;

    if (vkCreateRenderPass(m_device, &renderPassInfo, nullptr, &m_renderPass) != VK_SUCCESS) {
        std::cerr << "[RenderPassForward] Failed to create 4x MSAA Forward+ RenderPass!" << std::endl;
        return false;
    }

    std::cout << "[RenderPassForward] Created 4x MSAA RenderPass with direct swapchain subpass resolve." << std::endl;
    return true;
}

void RenderPassForward::Shutdown() noexcept {
    if (m_renderPass != VK_NULL_HANDLE && m_device != VK_NULL_HANDLE) {
        vkDestroyRenderPass(m_device, m_renderPass, nullptr);
        m_renderPass = VK_NULL_HANDLE;
    }
}

bool RenderPassForward::CreateMsaaTargets(
    VmaAllocator allocator,
    VkExtent2D extent,
    VkFormat colorFormat,
    VkFormat depthFormat
) noexcept {
    DestroyMsaaTargets(allocator);

    m_msaaTargets.extent = extent;

    // 1. Transient 4x Multisampled Color Buffer
    {
        VkImageCreateInfo imageInfo{};
        imageInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.imageType     = VK_IMAGE_TYPE_2D;
        imageInfo.extent.width  = extent.width;
        imageInfo.extent.height = extent.height;
        imageInfo.extent.depth  = 1;
        imageInfo.mipLevels     = 1;
        imageInfo.arrayLayers   = 1;
        imageInfo.format        = colorFormat;
        imageInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        imageInfo.usage         = VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        imageInfo.samples       = VK_SAMPLE_COUNT_4_BIT;
        imageInfo.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage          = VMA_MEMORY_USAGE_GPU_ONLY;
        allocInfo.preferredFlags = VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT; // Zero physical memory cost on tile GPUs

        if (vmaCreateImage(allocator, &imageInfo, &allocInfo,
                           &m_msaaTargets.colorImage,
                           &m_msaaTargets.colorAllocation,
                           nullptr) != VK_SUCCESS) {
            std::cerr << "[RenderPassForward] Failed to allocate transient 4x MSAA Color Image!" << std::endl;
            return false;
        }

        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image                           = m_msaaTargets.colorImage;
        viewInfo.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format                          = colorFormat;
        viewInfo.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel   = 0;
        viewInfo.subresourceRange.levelCount     = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount     = 1;

        if (vkCreateImageView(m_device, &viewInfo, nullptr, &m_msaaTargets.colorImageView) != VK_SUCCESS) {
            std::cerr << "[RenderPassForward] Failed to create 4x MSAA Color ImageView!" << std::endl;
            return false;
        }
    }

    // 2. Transient 4x Multisampled Depth Buffer
    {
        VkImageCreateInfo imageInfo{};
        imageInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.imageType     = VK_IMAGE_TYPE_2D;
        imageInfo.extent.width  = extent.width;
        imageInfo.extent.height = extent.height;
        imageInfo.extent.depth  = 1;
        imageInfo.mipLevels     = 1;
        imageInfo.arrayLayers   = 1;
        imageInfo.format        = depthFormat;
        imageInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        imageInfo.usage         = VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        imageInfo.samples       = VK_SAMPLE_COUNT_4_BIT;
        imageInfo.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage          = VMA_MEMORY_USAGE_GPU_ONLY;
        allocInfo.preferredFlags = VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;

        if (vmaCreateImage(allocator, &imageInfo, &allocInfo,
                           &m_msaaTargets.depthImage,
                           &m_msaaTargets.depthAllocation,
                           nullptr) != VK_SUCCESS) {
            std::cerr << "[RenderPassForward] Failed to allocate transient 4x MSAA Depth Image!" << std::endl;
            return false;
        }

        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image                           = m_msaaTargets.depthImage;
        viewInfo.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format                          = depthFormat;
        viewInfo.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_DEPTH_BIT;
        viewInfo.subresourceRange.baseMipLevel   = 0;
        viewInfo.subresourceRange.levelCount     = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount     = 1;

        if (vkCreateImageView(m_device, &viewInfo, nullptr, &m_msaaTargets.depthImageView) != VK_SUCCESS) {
            std::cerr << "[RenderPassForward] Failed to create 4x MSAA Depth ImageView!" << std::endl;
            return false;
        }
    }

    return true;
}

void RenderPassForward::DestroyMsaaTargets(VmaAllocator allocator) noexcept {
    if (m_device != VK_NULL_HANDLE) {
        if (m_msaaTargets.colorImageView != VK_NULL_HANDLE) {
            vkDestroyImageView(m_device, m_msaaTargets.colorImageView, nullptr);
            m_msaaTargets.colorImageView = VK_NULL_HANDLE;
        }
        if (m_msaaTargets.depthImageView != VK_NULL_HANDLE) {
            vkDestroyImageView(m_device, m_msaaTargets.depthImageView, nullptr);
            m_msaaTargets.depthImageView = VK_NULL_HANDLE;
        }
    }

    if (allocator != VK_NULL_HANDLE) {
        if (m_msaaTargets.colorImage != VK_NULL_HANDLE) {
            vmaDestroyImage(allocator, m_msaaTargets.colorImage, m_msaaTargets.colorAllocation);
            m_msaaTargets.colorImage      = VK_NULL_HANDLE;
            m_msaaTargets.colorAllocation = VK_NULL_HANDLE;
        }
        if (m_msaaTargets.depthImage != VK_NULL_HANDLE) {
            vmaDestroyImage(allocator, m_msaaTargets.depthImage, m_msaaTargets.depthAllocation);
            m_msaaTargets.depthImage      = VK_NULL_HANDLE;
            m_msaaTargets.depthAllocation = VK_NULL_HANDLE;
        }
    }
}

VkPipelineMultisampleStateCreateInfo RenderPassForward::CreateMultisampleState4x(
    bool sampleShadingEnable,
    float minSampleShading
) noexcept {
    VkPipelineMultisampleStateCreateInfo msInfo{};
    msInfo.sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    msInfo.rasterizationSamples = VK_SAMPLE_COUNT_4_BIT;
    msInfo.sampleShadingEnable  = sampleShadingEnable ? VK_TRUE : VK_FALSE;
    msInfo.minSampleShading     = minSampleShading;
    msInfo.pSampleMask          = nullptr;
    msInfo.alphaToCoverageEnable = VK_FALSE;
    msInfo.alphaToOneEnable      = VK_FALSE;
    return msInfo;
}

} // namespace client::renderer
