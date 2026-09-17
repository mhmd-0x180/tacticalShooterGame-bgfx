#pragma once

#include <volk.h>
#include <cstdint>
#include <array>

namespace client::renderer {

/// Non-blocking, double-buffered GPU timestamp profiler for Vulkan.
/// Accurately measures GPU stage and render pass execution times with zero dynamic memory allocations.
class GpuProfiler {
public:
    static constexpr uint32_t kMaxFramesInFlight = 2;
    static constexpr uint32_t kTotalQueries      = 64;
    static constexpr uint32_t kQueriesPerFrame   = kTotalQueries / kMaxFramesInFlight; // 32

    GpuProfiler() noexcept = default;
    ~GpuProfiler() noexcept;

    // Non-copyable, non-movable
    GpuProfiler(const GpuProfiler&) = delete;
    GpuProfiler& operator=(const GpuProfiler&) = delete;
    GpuProfiler(GpuProfiler&&) = delete;
    GpuProfiler& operator=(GpuProfiler&&) = delete;

    /// Creates the timestamp query pool and reads the hardware timestamp period limit.
    bool Initialize(VkDevice device, VkPhysicalDevice physicalDevice) noexcept;

    /// Destroys the Vulkan query pool and releases resources.
    void Shutdown() noexcept;

    /// Resets the active frame's timestamp queries on the command buffer.
    void Reset(VkCommandBuffer cmd, uint32_t frameIndex) noexcept;

    /// Writes a GPU timestamp marker at the specified pipeline stage for the current frame.
    void WriteTimestamp(VkCommandBuffer cmd, VkPipelineStageFlagBits stage, uint32_t queryIndex) noexcept;

    /// Writes a GPU timestamp marker with explicit frameIndex.
    void WriteTimestamp(VkCommandBuffer cmd, VkPipelineStageFlagBits stage, uint32_t queryIndex, uint32_t frameIndex) noexcept;

    /// Computes the elapsed GPU time in milliseconds between two queries for a given frame.
    /// Uses non-blocking vkGetQueryPoolResults with VK_QUERY_RESULT_64_BIT.
    [[nodiscard]] float GetTimeDifferenceMs(uint32_t frameIndex, uint32_t startQuery, uint32_t endQuery) const noexcept;

    /// Returns the raw hardware timestamp period in nanoseconds per tick.
    [[nodiscard]] float GetTimestampPeriodNs() const noexcept { return m_timestampPeriod; }

    /// Returns the active VkQueryPool handle.
    [[nodiscard]] VkQueryPool GetQueryPool() const noexcept { return m_queryPool; }

private:
    VkDevice    m_device{VK_NULL_HANDLE};
    VkQueryPool m_queryPool{VK_NULL_HANDLE};
    float       m_timestampPeriod{1.0f}; // Nanoseconds per timestamp tick
    uint32_t    m_currentFrame{0};
    bool        m_initialized{false};
};

} // namespace client::renderer
