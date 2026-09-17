#include "MeshBuffer.hpp"
#include <iostream>
#include <cstring>

namespace client::renderer {

MeshBuffer::~MeshBuffer() noexcept {
    Destroy();
}

MeshBuffer::MeshBuffer(MeshBuffer&& other) noexcept
    : m_allocator(other.m_allocator),
      m_buffer(other.m_buffer),
      m_allocation(other.m_allocation),
      m_vertexCount(other.m_vertexCount),
      m_indexCount(other.m_indexCount),
      m_indexOffset(other.m_indexOffset) {
    other.m_allocator   = VK_NULL_HANDLE;
    other.m_buffer      = VK_NULL_HANDLE;
    other.m_allocation  = VK_NULL_HANDLE;
    other.m_vertexCount = 0;
    other.m_indexCount  = 0;
    other.m_indexOffset = 0;
}

MeshBuffer& MeshBuffer::operator=(MeshBuffer&& other) noexcept {
    if (this != &other) {
        Destroy();
        m_allocator   = other.m_allocator;
        m_buffer      = other.m_buffer;
        m_allocation  = other.m_allocation;
        m_vertexCount = other.m_vertexCount;
        m_indexCount  = other.m_indexCount;
        m_indexOffset = other.m_indexOffset;

        other.m_allocator   = VK_NULL_HANDLE;
        other.m_buffer      = VK_NULL_HANDLE;
        other.m_allocation  = VK_NULL_HANDLE;
        other.m_vertexCount = 0;
        other.m_indexCount  = 0;
        other.m_indexOffset = 0;
    }
    return *this;
}

void MeshBuffer::Destroy() noexcept {
    if (m_buffer != VK_NULL_HANDLE && m_allocator != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_allocator, m_buffer, m_allocation);
        m_buffer      = VK_NULL_HANDLE;
        m_allocation  = VK_NULL_HANDLE;
        m_allocator   = VK_NULL_HANDLE;
        m_vertexCount = 0;
        m_indexCount  = 0;
        m_indexOffset = 0;
    }
}

bool MeshBuffer::Upload(
    VmaAllocator allocator,
    VkDevice device,
    VkQueue transferQueue,
    VkCommandPool pool,
    const Vertex* vertices,
    size_t vertexCount,
    const uint32_t* indices,
    size_t indexCount
) noexcept {
    if (!vertices || vertexCount == 0 || !indices || indexCount == 0) {
        return false;
    }

    Destroy();

    const VkDeviceSize vertexDataSize = vertexCount * sizeof(Vertex);
    const VkDeviceSize indexOffset    = (vertexDataSize + 3) & ~static_cast<VkDeviceSize>(3); // 4-byte index alignment
    const VkDeviceSize indexDataSize  = indexCount * sizeof(uint32_t);
    const VkDeviceSize totalSize      = indexOffset + indexDataSize;

    // 1. Transient Host-Visible Staging Buffer
    VkBuffer stagingBuffer{VK_NULL_HANDLE};
    VmaAllocation stagingAlloc{VK_NULL_HANDLE};

    VkBufferCreateInfo stagingBufferInfo{};
    stagingBufferInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingBufferInfo.size        = totalSize;
    stagingBufferInfo.usage       = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    stagingBufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
    stagingAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                             VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VmaAllocationInfo stagingAllocResult{};
    if (vmaCreateBuffer(allocator, &stagingBufferInfo, &stagingAllocInfo,
                        &stagingBuffer, &stagingAlloc, &stagingAllocResult) != VK_SUCCESS || !stagingAllocResult.pMappedData) {
        std::cerr << "[MeshBuffer] Failed to allocate/map staging buffer!" << std::endl;
        return false;
    }

    // Copy CPU vertex and index data contiguously into staging memory
    void* mappedData = stagingAllocResult.pMappedData;
    std::memcpy(mappedData, vertices, vertexDataSize);
    std::memcpy(static_cast<uint8_t*>(mappedData) + indexOffset, indices, indexDataSize);
    vmaFlushAllocation(allocator, stagingAlloc, 0, totalSize);

    // 2. Single Combined Device-Local Vertex + Index Buffer
    VkBufferCreateInfo gpuBufferInfo{};
    gpuBufferInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    gpuBufferInfo.size        = totalSize;
    gpuBufferInfo.usage       = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                                VK_BUFFER_USAGE_INDEX_BUFFER_BIT  |
                                VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    gpuBufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo gpuAllocInfo{};
    gpuAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    if (vmaCreateBuffer(allocator, &gpuBufferInfo, &gpuAllocInfo,
                        &m_buffer, &m_allocation, nullptr) != VK_SUCCESS) {
        std::cerr << "[MeshBuffer] Failed to allocate GPU device-local mesh buffer!" << std::endl;
        vmaDestroyBuffer(allocator, stagingBuffer, stagingAlloc);
        return false;
    }

    // 3. One-Time Transfer Command Execution with Fence Synchronization
    VkCommandBufferAllocateInfo cmdAllocInfo{};
    cmdAllocInfo.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdAllocInfo.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdAllocInfo.commandPool        = pool;
    cmdAllocInfo.commandBufferCount = 1;

    VkCommandBuffer copyCmd{VK_NULL_HANDLE};
    if (vkAllocateCommandBuffers(device, &cmdAllocInfo, &copyCmd) != VK_SUCCESS) {
        vmaDestroyBuffer(allocator, stagingBuffer, stagingAlloc);
        Destroy();
        return false;
    }

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    vkBeginCommandBuffer(copyCmd, &beginInfo);

    VkBufferCopy copyRegion{};
    copyRegion.srcOffset = 0;
    copyRegion.dstOffset = 0;
    copyRegion.size      = totalSize;
    vkCmdCopyBuffer(copyCmd, stagingBuffer, m_buffer, 1, &copyRegion);

    vkEndCommandBuffer(copyCmd);

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;

    VkFence fence{VK_NULL_HANDLE};
    vkCreateFence(device, &fenceInfo, nullptr, &fence);

    VkSubmitInfo submitInfo{};
    submitInfo.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers    = &copyCmd;

    vkQueueSubmit(transferQueue, 1, &submitInfo, fence);
    vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);

    vkDestroyFence(device, fence, nullptr);
    vkFreeCommandBuffers(device, pool, 1, &copyCmd);
    vmaDestroyBuffer(allocator, stagingBuffer, stagingAlloc);

    m_allocator   = allocator;
    m_vertexCount = static_cast<uint32_t>(vertexCount);
    m_indexCount  = static_cast<uint32_t>(indexCount);
    m_indexOffset = indexOffset;

    return true;
}

