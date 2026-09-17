#pragma once

#include "SimulationTypes.hpp"
#include "CollisionWorld.hpp"
#include "PlayerController.hpp"

namespace simulation {

// -----------------------------------------------------------------------------
// Kinematic Character Dimensions & Movement Tuning
// -----------------------------------------------------------------------------
namespace KinematicConfig {
    inline constexpr float STAND_RADIUS    = MovementConfig::CAPSULE_RADIUS; // 16.0f units = 0.40m
    inline constexpr float STAND_HEIGHT    = MovementConfig::STAND_HALF_H * 2.0f; // 72.0f units = 1.80m
    inline constexpr float STAND_HALF_H    = MovementConfig::STAND_HALF_H;   // 36.0f units
    inline constexpr float CROUCH_HALF_H   = MovementConfig::CROUCH_HALF_H;  // 27.0f units
    inline constexpr float MAX_STEP_SIZE   = 18.0f;  // 0.45m max step-up height
    inline constexpr float SKIN_OFFSET     = 0.001f; // Skin offset to prevent penetration
    inline constexpr float GROUND_NORMAL_Z = 0.7f;   // Slopes steeper than ~45 degrees are not walkable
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
[[nodiscard]] PlayerStateHot StepPlayerPhysics(
    const PlayerStateHot& current,
    const UserCommand& cmd,
    const CollisionWorld& world,
    float dt
) noexcept;

} // namespace simulation
