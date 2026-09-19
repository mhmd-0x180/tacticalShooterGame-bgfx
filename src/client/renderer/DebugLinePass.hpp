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

#include "simulation/SimulationTypes.hpp"
#include "simulation/CollisionWorld.hpp"
#include "core/ConsoleVariables.hpp"

#include <array>
#include <cstdint>
#include <cstddef>

namespace client {
    class RemoteEntityManager;
}

namespace client::renderer {

// -----------------------------------------------------------------------------
// Debug Vertex Layout (16 bytes)
// -----------------------------------------------------------------------------
struct DebugVertex {
    simulation::Vec3 pos;   // 12 bytes
    uint32_t         color; // 4 bytes (RGBA8 UNORM packed)
};

static_assert(sizeof(DebugVertex) == 16, "DebugVertex must be exactly 16 bytes!");

// Color helper (RGBA8 UNORM packed into uint32_t)
inline constexpr uint32_t MakeDebugColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept {
    return static_cast<uint32_t>(r) |
          (static_cast<uint32_t>(g) << 8) |
          (static_cast<uint32_t>(b) << 16) |
          (static_cast<uint32_t>(a) << 24);
}

namespace DebugColors {
    inline constexpr uint32_t Red     = MakeDebugColor(255, 30, 30, 255);
    inline constexpr uint32_t Green   = MakeDebugColor(30, 255, 30, 255);
    inline constexpr uint32_t Blue    = MakeDebugColor(50, 100, 255, 255);
    inline constexpr uint32_t Cyan    = MakeDebugColor(0, 255, 255, 255);
    inline constexpr uint32_t Yellow  = MakeDebugColor(255, 255, 0, 255);
    inline constexpr uint32_t Orange  = MakeDebugColor(255, 140, 0, 255);
    inline constexpr uint32_t White   = MakeDebugColor(255, 255, 255, 255);
    inline constexpr uint32_t Magenta = MakeDebugColor(255, 0, 255, 255);
}

// -----------------------------------------------------------------------------
// Persistent Trace Structures (Fixed capacity, zero runtime heap allocations)
// -----------------------------------------------------------------------------
struct PersistentLine {
    simulation::Vec3 start{0.0f, 0.0f, 0.0f};
    simulation::Vec3 end{0.0f, 0.0f, 0.0f};
    uint32_t         color{0};
    float            remainingTime{0.0f};
};

struct PersistentCapsule {
    simulation::Vec3 start{0.0f, 0.0f, 0.0f};
    simulation::Vec3 end{0.0f, 0.0f, 0.0f};
    float            radius{0.0f};
    float            halfHeight{0.0f};
    uint32_t         color{0};
    float            remainingTime{0.0f};
};

struct PersistentImpact {
    simulation::Vec3 position{0.0f, 0.0f, 0.0f};
    simulation::Vec3 normal{0.0f, 0.0f, 1.0f};
    uint32_t         color{0};
    float            remainingTime{0.0f};
};

// -----------------------------------------------------------------------------
// DebugLinePass: Immediate-Mode 3D Line Drawing Pass
// -----------------------------------------------------------------------------
class DebugLinePass {
public:
    static constexpr size_t MAX_FRAMES_IN_FLIGHT = 2;
    static constexpr size_t BUFFER_SIZE_BYTES    = 8 * 1024 * 1024; // 8 MB host-visible ring buffer
    static constexpr size_t MAX_VERTICES         = BUFFER_SIZE_BYTES / sizeof(DebugVertex); // 524,288 vertices (262,144 lines)

    static constexpr size_t MAX_PERSISTENT_LINES    = 256;
    static constexpr size_t MAX_PERSISTENT_CAPSULES = 64;
    static constexpr size_t MAX_PERSISTENT_IMPACTS  = 256;

    DebugLinePass() noexcept = default;
    ~DebugLinePass() noexcept;

    DebugLinePass(const DebugLinePass&) = delete;
    DebugLinePass& operator=(const DebugLinePass&) = delete;

    bool Initialize(
        VkDevice device,
        VmaAllocator allocator,
        VkRenderPass renderPass,
        VkSampleCountFlagBits msaaSamples = VK_SAMPLE_COUNT_4_BIT
    ) noexcept;

    void Shutdown() noexcept;

    /// Advances frame slot and resets transient vertex count for the new frame.
    void BeginFrame(uint32_t frameIndex) noexcept;

    /// Updates lifetime of active persistent hitscan rays and swept capsule trajectories.
    void Update(float dt) noexcept;