void MeshBuffer::Draw(VkCommandBuffer cmd) const noexcept {
    if (m_buffer == VK_NULL_HANDLE || m_indexCount == 0) return;

    const VkDeviceSize vertexOffsets[] = { 0 };
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_buffer, vertexOffsets);
    vkCmdBindIndexBuffer(cmd, m_buffer, m_indexOffset, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, m_indexCount, 1, 0, 0, 0);
}

// -----------------------------------------------------------------------------
// Helper: Append a quad to vertex and index streams
// -----------------------------------------------------------------------------
static void AddQuad(
    std::vector<Vertex>& vertices,
    std::vector<uint32_t>& indices,
    const Vertex& v0,
    const Vertex& v1,
    const Vertex& v2,
    const Vertex& v3
) {
    const uint32_t baseIdx = static_cast<uint32_t>(vertices.size());
    vertices.push_back(v0);
    vertices.push_back(v1);
    vertices.push_back(v2);
    vertices.push_back(v3);

    // Two triangles: (0, 1, 2) and (2, 3, 0)
    indices.push_back(baseIdx + 0);
    indices.push_back(baseIdx + 1);
    indices.push_back(baseIdx + 2);

    indices.push_back(baseIdx + 2);
    indices.push_back(baseIdx + 3);
    indices.push_back(baseIdx + 0);
}

