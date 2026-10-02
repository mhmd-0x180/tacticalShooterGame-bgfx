#pragma once

#include <cstdint>
#include <cstddef>
#include <memory>

#include "SimulationTypes.hpp"

namespace JPH {
    class PhysicsSystem;
    class TempAllocatorImpl;
    class JobSystem;
    class BodyID;
    class Shape;
}

namespace simulation {

namespace Layers {
    inline constexpr uint16_t NON_MOVING = 0; // Static map geometry
    inline constexpr uint16_t MOVING     = 1; // Dynamic characters / hitboxes
    inline constexpr uint16_t NUM_LAYERS = 2;
}

// -----------------------------------------------------------------------------
// Query Hit Result Structures
// -----------------------------------------------------------------------------
struct SweepHit {
    bool  hasHit{false};
    float fraction{1.0f}; // 0.0 to 1.0 along delta
    Vec3  hitPoint{0.0f, 0.0f, 0.0f};
    Vec3  hitNormal{0.0f, 0.0f, 1.0f};
};

struct RaycastHit {
    bool  hasHit{false};
    float fraction{1.0f};
    Vec3  hitPoint{0.0f, 0.0f, 0.0f};
    Vec3  hitNormal{0.0f, 0.0f, 1.0f};
};

// -----------------------------------------------------------------------------
// CollisionWorld: Minimal, Deterministic Jolt Physics Abstraction
// -----------------------------------------------------------------------------
class CollisionWorld {
public:
    CollisionWorld() noexcept;
    ~CollisionWorld() noexcept;

    // Non-copyable
    CollisionWorld(const CollisionWorld&) = delete;
    CollisionWorld& operator=(const CollisionWorld&) = delete;

    // Moveable
    CollisionWorld(CollisionWorld&& other) noexcept;
    CollisionWorld& operator=(CollisionWorld&& other) noexcept;

    /// Initializes Jolt physics system with 4MB TempAllocator and single-threaded deterministic model.
    bool Initialize() noexcept;

    /// Shuts down Jolt physics and cleans up all body/shape allocations.
    void Shutdown() noexcept;

    /// Clears any loaded static level geometry and shapes without tearing down the physics world.
    void ClearStaticMap() noexcept;

    /// Builds a static JPH::MeshShape from raw triangle data (zero friction/restitution).
    void LoadStaticMesh(
        const float* vertices,
        size_t vertCount,
        const uint32_t* indices,
        size_t indexCount
    ) noexcept;

    /// Loads a pre-cooked JPH::Shape directly into the physics world (zero mesh bake time).
    void LoadStaticShape(const JPH::Shape* shape) noexcept;

    /// Direct access to underlying JPH::PhysicsSystem
    [[nodiscard]] JPH::PhysicsSystem* GetPhysicsSystem() noexcept;

    /// Read-only accessors for currently loaded static level collision geometry (for debug wireframe rendering)
    [[nodiscard]] const float* GetStaticVertices() const noexcept;
    [[nodiscard]] size_t GetStaticVertexCount() const noexcept;
    [[nodiscard]] const uint32_t* GetStaticIndices() const noexcept;
    [[nodiscard]] size_t GetStaticIndexCount() const noexcept;

    /// Sweeps a vertical capsule through the world against static level geometry.
    /// Strictly zero heap allocations on the query hot path.
    [[nodiscard]] SweepHit SweepCapsule(
        Vec3 start,
        Vec3 delta,
        float radius,
        float halfHeight
    ) const noexcept;

    /// Casts an authoritative line trace for bullet hitscan validation.
    /// Strictly zero heap allocations on the query hot path.
    [[nodiscard]] bool Raycast(
        Vec3 start,
        Vec3 dir,
        float maxDist,
        RaycastHit& outHit
    ) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace simulation
