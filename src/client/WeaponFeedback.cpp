#include "WeaponFeedback.hpp"
#include "HudOverlay.hpp"
#include "RemoteEntityBuffer.hpp"
#include "client/renderer/BgfxRenderer.hpp"
#include "simulation/CollisionWorld.hpp"
#include "simulation/PlayerController.hpp"
#include "server/LagCompensator.hpp"
#include "audio/AudioSystem.hpp"

namespace client {

void WeaponFeedback::Initialize(const WeaponState& initialState) noexcept {
    localState = initialState;
    stateHistory.fill(initialState);
    lastMuzzleFlashTick = 0;
    m_correctionCount = 0;
    m_prevLoggedAmmoInMag = -1;
    m_prevLoggedReserveAmmo = -1;
    m_prevLoggedIsReloading = false;
}

void WeaponFeedback::AddTracer(const simulation::Vec3& start, const simulation::Vec3& end, float maxLifeTime) noexcept {
    if (m_activeTracerCount < MAX_ACTIVE_TRACERS) {
        m_activeTracers[m_activeTracerCount++] = ActiveTracer{
            .start = start,
            .end = end,
            .lifeTime = 0.0f,
            .maxLifeTime = maxLifeTime
        };
    } else {
        for (size_t i = 1; i < MAX_ACTIVE_TRACERS; ++i) {
            m_activeTracers[i - 1] = m_activeTracers[i];
        }
        m_activeTracers[MAX_ACTIVE_TRACERS - 1] = ActiveTracer{
            .start = start,
            .end = end,
            .lifeTime = 0.0f,
            .maxLifeTime = maxLifeTime
        };
    }
}

void WeaponFeedback::AddImpact(const simulation::Vec3& pos, const simulation::Vec3& normal, float maxLifeTime) noexcept {
    if (m_activeImpactCount < MAX_ACTIVE_IMPACTS) {
        m_activeImpacts[m_activeImpactCount++] = ActiveImpact{
            .pos = pos,
            .normal = normal,
            .lifeTime = 0.0f,
            .maxLifeTime = maxLifeTime
        };
    } else {
        for (size_t i = 1; i < MAX_ACTIVE_IMPACTS; ++i) {
            m_activeImpacts[i - 1] = m_activeImpacts[i];
        }
        m_activeImpacts[MAX_ACTIVE_IMPACTS - 1] = ActiveImpact{
            .pos = pos,
            .normal = normal,
            .lifeTime = 0.0f,
            .maxLifeTime = maxLifeTime
        };
    }
}

simulation::FireResult WeaponFeedback::PredictTick(
    const simulation::UserCommand& cmd,
    const simulation::PlayerStateHot& predictedPlayer,
    const WeaponDef& def,
    uint32_t currentTick,
    bool isReplayingRollback
) {
    // 1. Advance pure weapon simulation state machine (wasAttackHeldLastTick tracked internally in localState)
    const simulation::FireResult fireResult = simulation::StepWeapon(
        localState,
        def,
        cmd,
        predictedPlayer,
        currentTick
    );

    // 2. Store resulting localState into circular history buffer
    // Must happen on every tick (replaying or not) for predictive alignment with UserCommands
    stateHistory[cmd.sequenceNumber % HISTORY_CAPACITY] = localState;

    // 3. Visual/Audio Dispatch (Strictly gated on first-time interactive prediction)
    if (fireResult.didFire && !isReplayingRollback) {
        // Visible Muzzle Tracer & Impact Calculation
        constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
        const float pitchRad = predictedPlayer.viewAngles.x * DEG2RAD;
        const float yawRad   = predictedPlayer.viewAngles.y * DEG2RAD;

        const simulation::Vec3 camForward{
            std::cos(pitchRad) * std::cos(yawRad),
            std::cos(pitchRad) * std::sin(yawRad),
            std::sin(pitchRad)
        };
        const simulation::Vec3 worldUp{0.0f, 0.0f, 1.0f};
        simulation::Vec3 camRight = camForward.Cross(worldUp);
        if (camRight.LengthSq() < 0.00001f) {
            camRight = simulation::Vec3{1.0f, 0.0f, 0.0f};
        } else {
            camRight = camRight.Normalized();
        }
        const simulation::Vec3 camUp = camRight.Cross(camForward).Normalized();
        const simulation::Vec3 camDown = camUp * -1.0f;

        // 1. Raycast static world geometry
        simulation::Vec3 impactPoint = fireResult.fireOrigin + fireResult.finalFireDirection * 250.0f;
        simulation::Vec3 impactNormal{0.0f, 0.0f, 1.0f};
        float closestDist = 250.0f;
        bool hitSurface = false;

        if (m_collisionWorld) {
            simulation::RaycastHit hit{};
            if (m_collisionWorld->Raycast(fireResult.fireOrigin, fireResult.finalFireDirection, 250.0f, hit)) {
                closestDist  = hit.fraction * 250.0f;
                impactPoint  = hit.hitPoint;
                impactNormal = hit.hitNormal;
                hitSurface   = true;
            }
        }

        // 2. Raycast remote player / bot meshes / hitboxes
        bool hitPlayer = false;
        if (m_remoteEntityManager) {
            m_remoteEntityManager->ForEachActiveEntity([&](uint32_t /*entityId*/, const RemoteEntityInterpolatedState& state) {
                simulation::PlayerStateHot remoteHot{};
                remoteHot.position = state.position;
                remoteHot.viewAngles = state.viewAngles;
                remoteHot.flags = state.flags;

                const simulation::HitboxSet hitboxes = simulation::BuildHitboxes(remoteHot);
                bool entityHit = false;

                if (m_characterMesh && m_characterMesh->loaded && !m_characterMesh->parts.empty()) {
                    constexpr float DEG2RAD_L = 3.14159265358979323846f / 180.0f;
                    const float rotRad = (state.viewAngles.y - 90.0f) * DEG2RAD_L;
                    const float cosR = std::cos(rotRad);
                    const float sinR = std::sin(rotRad);
                    const float halfHeight = (state.flags & simulation::PlayerFlags::DUCKING)
                        ? simulation::KinematicConfig::CROUCH_HALF_H
                        : simulation::KinematicConfig::STAND_HALF_H;
                    const float feetZ = state.position.z - halfHeight;

                    auto transformModelPoint = [&](float mx, float my, float mz, uint8_t bone) -> simulation::Vec3 {
                        if (bone == static_cast<uint8_t>(simulation::HitboxBone::Head)) {
                            const float remotePitchRad = state.viewAngles.x * DEG2RAD_L;
                            const float cosP = std::cos(remotePitchRad);
                            const float sinP = std::sin(remotePitchRad);

                            float lx = mx;
                            float ly = my;
                            float lz = mz - 1.50f;

                            float p_ly = ly * cosP - lz * sinP;
                            float p_lz = ly * sinP + lz * cosP;

                            float wx = cosR * lx - sinR * p_ly + state.position.x;
                            float wy = sinR * lx + cosR * p_ly + state.position.y;
                            float wz = p_lz + 1.50f + feetZ;
                            return {wx, wy, wz};
                        }
                        float wx = cosR * mx - sinR * my + state.position.x;
                        float wy = sinR * mx + cosR * my + state.position.y;
                        float wz = mz + feetZ;
                        return {wx, wy, wz};
                    };

                    // Broad-Phase Whole Player Bounding Box Check (Blender Dimensions: X=1.37m, Y=0.426m, Z=1.85m)
                    {
                        simulation::OBB playerOBB;
                        playerOBB.center = simulation::Vec3{state.position.x, state.position.y, feetZ + 0.925f};
                        playerOBB.extents = simulation::Vec3{0.685f, 0.213f, 0.925f} * 1.15f; // Half-dimensions + 15% margin
                        playerOBB.axes[0] = simulation::Vec3{cosR, sinR, 0.0f};
                        playerOBB.axes[1] = simulation::Vec3{-sinR, cosR, 0.0f};
                        playerOBB.axes[2] = simulation::Vec3{0.0f, 0.0f, 1.0f};

                        float broadDist = 0.0f;
                        if (!server::LagCompensator::IntersectRayOBB(fireResult.fireOrigin, fireResult.finalFireDirection, playerOBB, broadDist)) {
                            // Ray does not intersect this player's broad volume; continue to next entity
                            return;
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

                            const simulation::Vec3 v0 = transformModelPoint(part.vertices[i0 * 3 + 0], part.vertices[i0 * 3 + 1], part.vertices[i0 * 3 + 2], part.boneId);
                            const simulation::Vec3 v1 = transformModelPoint(part.vertices[i1 * 3 + 0], part.vertices[i1 * 3 + 1], part.vertices[i1 * 3 + 2], part.boneId);
                            const simulation::Vec3 v2 = transformModelPoint(part.vertices[i2 * 3 + 0], part.vertices[i2 * 3 + 1], part.vertices[i2 * 3 + 2], part.boneId);

                            float triDist = 0.0f;
                            if (server::LagCompensator::IntersectRayTriangle(fireResult.fireOrigin, fireResult.finalFireDirection, v0, v1, v2, triDist)) {
                                if (triDist < closestDist) {
                                    closestDist  = triDist;
                                    impactPoint  = fireResult.fireOrigin + fireResult.finalFireDirection * triDist;
                                    impactNormal = (fireResult.finalFireDirection * -1.0f).Normalized();
                                    hitPlayer    = true;
                                    hitSurface   = true;
                                    entityHit    = true;
                                }
                            }
                        }
                    }
                }

                if (!entityHit && (!m_characterMesh || !m_characterMesh->loaded || m_characterMesh->parts.empty())) {
                    for (size_t b = 0; b < static_cast<size_t>(simulation::HitboxBone::Count); ++b) {
                        float dist = 0.0f;
                        if (server::LagCompensator::IntersectRayOBB(fireResult.fireOrigin, fireResult.finalFireDirection, hitboxes.bones[b], dist)) {
                            if (dist < closestDist) {
                                closestDist  = dist;
                                impactPoint  = fireResult.fireOrigin + fireResult.finalFireDirection * dist;
                                impactNormal = (fireResult.finalFireDirection * -1.0f).Normalized();
                                hitPlayer    = true;
                                hitSurface   = true;
                            }
                        }
                    }
                }
            });
        }

        // 3. Trigger immediate hitmarker & sound
        if (hitPlayer) {
            if (m_hudOverlay) {
                m_hudOverlay->ShowHitMarker(false);
            }
            audio::AudioSystem::Get().PlaySound2D(
                audio::SoundId::BulletImpactBody,
                1.0f,
                1.0f,
                audio::AudioCategory::UI
            );
        }

        const simulation::Vec3 muzzleOrigin = fireResult.fireOrigin + (camRight * 0.18f) + (camDown * 0.12f) + (camForward * 0.35f);
        AddTracer(muzzleOrigin, impactPoint, 0.08f);

        if (hitSurface) {
            AddImpact(impactPoint, impactNormal, 4.0f);
        }

        // Muzzle Flash: Update queryable tick timestamp and optional callback hook
        lastMuzzleFlashTick = currentTick;
        if (m_muzzleFlashHook) {
            m_muzzleFlashHook(currentTick, m_muzzleFlashUserData);
        }

        // First-Person Gunshot Audio: Direct 2D stereo (centered, zero spatial lag while moving)
        audio::SoundId defaultSound = audio::SoundId::WeaponM4A1Fire;
        if (def.weaponId == simulation::WeaponId::AK12) {
            defaultSound = audio::SoundId::WeaponAK12Fire;
        } else if (def.weaponId == simulation::WeaponId::DesertEagle) {
            defaultSound = audio::SoundId::Gunshot556;
        } else if (def.weaponId == simulation::WeaponId::Korth) {
            defaultSound = audio::SoundId::Gunshot762x54r;
        }

        const auto soundToPlay = (m_customFireSound != audio::SoundId::None)
            ? m_customFireSound
            : defaultSound;

        audio::AudioSystem::Get().PlaySound2D(
            soundToPlay,
            0.50f,
            1.0f,
            audio::AudioCategory::Weapon
        );
    }

    // 4. Logging & Diagnostics: Log only on state transition, guarded by cl_showtelemetry
    if (core::ConsoleVariables::GetBool("cl_showtelemetry")) {
        if (localState.currentAmmoInMag != m_prevLoggedAmmoInMag ||
            localState.reserveAmmo      != m_prevLoggedReserveAmmo ||
            localState.isReloading      != m_prevLoggedIsReloading) {
            LOG_DEBUG(::core::LogCategory::Sim,
                      "Weapon: Ammo [{}/{}] Reloading={}",
                      localState.currentAmmoInMag,
                      localState.reserveAmmo,
                      localState.isReloading ? 1 : 0);

            m_prevLoggedAmmoInMag   = localState.currentAmmoInMag;
            m_prevLoggedReserveAmmo = localState.reserveAmmo;
            m_prevLoggedIsReloading = localState.isReloading;
        }
    }

    return fireResult;
}

void WeaponFeedback::RenderVisuals(float dt) noexcept {
    if (!m_bgfxRenderer) return;

    const bool drawTracers = core::r_drawbullettracer.GetBool();
    const bool drawImpacts = core::r_drawbulletimpact.GetBool();

    // 1. Draw & Update Active Tracers
    size_t writeTracerIdx = 0;
    for (size_t i = 0; i < m_activeTracerCount; ++i) {
        auto& tracer = m_activeTracers[i];
        tracer.lifeTime += dt;

        if (tracer.lifeTime < tracer.maxLifeTime) {
            if (drawTracers) {
                // Bright beam line: Cyan / White with slight yellow tint
                m_bgfxRenderer->PushLine(
                    renderer::Vec3{tracer.start.x, tracer.start.y, tracer.start.z},
                    renderer::Vec3{tracer.end.x, tracer.end.y, tracer.end.z},
                    0xffffff00 // Bright Cyan/Yellow ABGR
                );
            }
            if (writeTracerIdx != i) {
                m_activeTracers[writeTracerIdx] = tracer;
            }
            ++writeTracerIdx;
        }
    }
    m_activeTracerCount = writeTracerIdx;

    // 2. Draw & Update Active Bullet Impacts
    size_t writeImpactIdx = 0;
    for (size_t i = 0; i < m_activeImpactCount; ++i) {
        auto& impact = m_activeImpacts[i];
        impact.lifeTime += dt;

        if (impact.lifeTime < impact.maxLifeTime) {
            if (drawImpacts) {
                // Compute tangent and bitangent perpendicular to impact normal
                simulation::Vec3 up = (std::abs(impact.normal.z) < 0.9f)
                    ? simulation::Vec3{0.0f, 0.0f, 1.0f}
                    : simulation::Vec3{1.0f, 0.0f, 0.0f};
                simulation::Vec3 tangent = impact.normal.Cross(up).Normalized();
                simulation::Vec3 bitangent = impact.normal.Cross(tangent).Normalized();

                constexpr float IMPACT_SIZE = 0.04f; // 4cm tactical impact cross
                const simulation::Vec3 center = impact.pos + impact.normal * 0.005f; // Lift slightly off surface
                const simulation::Vec3 p1 = center - tangent * IMPACT_SIZE;
                const simulation::Vec3 p2 = center + tangent * IMPACT_SIZE;
                const simulation::Vec3 p3 = center - bitangent * IMPACT_SIZE;
                const simulation::Vec3 p4 = center + bitangent * IMPACT_SIZE;

                // Impact normal indicator needle (5cm)
                const simulation::Vec3 pNorm = center + impact.normal * 0.05f;

                // Color fades or stays crisp red/orange
                constexpr uint32_t IMPACT_COLOR = 0xff0044ff; // Vibrant Red-Orange
                constexpr uint32_t NORMAL_COLOR = 0xff00ffff; // Yellow Normal Needle

                // Render 3D Impact Crosshair & Normal Spike
                m_bgfxRenderer->PushLine(renderer::Vec3{p1.x, p1.y, p1.z}, renderer::Vec3{p2.x, p2.y, p2.z}, IMPACT_COLOR);
                m_bgfxRenderer->PushLine(renderer::Vec3{p3.x, p3.y, p3.z}, renderer::Vec3{p4.x, p4.y, p4.z}, IMPACT_COLOR);
                m_bgfxRenderer->PushLine(renderer::Vec3{center.x, center.y, center.z}, renderer::Vec3{pNorm.x, pNorm.y, pNorm.z}, NORMAL_COLOR);
            }

            if (writeImpactIdx != i) {
                m_activeImpacts[writeImpactIdx] = impact;
            }
            ++writeImpactIdx;
        }
    }
    m_activeImpactCount = writeImpactIdx;
}

void WeaponFeedback::Reconcile(uint32_t ackSequence, const WeaponState& serverState, const WeaponDef& def) {
    (void)def;

    const size_t histIdx = ackSequence % HISTORY_CAPACITY;
    const WeaponState& predictedState = stateHistory[histIdx];

    // Check for divergence between predicted historical state and authoritative server state.
    // wasAttackHeldLastTick lives inside WeaponState and is strictly part of the snapshotted state:
    // its correctness during client-side rollback replay depends entirely on Reconcile overwriting
    // the FULL WeaponState (including wasAttackHeldLastTick) at the corrected index when the server disagrees.
    const bool mismatch =
        (predictedState.currentAmmoInMag      != serverState.currentAmmoInMag) ||
        (predictedState.reserveAmmo           != serverState.reserveAmmo) ||
        (predictedState.shotsFiredThisBurst   != serverState.shotsFiredThisBurst) ||
        (predictedState.isReloading           != serverState.isReloading) ||
        (predictedState.wasAttackHeldLastTick != serverState.wasAttackHeldLastTick) ||
        (predictedState.lastFireTick          != serverState.lastFireTick) ||
        (predictedState.reloadStartTick       != serverState.reloadStartTick);

    if (mismatch) {
        // Overwrite full historical record (including wasAttackHeldLastTick) with authoritative ground truth
        stateHistory[histIdx] = serverState;

        // Flag state correction for telemetry
        m_correctionCount++;

        // Snap predicted localState to serverState for re-simulation
        localState = serverState;
    }
}

void WeaponFeedback::TriggerHitMarker(bool wasKill) noexcept {
    if (m_hudOverlay) {
        m_hudOverlay->ShowHitMarker(wasKill);
    }
}

} // namespace client
