#include "VulkanDebug.hpp"

#include <iostream>
#include <iomanip>
#include <cstring>
#include <cstdlib>

// Hard debug breakpoint macro for CPU halt at bad callsite
#if defined(_MSC_VER)
    #define VULKAN_DEBUG_BREAK() __debugbreak()
#elif defined(__GNUC__) || defined(__clang__)
    #if defined(__i386__) || defined(__x86_64__)
        #define VULKAN_DEBUG_BREAK() __asm__ volatile("int3")
    #else
        #define VULKAN_DEBUG_BREAK() __builtin_trap()
    #endif
#else
    #define VULKAN_DEBUG_BREAK() std::abort()
#endif

namespace client::renderer {

const char* GetStageName(uint32_t stageId) noexcept {
    switch (stageId) {
        case PipelineStageId::NONE:                return "NONE";
        case PipelineStageId::FRAME_BEGIN:         return "FRAME_BEGIN";
        case PipelineStageId::CLUSTER_CULL:        return "CLUSTER_CULL_COMPUTE";
        case PipelineStageId::DEPTH_PREPASS:       return "DEPTH_PREPASS";
        case PipelineStageId::FORWARD_OPAQUE:      return "FORWARD_OPAQUE_PASS";
        case PipelineStageId::FORWARD_TRANSPARENT: return "FORWARD_TRANSPARENT_PASS";
        case PipelineStageId::POST_PROCESS:        return "POST_PROCESS_PASS";
        case PipelineStageId::UI_OVERLAY:          return "UI_OVERLAY_PASS";
        case PipelineStageId::FRAME_END:           return "FRAME_END";
        default:                                   return "CUSTOM_OR_UNKNOWN_STAGE";
    }
}

// -----------------------------------------------------------------------------
// VulkanDebugMessenger Implementation
// -----------------------------------------------------------------------------
VulkanDebugMessenger::~VulkanDebugMessenger() noexcept {
    Shutdown();
}

void VulkanDebugMessenger::PopulateCreateInfo(VkDebugUtilsMessengerCreateInfoEXT& createInfo) noexcept {
    createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    createInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                 VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    createInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    createInfo.pfnUserCallback = DebugCallback;
    createInfo.pUserData = nullptr;
}

bool VulkanDebugMessenger::Initialize(VkInstance instance) noexcept {
    m_instance = instance;
    if (m_instance == VK_NULL_HANDLE) {
        return false;
    }

    VkDebugUtilsMessengerCreateInfoEXT createInfo{};
    PopulateCreateInfo(createInfo);

    // Resolve vkCreateDebugUtilsMessengerEXT via volk or vkGetInstanceProcAddr
    auto pfnCreate = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(m_instance, "vkCreateDebugUtilsMessengerEXT")
    );
    if (!pfnCreate && vkCreateDebugUtilsMessengerEXT) {
        pfnCreate = vkCreateDebugUtilsMessengerEXT;
    }

    if (!pfnCreate) {
        std::cerr << "[VulkanDebug] vkCreateDebugUtilsMessengerEXT function address not found." << std::endl;
        return false;
    }

    VkResult res = pfnCreate(m_instance, &createInfo, nullptr, &m_messenger);
    if (res != VK_SUCCESS) {
        std::cerr << "[VulkanDebug] Failed to create VkDebugUtilsMessengerEXT! Result: " << res << std::endl;
        return false;
    }

    std::cout << "[VulkanDebug] VkDebugUtilsMessengerEXT hooked successfully. Error breakpoint armed." << std::endl;
    return true;
}

void VulkanDebugMessenger::Shutdown() noexcept {
    if (m_messenger != VK_NULL_HANDLE && m_instance != VK_NULL_HANDLE) {
        auto pfnDestroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(m_instance, "vkDestroyDebugUtilsMessengerEXT")
        );
        if (!pfnDestroy && vkDestroyDebugUtilsMessengerEXT) {
            pfnDestroy = vkDestroyDebugUtilsMessengerEXT;
        }

        if (pfnDestroy) {
            pfnDestroy(m_instance, m_messenger, nullptr);
        }
        m_messenger = VK_NULL_HANDLE;
    }
    m_instance = VK_NULL_HANDLE;
}

