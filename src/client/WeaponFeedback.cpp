#include "WeaponFeedback.hpp"
#include "HudOverlay.hpp"
#include "client/renderer/ViewModelRenderer.hpp"
#include "client/renderer/DebugLinePass.hpp"
#include "simulation/CollisionWorld.hpp"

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
        // Recoil Kick: ViewModelRenderer consumes recoilPitchDelta/recoilYawDelta directly
        // so visual gun kick matches the actual per-shot recoil applied to camera
        if (m_viewModelRenderer) {
            const float absPitch = std::abs(fireResult.recoilPitchDelta);
            const float punchScale = (absPitch > 0.05f) ? absPitch : 0.20f;
            const float pitchKick = -0.005f * punchScale;
            const float yawKick   =  0.006f * fireResult.recoilYawDelta;
            m_viewModelRenderer->ApplyRecoilKick(simulation::Vec3{ yawKick, pitchKick, 0.015f });
        }

        // Visible Muzzle Tracer: Compute weapon barrel tip origin using camera basis vectors
        if (m_debugLinePass) {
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

            // Raycast static world geometry to find exact surface impact point and surface normal
            simulation::Vec3 impactPoint = fireResult.fireOrigin + fireResult.finalFireDirection * 250.0f;
            simulation::Vec3 impactNormal{0.0f, 0.0f, 1.0f};
            bool hitGeometry = false;

            if (m_collisionWorld) {
                simulation::RaycastHit hit{};
                if (m_collisionWorld->Raycast(fireResult.fireOrigin, fireResult.finalFireDirection, 250.0f, hit)) {
                    impactPoint = hit.hitPoint;
                    impactNormal = hit.hitNormal;
                    hitGeometry = true;
                }
            }

            const simulation::Vec3 muzzleOrigin = fireResult.fireOrigin + (camRight * 0.18f) + (camDown * 0.12f) + (camForward * 0.35f);
            m_debugLinePass->AddHitscanRay(muzzleOrigin, impactPoint, 0.12f, renderer::DebugColors::Cyan);

            // CS/Valorant style bullet impact hole: 5.0s persistent visible decal on walls
            if (hitGeometry) {
                m_debugLinePass->AddBulletImpact(impactPoint, impactNormal, 5.0f, renderer::DebugColors::Yellow);
            }
        }

        // Muzzle Flash: Update queryable tick timestamp and optional callback hook
        lastMuzzleFlashTick = currentTick;
        if (m_muzzleFlashHook) {
            m_muzzleFlashHook(currentTick, m_muzzleFlashUserData);
        }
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
