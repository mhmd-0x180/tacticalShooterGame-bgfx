#pragma once

#include <array>
#include <cstdint>
#include <type_traits>
#include <memory>

#include "core/RingBuffer.hpp"
#include "core/GltfLoader.hpp"
#include "simulation/SimulationTypes.hpp"

namespace server {

// -----------------------------------------------------------------------------
// Hitbox Bone Classifications & Damage Multipliers
// -----------------------------------------------------------------------------
using HitboxBone = simulation::HitboxBone;
using OBB        = simulation::OBB;
using HitboxSet  = simulation::HitboxSet;

// -----------------------------------------------------------------------------
// Per-Tick Player Hitbox Snapshot (128-Tick Circular History)
// -----------------------------------------------------------------------------
struct PlayerSnapshot {
    uint32_t                  tick{0};
    bool                      valid{false};
    simulation::PlayerStateHot state{};
    HitboxSet                 hitboxes{};
};

struct HitResult {
    bool             hit{false};
    HitboxBone       bone{HitboxBone::Body};
    float            hitDistance{0.0f};
    simulation::Vec3 hitPoint{0.0f, 0.0f, 0.0f};
    float            damageMultiplier{1.0f};
};

static_assert(std::is_standard_layout_v<OBB> && std::is_trivially_copyable_v<OBB>,
              "OBB must be standard layout POD!");
static_assert(std::is_standard_layout_v<HitboxSet> && std::is_trivially_copyable_v<HitboxSet>,
              "HitboxSet must be standard layout POD!");
static_assert(std::is_standard_layout_v<PlayerSnapshot> && std::is_trivially_copyable_v<PlayerSnapshot>,
              "PlayerSnapshot must be standard layout POD!");

// -----------------------------------------------------------------------------
// LagCompensator: 128-Tick Rewind & Hitbox Interpolation Engine
// -----------------------------------------------------------------------------
class LagCompensator {
public:
    static constexpr size_t HISTORY_CAPACITY = 128; // Exactly 1.0 second of history at 128 Hz
    static constexpr size_t MAX_TRACKED_PLAYERS = 128; // Clients (0-15) and Bots (100-103)

    LagCompensator() noexcept = default;

    /// Builds the 4 bone OBBs (Head, Torso, Arms, Legs) matching the player's position, stance, and view angles.
    [[nodiscard]] static HitboxSet BuildHitboxes(const simulation::PlayerStateHot& state) noexcept;

    /// Records the authoritative tick snapshot for a player in the circular history buffer.
    void RecordSnapshot(uint32_t currentTick, uint32_t playerId, const simulation::PlayerStateHot& state) noexcept;

    /// Performs lag-compensated hit validation:
    /// 1. Verifies clientFiredTick is within the last 128 ticks.
    /// 2. Rewinds and interpolates target player's bone OBBs between surrounding snapshots.
    /// 3. Executes ray-OBB slab intersection tests against all bones.
    /// 4. Restores active hitboxes immediately upon completion.
    [[nodiscard]] bool ValidateHit(
        uint32_t currentServerTick,
        uint32_t clientFiredTick,
        const simulation::Vec3& rayOrigin,
        const simulation::Vec3& rayDir,
        uint32_t targetPlayerId,
        HitResult& outResult
    ) noexcept;

    /// Pure Ray-OBB slab intersection algorithm (inline — shared by client and server).
    [[nodiscard]] static inline bool IntersectRayOBB(
        const simulation::Vec3& rayOrigin,
        const simulation::Vec3& rayDir,
        const OBB& obb,
        float& outDistance
    ) noexcept {
        float tMin = 0.0f;
        float tMax = 100000.0f;
        const simulation::Vec3 p = obb.center - rayOrigin;
        const float extentsArr[3] = { obb.extents.x, obb.extents.y, obb.extents.z };

        for (int i = 0; i < 3; ++i) {
            const float e = obb.axes[i].Dot(rayDir);
            const float f = obb.axes[i].Dot(p);

            if (e > 0.00001f || e < -0.00001f) {
                float t1 = (f - extentsArr[i]) / e;
                float t2 = (f + extentsArr[i]) / e;
                if (t1 > t2) { const float tmp = t1; t1 = t2; t2 = tmp; }
                if (t1 > tMin) tMin = t1;
                if (t2 < tMax) tMax = t2;
                if (tMin > tMax || tMax < 0.0f) return false;
            } else {
                if (f > extentsArr[i] || f < -extentsArr[i]) return false;
            }
        }
        outDistance = tMin;
        return true;
    }

    /// Pure Möller–Trumbore Ray-Triangle intersection algorithm.
    [[nodiscard]] static inline bool IntersectRayTriangle(
        const simulation::Vec3& rayOrigin,
        const simulation::Vec3& rayDir,
        const simulation::Vec3& v0,
        const simulation::Vec3& v1,
        const simulation::Vec3& v2,
        float& outDistance
    ) noexcept {
        constexpr float EPSILON = 1e-7f;
        const simulation::Vec3 edge1 = v1 - v0;
        const simulation::Vec3 edge2 = v2 - v0;
        const simulation::Vec3 h = rayDir.Cross(edge2);
        const float a = edge1.Dot(h);

        if (a > -EPSILON && a < EPSILON) {
            return false; // Ray is parallel to triangle
        }

        const float f = 1.0f / a;
        const simulation::Vec3 s = rayOrigin - v0;
        const float u = f * s.Dot(h);

        if (u < 0.0f || u > 1.0f) {
            return false;
        }

        const simulation::Vec3 q = s.Cross(edge1);
        const float v = f * rayDir.Dot(q);

        if (v < 0.0f || (u + v) > 1.0f) {
            return false;
        }

        const float t = f * edge2.Dot(q);
        if (t > EPSILON) {
            outDistance = t;
            return true;
        }

        return false;
    }

    /// Sets the authoritative character mesh geometry for exact per-triangle hitscan tests.
    void SetCharacterMesh(const std::shared_ptr<const core::CharacterMeshSet>& meshSet) noexcept {
        m_characterMesh = meshSet;
    }

    [[nodiscard]] const core::CharacterMeshSet* GetCharacterMesh() const noexcept {
        return m_characterMesh.get();
    }

private:
    struct PlayerHistory {
        core::RingBuffer<PlayerSnapshot, HISTORY_CAPACITY> snapshots{};
        HitboxSet                                         currentHitboxes{};
    };

    std::array<PlayerHistory, MAX_TRACKED_PLAYERS>    m_playerHistories{};
    std::shared_ptr<const core::CharacterMeshSet>     m_characterMesh{nullptr};

    /// Interpolates two OBBs by lerping center, extents, and slerping/normalizing basis axes.
    [[nodiscard]] static OBB InterpolateOBB(const OBB& a, const OBB& b, float alpha) noexcept;
};

} // namespace server