    // --- Immediate-Mode Drawing Primitives (Zero heap allocations) ---
    void DrawLine(const simulation::Vec3& start, const simulation::Vec3& end, uint32_t color) noexcept;
    void DrawOBB(const simulation::OBB& obb, uint32_t color) noexcept;
    void DrawAABB(const simulation::Vec3& min, const simulation::Vec3& max, uint32_t color) noexcept;
    void DrawSphere(const simulation::Vec3& center, float radius, uint32_t color, int segments = 16) noexcept;
    void DrawCapsule(const simulation::Vec3& center, float radius, float halfHeight, uint32_t color, int segments = 12) noexcept;
    void DrawSweptCapsule(const simulation::Vec3& start, const simulation::Vec3& end, float radius, float halfHeight, uint32_t color) noexcept;

    // --- High-Level Game State Visualizers ---
    void DrawPlayerHitboxes(const simulation::PlayerStateHot& state) noexcept;
    void DrawCollisionGeometry(const simulation::CollisionWorld& world, uint32_t color = DebugColors::Orange) noexcept;

    // --- Persistent Trace Registrations ---
    /// Shot fired: 2.0s persistent line (Green for validated hit, Red for miss)
    void AddHitscanTrace(const simulation::Vec3& from, const simulation::Vec3& to, bool hit) noexcept;

    /// Hitscan visual ray with custom duration and color (e.g. 0.1s Cyan for local prediction)
    void AddHitscanRay(const simulation::Vec3& from, const simulation::Vec3& to, float duration = 0.1f, uint32_t color = DebugColors::Cyan) noexcept;

    /// Jump/land: persistent swept kinematic capsule trajectory in cyan (2.0s)
    void AddSweptCapsuleTrajectory(const simulation::Vec3& start, const simulation::Vec3& end, float radius, float halfHeight) noexcept;

    /// Bullet impact hole / decal marker on surfaces (CS/Valorant style, e.g. 5.0s persistent Decal mark)
    void AddBulletImpact(const simulation::Vec3& position, const simulation::Vec3& normal, float duration = 5.0f, uint32_t color = DebugColors::Yellow) noexcept;
    void DrawBulletImpact(const simulation::Vec3& position, const simulation::Vec3& normal, uint32_t color, float radius = 0.035f) noexcept;

    /// Submits and renders all queued debug lines within the active Forward+ RenderPass.
    void Render(
        VkCommandBuffer cmd,
        const float viewProj[16],
        uint32_t frameIndex,
        const simulation::CollisionWorld* collisionWorld = nullptr,
        const simulation::PlayerStateHot* localPlayer = nullptr,
        const client::RemoteEntityManager* remoteEntities = nullptr
    ) noexcept;

    [[nodiscard]] uint32_t GetVertexCount(uint32_t frameIndex) const noexcept {
        return (frameIndex < MAX_FRAMES_IN_FLIGHT) ? m_vertexCounts[frameIndex] : 0;
    }

private:
    bool CreatePipeline(VkRenderPass renderPass, VkSampleCountFlagBits msaaSamples) noexcept;
    bool CreateBuffers() noexcept;
    void DestroyBuffers() noexcept;
    VkShaderModule CreateShaderModule(const uint32_t* code, size_t sizeBytes) noexcept;

    VkDevice         m_device{VK_NULL_HANDLE};
    VmaAllocator     m_allocator{VK_NULL_HANDLE};
    VkPipelineLayout m_pipelineLayout{VK_NULL_HANDLE};
    VkPipeline       m_pipeline{VK_NULL_HANDLE};

    // Pre-allocated 64 KB transient host-visible vertex buffers (double-buffered)
    std::array<VkBuffer, MAX_FRAMES_IN_FLIGHT>      m_vertexBuffers{};
    std::array<VmaAllocation, MAX_FRAMES_IN_FLIGHT> m_allocations{};
    std::array<DebugVertex*, MAX_FRAMES_IN_FLIGHT>  m_mappedVertices{};
    std::array<uint32_t, MAX_FRAMES_IN_FLIGHT>      m_vertexCounts{};

    uint32_t m_currentFrame{0};

    // Persistent shape rings (Zero runtime heap allocations)
    std::array<PersistentLine, MAX_PERSISTENT_LINES>       m_persistentLines{};
    size_t                                                 m_persistentLineCount{0};

    std::array<PersistentCapsule, MAX_PERSISTENT_CAPSULES> m_persistentCapsules{};
    size_t                                                 m_persistentCapsuleCount{0};

    std::array<PersistentImpact, MAX_PERSISTENT_IMPACTS>   m_persistentImpacts{};
    size_t                                                 m_persistentImpactCount{0};
};

} // namespace client::renderer
