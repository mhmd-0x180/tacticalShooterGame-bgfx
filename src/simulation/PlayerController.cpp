#include "PlayerController.hpp"
#include "core/ConsoleVariables.hpp"
#include <cmath>
#include <algorithm>

namespace simulation {

// -----------------------------------------------------------------------------
// Core Movement Math Primitives
// -----------------------------------------------------------------------------

void Accelerate(Vec3& vel, const Vec3& wishDir, float wishSpeed, float accel, float dt) noexcept {
    const float currentSpeed = vel.Dot(wishDir);
    const float addSpeed = wishSpeed - currentSpeed;

    if (addSpeed <= 0.0f) {
        return;
    }

    float accelSpeed = accel * wishSpeed * dt;
    if (accelSpeed > addSpeed) {
        accelSpeed = addSpeed;
    }

    vel += wishDir * accelSpeed;
}

void AirAccelerate(Vec3& vel, const Vec3& wishDir, float wishSpeed, float wishSpdCap, float accel, float dt) noexcept {
    // Determine the maximum speed projection towards wishDir we can add up to
    const float wishSpd = std::min(wishSpeed, wishSpdCap);
    const float currentSpeed = vel.Dot(wishDir);
    const float addSpeed = wishSpd - currentSpeed;

    if (addSpeed <= 0.0f) {
        return;
    }

    // Authentic Source / Quake air accelerate rate:
    // Uses uncapped wishSpeed (e.g. max run speed) * airAccelerate * dt so turning rate is responsive,
    // while clamping the delta to addSpeed prevents gaining unlimited forward velocity.
    float accelSpeed = accel * wishSpeed * dt;
    if (accelSpeed > addSpeed) {
        accelSpeed = addSpeed;
    }

    vel += wishDir * accelSpeed;
}

void ApplyFriction(Vec3& vel, float friction, float stopSpeed, float dt) noexcept {
    const float speed = vel.Length2D();
    if (speed < 0.0001f) {
        vel.x = 0.0f;
        vel.y = 0.0f;
        return;
    }

    const float control = (speed < stopSpeed) ? stopSpeed : speed;
    const float drop = control * friction * dt;

    float newSpeed = speed - drop;
    if (newSpeed < 0.0f) {
        newSpeed = 0.0f;
    }

    if (newSpeed != speed) {
        const float scale = newSpeed / speed;
        vel.x *= scale;
        vel.y *= scale;
    }
}

// -----------------------------------------------------------------------------
// Quake/Source-Style Tactical Move-and-Slide & Step Resolution
// -----------------------------------------------------------------------------

MoveResult ResolveSlideMove(
    Vec3 startPos,
    Vec3 startVel,
    float radius,
    float halfHeight,
    const CollisionWorld& world,
    float dt
) noexcept {
    MoveResult result;
    result.position = startPos;
    result.velocity = startVel;
    result.onGround = false;

    constexpr int MAX_PLANES = 4;
    float timeRemaining = dt;

    for (int bump = 0; bump < MAX_PLANES && timeRemaining > 0.0001f; ++bump) {
        const Vec3 delta = result.velocity * timeRemaining;
        if (delta.LengthSq() < 0.000001f) {
            break;
        }

        const SweepHit hit = world.SweepCapsule(result.position, delta, radius, halfHeight);

        if (hit.hasHit) {
            // Advance position to contact with skin offset along normal to prevent snagging
            result.position = result.position + delta * hit.fraction + hit.hitNormal * KinematicConfig::SKIN_OFFSET;
            timeRemaining  -= timeRemaining * hit.fraction;

            // If initial contact had zero progress, push out and decay timeRemaining to prevent penetration stall
            if (hit.fraction <= 0.001f) {
                timeRemaining *= 0.5f;
            }

            // Ground plane check: slope <= ~45 degrees is walkable
            if (hit.hitNormal.z > KinematicConfig::GROUND_NORMAL_Z) {
                result.onGround = true;
            }

            // Clip velocity along the contact plane: v' = v - (v . n) * n (only if moving into plane)
            const float backoff = result.velocity.Dot(hit.hitNormal);
            if (backoff < 0.0f) {
                result.velocity = result.velocity - hit.hitNormal * backoff;
            }

            // If sliding against a steep wall (n.z <= 0.7f), preserve downward vertical falling velocity
            if (hit.hitNormal.z <= KinematicConfig::GROUND_NORMAL_Z && startVel.z < 0.0f) {
                if (result.velocity.z > startVel.z) {
                    result.velocity.z = startVel.z;
                }
            }
        } else {
            // Path is completely unobstructed
            result.position += delta;
            break;
        }
    }

    return result;
}

MoveResult ResolveStepMove(
    Vec3 startPos,
    Vec3 startVel,
    float radius,
    float halfHeight,
    const CollisionWorld& world,
    float dt
) noexcept {
    // 1. First attempt a standard ground slide move
    const MoveResult slideResult = ResolveSlideMove(startPos, startVel, radius, halfHeight, world, dt);

    // If movement was unobstructed, or if player is airborne, step-up is not applicable
    const float horizontalVelSq = startVel.x * startVel.x + startVel.y * startVel.y;
    if (horizontalVelSq < 0.001f) {
        return slideResult;
    }

    // 2. Step-Up Logic (Stairs & Small Ledges up to 0.35m)
    // Step 2a: Trace capsule straight UP by max step height
    const Vec3 stepUpDelta{0.0f, 0.0f, KinematicConfig::MAX_STEP_SIZE};
    const SweepHit upHit = world.SweepCapsule(startPos, stepUpDelta, radius, halfHeight);
    const Vec3 steppedUpPos = startPos + stepUpDelta * upHit.fraction;

    // Step 2b: Trace FORWARD from elevated position by remaining velocity delta
    const MoveResult forwardResult = ResolveSlideMove(steppedUpPos, startVel, radius, halfHeight, world, dt);

    // Step 2c: Trace straight DOWN to find step landing surface
    const Vec3 stepDownDelta{0.0f, 0.0f, -(KinematicConfig::MAX_STEP_SIZE + 0.05f)};
    const SweepHit downHit = world.SweepCapsule(forwardResult.position, stepDownDelta, radius, halfHeight);

    if (downHit.hasHit && downHit.hitNormal.z > KinematicConfig::GROUND_NORMAL_Z) {
        const Vec3 steppedFinalPos = forwardResult.position +
                                     stepDownDelta * downHit.fraction +
                                     downHit.hitNormal * KinematicConfig::SKIN_OFFSET;

        // Verify that stepping up made more horizontal progress than normal slide move
        const float slideProgressSq = (slideResult.position - startPos).Length2DSq();
        const float stepProgressSq  = (steppedFinalPos - startPos).Length2DSq();

        if (stepProgressSq > slideProgressSq) {
            MoveResult stepSuccess;
            stepSuccess.position   = steppedFinalPos;
            stepSuccess.velocity   = forwardResult.velocity;
            stepSuccess.velocity.z = 0.0f; // Rest on step
            stepSuccess.onGround   = true;
            return stepSuccess;
        }
    }

    return slideResult;
}

// -----------------------------------------------------------------------------
// Pure Authoritative Simulation Function
// -----------------------------------------------------------------------------

PlayerStateHot StepPlayer(
    const PlayerStateHot& current,
    const UserCommand& cmd,
    const CollisionWorld& world,
    float dt
) noexcept {
    PlayerStateHot next = current;

    // 1. Unpack & Clamp View Angles (Bit-exact float)
    const float pitchDeg = std::clamp(cmd.pitch, -89.0f, 89.0f);
    const float yawDeg   = cmd.yaw;
    next.viewAngles = Vec2{pitchDeg, yawDeg};

    // 2. Jump Impulse & Liftoff
    // Jump liftoff is processed first so air vs ground state is deterministic before stance transitions.
    const bool wantsJump = (cmd.buttons & ButtonFlags::JUMP) != 0;
    if (next.onGround && wantsJump) {
        next.velocity.z = MovementConfig::JUMP_IMPULSE;
        next.onGround   = false;
    }

    // 3. Posture & Stance Transitions
    const bool wasCrouched = (current.flags & PlayerFlags::DUCKING) != 0;
    bool isCrouched = (cmd.buttons & ButtonFlags::DUCK) != 0;

    constexpr float HULL_DELTA = KinematicConfig::STAND_HALF_H - KinematicConfig::CROUCH_HALF_H; // 0.90m - 0.675m = 0.225m

    if (wasCrouched && !isCrouched) {
        // Player wants to uncrouch (stand up).
        // Trace upward from crouching capsule to ensure headroom for full standing height.
        const Vec3 headCheckDelta{0.0f, 0.0f, HULL_DELTA * 2.0f};
        const SweepHit headHit = world.SweepCapsule(next.position, headCheckDelta, KinematicConfig::STAND_RADIUS, KinematicConfig::CROUCH_HALF_H);

        if (headHit.hasHit) {
            // Ceiling blocks standing up: remain crouched
            isCrouched = true;
        }
    }

    const bool isWalking  = (cmd.buttons & ButtonFlags::WALK) != 0;
    const float halfHeight = isCrouched ? KinematicConfig::CROUCH_HALF_H : KinematicConfig::STAND_HALF_H;

    float maxSpeed = MovementConfig::MAX_RUN_SPEED;
    if (isCrouched) {
        maxSpeed = MovementConfig::MAX_CROUCH_SPEED;
    } else if (isWalking) {
        maxSpeed = MovementConfig::MAX_WALK_SPEED;
    }

    // 4. Directional Movement Vectors
    constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
    const float yawRad = yawDeg * DEG2RAD;
    const Vec3 forward{std::cos(yawRad), std::sin(yawRad), 0.0f};
    const Vec3 right{std::sin(yawRad), -std::cos(yawRad), 0.0f};

    const float fwdInput   = static_cast<float>(cmd.moveForward) / 127.0f;
    const float rightInput = static_cast<float>(cmd.moveRight) / 127.0f;

    Vec3 wishDir = forward * fwdInput + right * rightInput;
    wishDir.z = 0.0f;
    float wishSpeed = wishDir.Length2D();
    if (wishSpeed > 0.0001f) {
        wishDir = wishDir.Normalized();
        wishSpeed = std::min(wishSpeed * maxSpeed, maxSpeed);
    } else {
        wishSpeed = 0.0f;
    }

    // 5. Ground Friction & Acceleration
    if (next.onGround) {
        // Scale stop speed proportionally to current maxSpeed (40% ratio) so crouch acceleration easily
        // overcomes friction threshold, maintaining a constant steady-state speed instead of decelerating to zero.
        const float effectiveStopSpeed = std::min(MovementConfig::STOP_SPEED, maxSpeed * 0.40f);
        ApplyFriction(next.velocity, MovementConfig::FRICTION, effectiveStopSpeed, dt);
        Accelerate(next.velocity, wishDir, wishSpeed, MovementConfig::GROUND_ACCEL, dt);

        // Ground Speed Cap: Strictly clamp ground velocity to current stance's maxSpeed
        const float groundSpeed = next.velocity.Length2D();
        if (groundSpeed > maxSpeed) {
            const float scale = maxSpeed / groundSpeed;
            next.velocity.x *= scale;
            next.velocity.y *= scale;
        }
    } else {
        // Authentic Source / Counter-Strike Air Movement (Air Strafing & Surfing):
        // In the air, projection is capped to airWishCap (CS: 30 ups -> ~0.75 m/s) to prevent unbounded forward gain,
        // while wishSpeed * airAccel provides full directional steering velocity per tick.
        const float airAccel = core::sv_airaccelerate.GetFloat();
        const float airWishCap = core::sv_air_max_wishspeed.GetFloat();
        AirAccelerate(next.velocity, wishDir, wishSpeed, airWishCap, airAccel, dt);
        next.velocity.z -= MovementConfig::GRAVITY * dt;
    }

    // 5. Kinematic Swept Move-and-Slide with Step-Up Resolution
    MoveResult moveRes{};
    if (next.onGround) {
        moveRes = ResolveStepMove(next.position, next.velocity, KinematicConfig::STAND_RADIUS, halfHeight, world, dt);
    } else {
        moveRes = ResolveSlideMove(next.position, next.velocity, KinematicConfig::STAND_RADIUS, halfHeight, world, dt);
    }

    next.position = moveRes.position;
    next.velocity = moveRes.velocity;
    next.onGround = moveRes.onGround;

    // 6. Downward Ground Probe (0.05m / 5cm) to confirm ground adhesion
    // probeHit.hitPoint is the swept capsule center at impact; lift by SKIN_OFFSET to prevent ground penetration
    if (next.velocity.z <= 0.0f) {
        const Vec3 probeDelta{0.0f, 0.0f, -0.05f};
        const SweepHit probeHit = world.SweepCapsule(next.position, probeDelta, KinematicConfig::STAND_RADIUS, halfHeight);

        if (probeHit.hasHit && probeHit.hitNormal.z > KinematicConfig::GROUND_NORMAL_Z) {
            next.onGround   = true;
            next.position.z = probeHit.hitPoint.z + KinematicConfig::SKIN_OFFSET;
            next.velocity.z = 0.0f;
        } else if (!moveRes.onGround) {
            next.onGround = false;
        }
    }

    // Global Tactical Hard Velocity Cap:
    // When on ground, clamp to current stance maxSpeed.
    // When in air, preserve full running momentum (MAX_RUN_SPEED) even when crouching mid-air (crouch-jump),
    // but prevent any glitch/slope-slide from exceeding MAX_RUN_SPEED.
    const float horizSpeed = next.velocity.Length2D();
    const float hardCap = next.onGround ? maxSpeed : MovementConfig::MAX_RUN_SPEED;
    if (horizSpeed > hardCap) {
        const float scale = hardCap / horizSpeed;
        next.velocity.x *= scale;
        next.velocity.y *= scale;
    }

    // 7. Update Status Flags
    if (next.onGround) {
        next.flags |= PlayerFlags::ON_GROUND;
    } else {
        next.flags &= ~PlayerFlags::ON_GROUND;
    }

    if (isCrouched) {
        next.flags |= PlayerFlags::DUCKING;
    } else {
        next.flags &= ~PlayerFlags::DUCKING;
    }

    // 8. Velocity-Based Accuracy Deadzone Snap (<= 33% max speed)
    const float speed2D = next.velocity.Length2D();
    const float deadzoneThreshold = maxSpeed * MovementConfig::DEADZONE_RATIO;

    if (speed2D <= deadzoneThreshold) {
        next.inaccuracy = MovementConfig::BASE_INACCURACY;
    } else {
        const float excess = (speed2D - deadzoneThreshold) / (MovementConfig::MAX_RUN_SPEED - deadzoneThreshold);
        next.inaccuracy = MovementConfig::BASE_INACCURACY + excess * 0.05f;
    }

    // 9. Recoil recovery decay is handled by simulation::ApplyRecoilRecovery() in WeaponSystem.

    return next;
}

HitboxSet BuildHitboxes(const PlayerStateHot& state) noexcept {
    HitboxSet set{};

    constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
    const float yawRad   = state.viewAngles.y * DEG2RAD;
    const float pitchRad = state.viewAngles.x * DEG2RAD;

    // Body Orientation Basis Axes matching character model orientation:
    // When viewAngles.y = 90 (Facing +Y / North): forward = (0, 1, 0), right = (1, 0, 0)
    const Vec3 forward{std::cos(yawRad), std::sin(yawRad), 0.0f};
    const Vec3 right{std::sin(yawRad), -std::cos(yawRad), 0.0f};
    const Vec3 up{0.0f, 0.0f, 1.0f};

    // Stance scale (crouch compression)
    const bool isCrouched = (state.flags & PlayerFlags::DUCKING) != 0;
    const float heightScale = isCrouched ? 0.75f : 1.0f;

    // 1. Head Hitbox (Oriented with both pitch and yaw)
    {
        OBB& head = set.bones[static_cast<size_t>(HitboxBone::Head)];
        const float headZOffset = isCrouched ? 0.44f : 0.65f;
        head.center = state.position + up * headZOffset;
        head.extents = Vec3{0.11f, 0.11f, 0.12f};

        const Vec3 headForward{
            std::cos(yawRad) * std::cos(pitchRad),
            std::sin(yawRad) * std::cos(pitchRad),
            std::sin(pitchRad)
        };
        head.axes[0] = headForward.Normalized();
        head.axes[1] = right;
        head.axes[2] = head.axes[1].Cross(head.axes[0]).Normalized();
    }

    // 2. Body / Torso Hitbox
    {
        OBB& body = set.bones[static_cast<size_t>(HitboxBone::Body)];
        const float bodyZOffset = isCrouched ? 0.12f : 0.18f;
        body.center = state.position + up * bodyZOffset;
        body.extents = Vec3{0.14f, 0.20f, 0.28f * heightScale};
        body.axes[0] = forward;
        body.axes[1] = right;
        body.axes[2] = up;
    }

    // 3. Hands Hitbox
    {
        OBB& hands = set.bones[static_cast<size_t>(HitboxBone::Hands)];
        const float handZOffset = isCrouched ? 0.05f : 0.10f;
        hands.center = state.position + up * handZOffset + forward * 0.25f;
        hands.extents = Vec3{0.12f, 0.16f, 0.12f * heightScale};
        hands.axes[0] = forward;
        hands.axes[1] = right;
        hands.axes[2] = up;
    }

    // 4. Arms Hitbox
    {
        OBB& arms = set.bones[static_cast<size_t>(HitboxBone::Arms)];
        const float armZOffset = isCrouched ? 0.14f : 0.20f;
        arms.center = state.position + up * armZOffset;
        arms.extents = Vec3{0.12f, 0.32f, 0.22f * heightScale};
        arms.axes[0] = forward;
        arms.axes[1] = right;
        arms.axes[2] = up;
    }

    // 5. Legs Hitbox
    {
        OBB& legs = set.bones[static_cast<size_t>(HitboxBone::Legs)];
        const float legZOffset = isCrouched ? -0.32f : -0.44f;
        legs.center = state.position + up * legZOffset;
        legs.extents = Vec3{0.14f, 0.22f, 0.38f * heightScale};
        legs.axes[0] = forward;
        legs.axes[1] = right;
        legs.axes[2] = up;
    }

    return set;
}

} // namespace simulation
