#include "HitscanResolver.hpp"
#include <iostream>
#include <algorithm>
#include <cfloat>

namespace server {

namespace {

[[nodiscard]] simulation::HitZone ConvertBoneToHitZone(HitboxBone bone) noexcept {
    switch (bone) {
        case HitboxBone::Head:
            return simulation::HitZone::Head;
        case HitboxBone::Hands:
        case HitboxBone::Arms:
            return simulation::HitZone::Arms;
        case HitboxBone::Legs:
            return simulation::HitZone::Legs;
        case HitboxBone::Body:
        default:
            return simulation::HitZone::Body;
    }
}

} // anonymous namespace

HitscanResult ResolveHitscan(
    const FireResult& fire,
    const WeaponDef& def,
    uint32_t shooterPlayerId,
    const CollisionWorld& world,
    LagCompensator& lagComp,
    uint32_t clientFiredTick
) noexcept {
    // 1. World Query:
    // Determine maximum range from weapon's outer damage bracket
    float maxWeaponRange = 250.0f;
    if (def.numDamageBrackets > 0) {
        const float bRange = def.damageBrackets[def.numDamageBrackets - 1].maxRange;
        if (bRange < FLT_MAX && bRange > 0.0f) {
            maxWeaponRange = bRange;
        }
    }

    // Raycast static level geometry along fire.finalFireDirection from fire.fireOrigin
    simulation::RaycastHit worldHitInfo{};
    const bool worldHit = world.Raycast(
        fire.fireOrigin,
        fire.finalFireDirection,
        maxWeaponRange,
        worldHitInfo
    );
    const float worldHitDistance = worldHit ? (worldHitInfo.fraction * maxWeaponRange) : maxWeaponRange;
    const Vec3 worldHitPoint = worldHit ? worldHitInfo.hitPoint : (fire.fireOrigin + fire.finalFireDirection * maxWeaponRange);
    const Vec3 worldHitNormal = worldHit ? worldHitInfo.hitNormal : Vec3{0.0f, 0.0f, 0.0f};

    // 2. Player Query:
    // Query LagCompensator::ValidateHit for all other active players at clientFiredTick
    bool playerHit = false;
    float playerHitDistance = maxWeaponRange;
    uint32_t hitPlayerId = 0;
    Vec3 playerHitPoint{0.0f, 0.0f, 0.0f};
    HitboxBone hitBone = HitboxBone::Body;

    for (uint32_t targetId = 0; targetId < LagCompensator::MAX_TRACKED_PLAYERS; ++targetId) {
        if (targetId == shooterPlayerId) {
            continue;
        }

        HitResult hitInfo{};
        const bool hit = lagComp.ValidateHit(
            fire.fireTick,
            clientFiredTick,
            fire.fireOrigin,
            fire.finalFireDirection,
            targetId,
            hitInfo
        );

        if (hit && hitInfo.hit && hitInfo.hitDistance <= maxWeaponRange) {
            if (!playerHit || hitInfo.hitDistance < playerHitDistance) {
                playerHit = true;
                playerHitDistance = hitInfo.hitDistance;
                hitPlayerId = targetId;
                playerHitPoint = hitInfo.hitPoint;
                hitBone = hitInfo.bone;
            }
        }
    }

    // 3. Occlusion Rule:
    HitscanResult result{};

    if (playerHit && (!worldHit || playerHitDistance < worldHitDistance)) {
        result.hitPlayer   = true;
        result.hitWorld    = false;
        result.hitPlayerId = hitPlayerId;
        result.hitPoint    = playerHitPoint;
        result.hitNormal   = (fire.finalFireDirection * -1.0f).Normalized();
        result.distance    = playerHitDistance;

        // Resolve damage using WeaponSystem's distance falloff brackets and hit zones
        const simulation::HitZone zone = ConvertBoneToHitZone(hitBone);
        result.damageDealt = simulation::ResolveDamage(def, playerHitDistance, zone);
    } else if (worldHit) {
        result.hitPlayer   = false;
        result.hitWorld    = true;
        result.hitPlayerId = 0;
        result.hitPoint    = worldHitPoint;
        result.hitNormal   = worldHitNormal;
        result.distance    = worldHitDistance;
        result.damageDealt = 0.0f;
    } else {
        result.hitPlayer   = false;
        result.hitWorld    = false;
        result.hitPlayerId = 0;
        result.hitPoint    = fire.fireOrigin + fire.finalFireDirection * maxWeaponRange;
        result.hitNormal   = Vec3{0.0f, 0.0f, 0.0f};
        result.distance    = maxWeaponRange;
        result.damageDealt = 0.0f;
    }

    // 4. Logging resolved shot:
    LOG_INFO(::core::LogCategory::Sim,
             "Hitscan shooter={} hitPlayer={} target={} dmg={:.1f} dist={:.1f}",
             shooterPlayerId,
             result.hitPlayer ? 1 : 0,
             result.hitPlayerId,
             result.damageDealt,
             result.distance);

    if (result.hitPlayer) {
        std::cout << "[Server Hitscan] Shooter " << shooterPlayerId << " HIT Target " << result.hitPlayerId 
                  << " (" << result.damageDealt << " dmg at " << result.distance << "m)" << std::endl;
    }

    return result;
}

} // namespace server
