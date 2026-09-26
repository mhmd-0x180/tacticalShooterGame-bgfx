#include "LagCompensator.hpp"
#include "simulation/PlayerController.hpp"
#include <cmath>
#include <algorithm>

namespace server {

HitboxSet LagCompensator::BuildHitboxes(const simulation::PlayerStateHot& state) noexcept {
    return simulation::BuildHitboxes(state);
}

void LagCompensator::RecordSnapshot(
    uint32_t currentTick,
    uint32_t playerId,
    const simulation::PlayerStateHot& state
) noexcept {
    if (playerId >= MAX_TRACKED_PLAYERS) return;

    PlayerHistory& history = m_playerHistories[playerId];
    const HitboxSet hitboxes = BuildHitboxes(state);
    history.currentHitboxes = hitboxes;

    PlayerSnapshot snapshot;
    snapshot.tick     = currentTick;
    snapshot.valid    = true;
    snapshot.state    = state;
    snapshot.hitboxes = hitboxes;

    history.snapshots.Push(snapshot);
}

OBB LagCompensator::InterpolateOBB(const OBB& a, const OBB& b, float alpha) noexcept {
    OBB result;
    result.center  = a.center + (b.center - a.center) * alpha;
    result.extents = a.extents + (b.extents - a.extents) * alpha;

    for (int i = 0; i < 3; ++i) {
        const simulation::Vec3 axis = a.axes[i] + (b.axes[i] - a.axes[i]) * alpha;
        result.axes[i] = axis.Normalized();
    }

    return result;
}


bool LagCompensator::ValidateHit(
    uint32_t currentServerTick,
    uint32_t clientFiredTick,
    const simulation::Vec3& rayOrigin,
    const simulation::Vec3& rayDir,
    uint32_t targetPlayerId,
    HitResult& outResult
) noexcept {
    outResult.hit = false;

    if (targetPlayerId >= MAX_TRACKED_PLAYERS) return false;

    PlayerHistory& history = m_playerHistories[targetPlayerId];
    if (history.snapshots.Empty()) return false;

    // Determine valid tick range recorded in history
    const uint32_t latestTick = history.snapshots.Latest().tick;
    const uint32_t oldestTick = history.snapshots.Oldest().tick;

    // 1. Safe target tick resolution:
    // If client tick is 0, desynchronized, or out of window, clamp smoothly to latest recorded range
    uint32_t targetTick = clientFiredTick;
    if (targetTick == 0 || targetTick > latestTick ||
        (currentServerTick >= targetTick && (currentServerTick - targetTick) >= HISTORY_CAPACITY)) {
        targetTick = (latestTick >= 2) ? (latestTick - 2) : latestTick;
    }
    targetTick = std::clamp(targetTick, oldestTick, latestTick);

    // 2. Locate surrounding history snapshots
    const size_t count = history.snapshots.Size();
    const PlayerSnapshot* snapOlder = nullptr;
    const PlayerSnapshot* snapNewer = nullptr;

    const size_t head = history.snapshots.HeadIndex();
    for (size_t i = 0; i < count; ++i) {
        const size_t idx = head - 1 - i;
        const PlayerSnapshot& snap = history.snapshots[idx];
        if (!snap.valid) continue;

        if (snap.tick <= targetTick) {
            snapOlder = &snap;
            if (i > 0) {
                snapNewer = &history.snapshots[idx + 1];
            } else {
                snapNewer = &snap;
            }
            break;
        }
    }

    if (!snapOlder) {
        snapOlder = &history.snapshots.Oldest();
        snapNewer = snapOlder;
    }
    if (!snapNewer) {
        snapNewer = snapOlder;
    }

    // 3. Compute temporal interpolation factor alpha
    float alpha = 0.0f;
    if (snapNewer && snapOlder && snapNewer->tick > snapOlder->tick) {
        alpha = static_cast<float>(targetTick - snapOlder->tick) /
                static_cast<float>(snapNewer->tick - snapOlder->tick);
        alpha = std::clamp(alpha, 0.0f, 1.0f);
    }

    // 4. Synthesize rewound target hitboxes
    HitboxSet rewoundHitboxes;
    for (size_t b = 0; b < static_cast<size_t>(HitboxBone::Count); ++b) {
        if (snapNewer && snapOlder && snapNewer != snapOlder) {
            rewoundHitboxes.bones[b] = InterpolateOBB(
                snapOlder->hitboxes.bones[b],
                snapNewer->hitboxes.bones[b],
                alpha
            );
        } else if (snapOlder) {
            rewoundHitboxes.bones[b] = snapOlder->hitboxes.bones[b];
        }
    }

    // 5. Test Ray-OBB slab intersection against each bone
    float closestDist = 1e9f;
    HitboxBone hitBone = HitboxBone::Chest;
    bool foundHit = false;

    for (size_t b = 0; b < static_cast<size_t>(HitboxBone::Count); ++b) {
        float hitDist = 0.0f;
        if (IntersectRayOBB(rayOrigin, rayDir, rewoundHitboxes.bones[b], hitDist)) {
            if (hitDist < closestDist) {
                closestDist = hitDist;
                hitBone = static_cast<HitboxBone>(b);
                foundHit = true;
            }
        }
    }

    if (foundHit) {
        outResult.hit         = true;
        outResult.bone        = hitBone;
        outResult.hitDistance = closestDist;
        outResult.hitPoint    = rayOrigin + rayDir * closestDist;

        // Tactical bone damage multipliers
        switch (hitBone) {
            case HitboxBone::Head:   outResult.damageMultiplier = 4.0f;  break;
            case HitboxBone::Chest:  outResult.damageMultiplier = 1.0f;  break;
            case HitboxBone::Pelvis: outResult.damageMultiplier = 1.0f;  break;
            case HitboxBone::Arms:   outResult.damageMultiplier = 0.8f;  break;
            case HitboxBone::Legs:   outResult.damageMultiplier = 0.75f; break;
            default:                 outResult.damageMultiplier = 1.0f;  break;
        }
    }

    // Note: Temporary rewind hitboxes were evaluated on the stack.
    // Active authoritative hitboxes in history.currentHitboxes remain pristine with zero latency ambiguity.

    return foundHit;
}

} // namespace server
