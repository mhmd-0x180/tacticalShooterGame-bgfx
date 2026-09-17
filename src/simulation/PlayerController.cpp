#include "PlayerController.hpp"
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

    // 2. Step-Up Logic (Stairs & Small Ledges up to 18.0f units)
    // Step 2a: Trace capsule straight UP by max step height
    const Vec3 stepUpDelta{0.0f, 0.0f, KinematicConfig::MAX_STEP_SIZE};
    const SweepHit upHit = world.SweepCapsule(startPos, stepUpDelta, radius, halfHeight);
    const Vec3 steppedUpPos = startPos + stepUpDelta * upHit.fraction;

    // Step 2b: Trace FORWARD from elevated position by remaining velocity delta
    const MoveResult forwardResult = ResolveSlideMove(steppedUpPos, startVel, radius, halfHeight, world, dt);

    // Step 2c: Trace straight DOWN to find step landing surface
    const Vec3 stepDownDelta{0.0f, 0.0f, -(KinematicConfig::MAX_STEP_SIZE + 2.0f)};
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

    // 1. Unpack & Clamp View Angles
    constexpr float ANGLE_SCALE = 180.0f / 32767.0f;
    float pitchDeg = static_cast<float>(cmd.pitch) * ANGLE_SCALE;
    float yawDeg   = static_cast<float>(cmd.yaw) * ANGLE_SCALE;
    pitchDeg = std::clamp(pitchDeg, -89.0f, 89.0f);
    next.viewAngles = Vec2{pitchDeg, yawDeg};

    // 2. Posture & Stance Transitions
    const bool wasCrouched = (current.flags & PlayerFlags::DUCKING) != 0;
    bool isCrouched = (cmd.buttons & ButtonFlags::DUCK) != 0;

    constexpr float HULL_DELTA = KinematicConfig::STAND_HALF_H - KinematicConfig::CROUCH_HALF_H; // 36.0f - 27.0f = 9.0f

    if (wasCrouched && !isCrouched) {
        // Player wants to uncrouch (stand up).
        if (next.onGround) {
            // Check for ceiling headroom before expanding capsule from crouch (height 54) to stand (height 72).
            // Head height increases by HULL_DELTA * 2.0f (18.0f units).
            const Vec3 headCheckDelta{0.0f, 0.0f, HULL_DELTA * 2.0f};
            const SweepHit headHit = world.SweepCapsule(next.position, headCheckDelta, KinematicConfig::STAND_RADIUS, KinematicConfig::CROUCH_HALF_H);

            if (headHit.hasHit) {
                // Ceiling blocks standing up: remain crouched
                isCrouched = true;
            } else {
                // Headroom is clear: raise capsule center so feet stay planted at the floor surface
                next.position.z += HULL_DELTA;
            }
        } else {
            // Mid-air uncrouch: legs extend back down, capsule center drops back by HULL_DELTA
            next.position.z -= HULL_DELTA;
        }
    } else if (!wasCrouched && isCrouched) {
        // Player transitions from standing to crouching.
        if (next.onGround) {
            // On ground: drop capsule center while grounded so feet remain planted on the ground
            next.position.z -= HULL_DELTA;
        } else {
            // Mid-air crouch (jump-crouch): pull legs UP towards chest!
            // Raising capsule center by HULL_DELTA maintains constant head/eye elevation while tucking feet up by 18 units.
            next.position.z += HULL_DELTA;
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

    // 3. Directional Movement Vectors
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

    // 4. Ground Friction & Acceleration
    if (next.onGround) {
        // Scale stop speed proportionally to current max speed (40% ratio) so crouch acceleration easily
        // overcomes friction threshold, maintaining a constant steady-state speed instead of decelerating to zero.
        const float effectiveStopSpeed = std::min(MovementConfig::STOP_SPEED, maxSpeed * 0.40f);
        ApplyFriction(next.velocity, MovementConfig::FRICTION, effectiveStopSpeed, dt);

        if ((cmd.buttons & ButtonFlags::JUMP) != 0) {
            next.velocity.z = MovementConfig::JUMP_IMPULSE;
            next.onGround = false;
        } else {
            Accelerate(next.velocity, wishDir, wishSpeed, MovementConfig::GROUND_ACCEL, dt);
        }
    } else {
        Accelerate(next.velocity, wishDir, wishSpeed, MovementConfig::AIR_ACCEL_CLAMP, dt);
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

    // 6. Downward Ground Probe (2.0 units) to confirm ground adhesion
    // probeHit.hitPoint is the swept capsule center at impact; lift by SKIN_OFFSET to prevent ground penetration
    if (next.velocity.z <= 0.0f) {
        const Vec3 probeDelta{0.0f, 0.0f, -2.0f};
        const SweepHit probeHit = world.SweepCapsule(next.position, probeDelta, KinematicConfig::STAND_RADIUS, halfHeight);

        if (probeHit.hasHit && probeHit.hitNormal.z > KinematicConfig::GROUND_NORMAL_Z) {
            next.onGround   = true;
            next.position.z = probeHit.hitPoint.z + KinematicConfig::SKIN_OFFSET;
            next.velocity.z = 0.0f;
        } else if (!moveRes.onGround) {
            next.onGround = false;
        }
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

    // 9. Recoil Recovery Decay
    if ((cmd.buttons & ButtonFlags::ATTACK) == 0) {
        const float decay = std::max(0.0f, 1.0f - MovementConfig::RECOIL_DECAY * dt);
        next.recoilPitch *= decay;
        next.recoilYaw   *= decay;
    }

    return next;
}

} // namespace simulation
