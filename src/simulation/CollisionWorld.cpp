#include "CollisionWorld.hpp"
#include "PlayerController.hpp"

#include "core/Logger.hpp"

#include <iostream>
#include <vector>
#include <cmath>
#include <mutex>
#include <cstdarg>
#include <cstdio>

// -----------------------------------------------------------------------------
// Jolt Physics Core Headers (Suppress external conversion warnings under -Werror)
// -----------------------------------------------------------------------------
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace simulation {

// -----------------------------------------------------------------------------
// Jolt Layer Definitions
// -----------------------------------------------------------------------------
namespace BroadPhaseLayers {
    static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
    static constexpr JPH::BroadPhaseLayer MOVING(1);
    static constexpr uint32_t NUM_LAYERS = 2;
}

// BroadPhaseLayerInterface implementation
class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        mObjectToBroadPhase[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        mObjectToBroadPhase[Layers::MOVING]     = BroadPhaseLayers::MOVING;
    }

    uint32_t GetNumBroadPhaseLayers() const override {
        return BroadPhaseLayers::NUM_LAYERS;
    }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        JPH_ASSERT(inLayer < Layers::NUM_LAYERS);
        return mObjectToBroadPhase[inLayer];
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch ((JPH::BroadPhaseLayer::Type)inLayer) {
            case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::NON_MOVING: return "NON_MOVING";
            case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::MOVING:     return "MOVING";
            default: JPH_ASSERT(false); return "INVALID";
        }
    }
#endif

private:
    JPH::BroadPhaseLayer mObjectToBroadPhase[Layers::NUM_LAYERS];
};

// Object vs BroadPhase layer filter
class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        switch (inLayer1) {
            case Layers::NON_MOVING:
                return inLayer2 == BroadPhaseLayers::MOVING;
            case Layers::MOVING:
                return true;
            default:
                return false;
        }
    }
};

// Object vs Object layer filter
class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        switch (inObject1) {
            case Layers::NON_MOVING:
                return inObject2 == Layers::MOVING;
            case Layers::MOVING:
                return true;
            default:
                return false;
        }
    }
};

// -----------------------------------------------------------------------------
// CollisionWorld Internal Implementation (Pimpl)
// -----------------------------------------------------------------------------
struct CollisionWorld::Impl {
    BPLayerInterfaceImpl                bpLayerInterface{};
    ObjectVsBroadPhaseLayerFilterImpl   objVsBpFilter{};
    ObjectLayerPairFilterImpl           objPairFilter{};

    std::unique_ptr<JPH::TempAllocatorImpl> tempAllocator{};
    std::unique_ptr<JPH::JobSystem>         jobSystem{};
    std::unique_ptr<JPH::PhysicsSystem>     physicsSystem{};

    JPH::BodyID                             staticBodyId{};

    // Pre-allocated vertical capsule shapes to eliminate heap allocations during sweeps
    JPH::Ref<JPH::Shape>                    standingCapsuleShape{};
    JPH::Ref<JPH::Shape>                    crouchingCapsuleShape{};

    // Retained copy of active static collision geometry for debug wireframe rendering (r_showCollision)
    std::vector<float>                      staticVertices{};
    std::vector<uint32_t>                   staticIndices{};

    // Helper: Creates a vertical capsule aligned with the world Z-axis
    static JPH::Ref<JPH::Shape> CreateVerticalCapsule(float radius, float halfHeight) {
        // Jolt capsules default to Y-axis orientation; rotate 90 degrees around X to align with Z-axis
        const float cylinderHalfH = std::max(0.01f, halfHeight - radius);
        const JPH::Quat rotation = JPH::Quat::sRotation(JPH::Vec3::sAxisX(), 0.5f * JPH::JPH_PI);

        return new JPH::RotatedTranslatedShape(
            JPH::Vec3::sZero(),
            rotation,
            new JPH::CapsuleShape(cylinderHalfH, radius)
        );
    }
};

static void JoltTraceImpl(const char* inFMT, ...) {
    char buffer[1024];
    va_list list;
    va_start(list, inFMT);
    vsnprintf(buffer, sizeof(buffer), inFMT, list);
    va_end(list);

    LOG_DEBUG(core::LogCategory::Physics, "[Jolt] {}", buffer);
}

