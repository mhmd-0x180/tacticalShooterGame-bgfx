#pragma once

#include "SimulationTypes.hpp"

namespace simulation {

// -----------------------------------------------------------------------------
// Movement Configuration Constants
// -----------------------------------------------------------------------------
namespace MovementConfig {
    inline constexpr float STOP_SPEED       = 100.0f;  // Units/sec threshold for aggressive counter-strafe friction
    inline constexpr float FRICTION         = 5.2f;    // Ground friction coefficient
    inline constexpr float GROUND_ACCEL     = 5.5f;    // Ground acceleration multiplier
    inline constexpr float AIR_ACCEL_CLAMP  = 1.5f;    // Air acceleration strictly clamped to prevent uncontrolled air-strafing
    inline constexpr float MAX_RUN_SPEED    = 250.0f;  // Maximum uncrouched run speed (units/s)
    inline constexpr float MAX_WALK_SPEED   = 130.0f;  // Walk speed (units/s)
    inline constexpr float MAX_CROUCH_SPEED = 85.0f;   // Crouch speed (units/s)
    inline constexpr float JUMP_IMPULSE     = 300.0f;  // Instantaneous vertical jump velocity
    inline constexpr float GRAVITY          = 800.0f;  // Standard downward gravitational acceleration (units/s^2)
    inline constexpr float CAPSULE_RADIUS   = 16.0f;   // Player capsule radius (0.40m)
    inline constexpr float STAND_HALF_H     = 36.0f;   // Standing capsule half-height (72 total, 1.80m)
    inline constexpr float CROUCH_HALF_H    = 27.0f;   // Crouching capsule half-height (54 total, 1.35m)
    inline constexpr float DEADZONE_RATIO   = 0.33f;   // Inaccuracy snaps to zero below 33% max speed
    inline constexpr float BASE_INACCURACY  = 0.001f;  // Pinpoint static spread
    inline constexpr float RECOIL_DECAY     = 10.0f;   // Recoil recovery rate per second
}

// -----------------------------------------------------------------------------
// Core Movement Math Primitives
// -----------------------------------------------------------------------------

/// Source/Quake-style directional acceleration:
/// Accelerates velocity vector toward wishDir at wishSpeed * accel, clamped to wishSpeed.
void Accelerate(Vec3& vel, const Vec3& wishDir, float wishSpeed, float accel, float dt) noexcept;

/// Source/Quake-style ground friction with crisp stopSpeed threshold:
/// Drops speed proportionally to friction * control * dt.
void ApplyFriction(Vec3& vel, float friction, float stopSpeed, float dt) noexcept;

} // namespace simulation
