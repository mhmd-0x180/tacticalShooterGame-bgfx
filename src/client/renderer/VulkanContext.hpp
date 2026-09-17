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
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <vector>
#include <cstdint>
#include <string>

namespace client::renderer {

struct QueueFamilyIndices {
    uint32_t graphicsFamily{UINT32_MAX};
    uint32_t computeFamily{UINT32_MAX};
    uint32_t presentFamily{UINT32_MAX};

    [[nodiscard]] bool IsComplete() const noexcept {
        return graphicsFamily != UINT32_MAX &&
               computeFamily != UINT32_MAX &&
               presentFamily != UINT32_MAX;
    }
};

struct SwapchainDetails {
    VkSwapchainKHR           swapchain{VK_NULL_HANDLE};
    VkFormat                 imageFormat{VK_FORMAT_UNDEFINED};
    VkColorSpaceKHR          colorSpace{VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    VkExtent2D               extent{0, 0};
    VkPresentModeKHR         presentMode{VK_PRESENT_MODE_FIFO_KHR};
    std::vector<VkImage>     images{};
    std::vector<VkImageView> imageViews{};
};

class VulkanContext {
public:
    VulkanContext() noexcept = default;
    ~VulkanContext() noexcept;

    // Non-copyable
    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    /// Initializes volk, Vulkan 1.3 Instance, SDL3 Surface, selects Discrete GPU,
    /// creates Device, VMA Allocator, Queues, and low-latency Mailbox Swapchain.
    bool Initialize(SDL_Window* window, const char* appName = "TacticalShooter") noexcept;

    /// Destroys resources and cleans up Vulkan context.
    void Shutdown() noexcept;

    /// Handles window resizing by re-creating swapchain with mailbox presentation mode.
    bool RecreateSwapchain(int width, int height) noexcept;

    /// Sets whether framerate is unlocked (VK_PRESENT_MODE_IMMEDIATE_KHR)
    /// or locked/vsynced (VK_PRESENT_MODE_MAILBOX_KHR / VK_PRESENT_MODE_FIFO_KHR).
    void SetUnlockedFps(bool unlocked) noexcept { m_unlockedFps = unlocked; }
    [[nodiscard]] bool IsFpsUnlocked() const noexcept { return m_unlockedFps; }

    [[nodiscard]] VkInstance GetInstance() const noexcept { return m_instance; }
    [[nodiscard]] VkPhysicalDevice GetPhysicalDevice() const noexcept { return m_physicalDevice; }
    [[nodiscard]] VkDevice GetDevice() const noexcept { return m_device; }
    [[nodiscard]] VmaAllocator GetAllocator() const noexcept { return m_allocator; }
    [[nodiscard]] VkSurfaceKHR GetSurface() const noexcept { return m_surface; }
    [[nodiscard]] const SwapchainDetails& GetSwapchain() const noexcept { return m_swapchain; }
    [[nodiscard]] const QueueFamilyIndices& GetQueueFamilies() const noexcept { return m_queueFamilies; }

    [[nodiscard]] VkQueue GetGraphicsQueue() const noexcept { return m_graphicsQueue; }
    [[nodiscard]] VkQueue GetComputeQueue() const noexcept { return m_computeQueue; }
    [[nodiscard]] VkQueue GetPresentQueue() const noexcept { return m_presentQueue; }

private:
    bool CreateInstance(const char* appName) noexcept;
    bool CreateSurface(SDL_Window* window) noexcept;
    bool PickPhysicalDevice() noexcept;
    bool CreateLogicalDevice() noexcept;
    bool CreateVmaAllocator() noexcept;
    bool CreateSwapchain(int width, int height) noexcept;
    void CleanupSwapchain() noexcept;

    QueueFamilyIndices FindQueueFamilies(VkPhysicalDevice device) const noexcept;

    VkInstance         m_instance{VK_NULL_HANDLE};
    VkSurfaceKHR       m_surface{VK_NULL_HANDLE};
    VkPhysicalDevice   m_physicalDevice{VK_NULL_HANDLE};
    VkDevice           m_device{VK_NULL_HANDLE};
    VmaAllocator       m_allocator{VK_NULL_HANDLE};

    QueueFamilyIndices m_queueFamilies{};
    VkQueue            m_graphicsQueue{VK_NULL_HANDLE};
    VkQueue            m_computeQueue{VK_NULL_HANDLE};
    VkQueue            m_presentQueue{VK_NULL_HANDLE};

    SwapchainDetails   m_swapchain{};
    SDL_Window*        m_window{nullptr};
    bool               m_unlockedFps{true};
};

} // namespace client::renderer