#ifdef JPH_ENABLE_ASSERTS
static bool JoltAssertFailedImpl(const char* inExpression, const char* inMessage, const char* inFile, JPH::uint inLine) {
    LOG_WARN(core::LogCategory::Physics, "[Jolt ASSERT] {} ({}) at {}:{}", inExpression, inMessage ? inMessage : "", inFile, inLine);
    return false; // Return false so execution continues without raising EXCEPTION_BREAKPOINT (int 3)
}
#endif

static std::once_flag g_joltInitOnce;

static void EnsureJoltGlobalInit() {
    std::call_once(g_joltInitOnce, []() {
        JPH::RegisterDefaultAllocator();

        JPH::Trace = JoltTraceImpl;
#ifdef JPH_ENABLE_ASSERTS
        JPH::AssertFailed = JoltAssertFailedImpl;
#endif

        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    });
}

CollisionWorld::CollisionWorld() noexcept
    : m_impl(std::make_unique<Impl>()) {}

CollisionWorld::~CollisionWorld() noexcept {
    Shutdown();
}

CollisionWorld::CollisionWorld(CollisionWorld&& other) noexcept = default;
CollisionWorld& CollisionWorld::operator=(CollisionWorld&& other) noexcept = default;

bool CollisionWorld::Initialize() noexcept {
    EnsureJoltGlobalInit();

    // 1. Pre-allocate 4 MB linear TempAllocator
    constexpr uint32_t TEMP_ALLOCATOR_SIZE = 4 * 1024 * 1024;
    m_impl->tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(TEMP_ALLOCATOR_SIZE);

    // 2. Single-threaded / deterministic execution model (0 worker threads)
    m_impl->jobSystem = std::make_unique<JPH::JobSystemThreadPool>(
        JPH::cMaxPhysicsJobs,
        JPH::cMaxPhysicsBarriers,
        0
    );

    // 3. Initialize PhysicsSystem
    constexpr uint32_t MAX_BODIES             = 1024;
    constexpr uint32_t NUM_BODY_MUTEXES       = 0;
    constexpr uint32_t MAX_BODY_PAIRS         = 2048;
    constexpr uint32_t MAX_CONTACT_CONSTRAINTS = 1024;

    m_impl->physicsSystem = std::make_unique<JPH::PhysicsSystem>();
    m_impl->physicsSystem->Init(
        MAX_BODIES,
        NUM_BODY_MUTEXES,
        MAX_BODY_PAIRS,
        MAX_CONTACT_CONSTRAINTS,
        m_impl->bpLayerInterface,
        m_impl->objVsBpFilter,
        m_impl->objPairFilter
    );

    // 4. Pre-create vertical capsules (standing and crouching)
    m_impl->standingCapsuleShape = Impl::CreateVerticalCapsule(
        MovementConfig::CAPSULE_RADIUS,
        MovementConfig::STAND_HALF_H
    );

    m_impl->crouchingCapsuleShape = Impl::CreateVerticalCapsule(
        MovementConfig::CAPSULE_RADIUS,
        MovementConfig::CROUCH_HALF_H
    );

    m_impl->physicsSystem->OptimizeBroadPhase();

    return true;
}

void CollisionWorld::Shutdown() noexcept {
    if (!m_impl || !m_impl->physicsSystem) return;

    ClearStaticMap();

    m_impl->standingCapsuleShape  = nullptr;
    m_impl->crouchingCapsuleShape = nullptr;
    m_impl->physicsSystem         = nullptr;
    m_impl->jobSystem             = nullptr;
    m_impl->tempAllocator         = nullptr;
}

void CollisionWorld::ClearStaticMap() noexcept {
    if (!m_impl || !m_impl->physicsSystem) return;

    if (!m_impl->staticBodyId.IsInvalid()) {
        auto& bodyInterface = m_impl->physicsSystem->GetBodyInterface();
        bodyInterface.RemoveBody(m_impl->staticBodyId);
        bodyInterface.DestroyBody(m_impl->staticBodyId);
        m_impl->staticBodyId = JPH::BodyID();
    }

    m_impl->staticVertices.clear();
    m_impl->staticIndices.clear();
}

