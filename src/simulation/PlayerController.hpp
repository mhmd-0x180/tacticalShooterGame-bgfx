#pragma once

#include "SimulationTypes.hpp"
#include "CollisionWorld.hpp"

namespace simulation {

// -----------------------------------------------------------------------------
// Movement Configuration Constants
// -----------------------------------------------------------------------------
namespace MovementConfig {
    inline constexpr float STOP_SPEED           = 1.90f;   // Crisp counter-strafe threshold (CS:GO / CS2 stopSpeed)
    inline constexpr float FRICTION             = 6.5f;    // Snappy, grounded friction (no sliding/skating)
    inline constexpr float GROUND_ACCEL         = 6.0f;    // Immediate, responsive acceleration
    inline constexpr float AIR_ACCELERATE       = 12.0f;   // Authentic Counter-Strike / Source air acceleration rate
    inline constexpr float AIR_MAX_WISH_SPEED   = 0.75f;   // CS:GO / CS2 air wish speed cap (30 ups / ~0.75 m/s) preventing infinite speed gain
    inline constexpr float MAX_RUN_SPEED        = 5.80f;   // Tactical run speed (~20.8 km/h, matches CS knife/pistol run speed)
    inline constexpr float MAX_WALK_SPEED   = 3.10f;   // Tactical walk speed (~11.1 km/h)
    inline constexpr float MAX_CROUCH_SPEED = 1.95f;   // Crouch speed (~7.0 km/h)
    inline constexpr float JUMP_IMPULSE     = 6.5f;   // Snappy vertical jump (~0.72m jump apex)
    inline constexpr float GRAVITY          = 18.0f;   // Heavy, authentic tactical gravity (no moon jump)
    inline constexpr float CAPSULE_RADIUS   = 0.35f;   // Player capsule radius (0.35m, 0.70m shoulder span)
    inline constexpr float STAND_HALF_H     = 0.90f;   // Standing capsule half-height (1.80m total height)
    inline constexpr float CROUCH_HALF_H    = 0.675f;  // Crouching capsule half-height (1.35m total height)
    inline constexpr float DEADZONE_RATIO   = 0.33f;   // Inaccuracy snaps to zero below 33% max speed
    inline constexpr float BASE_INACCURACY  = 0.001f;  // Pinpoint static spread
    inline constexpr float RECOIL_DECAY     = 5.0f;    // Recoil recovery rate per second (matches WeaponDef.recoilRecoveryRate)
}

// -----------------------------------------------------------------------------
// Kinematic Character Dimensions & Movement Tuning
// -----------------------------------------------------------------------------
namespace KinematicConfig {
    inline constexpr float STAND_RADIUS    = MovementConfig::CAPSULE_RADIUS; // 0.35m
    inline constexpr float STAND_HEIGHT    = MovementConfig::STAND_HALF_H * 2.0f; // 1.80m
    inline constexpr float STAND_HALF_H    = MovementConfig::STAND_HALF_H;   // 0.90m
    inline constexpr float CROUCH_HALF_H   = MovementConfig::CROUCH_HALF_H;  // 0.675m
    inline constexpr float MAX_STEP_SIZE   = 0.45f;    // 0.45m max step-up height (45cm stairs/curb)
    inline constexpr float SKIN_OFFSET     = 0.005f;   // 5mm precision floor to prevent penetration & jitter
    inline constexpr float GROUND_NORMAL_Z = 0.7f;     // Slopes steeper than ~45 degrees are not walkable
}

// -----------------------------------------------------------------------------
// Movement Resolution Result
// -----------------------------------------------------------------------------
struct MoveResult {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 velocity{0.0f, 0.0f, 0.0f};
    bool onGround{false};
};

// -----------------------------------------------------------------------------
// Core Movement Math Primitives
// -----------------------------------------------------------------------------

/// Source/Quake-style directional ground acceleration:
/// Accelerates velocity vector toward wishDir at wishSpeed * accel, clamped to wishSpeed.
void Accelerate(Vec3& vel, const Vec3& wishDir, float wishSpeed, float accel, float dt) noexcept;

/// Source/Quake-style air acceleration & air-strafing:
/// Clamps wishSpeed to wishSpdCap for addSpeed ceiling, while scaling acceleration by original wishSpeed and accel.
void AirAccelerate(Vec3& vel, const Vec3& wishDir, float wishSpeed, float wishSpdCap, float accel, float dt) noexcept;

/// Source/Quake-style ground friction with crisp stopSpeed threshold:
/// Drops speed proportionally to friction * control * dt.
void ApplyFriction(Vec3& vel, float friction, float stopSpeed, float dt) noexcept;

// -----------------------------------------------------------------------------
// Quake/Source-Style Tactical Move-and-Slide & Step Resolution
// -----------------------------------------------------------------------------

/// Performs standard swept slide-move against world geometry (up to 4 collision planes).
[[nodiscard]] MoveResult ResolveSlideMove(
    Vec3 startPos,
    Vec3 startVel,
    float radius,
    float halfHeight,
    const CollisionWorld& world,
    float dt
) noexcept;

/// Quake/Source-style step-up algorithm for traversing stairs and small ledges (up to 18.0f units).
[[nodiscard]] MoveResult ResolveStepMove(
    Vec3 startPos,
    Vec3 startVel,
    float radius,
    float halfHeight,
    const CollisionWorld& world,
    float dt
) noexcept;

// -----------------------------------------------------------------------------
// Pure Authoritative Simulation Function
// -----------------------------------------------------------------------------

/// Pure deterministic state transition bridging player input, tactical gunplay,
/// and Jolt physical swept capsule collisions with zero dynamic heap allocations.
/// This is the SINGLE PUBLIC ENTRY POINT for player physics simulation across
/// client prediction and authoritative server ticks.
[[nodiscard]] PlayerStateHot StepPlayer(
    const PlayerStateHot& current,
    const UserCommand& cmd,
    const CollisionWorld& world,
    float dt
) noexcept;

/// Builds the 5 bone OBBs (Head, Chest, Pelvis, Arms, Legs) matching the player's position, stance, and view angles.
[[nodiscard]] HitboxSet BuildHitboxes(const PlayerStateHot& state) noexcept;

/// Backward-compatible alias for StepPlayer
[[nodiscard]] inline PlayerStateHot StepPlayerPhysics(
    const PlayerStateHot& current,
    const UserCommand& cmd,
    const CollisionWorld& world,
    float dt
) noexcept {
    return StepPlayer(current, cmd, world, dt);
}

} // namespace simulation
