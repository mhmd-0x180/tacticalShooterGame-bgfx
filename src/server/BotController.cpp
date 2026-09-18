#include "BotController.hpp"
#include <cmath>
#include <algorithm>

namespace server {

namespace {

constexpr float RAD2DEG = 180.0f / 3.14159265358979323846f;
constexpr float DEG2INT16 = 32767.0f / 180.0f;
constexpr float ARRIVAL_THRESHOLD_SQ = 1.0f * 1.0f; // 1.0 meter arrival radius squared

// Direction vector to encoded (pitch, yaw) in UserCommand format
// pitchRad = asin(dir.z), yawRad = atan2(dir.y, dir.x)
void DirectionToPitchYawInt16(const simulation::Vec3& dir, int16_t& outPitch, int16_t& outYaw) noexcept {
    const float horizLen = std::sqrt(dir.x * dir.x + dir.y * dir.y);
    float pitchDeg = 0.0f;
    float yawDeg = 0.0f;

    if (dir.LengthSq() > 0.000001f) {
        pitchDeg = std::asin(std::clamp(dir.z / dir.Length(), -1.0f, 1.0f)) * RAD2DEG;
        pitchDeg = std::clamp(pitchDeg, -89.0f, 89.0f);
    }

    if (horizLen > 0.000001f) {
        yawDeg = std::atan2(dir.y, dir.x) * RAD2DEG;
    }

    outPitch = static_cast<int16_t>(std::round(pitchDeg * DEG2INT16));
    outYaw   = static_cast<int16_t>(std::round(yawDeg * DEG2INT16));
}

} // anonymous namespace

simulation::UserCommand GenerateBotCommand(
    BotState& state,
    const BotConfig& config,
    const simulation::PlayerStateHot& botPlayer,
    uint32_t currentTick
) noexcept {
    simulation::UserCommand cmd{};
    cmd.sequenceNumber = ++state.sequenceNumber;
    cmd.clientTick     = currentTick;
    cmd.buttons        = 0;
    cmd.moveForward    = 0;
    cmd.moveRight      = 0;
    cmd._padding       = 0;

    switch (config.behavior) {
        case BotBehavior::Stationary: {
            // Stationary mode: moveForward = 0, moveRight = 0, buttons = 0.
            // Pitch/yaw computed to face stationaryFacingDirection.
            DirectionToPitchYawInt16(config.stationaryFacingDirection, cmd.pitch, cmd.yaw);
            break;
        }

        case BotBehavior::Patrol: {
            if (config.numWaypoints == 0) {
                // Degenerate config fallback: stationary facing forward
                DirectionToPitchYawInt16(simulation::Vec3{1.0f, 0.0f, 0.0f}, cmd.pitch, cmd.yaw);
                break;
            }

            // Ensure waypoint index is within valid range
            state.currentWaypointIndex %= config.numWaypoints;

            if (state.waitTicksRemaining > 0) {
                // Bot is paused at current waypoint: decrement pause timer
                --state.waitTicksRemaining;

                // Face toward the NEXT waypoint so it looks poised to move rather than idle-staring
                const uint32_t nextWaypointIndex = (state.currentWaypointIndex + 1) % config.numWaypoints;
                const simulation::Vec3 lookDelta = config.waypoints[nextWaypointIndex].position - botPlayer.position;
                DirectionToPitchYawInt16(lookDelta, cmd.pitch, cmd.yaw);

                // Zero movement while paused
                cmd.moveForward = 0;
                cmd.moveRight   = 0;
            } else {
                const simulation::Vec3 targetPos = config.waypoints[state.currentWaypointIndex].position;
                const simulation::Vec3 toTarget = targetPos - botPlayer.position;
                const float distSq = toTarget.LengthSq();

                if (distSq <= ARRIVAL_THRESHOLD_SQ) {
                    // Arrived at target waypoint: trigger pause duration and advance index
                    const float configuredWait = config.waypoints[state.currentWaypointIndex].waitTicks;
                    state.waitTicksRemaining = configuredWait > 0.0f ? static_cast<uint32_t>(configuredWait) : 0u;
                    state.currentWaypointIndex = (state.currentWaypointIndex + 1) % config.numWaypoints;

                    // Face toward the newly selected waypoint
                    const simulation::Vec3 nextTargetPos = config.waypoints[state.currentWaypointIndex].position;
                    const simulation::Vec3 nextLookDelta = nextTargetPos - botPlayer.position;
                    DirectionToPitchYawInt16(nextLookDelta, cmd.pitch, cmd.yaw);

                    cmd.moveForward = 0;
                    cmd.moveRight   = 0;
                } else {
                    // Moving toward target waypoint
                    DirectionToPitchYawInt16(toTarget, cmd.pitch, cmd.yaw);

                    const float clampedSpeed = std::clamp(config.moveSpeed, 0.0f, 1.0f);
                    cmd.moveForward = static_cast<int8_t>(std::round(127.0f * clampedSpeed));
                    cmd.moveRight   = 0;
                }
            }
            break;
        }
    }

    return cmd;
}

} // namespace server