// -----------------------------------------------------------------------------
// Helper: Append an oriented 3D Box (6 faces)
// -----------------------------------------------------------------------------
static void AddBox(
    std::vector<Vertex>& vertices,
    std::vector<uint32_t>& indices,
    float minX, float maxX,
    float minY, float maxY,
    float minZ, float maxZ,
    uint32_t color
) {
    // Top (+Z)
    AddQuad(vertices, indices,
        Vertex{{minX, minY, maxZ}, { 0.0f,  0.0f,  1.0f}, {0.0f, 0.0f}, color},
        Vertex{{maxX, minY, maxZ}, { 0.0f,  0.0f,  1.0f}, {1.0f, 0.0f}, color},
        Vertex{{maxX, maxY, maxZ}, { 0.0f,  0.0f,  1.0f}, {1.0f, 1.0f}, color},
        Vertex{{minX, maxY, maxZ}, { 0.0f,  0.0f,  1.0f}, {0.0f, 1.0f}, color}
    );

    // Bottom (-Z)
    AddQuad(vertices, indices,
        Vertex{{minX, maxY, minZ}, { 0.0f,  0.0f, -1.0f}, {0.0f, 0.0f}, color},
        Vertex{{maxX, maxY, minZ}, { 0.0f,  0.0f, -1.0f}, {1.0f, 0.0f}, color},
        Vertex{{maxX, minY, minZ}, { 0.0f,  0.0f, -1.0f}, {1.0f, 1.0f}, color},
        Vertex{{minX, minY, minZ}, { 0.0f,  0.0f, -1.0f}, {0.0f, 1.0f}, color}
    );

    // North (+Y)
    AddQuad(vertices, indices,
        Vertex{{minX, maxY, minZ}, { 0.0f,  1.0f,  0.0f}, {0.0f, 0.0f}, color},
        Vertex{{maxX, maxY, minZ}, { 0.0f,  1.0f,  0.0f}, {1.0f, 0.0f}, color},
        Vertex{{maxX, maxY, maxZ}, { 0.0f,  1.0f,  0.0f}, {1.0f, 1.0f}, color},
        Vertex{{minX, maxY, maxZ}, { 0.0f,  1.0f,  0.0f}, {0.0f, 1.0f}, color}
    );

    // South (-Y)
    AddQuad(vertices, indices,
        Vertex{{maxX, minY, minZ}, { 0.0f, -1.0f,  0.0f}, {0.0f, 0.0f}, color},
        Vertex{{minX, minY, minZ}, { 0.0f, -1.0f,  0.0f}, {1.0f, 0.0f}, color},
        Vertex{{minX, minY, maxZ}, { 0.0f, -1.0f,  0.0f}, {1.0f, 1.0f}, color},
        Vertex{{maxX, minY, maxZ}, { 0.0f, -1.0f,  0.0f}, {0.0f, 1.0f}, color}
    );

    // East (+X)
    AddQuad(vertices, indices,
        Vertex{{maxX, minY, minZ}, { 1.0f,  0.0f,  0.0f}, {0.0f, 0.0f}, color},
        Vertex{{maxX, maxY, minZ}, { 1.0f,  0.0f,  0.0f}, {1.0f, 0.0f}, color},
        Vertex{{maxX, maxY, maxZ}, { 1.0f,  0.0f,  0.0f}, {1.0f, 1.0f}, color},
        Vertex{{maxX, minY, maxZ}, { 1.0f,  0.0f,  0.0f}, {0.0f, 1.0f}, color}
    );

    // West (-X)
    AddQuad(vertices, indices,
        Vertex{{minX, maxY, minZ}, {-1.0f,  0.0f,  0.0f}, {0.0f, 0.0f}, color},
        Vertex{{minX, minY, minZ}, {-1.0f,  0.0f,  0.0f}, {1.0f, 0.0f}, color},
        Vertex{{minX, minY, maxZ}, {-1.0f,  0.0f,  0.0f}, {1.0f, 1.0f}, color},
        Vertex{{minX, maxY, maxZ}, {-1.0f,  0.0f,  0.0f}, {0.0f, 1.0f}, color}
    );
}