void CollisionWorld::LoadStaticMesh(
    const float* vertices,
    size_t vertCount,
    const uint32_t* indices,
    size_t indexCount
) noexcept {
    if (!m_impl || !m_impl->physicsSystem || !vertices || vertCount == 0 || !indices || indexCount == 0) {
        return;
    }

    // Retain a local copy of static mesh for immediate-mode debug wireframe drawing (r_showCollision)
    m_impl->staticVertices.assign(vertices, vertices + vertCount * 3);
    m_impl->staticIndices.assign(indices, indices + indexCount);

    auto& bodyInterface = m_impl->physicsSystem->GetBodyInterface();

    // Destroy existing level geometry if reloading
    if (!m_impl->staticBodyId.IsInvalid()) {
        bodyInterface.RemoveBody(m_impl->staticBodyId);
        bodyInterface.DestroyBody(m_impl->staticBodyId);
        m_impl->staticBodyId = JPH::BodyID();
    }

    // Build Jolt vertex and triangle collections
    JPH::VertexList joltVertices;
    joltVertices.reserve(vertCount);
    for (size_t i = 0; i < vertCount; ++i) {
        joltVertices.push_back(JPH::Float3(
            vertices[i * 3 + 0],
            vertices[i * 3 + 1],
            vertices[i * 3 + 2]
        ));
    }

    JPH::IndexedTriangleList joltTriangles;
    joltTriangles.reserve(indexCount / 3);
    for (size_t i = 0; i < indexCount; i += 3) {
        joltTriangles.push_back(JPH::IndexedTriangle(
            indices[i + 0],
            indices[i + 1],
            indices[i + 2]
        ));
    }

    // Construct static mesh shape
    JPH::MeshShapeSettings meshSettings(joltVertices, joltTriangles);
    JPH::ShapeSettings::ShapeResult shapeResult = meshSettings.Create();

    if (!shapeResult.IsValid()) {
        std::cerr << "[CollisionWorld] Failed to build JPH::MeshShape: "
                  << shapeResult.GetError().c_str() << std::endl;
        return;
    }

    JPH::BodyCreationSettings bodySettings(
        shapeResult.Get(),
        JPH::RVec3::sZero(),
        JPH::Quat::sIdentity(),
        JPH::EMotionType::Static,
        Layers::NON_MOVING
    );

    // Pure frictionless/restitution-free static collider
    bodySettings.mFriction    = 0.0f;
    bodySettings.mRestitution = 0.0f;

    m_impl->staticBodyId = bodyInterface.CreateAndAddBody(
        bodySettings,
        JPH::EActivation::DontActivate
    );

    m_impl->physicsSystem->OptimizeBroadPhase();
}

void CollisionWorld::LoadStaticShape(const JPH::Shape* shape) noexcept {
    if (!m_impl || !m_impl->physicsSystem || !shape) {
        return;
    }

    auto& bodyInterface = m_impl->physicsSystem->GetBodyInterface();

    // Destroy existing level geometry if reloading
    if (!m_impl->staticBodyId.IsInvalid()) {
        bodyInterface.RemoveBody(m_impl->staticBodyId);
        bodyInterface.DestroyBody(m_impl->staticBodyId);
        m_impl->staticBodyId = JPH::BodyID();
    }

    JPH::BodyCreationSettings bodySettings(
        shape,
        JPH::RVec3::sZero(),
        JPH::Quat::sIdentity(),
        JPH::EMotionType::Static,
        Layers::NON_MOVING
    );

    bodySettings.mFriction    = 0.0f;
    bodySettings.mRestitution = 0.0f;

    m_impl->staticBodyId = bodyInterface.CreateAndAddBody(
        bodySettings,
        JPH::EActivation::DontActivate
    );

    m_impl->physicsSystem->OptimizeBroadPhase();
}

JPH::PhysicsSystem* CollisionWorld::GetPhysicsSystem() noexcept {
    return m_impl ? m_impl->physicsSystem.get() : nullptr;
}

const float* CollisionWorld::GetStaticVertices() const noexcept {
    return (m_impl && !m_impl->staticVertices.empty()) ? m_impl->staticVertices.data() : nullptr;
}

size_t CollisionWorld::GetStaticVertexCount() const noexcept {
    return m_impl ? (m_impl->staticVertices.size() / 3) : 0;
}

const uint32_t* CollisionWorld::GetStaticIndices() const noexcept {
    return (m_impl && !m_impl->staticIndices.empty()) ? m_impl->staticIndices.data() : nullptr;
}

size_t CollisionWorld::GetStaticIndexCount() const noexcept {
    return m_impl ? m_impl->staticIndices.size() : 0;
}

