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

    // 5. Interpolate target player state (position, viewAngles, flags)
    simulation::PlayerStateHot rewoundState = snapOlder->state;
    if (snapNewer && snapOlder && snapNewer != snapOlder) {
        rewoundState.position = snapOlder->state.position + (snapNewer->state.position - snapOlder->state.position) * alpha;
        rewoundState.viewAngles.x = snapOlder->state.viewAngles.x + (snapNewer->state.viewAngles.x - snapOlder->state.viewAngles.x) * alpha;
        rewoundState.viewAngles.y = snapOlder->state.viewAngles.y + (snapNewer->state.viewAngles.y - snapOlder->state.viewAngles.y) * alpha;
        if (alpha >= 0.5f) {
            rewoundState.flags = snapNewer->state.flags;
        }
    }

    float closestDist = 1e9f;
    HitboxBone hitBone = HitboxBone::Body;
    bool foundHit = false;

    // 6. True Per-Triangle Mesh Hitscan:
    // If the authoritative character mesh is loaded, transform each sub-mesh part into rewound world space
    // and test exact ray-triangle intersections.
    if (m_characterMesh && m_characterMesh->loaded && !m_characterMesh->parts.empty()) {
        constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
        const float rotRad = (rewoundState.viewAngles.y - 90.0f) * DEG2RAD;
        const float cosR = std::cos(rotRad);
        const float sinR = std::sin(rotRad);
        const float halfHeight = (rewoundState.flags & simulation::PlayerFlags::DUCKING)
            ? simulation::KinematicConfig::CROUCH_HALF_H
            : simulation::KinematicConfig::STAND_HALF_H;
        const float feetZ = rewoundState.position.z - halfHeight;

        const simulation::Vec3 worldPos = rewoundState.position;

        // Transform helper from normalized model space [0..1.80m] to world space:
        auto transformModelPoint = [&](float mx, float my, float mz, uint8_t bone) -> simulation::Vec3 {
            // If head bone and pitch is active, pitch around neck joint (~1.50m)
            if (bone == static_cast<uint8_t>(HitboxBone::Head)) {
                // Head local rotation with pitch:
                const float pitchRad = rewoundState.viewAngles.x * DEG2RAD;
                const float cosP = std::cos(pitchRad);
                const float sinP = std::sin(pitchRad);

                // Relative to neck
                float lx = mx;
                float ly = my;
                float lz = mz - 1.50f;

                // Pitch rotation (tilt forward/backward in local body space):
                float p_ly = ly * cosP - lz * sinP;
                float p_lz = ly * sinP + lz * cosP;

                // World yaw rotation + translation:
                float wx = cosR * lx - sinR * p_ly + worldPos.x;
                float wy = sinR * lx + cosR * p_ly + worldPos.y;
                float wz = p_lz + 1.50f + feetZ;
                return {wx, wy, wz};
            }

            // Standard body mesh transformation:
            float wx = cosR * mx - sinR * my + worldPos.x;
            float wy = sinR * mx + cosR * my + worldPos.y;
            float wz = mz + feetZ;
            return {wx, wy, wz};
        };

        // Broad-Phase Whole Player Bounding Box Check (Blender Dimensions: X=1.37m, Y=0.426m, Z=1.85m)
        {
            OBB playerOBB;
            playerOBB.center = simulation::Vec3{worldPos.x, worldPos.y, feetZ + 0.925f};
            playerOBB.extents = simulation::Vec3{0.685f, 0.213f, 0.925f} * 1.15f; // Half-dimensions + 15% margin
            playerOBB.axes[0] = simulation::Vec3{cosR, sinR, 0.0f};
            playerOBB.axes[1] = simulation::Vec3{-sinR, cosR, 0.0f};
            playerOBB.axes[2] = simulation::Vec3{0.0f, 0.0f, 1.0f};

            float broadDist = 0.0f;
            if (!IntersectRayOBB(rayOrigin, rayDir, playerOBB, broadDist)) {
                // Ray does not intersect player's overall bounding volume; skip all triangles
                return false;
            }
        }

        for (const auto& part : m_characterMesh->parts) {
            // Skip non-collidable parts (e.g. gun prop mesh)
            if (part.boneId == 255) {
                continue;
            }

            const size_t numTris = part.indices.size() / 3;
            for (size_t t = 0; t < numTris; ++t) {
                const uint32_t i0 = part.indices[t * 3 + 0];
                const uint32_t i1 = part.indices[t * 3 + 1];
                const uint32_t i2 = part.indices[t * 3 + 2];

                const simulation::Vec3 v0 = transformModelPoint(
                    part.vertices[i0 * 3 + 0],
                    part.vertices[i0 * 3 + 1],
                    part.vertices[i0 * 3 + 2],
                    part.boneId
                );
                const simulation::Vec3 v1 = transformModelPoint(
                    part.vertices[i1 * 3 + 0],
                    part.vertices[i1 * 3 + 1],
                    part.vertices[i1 * 3 + 2],
                    part.boneId
                );
                const simulation::Vec3 v2 = transformModelPoint(
                    part.vertices[i2 * 3 + 0],
                    part.vertices[i2 * 3 + 1],
                    part.vertices[i2 * 3 + 2],
                    part.boneId
                );

                float triDist = 0.0f;
                if (IntersectRayTriangle(rayOrigin, rayDir, v0, v1, v2, triDist)) {
                    if (triDist < closestDist) {
                        closestDist = triDist;
                        hitBone = static_cast<HitboxBone>(part.boneId);
                        foundHit = true;
                    }
                }
            }
        }
    }

    // 7. Fallback to precision OBB hitboxes only if character mesh geometry was NOT loaded
    if (!foundHit && (!m_characterMesh || !m_characterMesh->loaded || m_characterMesh->parts.empty())) {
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
    }

    if (foundHit) {
        outResult.hit         = true;
        outResult.bone        = hitBone;
        outResult.hitDistance = closestDist;
        outResult.hitPoint    = rayOrigin + rayDir * closestDist;

        // Tactical bone damage multipliers
        switch (hitBone) {
            case HitboxBone::Head:  outResult.damageMultiplier = 4.0f;  break;
            case HitboxBone::Body:  outResult.damageMultiplier = 1.0f;  break;
            case HitboxBone::Hands:
            case HitboxBone::Arms:  outResult.damageMultiplier = 0.8f;  break;
            case HitboxBone::Legs:  outResult.damageMultiplier = 0.75f; break;
            default:                outResult.damageMultiplier = 1.0f;  break;
        }
    }

    return foundHit;
}

} // namespace server
