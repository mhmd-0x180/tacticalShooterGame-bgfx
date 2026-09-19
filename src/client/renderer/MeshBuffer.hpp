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
#include <cstddef>
#include <vector>

namespace client::renderer {

// -----------------------------------------------------------------------------
// Standard Vertex Format (VertexPosNormCol, 16-byte aligned)
// -----------------------------------------------------------------------------
struct alignas(16) Vertex {
    float    pos[3]{0.0f, 0.0f, 0.0f};    // Local 3D coordinate (x, y, z)
    float    normal[3]{0.0f, 1.0f, 0.0f}; // Surface normal vector (nx, ny, nz)
    float    uv[2]{0.0f, 0.0f};           // Primary Diffuse Texture coordinates (u, v)
    uint32_t color{0xFFFFFFFFu};          // Packed 8-8-8-8 RGBA (little-endian: R in LSB, A in MSB)
    float    uv2[2]{0.0f, 0.0f};          // Secondary / Normal Map coordinates (u, v)
};

// Helper: Pack RGBA bytes into uint32_t
constexpr uint32_t PackRGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept {
    return static_cast<uint32_t>(r) |
          (static_cast<uint32_t>(g) << 8) |
          (static_cast<uint32_t>(b) << 16) |
          (static_cast<uint32_t>(a) << 24);
}

// -----------------------------------------------------------------------------
// Combined Device-Local Vertex + Index Buffer
// -----------------------------------------------------------------------------
class MeshBuffer {
public:
    MeshBuffer() noexcept = default;
    ~MeshBuffer() noexcept;

    // Moveable
    MeshBuffer(MeshBuffer&& other) noexcept;
    MeshBuffer& operator=(MeshBuffer&& other) noexcept;

    // Non-copyable
    MeshBuffer(const MeshBuffer&) = delete;
    MeshBuffer& operator=(const MeshBuffer&) = delete;

    /// Uploads vertices and indices into a single device-local VMA buffer via a transient staging pipeline.
    bool Upload(
        VmaAllocator allocator,
        VkDevice device,
        VkQueue transferQueue,
        VkCommandPool pool,
        const Vertex* vertices,
        size_t vertexCount,
        const uint32_t* indices,
        size_t indexCount
    ) noexcept;

    /// Destroys GPU buffer resources.
    void Destroy() noexcept;

    /// Binds combined vertex/index buffer and dispatches indexed draw call.
    void Draw(VkCommandBuffer cmd) const noexcept;

    [[nodiscard]] bool IsValid() const noexcept { return m_buffer != VK_NULL_HANDLE; }
    [[nodiscard]] VkBuffer GetBuffer() const noexcept { return m_buffer; }
    [[nodiscard]] uint32_t GetVertexCount() const noexcept { return m_vertexCount; }
    [[nodiscard]] uint32_t GetIndexCount() const noexcept { return m_indexCount; }

private:
    VmaAllocator  m_allocator{VK_NULL_HANDLE};
    VkBuffer      m_buffer{VK_NULL_HANDLE};
    VmaAllocation m_allocation{VK_NULL_HANDLE};

    uint32_t      m_vertexCount{0};
    uint32_t      m_indexCount{0};
    VkDeviceSize  m_indexOffset{0};
};

// -----------------------------------------------------------------------------
// Helper Primitive Generator: 40m x 40m x 8m Tactical Greybox Arena
// -----------------------------------------------------------------------------
[[nodiscard]] MeshBuffer CreateGreyboxArena(
    VmaAllocator allocator,
    VkDevice device,
    VkQueue transferQueue,
    VkCommandPool pool
) noexcept;

} // namespace client::renderer
