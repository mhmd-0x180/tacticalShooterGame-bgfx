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
#include <string_view>

namespace client::renderer {

// -----------------------------------------------------------------------------
// GPU Breadcrumb 64-bit Counter
// -----------------------------------------------------------------------------
struct GpuBreadcrumb {
    uint32_t stageId{0};
    uint32_t callId{0};
};

// Well-known pipeline stage IDs for breadcrumbs
namespace PipelineStageId {
    inline constexpr uint32_t NONE               = 0;
    inline constexpr uint32_t FRAME_BEGIN        = 1;
    inline constexpr uint32_t CLUSTER_CULL       = 2;
    inline constexpr uint32_t DEPTH_PREPASS      = 3;
    inline constexpr uint32_t FORWARD_OPAQUE     = 4;
    inline constexpr uint32_t FORWARD_TRANSPARENT= 5;
    inline constexpr uint32_t POST_PROCESS       = 6;
    inline constexpr uint32_t UI_OVERLAY         = 7;
    inline constexpr uint32_t FRAME_END          = 8;
}

[[nodiscard]] const char* GetStageName(uint32_t stageId) noexcept;

// -----------------------------------------------------------------------------
// Vulkan Debug Messenger
// -----------------------------------------------------------------------------
class VulkanDebugMessenger {
public:
    VulkanDebugMessenger() noexcept = default;
    ~VulkanDebugMessenger() noexcept;

    VulkanDebugMessenger(const VulkanDebugMessenger&) = delete;
    VulkanDebugMessenger& operator=(const VulkanDebugMessenger&) = delete;

    /// Sets up VkDebugUtilsMessengerEXT on the provided instance using volk.
    bool Initialize(VkInstance instance) noexcept;

    /// Destroys the debug messenger handle.
    void Shutdown() noexcept;

    /// Populates VkDebugUtilsMessengerCreateInfoEXT for use during vkCreateInstance.
    static void PopulateCreateInfo(VkDebugUtilsMessengerCreateInfoEXT& createInfo) noexcept;

    /// Static callback function that intercepts validation warnings and errors,
    /// filters out spam (loader notifications), and executes an immediate hard breakpoint
    /// on VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT.
    static VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
        VkDebugUtilsMessageTypeFlagsEXT messageType,
        const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
        void* pUserData
    ) noexcept;

    [[nodiscard]] bool IsInitialized() const noexcept { return m_messenger != VK_NULL_HANDLE; }
    [[nodiscard]] VkDebugUtilsMessengerEXT GetHandle() const noexcept { return m_messenger; }

private:
    VkInstance               m_instance{VK_NULL_HANDLE};
    VkDebugUtilsMessengerEXT m_messenger{VK_NULL_HANDLE};
};

// -----------------------------------------------------------------------------
// GPU Breadcrumbs Tracker
// -----------------------------------------------------------------------------
class GpuBreadcrumbs {
public:
    GpuBreadcrumbs() noexcept = default;
    ~GpuBreadcrumbs() noexcept;

    GpuBreadcrumbs(const GpuBreadcrumbs&) = delete;
    GpuBreadcrumbs& operator=(const GpuBreadcrumbs&) = delete;

    /// Allocates a host-visible, non-cached buffer holding GpuBreadcrumb (64-bit counter).
    /// Detects vkCmdWriteBufferMarkerAMD or sets up a host-visible staging buffer for vkCmdCopyBuffer fallback.
    bool Initialize(VkDevice device, VmaAllocator allocator, VkPhysicalDevice physicalDevice = VK_NULL_HANDLE) noexcept;

    /// Frees allocated buffer memory.
    void Shutdown() noexcept;

    /// Writes breadcrumb marker to command buffer.
    /// Uses vkCmdWriteBufferMarkerAMD if supported; otherwise uses staging vkCmdCopyBuffer fallback.
    void WriteMarker(VkCommandBuffer cmd, uint32_t stageId, uint32_t callId) noexcept;

    /// Reads the 64-bit breadcrumb counter from host-visible, non-cached memory without GPU sync.
    [[nodiscard]] GpuBreadcrumb ReadLastMarker() const noexcept;

    /// Checks if a VkResult indicates VK_ERROR_DEVICE_LOST. If lost, reads breadcrumb and logs the exact hung stage.
    bool CheckDeviceLost(VkResult result, const char* operationContext = nullptr) const noexcept;

    /// Dumps the last executed stage and call to stderr when a GPU hang is detected.
    void DumpBreadcrumbOnDeviceLost(const char* operationContext = nullptr) const noexcept;

    [[nodiscard]] bool HasAmdMarkerSupport() const noexcept { return m_pfnCmdWriteBufferMarkerAMD != nullptr; }
    [[nodiscard]] VkBuffer GetBuffer() const noexcept { return m_breadcrumbBuffer; }

private:
    VkDevice                      m_device{VK_NULL_HANDLE};
    VmaAllocator                  m_allocator{VK_NULL_HANDLE};

    // Primary host-visible, non-cached buffer (HOST_VISIBLE | HOST_COHERENT without HOST_CACHED)
    VkBuffer                      m_breadcrumbBuffer{VK_NULL_HANDLE};
    VmaAllocation                 m_breadcrumbAllocation{VK_NULL_HANDLE};
    volatile GpuBreadcrumb*       m_mappedBreadcrumb{nullptr};

    // AMD marker extension function pointer (if available)
    PFN_vkCmdWriteBufferMarkerAMD m_pfnCmdWriteBufferMarkerAMD{nullptr};

    // Staging ring buffer fallback for vkCmdCopyBuffer
    static constexpr size_t       STAGING_RING_SIZE = 4096;
    VkBuffer                      m_stagingBuffer{VK_NULL_HANDLE};
    VmaAllocation                 m_stagingAllocation{VK_NULL_HANDLE};
    GpuBreadcrumb*                m_mappedStaging{nullptr};
    uint32_t                      m_stagingIndex{0};
};

} // namespace client::renderer
