#pragma once

#include <array>
#include <cstdint>
#include <type_traits>

#include "core/RingBuffer.hpp"
#include "simulation/SimulationTypes.hpp"

namespace server {

// -----------------------------------------------------------------------------
// Hitbox Bone Classifications & Damage Multipliers
// -----------------------------------------------------------------------------
enum class HitboxBone : uint8_t {
    Head  = 0,
    Torso = 1,
    Arms  = 2,
    Legs  = 3,
    Count = 4
};

// -----------------------------------------------------------------------------
// Oriented Bounding Box (OBB) Definition (Standard Layout POD)
// -----------------------------------------------------------------------------
struct OBB {
    simulation::Vec3 center{0.0f, 0.0f, 0.0f};
    simulation::Vec3 extents{0.0f, 0.0f, 0.0f}; // Half-dimensions along local axes
    simulation::Vec3 axes[3]{                   // 3 orthonormal basis axes
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}
    };
};

struct HitboxSet {
    std::array<OBB, static_cast<size_t>(HitboxBone::Count)> bones{};
};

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
    HitboxBone       bone{HitboxBone::Torso};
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
    static constexpr size_t MAX_TRACKED_PLAYERS = 16;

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

    /// Pure Ray-OBB slab intersection algorithm.
    [[nodiscard]] static bool IntersectRayOBB(
        const simulation::Vec3& rayOrigin,
        const simulation::Vec3& rayDir,
        const OBB& obb,
        float& outDistance
    ) noexcept;

private:
    struct PlayerHistory {
        core::RingBuffer<PlayerSnapshot, HISTORY_CAPACITY> snapshots{};
        HitboxSet                                         currentHitboxes{};
    };

    std::array<PlayerHistory, MAX_TRACKED_PLAYERS> m_playerHistories{};

    /// Interpolates two OBBs by lerping center, extents, and slerping/normalizing basis axes.
    [[nodiscard]] static OBB InterpolateOBB(const OBB& a, const OBB& b, float alpha) noexcept;
};

} // namespace server
