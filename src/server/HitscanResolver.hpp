#pragma once

#include <cstdint>
#include <type_traits>

#include "core/Logger.hpp"
#include "simulation/SimulationTypes.hpp"
#include "simulation/CollisionWorld.hpp"
#include "simulation/WeaponSystem.hpp"
#include "server/LagCompensator.hpp"

namespace server {

using simulation::Vec3;
using simulation::FireResult;
using simulation::WeaponDef;
using simulation::CollisionWorld;

// -----------------------------------------------------------------------------
// 1. Hit Result POD
// -----------------------------------------------------------------------------
struct HitscanResult {
    bool     hitPlayer{false};
    bool     hitWorld{false};
    uint32_t hitPlayerId{0};
    Vec3     hitPoint{0.0f, 0.0f, 0.0f};
    Vec3     hitNormal{0.0f, 0.0f, 0.0f};
    float    distance{0.0f};
    float    damageDealt{0.0f};
};

static_assert(std::is_standard_layout_v<HitscanResult> && std::is_trivially_copyable_v<HitscanResult>,
              "HitscanResult must be standard layout POD!");

// -----------------------------------------------------------------------------
// 2. Core Resolver Function
// -----------------------------------------------------------------------------
/// Evaluates an authoritative hitscan bullet shot against:
/// 1. World geometry via CollisionWorld::Raycast
/// 2. Temporal player hitboxes via LagCompensator::ValidateHit
///
/// Strictly obeys occlusion order (closest hit takes precedence).
/// Pure execution contract: does NOT mutate player health or flags directly.
/// Zero dynamic heap allocations, noexcept.
[[nodiscard]] HitscanResult ResolveHitscan(
    const FireResult& fire,
    const WeaponDef& def,
    uint32_t shooterPlayerId,
    const CollisionWorld& world,
    LagCompensator& lagComp,
    uint32_t clientFiredTick
) noexcept;

} // namespace server

// -----------------------------------------------------------------------------
// Authoritative State Mutation Caller Pattern (for ServerMain.cpp):
// -----------------------------------------------------------------------------
// target.health = std::max<int16_t>(0, target.health - static_cast<int16_t>(result.damageDealt));
// if (target.health == 0) target.flags |= simulation::PlayerFlags::DEAD;