MeshBuffer CreateGreyboxArena(
    VmaAllocator allocator,
    VkDevice device,
    VkQueue transferQueue,
    VkCommandPool pool
) noexcept {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;

    // Room parameters: 40m x 40m x 8m (-20 to +20 on X/Y, 0 to 8 on Z)
    constexpr float halfW = 20.0f;
    constexpr float halfL = 20.0f;
    constexpr float height = 8.0f;

    const uint32_t floorColor   = PackRGBA(48, 52, 58);   // Dark tactical grey
    const uint32_t ceilingColor = PackRGBA(32, 35, 40);   // Dark industrial slate
    const uint32_t wallColorX   = PackRGBA(92, 98, 106);  // Light concrete
    const uint32_t wallColorY   = PackRGBA(84, 90, 98);   // Medium concrete

    // 1. Floor (Normal pointing UP +Z)
    AddQuad(vertices, indices,
        Vertex{{-halfW, -halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, { 0.0f,  0.0f}, floorColor},
        Vertex{{ halfW, -halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, {20.0f,  0.0f}, floorColor},
        Vertex{{ halfW,  halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, {20.0f, 20.0f}, floorColor},
        Vertex{{-halfW,  halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, { 0.0f, 20.0f}, floorColor}
    );

    // 2. Ceiling (Normal pointing DOWN -Z)
    AddQuad(vertices, indices,
        Vertex{{-halfW,  halfL, height}, {0.0f, 0.0f, -1.0f}, { 0.0f,  0.0f}, ceilingColor},
        Vertex{{ halfW,  halfL, height}, {0.0f, 0.0f, -1.0f}, {20.0f,  0.0f}, ceilingColor},
        Vertex{{ halfW, -halfL, height}, {0.0f, 0.0f, -1.0f}, {20.0f, 20.0f}, ceilingColor},
        Vertex{{-halfW, -halfL, height}, {0.0f, 0.0f, -1.0f}, { 0.0f, 20.0f}, ceilingColor}
    );

    // 3. Enclosing Walls (Inward pointing normals)
    // South Wall (y = -halfL, normal pointing +Y)
    AddQuad(vertices, indices,
        Vertex{{-halfW, -halfL, 0.0f},   {0.0f, 1.0f, 0.0f}, { 0.0f, 0.0f}, wallColorY},
        Vertex{{ halfW, -halfL, 0.0f},   {0.0f, 1.0f, 0.0f}, {20.0f, 0.0f}, wallColorY},
        Vertex{{ halfW, -halfL, height}, {0.0f, 1.0f, 0.0f}, {20.0f, 4.0f}, wallColorY},
        Vertex{{-halfW, -halfL, height}, {0.0f, 1.0f, 0.0f}, { 0.0f, 4.0f}, wallColorY}
    );

    // North Wall (y = +halfL, normal pointing -Y)
    AddQuad(vertices, indices,
        Vertex{{ halfW, halfL, 0.0f},   {0.0f, -1.0f, 0.0f}, { 0.0f, 0.0f}, wallColorY},
        Vertex{{-halfW, halfL, 0.0f},   {0.0f, -1.0f, 0.0f}, {20.0f, 0.0f}, wallColorY},
        Vertex{{-halfW, halfL, height}, {0.0f, -1.0f, 0.0f}, {20.0f, 4.0f}, wallColorY},
        Vertex{{ halfW, halfL, height}, {0.0f, -1.0f, 0.0f}, { 0.0f, 4.0f}, wallColorY}
    );

    // West Wall (x = -halfW, normal pointing +X)
    AddQuad(vertices, indices,
        Vertex{{-halfW,  halfL, 0.0f},   {1.0f, 0.0f, 0.0f}, { 0.0f, 0.0f}, wallColorX},
        Vertex{{-halfW, -halfL, 0.0f},   {1.0f, 0.0f, 0.0f}, {20.0f, 0.0f}, wallColorX},
        Vertex{{-halfW, -halfL, height}, {1.0f, 0.0f, 0.0f}, {20.0f, 4.0f}, wallColorX},
        Vertex{{-halfW,  halfL, height}, {1.0f, 0.0f, 0.0f}, { 0.0f, 4.0f}, wallColorX}
    );

    // East Wall (x = +halfW, normal pointing -X)
    AddQuad(vertices, indices,
        Vertex{{halfW, -halfL, 0.0f},   {-1.0f, 0.0f, 0.0f}, { 0.0f, 0.0f}, wallColorX},
        Vertex{{halfW,  halfL, 0.0f},   {-1.0f, 0.0f, 0.0f}, {20.0f, 0.0f}, wallColorX},
        Vertex{{halfW,  halfL, height}, {-1.0f, 0.0f, 0.0f}, {20.0f, 4.0f}, wallColorX},
        Vertex{{halfW, -halfL, height}, {-1.0f, 0.0f, 0.0f}, { 0.0f, 4.0f}, wallColorX}
    );

    // 4. 3 Distinct Tactical Obstacle Pillars (2.5m x 2.5m x 5m)
    // Pillar 1: Orange accent (Tactical Bomb Site Alpha cover)
    const uint32_t pillar1Color = PackRGBA(210, 120, 40);
    AddBox(vertices, indices, -9.5f, -7.0f, -8.5f, -6.0f, 0.0f, 5.0f, pillar1Color);

    // Pillar 2: Cyan accent (Tactical Bomb Site Bravo cover)
    const uint32_t pillar2Color = PackRGBA(40, 140, 210);
    AddBox(vertices, indices, 6.0f, 8.5f, 4.5f, 7.0f, 0.0f, 5.0f, pillar2Color);

    // Pillar 3: Neutral Gunmetal (Mid Lane high divider)
    const uint32_t pillar3Color = PackRGBA(120, 128, 138);
    AddBox(vertices, indices, -1.5f, 1.5f, 8.0f, 11.5f, 0.0f, 6.0f, pillar3Color);

    MeshBuffer mesh;
    mesh.Upload(
        allocator,
        device,
        transferQueue,
        pool,
        vertices.data(),
        vertices.size(),
        indices.data(),
        indices.size()
    );

    return mesh;
}

} // namespace client::renderer
