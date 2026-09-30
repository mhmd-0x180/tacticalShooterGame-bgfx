#include "WeaponSystem.hpp"
#include "core/ConsoleVariables.hpp"
#include <cmath>
#include <algorithm>

namespace simulation {

// -----------------------------------------------------------------------------
// System A: Hand-Authored Recoil Spray Patterns
// Total cumulative pitch calibrated to ~6-9 degrees, with natural rise, lateral sway, and settle.
// -----------------------------------------------------------------------------

// M4A1 Tactical Assault Rifle: 25-round pattern
// Full tactical climb to ~6.4 degrees total pitch, wide lateral S-curve sway, and ceiling loop
const std::array<RecoilShot, M4A1_RECOIL_COUNT> G_M4A1_RECOIL_TABLE = {{
    // --- Climb phase: shots 1-11 (full tactical climb to ~6.4 degrees) ---
    { 0.70f,  0.00f }, // Shot 1
    { 0.95f, -0.05f }, // Shot 2
    { 1.10f, -0.08f }, // Shot 3
    { 1.05f,  0.05f }, // Shot 4
    { 0.85f,  0.15f }, // Shot 5
    { 0.65f,  0.30f }, // Shot 6
    { 0.45f,  0.50f }, // Shot 7
    { 0.30f,  0.70f }, // Shot 8
    { 0.20f,  0.75f }, // Shot 9
    { 0.10f,  0.60f }, // Shot 10
    { 0.05f,  0.40f }, // Shot 11: ceiling reached (~6.4 deg)
    // --- Ceiling / loop phase: shots 12-25 (net zero pitch sum across loop, wide lateral sway) ---
    {  0.08f, -0.15f }, // Shot 12
    { -0.04f, -0.45f }, // Shot 13
    {  0.06f, -0.70f }, // Shot 14: left apex
    { -0.05f, -0.55f }, // Shot 15
    {  0.05f, -0.30f }, // Shot 16
    { -0.06f, -0.10f }, // Shot 17: crossing center
    {  0.08f,  0.25f }, // Shot 18
    { -0.04f,  0.55f }, // Shot 19: right apex
    {  0.05f,  0.70f }, // Shot 20
    { -0.05f,  0.50f }, // Shot 21
    {  0.06f,  0.25f }, // Shot 22
    { -0.06f,  0.05f }, // Shot 23
    {  0.04f, -0.10f }, // Shot 24
    { -0.17f, -0.40f }  // Shot 25: (sum of pitch: 0.00f)
}};

// AK-12 Assault Rifle: 30-round pattern
// Snappy initial climb to ~5.8 degrees with tight controllable spray
const std::array<RecoilShot, AK12_RECOIL_COUNT> G_AK12_RECOIL_TABLE = {{
    // --- Climb phase: shots 1-12 ---
    { 0.55f,  0.00f }, // Shot 1
    { 0.75f,  0.04f }, // Shot 2
    { 0.90f,  0.08f }, // Shot 3
    { 0.85f,  0.15f }, // Shot 4
    { 0.70f,  0.28f }, // Shot 5
    { 0.55f,  0.42f }, // Shot 6
    { 0.40f,  0.55f }, // Shot 7
    { 0.30f,  0.60f }, // Shot 8
    { 0.20f,  0.52f }, // Shot 9
    { 0.12f,  0.35f }, // Shot 10
    { 0.08f,  0.18f }, // Shot 11
    { 0.04f,  0.00f }, // Shot 12: ceiling reached
    // --- Ceiling / loop phase: shots 13-30 ---
    {  0.06f, -0.18f }, // Shot 13
    { -0.03f, -0.40f }, // Shot 14
    {  0.05f, -0.60f }, // Shot 15
    { -0.04f, -0.50f }, // Shot 16
    {  0.04f, -0.25f }, // Shot 17
    { -0.05f,  0.05f }, // Shot 18
    {  0.06f,  0.35f }, // Shot 19
    { -0.03f,  0.58f }, // Shot 20
    {  0.04f,  0.62f }, // Shot 21
    { -0.04f,  0.45f }, // Shot 22
    {  0.05f,  0.20f }, // Shot 23
    { -0.05f, -0.05f }, // Shot 24
    {  0.04f, -0.30f }, // Shot 25
    { -0.03f, -0.50f }, // Shot 26
    {  0.04f, -0.35f }, // Shot 27
    { -0.04f,  0.00f }, // Shot 28
    {  0.05f,  0.30f }, // Shot 29
    { -0.11f, -0.05f }  // Shot 30
}};

// Desert Eagle Heavy Handgun: 7-round pattern
// High visual vertical kick per shot (2.4 deg), snappy single-fire profile
const std::array<RecoilShot, DEAGLE_RECOIL_COUNT> G_DEAGLE_RECOIL_TABLE = {{
    { 2.20f,  0.00f }, // Shot 1
    { 2.50f,  0.15f }, // Shot 2
    { 2.70f, -0.20f }, // Shot 3
    { 2.80f,  0.30f }, // Shot 4
    { 2.90f, -0.35f }, // Shot 5
    { 3.00f,  0.40f }, // Shot 6
    { 3.10f, -0.10f }  // Shot 7
}};

// Korth Precision Revolver: 6-round pattern
// Clean vertical kick with minimal horizontal drift
const std::array<RecoilShot, KORTH_RECOIL_COUNT> G_KORTH_RECOIL_TABLE = {{
    { 2.60f,  0.00f }, // Shot 1
    { 2.90f,  0.08f }, // Shot 2
    { 3.10f, -0.10f }, // Shot 3
    { 3.20f,  0.12f }, // Shot 4
    { 3.30f, -0.15f }, // Shot 5
    { 3.40f,  0.05f }  // Shot 6
}};

namespace {

// -----------------------------------------------------------------------------
// Independent deterministic pseudo-random hash functions for uniform-disc sampling
// -----------------------------------------------------------------------------
// hash1: MurmurHash3 32-bit finalizer / mixing constants
constexpr float Hash1(uint32_t fireTick, uint32_t shotsFired) noexcept {
    uint32_t h = fireTick * 0x85ebca6bu ^ shotsFired * 0xc2b2ae35u;
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    h ^= h >> 16;
    return static_cast<float>(h & 0x00FFFFFFu) / 16777216.0f; // [0, 1)
}

// hash2: PCG-XSH-RR mixing constants with independent multipliers
constexpr float Hash2(uint32_t fireTick, uint32_t shotsFired) noexcept {
    uint32_t h = fireTick * 0x74779645u + shotsFired * 0x28913365u + 0x9e3779b9u;
    h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
    h = (h >> 22u) ^ h;
    return static_cast<float>(h & 0x00FFFFFFu) / 16777216.0f; // [0, 1)
}

constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
constexpr float TWO_PI  = 6.28318530717958647692f;

} // anonymous namespace

// -----------------------------------------------------------------------------
// 6. Recoil Recovery
// -----------------------------------------------------------------------------
void ApplyRecoilRecovery(
    simulation::PlayerStateHot& player,
    const WeaponState& state,
    const WeaponDef& def,
    uint32_t currentTick,
    float dt
) noexcept {
    if (dt <= 0.0f) return;

    // Grace period: suppress decay while spraying or within one full fire interval after the
    // last shot (+ 2 ticks margin so decay never fires between consecutive automatic shots).
    // Using def.fireIntervalTicks makes this correct for any weapon fire rate.
    const uint32_t graceTicks = def.fireIntervalTicks + 2;
    if (state.lastFireTick > 0 && currentTick >= state.lastFireTick &&
        (currentTick - state.lastFireTick) <= graceTicks) {
        return;
    }

    const float decayAlpha = std::clamp(dt * def.recoilRecoveryRate, 0.0f, 1.0f);
    player.recoilPitch = std::lerp(player.recoilPitch, 0.0f, decayAlpha);
    player.recoilYaw   = std::lerp(player.recoilYaw,   0.0f, decayAlpha);

    if (std::abs(player.recoilPitch) < 0.001f) {
        player.recoilPitch = 0.0f;
    }
    if (std::abs(player.recoilYaw) < 0.001f) {
        player.recoilYaw = 0.0f;
    }
}

// -----------------------------------------------------------------------------
// 7. Damage Resolution Helper
// -----------------------------------------------------------------------------
float ResolveDamage(
    const WeaponDef& def,
    float distance,
    HitZone zone
) noexcept {
    const uint32_t count = std::min(def.numDamageBrackets, static_cast<uint32_t>(def.damageBrackets.size()));
    for (uint32_t i = 0; i < count; ++i) {
        const auto& bracket = def.damageBrackets[i];
        if (distance <= bracket.maxRange) {
            switch (zone) {
                case HitZone::Head: return bracket.headDamage;
                case HitZone::Body: return bracket.bodyDamage;
                case HitZone::Arms: return bracket.armDamage;
                case HitZone::Legs: return bracket.legDamage;
            }
        }
    }
    // Fallback if beyond all brackets: return the last bracket's damage
    if (count > 0) {
        const auto& last = def.damageBrackets[count - 1];
        switch (zone) {
            case HitZone::Head: return last.headDamage;
            case HitZone::Body: return last.bodyDamage;
            case HitZone::Arms: return last.armDamage;
            case HitZone::Legs: return last.legDamage;
        }
    }
    return 0.0f;
}

// -----------------------------------------------------------------------------
// 8. Pure Step Function
// -----------------------------------------------------------------------------
FireResult StepWeapon(
    WeaponState& state,
    const WeaponDef& def,
    const simulation::UserCommand& cmd,
    const simulation::PlayerStateHot& player,
    uint32_t currentTick
) noexcept {
    // a. Dead check: if PlayerFlags::DEAD set, cancel reload, return {}
    if ((player.flags & simulation::PlayerFlags::DEAD) != 0) {
        state.isReloading = false;
        state.shotsFiredThisBurst = 0;
        return {};
    }

    // b. Semi-auto fresh click edge detection & buffering:
    const bool currentAttackHeld = (cmd.buttons & simulation::ButtonFlags::ATTACK) != 0;
    const bool isFreshPress      = currentAttackHeld && !state.wasAttackHeldLastTick;
    state.wasAttackHeldLastTick  = currentAttackHeld;

    // For semi-auto weapons:
    // 1. A fresh click triggers or buffers a shot.
    // 2. If the user clicked way too early (before the tolerance window), or if they release the button early,
    //    we discard stale buffer entries so double-clicks don't cause ghost delayed shots.
    if (!def.isAutomatic) {
        if (isFreshPress) {
            // Buffer the click and timestamp when it occurred
            state.pendingSemiAutoFire = true;
            state.pendingSemiAutoPressTick = currentTick;
        } else if (state.pendingSemiAutoFire) {
            // If the buffer has expired (> kSemiAutoBufferWindowTicks) or user let go of attack, clear it
            const bool cooldownReady = (state.lastFireTick == 0) || ((currentTick - state.lastFireTick) >= def.fireIntervalTicks);
            if (!cooldownReady) {
                const uint32_t ticksUntilReady = def.fireIntervalTicks - (currentTick - state.lastFireTick);
                // Only keep buffer if we are within the tolerance window before next shot
                if (ticksUntilReady > kSemiAutoBufferWindowTicks && !currentAttackHeld) {
                    state.pendingSemiAutoFire = false;
                }
            }
        }
    }

    // c. Pattern reset: if (currentTick - state.lastFireTick) >= def.patternResetTicks,
    // set state.shotsFiredThisBurst = 0. This is INDEPENDENT of ammo/reload.
    if (state.lastFireTick > 0 && (currentTick - state.lastFireTick) >= def.patternResetTicks) {
        state.shotsFiredThisBurst = 0;
    }

    // d. Reload handling:
    // Complete active reload after reloadDurationTicks
    if (state.isReloading) {
        if ((currentTick - state.reloadStartTick) >= def.reloadDurationTicks) {
            const int32_t needed = def.magazineSize - state.currentAmmoInMag;
            const int32_t transfer = std::min(needed, state.reserveAmmo);
            state.currentAmmoInMag += transfer;
            state.reserveAmmo -= transfer;
            state.isReloading = false;
        }
        // Blocks firing while in progress
        return {};
    }

    // Start reload if RELOAD button pressed, not currently reloading, reserveAmmo > 0, mag not full
    const bool reloadPressed = (cmd.buttons & simulation::ButtonFlags::RELOAD) != 0;
    if (reloadPressed && !state.isReloading && state.reserveAmmo > 0 && state.currentAmmoInMag < def.magazineSize) {
        state.isReloading = true;
        state.reloadStartTick = currentTick;
        state.pendingSemiAutoFire = false;
        return {};
    }

    // e. Fire rate / ammo / semi-auto trigger check:
    // For automatic weapons: requires ATTACK to be held.
    // For semi-automatic weapons: requires a fresh click or a buffered click (will NOT fire repeatedly if held).
    if (def.isAutomatic) {
        if (!currentAttackHeld) {
            return {};
        }
    } else {
        if (!state.pendingSemiAutoFire) {
            return {};
        }
    }

    // Infinite ammo check for rapid testing (toggled via cl_infinite_ammo)
    const bool infiniteAmmo = core::cl_infinite_ammo.GetBool();
    if (infiniteAmmo) {
        if (state.reserveAmmo < 999999) {
            state.reserveAmmo = 999999;
        }
        if (state.currentAmmoInMag <= 0) {
            state.currentAmmoInMag = def.magazineSize;
        }
    }

    // Reject if magazine is empty
    if (state.currentAmmoInMag <= 0) {
        // Auto-trigger reload on empty trigger press if reserve ammo is available
        if (state.reserveAmmo > 0 && !state.isReloading) {
            state.isReloading = true;
            state.reloadStartTick = currentTick;
            state.pendingSemiAutoFire = false;
        }
        return {};
    }

    // Reject if fireIntervalTicks hasn't elapsed since last shot
    if (state.lastFireTick > 0 && (currentTick - state.lastFireTick) < def.fireIntervalTicks) {
        return {};
    }

    // Consume buffered semi-auto click on successful shot
    if (!def.isAutomatic) {
        state.pendingSemiAutoFire = false;
        state.pendingSemiAutoPressTick = 0;
    }

    // f. On successful fire:
    if (!infiniteAmmo) {
        state.currentAmmoInMag -= 1;
    }
    state.lastFireTick = currentTick;
    state.shotsFiredThisBurst += 1;

    FireResult result{};
    result.didFire = true;
    result.fireTick = currentTick;

    // --- System A: Deterministic Recoil Pattern (Affects Camera / View Angles via caller) ---
    if (def.recoilTable && def.recoilTableLength > 0) {
        const uint32_t shotIdx    = state.shotsFiredThisBurst - 1;
        const uint32_t loopStart  = def.recoilTableLoops ? def.recoilLoopStartIndex : def.recoilTableLength;
        uint32_t tableIdx;

        if (shotIdx < loopStart) {
            // Initial climb phase — walk the table entry-by-entry until the loop-start shot
            tableIdx = shotIdx;
        } else if (def.recoilTableLoops) {
            // Ceiling / sway loop: cycles through [loopStart, recoilTableLength) indefinitely.
            // Activates from shot (loopStart+1) onward — within the first magazine.
            const uint32_t loopLength = def.recoilTableLength - loopStart;
            tableIdx = loopStart + ((shotIdx - loopStart) % loopLength);
        } else {
            // No loop — clamp to last entry
            tableIdx = def.recoilTableLength - 1;
        }

        const RecoilShot& shot = def.recoilTable[tableIdx];
        result.recoilPitchDelta = shot.pitchOffset;
        result.recoilYawDelta   = shot.yawOffset;
    }

    // --- System B: Randomized Spread Cone (Invisible Landing Point, affects ONLY bullet trajectory) ---
    // 1. Determine player movement state and base half-angle cone in degrees via linear tier interpolation
    const bool onGround = (player.flags & simulation::PlayerFlags::ON_GROUND) != 0;
    const float horizSpeed = std::sqrt(player.velocity.x * player.velocity.x + player.velocity.y * player.velocity.y);

    float spreadDeg = 0.0f;
    if (!onGround) {
        // Airborne remains a hard override — jump-spread is intentionally a hard state in tactical shooters
        spreadDeg = def.airborneSpreadDeg;
    } else if (horizSpeed <= def.speedThresholdStanding) {
        spreadDeg = def.standStillSpreadDeg;
    } else if (horizSpeed <= def.speedThresholdWalking) {
        const float t = (horizSpeed - def.speedThresholdStanding) /
                        (def.speedThresholdWalking - def.speedThresholdStanding);
        spreadDeg = std::lerp(def.standStillSpreadDeg, def.walkSpreadDeg, std::clamp(t, 0.0f, 1.0f));
    } else {
        // Between walking threshold and run speed: interpolate from walkSpreadDeg to runSpreadDeg
        constexpr float MAX_RUN_SPEED = 6.5f;
        const float t = (horizSpeed - def.speedThresholdWalking) /
                        (MAX_RUN_SPEED - def.speedThresholdWalking);
        spreadDeg = std::lerp(def.walkSpreadDeg, def.runSpreadDeg, std::clamp(t, 0.0f, 1.0f));
    }

    // 2. Dynamic continuous spray bloom (Tactical burst penalty):
    // First 2 shots maintain pure baseline precision.
    // Shots 3-8 progressively ramp up to continuousSpraySpreadDeg and hold throughout sustained spray / infinite ammo.
    if (state.shotsFiredThisBurst > 2 && def.continuousSpraySpreadDeg > 0.0f) {
        const float burstT = std::clamp(static_cast<float>(state.shotsFiredThisBurst - 2) / 6.0f, 0.0f, 1.0f);
        spreadDeg += def.continuousSpraySpreadDeg * burstT;
    }

    // 3. Uniform-disc sampling with square-root radial scaling:
    // theta = 2 * PI * Hash1(fireTick, shotsFiredThisBurst)
    // r     = spreadRadiusForCurrentTier * sqrt(Hash2(fireTick, shotsFiredThisBurst))
    // Seeded independently with two distinct deterministic pseudo-random functions in [0, 1)
    const float theta = TWO_PI * Hash1(currentTick, state.shotsFiredThisBurst);
    const float r = spreadDeg * std::sqrt(Hash2(currentTick, state.shotsFiredThisBurst));

    const float conePitchOffsetDeg = r * std::sin(theta);
    const float coneYawOffsetDeg   = r * std::cos(theta);

    // --- Combine Directions: ---
    // Shot N leaves the barrel along the current aiming direction (carrying already accumulated recoil) + spread cone:
    //   effectivePitch = player.viewAngles.x + player.recoilPitch
    //   effectiveYaw   = player.viewAngles.y + player.recoilYaw
    // Shot N's own kick (recoilPitchDelta/recoilYawDelta) is returned to the caller to kick the camera AFTER firing.
    const float effectivePitch = player.viewAngles.x + player.recoilPitch;
    const float effectiveYaw   = player.viewAngles.y + player.recoilYaw;

    float finalPitchDeg = effectivePitch + conePitchOffsetDeg;
    float finalYawDeg   = effectiveYaw   + coneYawOffsetDeg;

    // Clamp pitch to avoid gimbal singularities
    finalPitchDeg = std::clamp(finalPitchDeg, -89.0f, 89.0f);

    const float pitchRad = finalPitchDeg * DEG2RAD;
    const float yawRad   = finalYawDeg   * DEG2RAD;

    result.finalFireDirection = Vec3{
        std::cos(pitchRad) * std::cos(yawRad),
        std::cos(pitchRad) * std::sin(yawRad),
        std::sin(pitchRad)
    }.Normalized();

    // Eye origin height: 0.70m above capsule center when standing, scaled when ducking
    constexpr float DUCKING_EYE_OFFSET_SCALE = 0.70f;
    const float eyeOffset = ((player.flags & simulation::PlayerFlags::DUCKING) != 0)
        ? (def.eyeOffsetZ * DUCKING_EYE_OFFSET_SCALE)
        : def.eyeOffsetZ;
    result.fireOrigin = player.position + Vec3{0.0f, 0.0f, eyeOffset};

    return result;
}

} // namespace simulation
