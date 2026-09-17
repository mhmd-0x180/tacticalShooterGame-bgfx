#include "WeaponSystem.hpp"
#include <cmath>
#include <algorithm>

namespace simulation {

// -----------------------------------------------------------------------------
// Pre-Calculated 30-Round Rifle Spray Table (Deterministic Pitch/Yaw Offsets)
// Pattern: Vertical rise (1-7), right swing (8-14), left swing (15-22), settle (23-30)
// -----------------------------------------------------------------------------
const std::array<RecoilShot, MAX_SPRAY_ROUNDS> G_RIFLE_SPRAY_PATTERN = {{
    { 0.60f,  0.00f }, // Shot 1
    { 1.10f, -0.05f }, // Shot 2
    { 1.50f, -0.10f }, // Shot 3
    { 1.80f, -0.15f }, // Shot 4
    { 2.00f,  0.05f }, // Shot 5
    { 2.20f,  0.30f }, // Shot 6
    { 2.10f,  0.65f }, // Shot 7
    { 1.80f,  1.10f }, // Shot 8
    { 1.30f,  1.50f }, // Shot 9
    { 0.80f,  1.90f }, // Shot 10
    { 0.40f,  2.20f }, // Shot 11
    { 0.15f,  2.30f }, // Shot 12
    {-0.10f,  2.10f }, // Shot 13
    {-0.05f,  1.60f }, // Shot 14
    { 0.15f,  0.90f }, // Shot 15
    { 0.10f, -0.10f }, // Shot 16
    { 0.20f, -1.20f }, // Shot 17
    { 0.10f, -2.10f }, // Shot 18
    {-0.10f, -2.60f }, // Shot 19
    { 0.00f, -2.70f }, // Shot 20
    { 0.20f, -2.30f }, // Shot 21
    { 0.10f, -1.60f }, // Shot 22
    {-0.05f, -0.70f }, // Shot 23
    { 0.10f,  0.30f }, // Shot 24
    { 0.20f,  1.30f }, // Shot 25
    { 0.05f,  1.90f }, // Shot 26
    {-0.10f,  2.00f }, // Shot 27
    { 0.05f,  1.50f }, // Shot 28
    { 0.00f,  0.70f }, // Shot 29
    { 0.05f,  0.00f }  // Shot 30
}};

float ComputeInaccuracy(
    const WeaponConfig& config,
    float horizontalSpeed,
    bool onGround,
    uint32_t shotsFired
) noexcept {
    // 1. Base pinpoint spread
    float totalSpread = config.baseSpread;

    // 2. Velocity-based deadzone check:
    // If horizontal speed <= deadzoneSpeed (75 units/s, ~33% max speed), movement spread penalty is ZERO.
    if (horizontalSpeed > config.deadzoneSpeed) {
        const float excessSpeed = horizontalSpeed - config.deadzoneSpeed;
        const float speedRange  = config.maxSpeed - config.deadzoneSpeed;
        const float speedRatio  = std::clamp(excessSpeed / speedRange, 0.0f, 1.0f);

        // Non-linear quadratic spread scaling above 33% speed
        totalSpread += config.moveSpreadMax * (speedRatio * speedRatio);
    }

    // 3. Airborne inaccuracy penalty
    if (!onGround) {
        totalSpread += config.airSpread;
    }

    // 4. Consecutive spray compounding spread
    totalSpread += static_cast<float>(shotsFired) * config.fireSpreadPerShot;

    return totalSpread;
}

bool StepWeapon(
    const WeaponConfig& config,
    WeaponState& state,
    PlayerStateHot& player,
    bool attackPressed,
    float dt
) noexcept {
    // Decrement cycle cooldown timer
    state.cooldown = std::max(0.0f, state.cooldown - dt);

    bool bulletFired = false;

    if (attackPressed && state.clip > 0 && !state.isReloading) {
        if (state.cooldown <= 0.0f) {
            // Discharge bullet
            --state.clip;
            state.cooldown = config.cycleTime;
            bulletFired = true;

            // Apply recoil offset from the pre-calculated spray table
            const uint32_t sprayIdx = std::min(state.shotsFired, static_cast<uint32_t>(MAX_SPRAY_ROUNDS - 1));
            const RecoilShot& shotDelta = G_RIFLE_SPRAY_PATTERN[sprayIdx];

            state.recoilPitch += shotDelta.pitchOffset;
            state.recoilYaw   += shotDelta.yawOffset;

            ++state.shotsFired;
        }
    } else {
        // Trigger released: exponential decay returning view angles and recoil to rest
        if (state.cooldown <= 0.0f) {
            const float decayFactor = std::exp(-config.recoilRecoveryRate * dt);
            state.recoilPitch *= decayFactor;
            state.recoilYaw   *= decayFactor;

            // Snap to zero when resting threshold is crossed
            if (std::abs(state.recoilPitch) < 0.001f) {
                state.recoilPitch = 0.0f;
            }
            if (std::abs(state.recoilYaw) < 0.001f) {
                state.recoilYaw = 0.0f;
            }

            // Burst recovery: shot counter resets as crosshair stabilizes
            if (state.shotsFired > 0) {
                const float shotRecovery = (config.recoilRecoveryRate * 2.0f) * dt;
                if (static_cast<float>(state.shotsFired) <= shotRecovery) {
                    state.shotsFired = 0;
                } else {
                    state.shotsFired -= static_cast<uint32_t>(shotRecovery);
                }
            }
        }
    }

    // Sync recoil state into PlayerStateHot
    player.recoilPitch = state.recoilPitch;
    player.recoilYaw   = state.recoilYaw;

    // Evaluate and sync current inaccuracy
    const float horizontalSpeed = player.velocity.Length2D();
    state.currentSpread = ComputeInaccuracy(config, horizontalSpeed, player.onGround, state.shotsFired);
    player.inaccuracy = state.currentSpread;

    return bulletFired;
}

} // namespace simulation