VKAPI_ATTR VkBool32 VKAPI_CALL VulkanDebugMessenger::DebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
    VkDebugUtilsMessageTypeFlagsEXT messageType,
    const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
    void* pUserData
) noexcept {
    (void)messageType;
    (void)pUserData;

    // Filter out messages lower than WARNING (e.g. VERBOSE and INFO loader logs)
    if (messageSeverity < VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        return VK_FALSE;
    }

    // Filter out known spam loader notifications
    if (pCallbackData && pCallbackData->pMessage) {
        const char* msg = pCallbackData->pMessage;
        const char* idName = pCallbackData->pMessageIdName;

        if ((idName && std::strstr(idName, "Loader Message")) ||
            std::strstr(msg, "Loading layer library") ||
            std::strstr(msg, "loader_get_json") ||
            std::strstr(msg, "Searching for ICD drivers") ||
            std::strstr(msg, "Validation Information: [") ||
            std::strstr(msg, "UNASSIGNED-khronos-validation-createinstance-status")) {
            return VK_FALSE;
        }
    }

    const char* idStr = (pCallbackData && pCallbackData->pMessageIdName) ? pCallbackData->pMessageIdName : "Unknown";
    const char* textStr = (pCallbackData && pCallbackData->pMessage) ? pCallbackData->pMessage : "No description";

    // 1. Critical Validation Error -> Immediate Hard Breakpoint
    if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        std::cerr << "\n"
                  << "======================================================================\n"
                  << "               [VULKAN VALIDATION ERROR TRIGGERED]                    \n"
                  << "======================================================================\n"
                  << "Message ID:   " << idStr << "\n"
                  << "Code:         " << (pCallbackData ? pCallbackData->messageIdNumber : 0) << "\n"
                  << "Description:  " << textStr << "\n"
                  << "======================================================================\n"
                  << "Triggering hard breakpoint: Inspect the current callstack to find the violating line!\n\n";
        std::cerr.flush();

        VULKAN_DEBUG_BREAK();
        return VK_FALSE;
    }

    // 2. Validation Warning
    if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        std::cerr << "[Vulkan Warning] [" << idStr << "]: " << textStr << "\n";
        std::cerr.flush();
        return VK_FALSE;
    }

    return VK_FALSE;
}

// -----------------------------------------------------------------------------
// GpuBreadcrumbs Implementation
// -----------------------------------------------------------------------------
GpuBreadcrumbs::~GpuBreadcrumbs() noexcept {
    Shutdown();
}

bool GpuBreadcrumbs::Initialize(VkDevice device, VmaAllocator allocator, VkPhysicalDevice physicalDevice) noexcept {
    (void)physicalDevice;
    m_device = device;
    m_allocator = allocator;

    if (m_device == VK_NULL_HANDLE || m_allocator == VK_NULL_HANDLE) {
        return false;
    }

    // 1. Detect vkCmdWriteBufferMarkerAMD
    m_pfnCmdWriteBufferMarkerAMD = reinterpret_cast<PFN_vkCmdWriteBufferMarkerAMD>(
        vkGetDeviceProcAddr(m_device, "vkCmdWriteBufferMarkerAMD")
    );
    if (!m_pfnCmdWriteBufferMarkerAMD && vkCmdWriteBufferMarkerAMD) {
        m_pfnCmdWriteBufferMarkerAMD = vkCmdWriteBufferMarkerAMD;
    }

    if (m_pfnCmdWriteBufferMarkerAMD) {
        std::cout << "[GpuBreadcrumbs] Native vkCmdWriteBufferMarkerAMD detected and enabled." << std::endl;
    } else {
        std::cout << "[GpuBreadcrumbs] vkCmdWriteBufferMarkerAMD not present; using host-visible staging vkCmdCopyBuffer fallback." << std::endl;
    }

    // 2. Allocate Host-Visible, Non-Cached Primary Breadcrumb Buffer
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = sizeof(GpuBreadcrumb);
    bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    VmaAllocationInfo resultAllocInfo{};
    VkResult res = vmaCreateBuffer(
        m_allocator,
        &bufferInfo,
        &allocInfo,
        &m_breadcrumbBuffer,
        &m_breadcrumbAllocation,
        &resultAllocInfo
    );

    if (res != VK_SUCCESS || !resultAllocInfo.pMappedData) {
        std::cerr << "[GpuBreadcrumbs] Failed to create host-visible breadcrumb buffer! Result: " << res << std::endl;
        return false;
    }

    m_mappedBreadcrumb = reinterpret_cast<volatile GpuBreadcrumb*>(resultAllocInfo.pMappedData);
    m_mappedBreadcrumb->stageId = PipelineStageId::NONE;
    m_mappedBreadcrumb->callId = 0;

    // 3. Allocate Staging Ring Buffer for Fallback (if AMD extension is unavailable)
    if (!m_pfnCmdWriteBufferMarkerAMD) {
        VkBufferCreateInfo stagingInfo{};
        stagingInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        stagingInfo.size = STAGING_RING_SIZE * sizeof(GpuBreadcrumb);
        stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        stagingInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        VmaAllocationCreateInfo stagingAllocInfo{};
        stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        stagingAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        stagingAllocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

        VmaAllocationInfo stagingResult{};
        res = vmaCreateBuffer(
            m_allocator,
            &stagingInfo,
            &stagingAllocInfo,
            &m_stagingBuffer,
            &m_stagingAllocation,
            &stagingResult
        );

        if (res != VK_SUCCESS || !stagingResult.pMappedData) {
            std::cerr << "[GpuBreadcrumbs] Failed to allocate staging breadcrumb buffer!" << std::endl;
            Shutdown();
            return false;
        }

        m_mappedStaging = reinterpret_cast<GpuBreadcrumb*>(stagingResult.pMappedData);
        m_stagingIndex = 0;
    }

    return true;
}

