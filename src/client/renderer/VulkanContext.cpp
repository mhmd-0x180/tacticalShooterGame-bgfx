#include "VulkanContext.hpp"

#include <iostream>
#include <vector>
#include <set>
#include <algorithm>
#include <cstring>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wshadow"
#endif

#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vk_mem_alloc.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace client::renderer {

VulkanContext::~VulkanContext() noexcept {
    Shutdown();
}

bool VulkanContext::Initialize(SDL_Window* window, const char* appName) noexcept {
    m_window = window;

    // 1. Initialize Volk function loader
    if (volkInitialize() != VK_SUCCESS) {
        std::cerr << "[VulkanContext] Failed to initialize volk!" << std::endl;
        return false;
    }

    // 2. Create Vulkan Instance
    if (!CreateInstance(appName)) {
        return false;
    }

    // 3. Create SDL3 Surface
    if (!CreateSurface(window)) {
        return false;
    }

    // 4. Select High-Performance Discrete GPU
    if (!PickPhysicalDevice()) {
        return false;
    }

    // 5. Create Logical Device & Queues
    if (!CreateLogicalDevice()) {
        return false;
    }

    // 6. Initialize VulkanMemoryAllocator (VMA)
    if (!CreateVmaAllocator()) {
        return false;
    }

    // 7. Initialize Low-Latency Mailbox Swapchain
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(window, &width, &height);
    if (!CreateSwapchain(width, height)) {
        return false;
    }

    std::cout << "[VulkanContext] Vulkan 1.3 pipeline initialized successfully with Mailbox presentation." << std::endl;
    return true;
}

void VulkanContext::Shutdown() noexcept {
    if (m_device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_device);
    }

    CleanupSwapchain();

    if (m_allocator != VK_NULL_HANDLE) {
        vmaDestroyAllocator(m_allocator);
        m_allocator = VK_NULL_HANDLE;
    }

    if (m_device != VK_NULL_HANDLE) {
        vkDestroyDevice(m_device, nullptr);
        m_device = VK_NULL_HANDLE;
    }

    if (m_surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
        m_surface = VK_NULL_HANDLE;
    }

    if (m_instance != VK_NULL_HANDLE) {
        vkDestroyInstance(m_instance, nullptr);
        m_instance = VK_NULL_HANDLE;
    }
}

bool VulkanContext::CreateInstance(const char* appName) noexcept {
    VkApplicationInfo appInfo{};
    appInfo.sType              = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName   = appName;
    appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.pEngineName        = "TacticalEngine";
    appInfo.engineVersion      = VK_MAKE_VERSION(1, 0, 0);
    appInfo.apiVersion         = VK_API_VERSION_1_3;

    // Fetch SDL3 required instance extensions
    Uint32 sdlExtCount = 0;
    const char* const* sdlExtensions = SDL_Vulkan_GetInstanceExtensions(&sdlExtCount);
    if (!sdlExtensions || sdlExtCount == 0) {
        std::cerr << "[VulkanContext] SDL_Vulkan_GetInstanceExtensions returned no extensions!" << std::endl;
        return false;
    }

    std::vector<const char*> extensions(sdlExtensions, sdlExtensions + sdlExtCount);

    VkInstanceCreateInfo createInfo{};
    createInfo.sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo        = &appInfo;
    createInfo.enabledExtensionCount   = static_cast<uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();

    if (vkCreateInstance(&createInfo, nullptr, &m_instance) != VK_SUCCESS) {
        std::cerr << "[VulkanContext] vkCreateInstance failed!" << std::endl;
        return false;
    }

    volkLoadInstance(m_instance);
    return true;
}

bool VulkanContext::CreateSurface(SDL_Window* window) noexcept {
    if (!SDL_Vulkan_CreateSurface(window, m_instance, nullptr, &m_surface)) {
        std::cerr << "[VulkanContext] SDL_Vulkan_CreateSurface failed: " << SDL_GetError() << std::endl;
        return false;
    }
    return true;
}

