#include "LagCompensator.hpp"
#include <cmath>
#include <algorithm>

namespace server {

HitboxSet LagCompensator::BuildHitboxes(const simulation::PlayerStateHot& state) noexcept {
    HitboxSet set;

    constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
    const float yawRad   = state.viewAngles.y * DEG2RAD;
    const float pitchRad = state.viewAngles.x * DEG2RAD;

    // Body Orientation Basis Axes
    const simulation::Vec3 forward{std::cos(yawRad), std::sin(yawRad), 0.0f};
    const simulation::Vec3 right{std::sin(yawRad), -std::cos(yawRad), 0.0f};
    const simulation::Vec3 up{0.0f, 0.0f, 1.0f};

    // Stance scale (crouch compression)
    const bool isCrouched = (state.flags & simulation::PlayerFlags::DUCKING) != 0;
    const float heightScale = isCrouched ? 0.75f : 1.0f;

    // 1. Head Hitbox (Oriented with both pitch and yaw)
    {
        OBB& head = set.bones[static_cast<size_t>(HitboxBone::Head)];
        const float headZOffset = isCrouched ? 20.0f : 28.0f;
        head.center = state.position + up * headZOffset;
        head.extents = simulation::Vec3{7.0f, 7.0f, 8.0f};

        // Pitch-oriented head axes
        const simulation::Vec3 headForward{
            std::cos(yawRad) * std::cos(pitchRad),
            std::sin(yawRad) * std::cos(pitchRad),
            std::sin(pitchRad)
        };
        head.axes[0] = headForward.Normalized();
        head.axes[1] = right;
        head.axes[2] = head.axes[1].Cross(head.axes[0]).Normalized();
    }

    // 2. Torso Hitbox
    {
        OBB& torso = set.bones[static_cast<size_t>(HitboxBone::Torso)];
        const float torsoZOffset = isCrouched ? 4.0f : 6.0f;
        torso.center = state.position + up * torsoZOffset;
        torso.extents = simulation::Vec3{9.0f, 13.0f, 13.0f * heightScale};
        torso.axes[0] = forward;
        torso.axes[1] = right;
        torso.axes[2] = up;
    }

    // 3. Arms Hitbox
    {
        OBB& arms = set.bones[static_cast<size_t>(HitboxBone::Arms)];
        const float armsZOffset = isCrouched ? 5.0f : 7.0f;
        arms.center = state.position + up * armsZOffset;
        arms.extents = simulation::Vec3{10.0f, 21.0f, 9.0f * heightScale};
        arms.axes[0] = forward;
        arms.axes[1] = right;
        arms.axes[2] = up;
    }

    // 4. Legs Hitbox
    {
        OBB& legs = set.bones[static_cast<size_t>(HitboxBone::Legs)];
        const float legsZOffset = isCrouched ? -14.0f : -20.0f;
        legs.center = state.position + up * legsZOffset;
        legs.extents = simulation::Vec3{11.0f, 12.0f, 15.0f * heightScale};
        legs.axes[0] = forward;
        legs.axes[1] = right;
        legs.axes[2] = up;
    }

    return set;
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

bool LagCompensator::IntersectRayOBB(
    const simulation::Vec3& rayOrigin,
    const simulation::Vec3& rayDir,
    const OBB& obb,
    float& outDistance
) noexcept {
    float tMin = 0.0f;
    float tMax = 100000.0f; // Maximum raycast limit
    const simulation::Vec3 p = obb.center - rayOrigin;

    const float extentsArr[3] = { obb.extents.x, obb.extents.y, obb.extents.z };

    for (int i = 0; i < 3; ++i) {
        const float e = obb.axes[i].Dot(rayDir);
        const float f = obb.axes[i].Dot(p);

        if (std::abs(e) > 0.00001f) {
            float t1 = (f - extentsArr[i]) / e;
            float t2 = (f + extentsArr[i]) / e;

            if (t1 > t2) {
                std::swap(t1, t2);
            }

            if (t1 > tMin) tMin = t1;
            if (t2 < tMax) tMax = t2;

            if (tMin > tMax || tMax < 0.0f) {
                return false;
            }
        } else {
            // Ray is parallel to the slab; verify origin falls within extents
            if ((-f - extentsArr[i] > 0.0f) || (-f + extentsArr[i] < 0.0f)) {
                return false;
            }
        }
    }

    outDistance = tMin;
    return true;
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

    // 1. Boundary check: ensure client tick is within authoritative 128-tick rewind window
    if (clientFiredTick > currentServerTick) return false;
    const uint32_t tickDelta = currentServerTick - clientFiredTick;
    if (tickDelta >= HISTORY_CAPACITY) return false;
    if (targetPlayerId >= MAX_TRACKED_PLAYERS) return false;

    PlayerHistory& history = m_playerHistories[targetPlayerId];
    if (history.snapshots.Empty()) return false;

    // 2. Locate surrounding history snapshots
    const size_t count = history.snapshots.Size();
    const PlayerSnapshot* snapOlder = nullptr;
    const PlayerSnapshot* snapNewer = nullptr;

    for (size_t i = 0; i < count; ++i) {
        // Iterate backwards from latest snapshot
        const size_t idx = (history.snapshots.HeadIndex() - 1 - i);
        const PlayerSnapshot& snap = history.snapshots[idx];
        if (!snap.valid) continue;

        if (snap.tick <= clientFiredTick) {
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
        // Oldest recorded snapshot is newer than client tick
        snapOlder = &history.snapshots.Oldest();
        snapNewer = snapOlder;
    }

    // 3. Compute temporal interpolation factor alpha
    float alpha = 0.0f;
    if (snapNewer && snapNewer->tick > snapOlder->tick) {
        alpha = static_cast<float>(clientFiredTick - snapOlder->tick) /
                static_cast<float>(snapNewer->tick - snapOlder->tick);
        alpha = std::clamp(alpha, 0.0f, 1.0f);
    }

    // 4. Synthesize rewound target hitboxes
    HitboxSet rewoundHitboxes;
    for (size_t b = 0; b < static_cast<size_t>(HitboxBone::Count); ++b) {
        if (snapNewer && snapNewer != snapOlder) {
            rewoundHitboxes.bones[b] = InterpolateOBB(
                snapOlder->hitboxes.bones[b],
                snapNewer->hitboxes.bones[b],
                alpha
            );
        } else {
            rewoundHitboxes.bones[b] = snapOlder->hitboxes.bones[b];
        }
    }

    // 5. Test Ray-OBB slab intersection against each bone
    float closestDist = 1e9f;
    HitboxBone hitBone = HitboxBone::Torso;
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
            case HitboxBone::Head:  outResult.damageMultiplier = 4.0f;  break;
            case HitboxBone::Torso: outResult.damageMultiplier = 1.0f;  break;
            case HitboxBone::Arms:  outResult.damageMultiplier = 0.8f;  break;
            case HitboxBone::Legs:  outResult.damageMultiplier = 0.75f; break;
            default:                outResult.damageMultiplier = 1.0f;  break;
        }
    }

    // Note: Temporary rewind hitboxes were evaluated on the stack.
    // Active authoritative hitboxes in history.currentHitboxes remain pristine with zero latency ambiguity.

    return foundHit;
}

} // namespace server