void GpuBreadcrumbs::Shutdown() noexcept {
    if (m_stagingBuffer != VK_NULL_HANDLE && m_allocator != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_allocator, m_stagingBuffer, m_stagingAllocation);
        m_stagingBuffer = VK_NULL_HANDLE;
        m_stagingAllocation = VK_NULL_HANDLE;
        m_mappedStaging = nullptr;
    }

    if (m_breadcrumbBuffer != VK_NULL_HANDLE && m_allocator != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_allocator, m_breadcrumbBuffer, m_breadcrumbAllocation);
        m_breadcrumbBuffer = VK_NULL_HANDLE;
        m_breadcrumbAllocation = VK_NULL_HANDLE;
        m_mappedBreadcrumb = nullptr;
    }

    m_pfnCmdWriteBufferMarkerAMD = nullptr;
    m_device = VK_NULL_HANDLE;
    m_allocator = VK_NULL_HANDLE;
}

void GpuBreadcrumbs::WriteMarker(VkCommandBuffer cmd, uint32_t stageId, uint32_t callId) noexcept {
    if (cmd == VK_NULL_HANDLE || m_breadcrumbBuffer == VK_NULL_HANDLE) {
        return;
    }

    // Path A: Native AMD Buffer Marker
    if (m_pfnCmdWriteBufferMarkerAMD) {
        m_pfnCmdWriteBufferMarkerAMD(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, m_breadcrumbBuffer, 0, stageId);
        m_pfnCmdWriteBufferMarkerAMD(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, m_breadcrumbBuffer, static_cast<VkDeviceSize>(sizeof(uint32_t)), callId);
        return;
    }

    // Path B: Staging vkCmdCopyBuffer Fallback
    if (m_mappedStaging && m_stagingBuffer != VK_NULL_HANDLE) {
        const uint32_t slot = (m_stagingIndex++) % static_cast<uint32_t>(STAGING_RING_SIZE);
        m_mappedStaging[slot].stageId = stageId;
        m_mappedStaging[slot].callId = callId;

        VkBufferCopy copyRegion{};
        copyRegion.srcOffset = static_cast<VkDeviceSize>(slot * sizeof(GpuBreadcrumb));
        copyRegion.dstOffset = 0;
        copyRegion.size = sizeof(GpuBreadcrumb);

        vkCmdCopyBuffer(cmd, m_stagingBuffer, m_breadcrumbBuffer, 1, &copyRegion);

        // Memory barrier to make sure the write reaches the host-coherent buffer before subsequent work proceeds
        VkBufferMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.buffer = m_breadcrumbBuffer;
        barrier.offset = 0;
        barrier.size = sizeof(GpuBreadcrumb);

        vkCmdPipelineBarrier(
            cmd,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            0,
            0, nullptr,
            1, &barrier,
            0, nullptr
        );
    }
}

GpuBreadcrumb GpuBreadcrumbs::ReadLastMarker() const noexcept {
    if (!m_mappedBreadcrumb) {
        return {PipelineStageId::NONE, 0};
    }

    // Non-cached host-visible coherent memory: directly readable without CPU cache invalidation
    GpuBreadcrumb result;
    result.stageId = m_mappedBreadcrumb->stageId;
    result.callId = m_mappedBreadcrumb->callId;
    return result;
}

bool GpuBreadcrumbs::CheckDeviceLost(VkResult result, const char* operationContext) const noexcept {
    if (result == VK_ERROR_DEVICE_LOST) {
        DumpBreadcrumbOnDeviceLost(operationContext);
        return true;
    }
    return false;
}

void GpuBreadcrumbs::DumpBreadcrumbOnDeviceLost(const char* operationContext) const noexcept {
    const GpuBreadcrumb marker = ReadLastMarker();
    const char* stageName = GetStageName(marker.stageId);

    std::cerr << "\n"
              << "======================================================================\n"
              << "            [CRITICAL GPU CRASH] VK_ERROR_DEVICE_LOST DETECTED         \n"
              << "======================================================================\n"
              << "Operation:       " << (operationContext ? operationContext : "vkQueueSubmit / vkQueuePresentKHR") << "\n"
              << "Last Hung Stage: 0x" << std::hex << std::uppercase << marker.stageId << std::dec << " (" << stageName << ")\n"
              << "Last Hung Call:  " << marker.callId << "\n"
              << "Diagnosis:       The GPU hung during this exact render pass or dispatch call.\n"
              << "======================================================================\n\n";
    std::cerr.flush();
}

} // namespace client::renderer