QueueFamilyIndices VulkanContext::FindQueueFamilies(VkPhysicalDevice device) const noexcept {
    QueueFamilyIndices indices;

    uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, nullptr);
    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, queueFamilies.data());

    for (uint32_t i = 0; i < queueFamilyCount; ++i) {
        const auto& q = queueFamilies[i];

        // Graphics queue
        if (q.queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            indices.graphicsFamily = i;
        }

        // Dedicated compute queue preference, fallback to any compute
        if (q.queueFlags & VK_QUEUE_COMPUTE_BIT) {
            if (indices.computeFamily == UINT32_MAX || !(q.queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
                indices.computeFamily = i;
            }
        }

        // Presentation queue
        VkBool32 presentSupport = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(device, i, m_surface, &presentSupport);
        if (presentSupport) {
            indices.presentFamily = i;
        }

        if (indices.IsComplete()) break;
    }

    return indices;
}

bool VulkanContext::PickPhysicalDevice() noexcept {
    uint32_t deviceCount = 0;
    vkEnumeratePhysicalDevices(m_instance, &deviceCount, nullptr);
    if (deviceCount == 0) {
        std::cerr << "[VulkanContext] No Vulkan-compatible physical devices found!" << std::endl;
        return false;
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(m_instance, &deviceCount, devices.data());

    VkPhysicalDevice discreteChoice = VK_NULL_HANDLE;
    VkPhysicalDevice fallbackChoice = VK_NULL_HANDLE;

    for (const auto& dev : devices) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(dev, &props);

        QueueFamilyIndices indices = FindQueueFamilies(dev);
        if (!indices.IsComplete()) continue;

        // Verify swapchain extension support
        uint32_t extCount = 0;
        vkEnumerateDeviceExtensionProperties(dev, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> availableExts(extCount);
        vkEnumerateDeviceExtensionProperties(dev, nullptr, &extCount, availableExts.data());

        bool swapchainSupported = false;
        for (const auto& ext : availableExts) {
            if (std::strcmp(ext.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
                swapchainSupported = true;
                break;
            }
        }
        if (!swapchainSupported) continue;

        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            discreteChoice = dev;
            std::cout << "[VulkanContext] Selected Discrete GPU: " << props.deviceName << std::endl;
            break;
        } else if (fallbackChoice == VK_NULL_HANDLE) {
            fallbackChoice = dev;
        }
    }

    m_physicalDevice = (discreteChoice != VK_NULL_HANDLE) ? discreteChoice : fallbackChoice;
    if (m_physicalDevice == VK_NULL_HANDLE) {
        std::cerr << "[VulkanContext] Failed to select a suitable GPU!" << std::endl;
        return false;
    }

    m_queueFamilies = FindQueueFamilies(m_physicalDevice);
    return true;
}

bool VulkanContext::CreateLogicalDevice() noexcept {
    std::set<uint32_t> uniqueFamilies = {
        m_queueFamilies.graphicsFamily,
        m_queueFamilies.computeFamily,
        m_queueFamilies.presentFamily
    };

    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    float queuePriority = 1.0f;

    for (uint32_t queueFamily : uniqueFamilies) {
        VkDeviceQueueCreateInfo queueInfo{};
        queueInfo.sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueInfo.queueFamilyIndex = queueFamily;
        queueInfo.queueCount       = 1;
        queueInfo.pQueuePriorities = &queuePriority;
        queueCreateInfos.push_back(queueInfo);
    }

    const std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME
    };

    VkPhysicalDeviceFeatures deviceFeatures{};
    deviceFeatures.samplerAnisotropy = VK_TRUE;

    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;

    VkDeviceCreateInfo createInfo{};
    createInfo.sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext                   = &features13;
    createInfo.queueCreateInfoCount    = static_cast<uint32_t>(queueCreateInfos.size());
    createInfo.pQueueCreateInfos       = queueCreateInfos.data();
    createInfo.enabledExtensionCount   = static_cast<uint32_t>(deviceExtensions.size());
    createInfo.ppEnabledExtensionNames = deviceExtensions.data();
    createInfo.pEnabledFeatures        = &deviceFeatures;

    if (vkCreateDevice(m_physicalDevice, &createInfo, nullptr, &m_device) != VK_SUCCESS) {
        std::cerr << "[VulkanContext] Failed to create logical device!" << std::endl;
        return false;
    }

    volkLoadDevice(m_device);

    vkGetDeviceQueue(m_device, m_queueFamilies.graphicsFamily, 0, &m_graphicsQueue);
    vkGetDeviceQueue(m_device, m_queueFamilies.computeFamily,  0, &m_computeQueue);
    vkGetDeviceQueue(m_device, m_queueFamilies.presentFamily,  0, &m_presentQueue);

    return true;
}

