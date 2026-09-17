#pragma once

#include "SimulationTypes.hpp"
#include <array>
#include <cstdint>
#include <type_traits>

namespace simulation {

// -----------------------------------------------------------------------------
// Tactical Rifle Recoil Spray Pattern (30-Round Pre-Calculated Offset Table)
// -----------------------------------------------------------------------------
struct RecoilShot {
    float pitchOffset; // Degrees crosshair pitches upward
    float yawOffset;   // Degrees crosshair yaws laterally (+ = right, - = left)
};

// -----------------------------------------------------------------------------
// Weapon Static Configuration (POD, Standard Layout)
// -----------------------------------------------------------------------------
struct WeaponConfig {
    float    cycleTime{0.09f};             // 666.6 RPM (~11.1 shots/sec)
    float    baseDamage{36.0f};            // Base torso damage
    float    baseSpread{0.0012f};          // Pinpoint base spread
    float    moveSpreadMax{0.085f};        // Spread penalty at full run
    float    airSpread{0.35f};             // Spread penalty while airborne
    float    fireSpreadPerShot{0.004f};    // Spread added per consecutive shot
    float    recoilRecoveryRate{12.0f};    // Exponential recovery rate per second
    float    deadzoneSpeed{75.0f};         // 33% of max speed (75 units/s)
    float    maxSpeed{250.0f};             // Standard weapon run speed
    uint32_t maxClip{30};                  // 30 rounds
};

// -----------------------------------------------------------------------------
// Weapon Dynamic Simulation State (POD, Standard Layout)
// -----------------------------------------------------------------------------
struct WeaponState {
    float    cooldown{0.0f};        // Cooldown timer until next shot is permitted (seconds)
    uint32_t clip{30};              // Remaining rounds in magazine
    uint32_t shotsFired{0};         // Consecutive continuous shots fired in current burst
    float    recoilPitch{0.0f};     // Active cumulative pitch offset (degrees)
    float    recoilYaw{0.0f};       // Active cumulative yaw offset (degrees)
    float    currentSpread{0.001f}; // Computed inaccuracy for the current tick
    bool     isReloading{false};    // Reload state
};

static_assert(std::is_standard_layout_v<RecoilShot> && std::is_trivially_copyable_v<RecoilShot>,
              "RecoilShot must be standard layout POD!");
static_assert(std::is_standard_layout_v<WeaponConfig> && std::is_trivially_copyable_v<WeaponConfig>,
              "WeaponConfig must be standard layout POD!");
static_assert(std::is_standard_layout_v<WeaponState> && std::is_trivially_copyable_v<WeaponState>,
              "WeaponState must be standard layout POD!");

// -----------------------------------------------------------------------------
// Recoil Spray Pattern Constants
// -----------------------------------------------------------------------------
inline constexpr size_t MAX_SPRAY_ROUNDS = 30;

/// Pre-calculated per-shot recoil delta offsets for shots 1 through 30.
extern const std::array<RecoilShot, MAX_SPRAY_ROUNDS> G_RIFLE_SPRAY_PATTERN;

// -----------------------------------------------------------------------------
// Gunplay Simulation Functions (Zero Dynamic Allocations)
// -----------------------------------------------------------------------------

/// Computes deterministic inaccuracy:
/// - Under 33% max speed (<= 75 units/s): snaps to pinpoint baseSpread.
/// - Above 75 units/s: non-linear quadratic scaling up to moveSpreadMax.
/// - Airborne: adds massive airSpread penalty.
/// - Spraying: compounds per-shot fire spread.
[[nodiscard]] float ComputeInaccuracy(
    const WeaponConfig& config,
    float horizontalSpeed,
    bool onGround,
    uint32_t shotsFired
) noexcept;

/// Advances weapon state machine for one fixed tick (128 Hz dt = 0.0078125s):
/// - Manages fire cooldown and ammo consumption.
/// - Injects recoil offsets from pre-calculated spray table during continuous fire.
/// - Executes exponential decay recoil recovery when attack button is released.
/// - Returns true if a bullet was discharged on this simulation tick.
bool StepWeapon(
    const WeaponConfig& config,
    WeaponState& state,
    PlayerStateHot& player,
    bool attackPressed,
    float dt
) noexcept;

} // namespace simulation
