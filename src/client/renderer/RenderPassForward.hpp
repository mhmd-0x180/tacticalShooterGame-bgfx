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

// -----------------------------------------------------------------------------
// Multisampled Render Target Resources (Transient VRAM Allocations)
// -----------------------------------------------------------------------------
struct MsaaTargets {
    // 4x Multisampled Color (Transient Attachment)
    VkImage       colorImage{VK_NULL_HANDLE};
    VkImageView   colorImageView{VK_NULL_HANDLE};
    VmaAllocation colorAllocation{VK_NULL_HANDLE};

    // 4x Multisampled Depth (Transient Attachment)
    VkImage       depthImage{VK_NULL_HANDLE};
    VkImageView   depthImageView{VK_NULL_HANDLE};
    VmaAllocation depthAllocation{VK_NULL_HANDLE};

    VkExtent2D    extent{0, 0};
};

class RenderPassForward {
public:
    RenderPassForward() noexcept = default;
    ~RenderPassForward() noexcept;

    // Non-copyable
    RenderPassForward(const RenderPassForward&) = delete;
    RenderPassForward& operator=(const RenderPassForward&) = delete;

    /// Creates the Forward+ Vulkan RenderPass configured with:
    /// - Attachment 0: 4x Multisampled Color (TRANSIENT, STORE_OP_DONT_CARE)
    /// - Attachment 1: 4x Multisampled Depth (TRANSIENT, STORE_OP_DONT_CARE)
    /// - Attachment 2: 1x Resolve Color Attachment (STORE_OP_STORE -> directly into swapchain)
    bool Initialize(
        VkDevice device,
        VkFormat colorFormat,
        VkFormat depthFormat = VK_FORMAT_D32_SFLOAT
    ) noexcept;

    /// Destroys the Vulkan RenderPass.
    void Shutdown() noexcept;

    /// Allocates transient 4x MSAA Color and Depth buffers via VMA matching swapchain extent.
    bool CreateMsaaTargets(
        VmaAllocator allocator,
        VkExtent2D extent,
        VkFormat colorFormat,
        VkFormat depthFormat = VK_FORMAT_D32_SFLOAT
    ) noexcept;

    /// Destroys transient 4x MSAA Color and Depth buffers.
    void DestroyMsaaTargets(VmaAllocator allocator) noexcept;

    /// Creates standard Pipeline Multisample State configured for VK_SAMPLE_COUNT_4_BIT.
    [[nodiscard]] static VkPipelineMultisampleStateCreateInfo CreateMultisampleState4x(
        bool sampleShadingEnable = false,
        float minSampleShading = 0.2f
    ) noexcept;

    [[nodiscard]] VkRenderPass GetRenderPass() const noexcept { return m_renderPass; }
    [[nodiscard]] const MsaaTargets& GetMsaaTargets() const noexcept { return m_msaaTargets; }
    [[nodiscard]] VkSampleCountFlagBits GetSampleCount() const noexcept { return VK_SAMPLE_COUNT_4_BIT; }

private:
    VkDevice     m_device{VK_NULL_HANDLE};
    VkRenderPass m_renderPass{VK_NULL_HANDLE};
    MsaaTargets  m_msaaTargets{};
};

} // namespace client::renderer
