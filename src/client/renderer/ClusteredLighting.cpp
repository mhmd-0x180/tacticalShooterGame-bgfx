#include "ClusteredLighting.hpp"
#include <iostream>
#include <cstring>
#include <algorithm>

namespace client::renderer {

namespace {

bool CreateBuffer(
    VmaAllocator allocator,
    VkDeviceSize size,
    VkBufferUsageFlags usage,
    VmaMemoryUsage memUsage,
    VmaAllocationCreateFlags allocFlags,
    ClusteredLighting::BufferResource& res
) noexcept {
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size        = size;
    bufferInfo.usage       = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = memUsage;
    allocInfo.flags = allocFlags;

    res.size = size;
    res.mappedData = nullptr;

    VmaAllocationInfo allocResultInfo{};
    const VkResult result = vmaCreateBuffer(
        allocator,
        &bufferInfo,
        &allocInfo,
        &res.buffer,
        &res.allocation,
        &allocResultInfo
    );

    if (result == VK_SUCCESS && (allocFlags & VMA_ALLOCATION_CREATE_MAPPED_BIT)) {
        res.mappedData = allocResultInfo.pMappedData;
    }

    return result == VK_SUCCESS;
}

void DestroyBuffer(VmaAllocator allocator, ClusteredLighting::BufferResource& res) noexcept {
    if (res.buffer != VK_NULL_HANDLE && res.allocation != VK_NULL_HANDLE) {
        vmaDestroyBuffer(allocator, res.buffer, res.allocation);
        res.buffer     = VK_NULL_HANDLE;
        res.allocation = VK_NULL_HANDLE;
        res.mappedData = nullptr;
        res.size       = 0;
    }
}

} // anonymous namespace

ClusteredLighting::~ClusteredLighting() noexcept {
    Shutdown();
}

void ClusteredLighting::Init(
    VkDevice device,
    VmaAllocator allocator,
    uint32_t width,
    uint32_t height
) noexcept {
    m_device    = device;
    m_allocator = allocator;
    m_width     = width;
    m_height    = height;

    // 1. PointLight Storage Buffer (Persistently mapped for zero-allocation tick updates)
    constexpr VkDeviceSize lightBufferSize = MAX_POINT_LIGHTS * sizeof(PointLight);
    if (!CreateBuffer(
            m_allocator,
            lightBufferSize,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT,
            m_lightBuffer
        )) {
        std::cerr << "[ClusteredLighting] Failed to allocate persistent PointLight buffer!" << std::endl;
        return;
    }

    // 2. Global Light Index Atomic Counter (Device-local uint32_t)
    constexpr VkDeviceSize counterBufferSize = sizeof(uint32_t);
    if (!CreateBuffer(
            m_allocator,
            counterBufferSize,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
            0,
            m_globalLightIndexCounter
        )) {
        std::cerr << "[ClusteredLighting] Failed to allocate atomic index counter buffer!" << std::endl;
        return;
    }

    // 3. Allocate screen-dependent cluster buffers
    AllocateGridDependentBuffers();

    std::cout << "[ClusteredLighting] Clustered Forward+ buffers initialized. Grid: "
              << m_gridDimX << "x" << m_gridDimY << "x" << CLUSTER_DEPTH_SLICES
              << " (" << m_clusterCount << " total clusters)." << std::endl;
}

void ClusteredLighting::Shutdown() noexcept {
    FreeGridDependentBuffers();

    if (m_allocator != VK_NULL_HANDLE) {
        DestroyBuffer(m_allocator, m_lightBuffer);
        DestroyBuffer(m_allocator, m_globalLightIndexCounter);
    }

    m_device    = VK_NULL_HANDLE;
    m_allocator = VK_NULL_HANDLE;
}

void ClusteredLighting::AllocateGridDependentBuffers() noexcept {
    m_gridDimX      = (m_width  + CLUSTER_TILE_SIZE - 1) / CLUSTER_TILE_SIZE;
    m_gridDimY      = (m_height + CLUSTER_TILE_SIZE - 1) / CLUSTER_TILE_SIZE;
    m_clusterCount  = m_gridDimX * m_gridDimY * CLUSTER_DEPTH_SLICES;

    // 1. clusterAABBBuffer (Device-local view-space bounding boxes)
    const VkDeviceSize clusterAABBSize = m_clusterCount * sizeof(ClusterAABB);
    if (!CreateBuffer(
        m_allocator,
        clusterAABBSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        0,
        m_clusterAABBBuffer
    )) {
        std::cerr << "[ClusteredLighting] Failed to allocate clusterAABBBuffer (" << clusterAABBSize << " bytes)!" << std::endl;
    }

    // 2. lightGridBuffer (LightGrid struct: offset + count per cluster)
    const VkDeviceSize lightGridSize = m_clusterCount * sizeof(LightGrid);
    if (!CreateBuffer(
        m_allocator,
        lightGridSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        0,
        m_lightGridBuffer
    )) {
        std::cerr << "[ClusteredLighting] Failed to allocate lightGridBuffer (" << lightGridSize << " bytes)!" << std::endl;
    }

    // 3. globalLightIndexListBuffer (Cluster-culled dynamic light indices)
    const VkDeviceSize globalIndexListSize = static_cast<VkDeviceSize>(m_clusterCount) *
                                             MAX_LIGHTS_PER_CLUSTER * sizeof(uint32_t);
    if (!CreateBuffer(
        m_allocator,
        globalIndexListSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        0,
        m_globalLightIndexListBuffer
    )) {
        std::cerr << "[ClusteredLighting] Failed to allocate globalLightIndexListBuffer (" << globalIndexListSize << " bytes)!" << std::endl;
    }
}

void ClusteredLighting::FreeGridDependentBuffers() noexcept {
    if (m_allocator == VK_NULL_HANDLE) return;

    DestroyBuffer(m_allocator, m_clusterAABBBuffer);
    DestroyBuffer(m_allocator, m_lightGridBuffer);
    DestroyBuffer(m_allocator, m_globalLightIndexListBuffer);
}

void ClusteredLighting::OnResize(uint32_t newWidth, uint32_t newHeight) noexcept {
    if (newWidth == 0 || newHeight == 0) return;
    if (newWidth == m_width && newHeight == m_height) return;

    m_width  = newWidth;
    m_height = newHeight;

    FreeGridDependentBuffers();
    AllocateGridDependentBuffers();

    std::cout << "[ClusteredLighting] Resized grid to " << m_gridDimX << "x" << m_gridDimY
              << " (" << m_clusterCount << " clusters)." << std::endl;
}

void ClusteredLighting::UpdateLights(const PointLight* lights, uint32_t lightCount) noexcept {
    if (m_lightBuffer.mappedData == nullptr || lights == nullptr) [[unlikely]] {
        return;
    }

    // Zero dynamic heap allocations: copy directly into persistently mapped VMA buffer
    const uint32_t uploadCount = std::min(lightCount, MAX_POINT_LIGHTS);
    const size_t uploadBytes = uploadCount * sizeof(PointLight);

    std::memcpy(m_lightBuffer.mappedData, lights, uploadBytes);

    // Explicit flush for architectures where device-local host access is not coherent
    vmaFlushAllocation(m_allocator, m_lightBuffer.allocation, 0, uploadBytes);

    m_activeLightCount = uploadCount;
}

} // namespace client::renderer