bool VulkanContext::CreateVmaAllocator() noexcept {
    VmaVulkanFunctions vmaFunctions{};
    vmaFunctions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    vmaFunctions.vkGetDeviceProcAddr   = vkGetDeviceProcAddr;

    VmaAllocatorCreateInfo allocatorInfo{};
    allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
    allocatorInfo.physicalDevice   = m_physicalDevice;
    allocatorInfo.device           = m_device;
    allocatorInfo.instance         = m_instance;
    allocatorInfo.pVulkanFunctions = &vmaFunctions;

    if (vmaCreateAllocator(&allocatorInfo, &m_allocator) != VK_SUCCESS) {
        std::cerr << "[VulkanContext] Failed to create VmaAllocator!" << std::endl;
        return false;
    }

    return true;
}

bool VulkanContext::CreateSwapchain(int width, int height) noexcept {
    VkSurfaceCapabilitiesKHR capabilities;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_physicalDevice, m_surface, &capabilities);

    // 1. Surface Format Selection (sRGB Color Space)
    uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_physicalDevice, m_surface, &formatCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(m_physicalDevice, m_surface, &formatCount, formats.data());

    VkSurfaceFormatKHR surfaceFormat = formats[0];
    for (const auto& fmt : formats) {
        if (fmt.format == VK_FORMAT_B8G8R8A8_SRGB && fmt.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            surfaceFormat = fmt;
            break;
        }
    }

    // 2. Presentation Mode Selection
    // - Unlocked FPS: VK_PRESENT_MODE_IMMEDIATE_KHR (uncapped framerate, zero V-blank wait, minimal input latency)
    // - Locked FPS:   VK_PRESENT_MODE_MAILBOX_KHR (tear-free triple buffering) or VK_PRESENT_MODE_FIFO_KHR (standard VSync)
    uint32_t presentModeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_physicalDevice, m_surface, &presentModeCount, nullptr);
    std::vector<VkPresentModeKHR> presentModes(presentModeCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(m_physicalDevice, m_surface, &presentModeCount, presentModes.data());

    VkPresentModeKHR chosenPresentMode = VK_PRESENT_MODE_FIFO_KHR; // Guaranteed baseline

    if (m_unlockedFps) {
        bool hasImmediate = false;
        for (const auto& mode : presentModes) {
            if (mode == VK_PRESENT_MODE_IMMEDIATE_KHR) {
                chosenPresentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
                hasImmediate = true;
                break;
            }
        }
        if (!hasImmediate) {
            for (const auto& mode : presentModes) {
                if (mode == VK_PRESENT_MODE_MAILBOX_KHR) {
                    chosenPresentMode = VK_PRESENT_MODE_MAILBOX_KHR;
                    break;
                }
            }
        }
    } else {
        for (const auto& mode : presentModes) {
            if (mode == VK_PRESENT_MODE_MAILBOX_KHR) {
                chosenPresentMode = VK_PRESENT_MODE_MAILBOX_KHR;
                break;
            }
        }
    }

    std::cout << "[VulkanContext] Swapchain Present Mode: "
              << (chosenPresentMode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "VK_PRESENT_MODE_IMMEDIATE_KHR (Unlocked / Zero VSync Latency)" :
                  chosenPresentMode == VK_PRESENT_MODE_MAILBOX_KHR   ? "VK_PRESENT_MODE_MAILBOX_KHR (VSync Locked to Refresh Rate)" :
                  chosenPresentMode == VK_PRESENT_MODE_FIFO_KHR      ? "VK_PRESENT_MODE_FIFO_KHR (VSync Locked to Refresh Rate)" :
                  "VK_PRESENT_MODE_OTHER")
              << std::endl;

    // 3. Swapchain Extent
    VkExtent2D extent;
    if (capabilities.currentExtent.width != UINT32_MAX) {
        extent = capabilities.currentExtent;
    } else {
        extent.width  = std::clamp(static_cast<uint32_t>(width),  capabilities.minImageExtent.width,  capabilities.maxImageExtent.width);
        extent.height = std::clamp(static_cast<uint32_t>(height), capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
    }

    // 4. Image Count (Triple buffering)
    uint32_t imageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0 && imageCount > capabilities.maxImageCount) {
        imageCount = capabilities.maxImageCount;
    }

    VkSwapchainCreateInfoKHR createInfo{};
    createInfo.sType            = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface          = m_surface;
    createInfo.minImageCount    = imageCount;
    createInfo.imageFormat      = surfaceFormat.format;
    createInfo.imageColorSpace  = surfaceFormat.colorSpace;
    createInfo.imageExtent      = extent;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage       = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    uint32_t queueIndices[] = { m_queueFamilies.graphicsFamily, m_queueFamilies.presentFamily };
    if (m_queueFamilies.graphicsFamily != m_queueFamilies.presentFamily) {
        createInfo.imageSharingMode      = VK_SHARING_MODE_CONCURRENT;
        createInfo.queueFamilyIndexCount = 2;
        createInfo.pQueueFamilyIndices   = queueIndices;
    } else {
        createInfo.imageSharingMode      = VK_SHARING_MODE_EXCLUSIVE;
    }

    createInfo.preTransform   = capabilities.currentTransform;
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode    = chosenPresentMode;
    createInfo.clipped        = VK_TRUE;

    if (vkCreateSwapchainKHR(m_device, &createInfo, nullptr, &m_swapchain.swapchain) != VK_SUCCESS) {
        std::cerr << "[VulkanContext] Failed to create Swapchain!" << std::endl;
        return false;
    }

    m_swapchain.imageFormat = surfaceFormat.format;
    m_swapchain.colorSpace  = surfaceFormat.colorSpace;
    m_swapchain.extent      = extent;
    m_swapchain.presentMode = chosenPresentMode;

    // 5. Query swapchain images and create Image Views
    uint32_t actualImageCount = 0;
    vkGetSwapchainImagesKHR(m_device, m_swapchain.swapchain, &actualImageCount, nullptr);
    m_swapchain.images.resize(actualImageCount);
    vkGetSwapchainImagesKHR(m_device, m_swapchain.swapchain, &actualImageCount, m_swapchain.images.data());

    m_swapchain.imageViews.resize(actualImageCount);
    for (size_t i = 0; i < actualImageCount; ++i) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image                           = m_swapchain.images[i];
        viewInfo.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format                          = m_swapchain.imageFormat;
        viewInfo.components.r                    = VK_COMPONENT_SWIZZLE_IDENTITY;
        viewInfo.components.g                    = VK_COMPONENT_SWIZZLE_IDENTITY;
        viewInfo.components.b                    = VK_COMPONENT_SWIZZLE_IDENTITY;
        viewInfo.components.a                    = VK_COMPONENT_SWIZZLE_IDENTITY;
        viewInfo.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel   = 0;
        viewInfo.subresourceRange.levelCount     = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount     = 1;

        if (vkCreateImageView(m_device, &viewInfo, nullptr, &m_swapchain.imageViews[i]) != VK_SUCCESS) {
            std::cerr << "[VulkanContext] Failed to create ImageView for swapchain image " << i << std::endl;
            return false;
        }
    }

    return true;
}

void VulkanContext::CleanupSwapchain() noexcept {
    for (auto imageView : m_swapchain.imageViews) {
        if (imageView != VK_NULL_HANDLE) {
            vkDestroyImageView(m_device, imageView, nullptr);
        }
    }
    m_swapchain.imageViews.clear();
    m_swapchain.images.clear();

    if (m_swapchain.swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(m_device, m_swapchain.swapchain, nullptr);
        m_swapchain.swapchain = VK_NULL_HANDLE;
    }
}

bool VulkanContext::RecreateSwapchain(int width, int height) noexcept {
    if (m_device == VK_NULL_HANDLE) return false;
    vkDeviceWaitIdle(m_device);

    CleanupSwapchain();
    return CreateSwapchain(width, height);
}

} // namespace client::renderer
