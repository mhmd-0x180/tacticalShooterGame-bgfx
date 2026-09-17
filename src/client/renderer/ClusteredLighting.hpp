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
#include <type_traits>

#include "simulation/SimulationTypes.hpp"

namespace client::renderer {

// -----------------------------------------------------------------------------
// Clustered Grid Constants
// -----------------------------------------------------------------------------
inline constexpr uint32_t CLUSTER_TILE_SIZE          = 16;     // 16x16 pixels per screen tile
inline constexpr uint32_t CLUSTER_DEPTH_SLICES       = 24;     // 24 logarithmic depth slices
inline constexpr float    CLUSTER_Z_NEAR             = 0.1f;   // Near plane
inline constexpr float    CLUSTER_Z_FAR              = 100.0f; // Far plane
inline constexpr uint32_t MAX_POINT_LIGHTS           = 256;    // Maximum dynamic point lights
inline constexpr uint32_t MAX_LIGHTS_PER_CLUSTER     = 64;     // Light index cap per cluster

// -----------------------------------------------------------------------------
// 16-Byte Aligned GLSL std430 SSBO Data Structures
// -----------------------------------------------------------------------------
struct alignas(16) Vec4 {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};
    float w{0.0f};

    constexpr Vec4() noexcept = default;
    constexpr Vec4(float inX, float inY, float inZ, float inW) noexcept
        : x(inX), y(inY), z(inZ), w(inW) {}
};

struct alignas(16) PointLight {
    simulation::Vec3 position{0.0f, 0.0f, 0.0f};
    float            radius{1.0f};
    simulation::Vec3 color{1.0f, 1.0f, 1.0f};
    float            intensity{1.0f};
};

struct alignas(16) ClusterAABB {
    Vec4 minPoint{-1.0f, -1.0f, -1.0f, 1.0f}; // Min bounding point in view space
    Vec4 maxPoint{ 1.0f,  1.0f,  1.0f, 1.0f}; // Max bounding point in view space
};

struct LightGrid {
    uint32_t offset{0}; // Start offset in globalLightIndexListBuffer
    uint32_t count{0};  // Number of active point lights intersecting this cluster
};

// Compile-time validation for std430 memory layouts
static_assert(sizeof(Vec4) == 16 && alignof(Vec4) == 16, "Vec4 must be 16 bytes with 16-byte alignment!");
static_assert(sizeof(PointLight) == 32 && alignof(PointLight) == 16, "PointLight must be 32 bytes with 16-byte alignment!");
static_assert(sizeof(ClusterAABB) == 32 && alignof(ClusterAABB) == 16, "ClusterAABB must be 32 bytes with 16-byte alignment!");
static_assert(sizeof(LightGrid) == 8, "LightGrid must be exactly 8 bytes!");

static_assert(std::is_standard_layout_v<PointLight> && std::is_trivially_copyable_v<PointLight>, "PointLight must be standard layout POD!");
static_assert(std::is_standard_layout_v<ClusterAABB> && std::is_trivially_copyable_v<ClusterAABB>, "ClusterAABB must be standard layout POD!");
static_assert(std::is_standard_layout_v<LightGrid> && std::is_trivially_copyable_v<LightGrid>, "LightGrid must be standard layout POD!");

// -----------------------------------------------------------------------------
// Clustered Forward+ Light Culling Pipeline
// -----------------------------------------------------------------------------
class ClusteredLighting {
public:
    struct BufferResource {
        VkBuffer      buffer{VK_NULL_HANDLE};
        VmaAllocation allocation{VK_NULL_HANDLE};
        VkDeviceSize  size{0};
        void*         mappedData{nullptr};
    };

    ClusteredLighting() noexcept = default;
    ~ClusteredLighting() noexcept;

    // Non-copyable
    ClusteredLighting(const ClusteredLighting&) = delete;
    ClusteredLighting& operator=(const ClusteredLighting&) = delete;

    /// Initializes cluster grid buffers and persistently mapped light SSBO.
    void Init(VkDevice device, VmaAllocator allocator, uint32_t width, uint32_t height) noexcept;

    /// Shuts down and deallocates all Vulkan VMA buffers.
    void Shutdown() noexcept;

    /// Updates dynamic point light data with strictly zero heap allocations.
    void UpdateLights(const PointLight* lights, uint32_t lightCount) noexcept;

    /// Re-allocates grid-dependent buffers when the swapchain or window is resized.
    void OnResize(uint32_t newWidth, uint32_t newHeight) noexcept;

    [[nodiscard]] uint32_t GetGridDimX() const noexcept { return m_gridDimX; }
    [[nodiscard]] uint32_t GetGridDimY() const noexcept { return m_gridDimY; }
    [[nodiscard]] uint32_t GetGridDimZ() const noexcept { return CLUSTER_DEPTH_SLICES; }
    [[nodiscard]] uint32_t GetClusterCount() const noexcept { return m_clusterCount; }
    [[nodiscard]] uint32_t GetActiveLightCount() const noexcept { return m_activeLightCount; }

    [[nodiscard]] VkBuffer GetClusterAABBBuffer() const noexcept { return m_clusterAABBBuffer.buffer; }
    [[nodiscard]] VkBuffer GetLightBuffer() const noexcept { return m_lightBuffer.buffer; }
    [[nodiscard]] VkBuffer GetLightGridBuffer() const noexcept { return m_lightGridBuffer.buffer; }
    [[nodiscard]] VkBuffer GetGlobalLightIndexListBuffer() const noexcept { return m_globalLightIndexListBuffer.buffer; }
    [[nodiscard]] VkBuffer GetGlobalLightIndexCounter() const noexcept { return m_globalLightIndexCounter.buffer; }

private:
    void AllocateGridDependentBuffers() noexcept;
    void FreeGridDependentBuffers() noexcept;

    VkDevice     m_device{VK_NULL_HANDLE};
    VmaAllocator m_allocator{VK_NULL_HANDLE};

    uint32_t m_width{0};
    uint32_t m_height{0};
    uint32_t m_gridDimX{0};
    uint32_t m_gridDimY{0};
    uint32_t m_clusterCount{0};
    uint32_t m_activeLightCount{0};

    // VMA Allocated SSBO Buffers
    BufferResource m_clusterAABBBuffer{};          // Cluster frustum view-space bounds
    BufferResource m_lightBuffer{};              // PointLight array (persistently mapped)
    BufferResource m_lightGridBuffer{};          // LightGrid array (offset + count per cluster)
    BufferResource m_globalLightIndexListBuffer; // Binned light index array
    BufferResource m_globalLightIndexCounter{};  // Atomic counter for index packing
};

} // namespace client::renderer
