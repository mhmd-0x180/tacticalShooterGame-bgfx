#include "GpuProfiler.hpp"

#include <iostream>
#include <algorithm>

namespace client::renderer {

GpuProfiler::~GpuProfiler() noexcept {
    Shutdown();
}

bool GpuProfiler::Initialize(VkDevice device, VkPhysicalDevice physicalDevice) noexcept {
    if (device == VK_NULL_HANDLE || physicalDevice == VK_NULL_HANDLE) {
        std::cerr << "[GpuProfiler] Invalid Vulkan device handles provided." << std::endl;
        return false;
    }

    m_device = device;

    // 1. Read hardware timestamp period (nanoseconds per tick) from device limits
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);

    m_timestampPeriod = properties.limits.timestampPeriod;
    if (m_timestampPeriod <= 0.0f) {
        std::cerr << "[GpuProfiler] Physical device does not support timestamps (period <= 0)." << std::endl;
        return false;
    }

    // 2. Create timestamp query pool with 64 slots (32 per flight frame)
    VkQueryPoolCreateInfo poolInfo{};
    poolInfo.sType      = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    poolInfo.queryType  = VK_QUERY_TYPE_TIMESTAMP;
    poolInfo.queryCount = kTotalQueries;

    const VkResult result = vkCreateQueryPool(m_device, &poolInfo, nullptr, &m_queryPool);
    if (result != VK_SUCCESS) {
        std::cerr << "[GpuProfiler] Failed to create VkQueryPool! Error: " << result << std::endl;
        return false;
    }

    m_currentFrame = 0;
    m_initialized  = true;

    std::cout << "[GpuProfiler] Initialized double-buffered query pool (" << kTotalQueries 
              << " slots, " << m_timestampPeriod << " ns/tick)." << std::endl;

    return true;
}

void GpuProfiler::Shutdown() noexcept {
    if (m_device != VK_NULL_HANDLE && m_queryPool != VK_NULL_HANDLE) {
        vkDestroyQueryPool(m_device, m_queryPool, nullptr);
        m_queryPool = VK_NULL_HANDLE;
    }
    m_device      = VK_NULL_HANDLE;
    m_initialized = false;
}

void GpuProfiler::Reset(VkCommandBuffer cmd, uint32_t frameIndex) noexcept {
    if (!m_initialized || cmd == VK_NULL_HANDLE) return;

    m_currentFrame = frameIndex % kMaxFramesInFlight;
    const uint32_t firstQuery = m_currentFrame * kQueriesPerFrame;

    vkCmdResetQueryPool(cmd, m_queryPool, firstQuery, kQueriesPerFrame);
}

void GpuProfiler::WriteTimestamp(
    VkCommandBuffer cmd,
    VkPipelineStageFlagBits stage,
    uint32_t queryIndex
) noexcept {
    if (!m_initialized || cmd == VK_NULL_HANDLE) return;

    const uint32_t baseQuery   = m_currentFrame * kQueriesPerFrame;
    const uint32_t actualQuery = baseQuery + (queryIndex % kQueriesPerFrame);

    vkCmdWriteTimestamp(cmd, stage, m_queryPool, actualQuery);
}

void GpuProfiler::WriteTimestamp(
    VkCommandBuffer cmd,
    VkPipelineStageFlagBits stage,
    uint32_t queryIndex,
    uint32_t frameIndex
) noexcept {
    if (!m_initialized || cmd == VK_NULL_HANDLE) return;

    const uint32_t slot        = frameIndex % kMaxFramesInFlight;
    const uint32_t baseQuery   = slot * kQueriesPerFrame;
    const uint32_t actualQuery = baseQuery + (queryIndex % kQueriesPerFrame);

    vkCmdWriteTimestamp(cmd, stage, m_queryPool, actualQuery);
}

float GpuProfiler::GetTimeDifferenceMs(
    uint32_t frameIndex,
    uint32_t startQuery,
    uint32_t endQuery
) const noexcept {
    if (!m_initialized || m_device == VK_NULL_HANDLE || m_queryPool == VK_NULL_HANDLE) {
        return 0.0f;
    }

    const uint32_t slot        = frameIndex % kMaxFramesInFlight;
    const uint32_t baseQuery   = slot * kQueriesPerFrame;
    const uint32_t actualStart = baseQuery + (startQuery % kQueriesPerFrame);
    const uint32_t actualEnd   = baseQuery + (endQuery   % kQueriesPerFrame);

    uint64_t startTimestamp = 0;
    uint64_t endTimestamp   = 0;

    // Non-blocking query readback without VK_QUERY_RESULT_WAIT_BIT
    const VkResult resStart = vkGetQueryPoolResults(
        m_device,
        m_queryPool,
        actualStart,
        1,
        sizeof(uint64_t),
        &startTimestamp,
        sizeof(uint64_t),
        VK_QUERY_RESULT_64_BIT
    );

    const VkResult resEnd = vkGetQueryPoolResults(
        m_device,
        m_queryPool,
        actualEnd,
        1,
        sizeof(uint64_t),
        &endTimestamp,
        sizeof(uint64_t),
        VK_QUERY_RESULT_64_BIT
    );

    if (resStart != VK_SUCCESS || resEnd != VK_SUCCESS) {
        return 0.0f;
    }

    if (endTimestamp < startTimestamp) {
        return 0.0f;
    }

    const uint64_t diffTicks = endTimestamp - startTimestamp;
    const double diffNs = static_cast<double>(diffTicks) * static_cast<double>(m_timestampPeriod);
    return static_cast<float>(diffNs * 1e-6); // Convert nanoseconds to milliseconds
}

} // namespace client::renderer