SweepHit CollisionWorld::SweepCapsule(
    Vec3 start,
    Vec3 delta,
    float radius,
    float halfHeight
) const noexcept {
    SweepHit hit;
    hit.hasHit    = false;
    hit.fraction  = 1.0f;
    hit.hitPoint  = start + delta;
    hit.hitNormal = Vec3{0.0f, 0.0f, 1.0f};

    if (!m_impl || !m_impl->physicsSystem) return hit;

    const float deltaSq = delta.LengthSq();
    if (deltaSq < 0.000001f) {
        return hit;
    }

    // Select pre-allocated vertical capsule matching requested stance
    const bool isCrouched = halfHeight < (MovementConfig::STAND_HALF_H - 0.05f);
    JPH::Ref<JPH::Shape> shape = isCrouched ? m_impl->crouchingCapsuleShape : m_impl->standingCapsuleShape;
    if (!shape) {
        shape = Impl::CreateVerticalCapsule(radius, halfHeight);
    }
    if (!shape) {
        return hit;
    }

    const JPH::RShapeCast shapeCast = JPH::RShapeCast::sFromWorldTransform(
        shape.GetPtr(),
        JPH::Vec3::sReplicate(1.0f),
        JPH::RMat44::sTranslation(JPH::RVec3(start.x, start.y, start.z)),
        JPH::Vec3(delta.x, delta.y, delta.z)
    );

    JPH::ShapeCastSettings castSettings;
    castSettings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
    castSettings.mActiveEdgeMode        = JPH::EActiveEdgeMode::CollideOnlyWithActive;

    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;

    // Single-threaded, zero heap allocation query against static level geometry
    m_impl->physicsSystem->GetNarrowPhaseQuery().CastShape(
        shapeCast,
        castSettings,
        JPH::RVec3::sZero(),
        collector,
        JPH::DefaultBroadPhaseLayerFilter(m_impl->objVsBpFilter, Layers::MOVING),
        JPH::SpecifiedObjectLayerFilter(Layers::NON_MOVING)
    );

    if (collector.HadHit()) {
        hit.hasHit   = true;
        hit.fraction = collector.mHit.mFraction;

        const JPH::RVec3 contactPos = shapeCast.GetPointOnRay(collector.mHit.mFraction);
        hit.hitPoint = Vec3(
            static_cast<float>(contactPos.GetX()),
            static_cast<float>(contactPos.GetY()),
            static_cast<float>(contactPos.GetZ())
        );

        // Penetration normal
        const JPH::Vec3 normal = -collector.mHit.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisZ());
        hit.hitNormal = Vec3(normal.GetX(), normal.GetY(), normal.GetZ());
    }

    return hit;
}

bool CollisionWorld::Raycast(
    Vec3 start,
    Vec3 dir,
    float maxDist,
    RaycastHit& outHit
) const noexcept {
    outHit.hasHit    = false;
    outHit.fraction  = 1.0f;
    outHit.hitPoint  = start + dir * maxDist;
    outHit.hitNormal = Vec3{0.0f, 0.0f, 1.0f};

    if (!m_impl || !m_impl->physicsSystem) return false;

    const JPH::RRayCast ray{
        JPH::RVec3(start.x, start.y, start.z),
        JPH::Vec3(dir.x * maxDist, dir.y * maxDist, dir.z * maxDist)
    };

    JPH::RayCastResult result;
    const bool hitFound = m_impl->physicsSystem->GetNarrowPhaseQuery().CastRay(
        ray,
        result,
        JPH::DefaultBroadPhaseLayerFilter(m_impl->objVsBpFilter, Layers::MOVING),
        JPH::SpecifiedObjectLayerFilter(Layers::NON_MOVING)
    );

    if (hitFound) {
        outHit.hasHit   = true;
        outHit.fraction = result.mFraction;

        const JPH::RVec3 hitPos = ray.GetPointOnRay(result.mFraction);
        outHit.hitPoint = Vec3(
            static_cast<float>(hitPos.GetX()),
            static_cast<float>(hitPos.GetY()),
            static_cast<float>(hitPos.GetZ())
        );

        // Retrieve accurate surface normal from colliding triangle
        JPH::BodyLockRead lock(m_impl->physicsSystem->GetBodyLockInterface(), result.mBodyID);
        if (lock.Succeeded()) {
            const JPH::Body& body = lock.GetBody();
            const JPH::Vec3 normal = body.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, hitPos);
            outHit.hitNormal = Vec3(normal.GetX(), normal.GetY(), normal.GetZ());
        }

        return true;
    }

    return false;
}

} // namespace simulation
