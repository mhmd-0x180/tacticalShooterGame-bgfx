#pragma once

#include <array>
#include <cstdint>
#include <type_traits>
#include "simulation/SimulationTypes.hpp"

namespace server {

// -----------------------------------------------------------------------------
// 1. Bot Behavior Modes (Data-driven, minimal)
// -----------------------------------------------------------------------------
enum class BotBehavior : uint8_t {
    Stationary,   // Never moves, faces a fixed direction
    Patrol        // Walks between a fixed list of waypoints, looping
};

// -----------------------------------------------------------------------------
// 2. Bot Definition
// -----------------------------------------------------------------------------
struct BotWaypoint {
    simulation::Vec3 position{0.0f, 0.0f, 0.0f};
    float waitTicks{0.0f}; // Pause duration (in ticks) at this waypoint before moving to next
};

static_assert(std::is_standard_layout_v<BotWaypoint> && std::is_trivially_copyable_v<BotWaypoint>,
              "BotWaypoint must be standard layout POD!");

struct BotConfig {
    BotBehavior behavior{BotBehavior::Stationary};
    simulation::Vec3 stationaryFacingDirection{1.0f, 0.0f, 0.0f}; // Used if Stationary
    std::array<BotWaypoint, 8> waypoints{};
    uint32_t numWaypoints{0};                                      // Used if Patrol
    float moveSpeed{1.0f};                                         // Scales moveForward magnitude, 0.0f - 1.0f
};

static_assert(std::is_standard_layout_v<BotConfig> && std::is_trivially_copyable_v<BotConfig>,
              "BotConfig must be standard layout POD!");

// -----------------------------------------------------------------------------
// 3. Bot Runtime State
// -----------------------------------------------------------------------------
struct BotState {
    uint32_t currentWaypointIndex{0};
    uint32_t waitTicksRemaining{0};
    uint32_t sequenceNumber{0}; // Monotonic sequence, same role as real client's UserCommand::sequenceNumber
};

static_assert(std::is_standard_layout_v<BotState> && std::is_trivially_copyable_v<BotState>,
              "BotState must be standard layout POD!");

// -----------------------------------------------------------------------------
// 4. Pure Command Generation Function
// -----------------------------------------------------------------------------
// Mirrors what a real client's InputManager::GenerateUserCommand produces, but computed
// server-side from bot logic instead of real input.
//
// Pure function: no randomness, no wall-clock time, zero heap allocation, deterministic
// given identical state/config/tick inputs — same discipline as StepPlayerPhysics, since
// bot commands feed directly into that same function.
[[nodiscard]] simulation::UserCommand GenerateBotCommand(
    BotState& state,
    const BotConfig& config,
    const simulation::PlayerStateHot& botPlayer,
    uint32_t currentTick
) noexcept;

// -----------------------------------------------------------------------------
// 5. Server Integration Architecture (Documentation)
// -----------------------------------------------------------------------------
// In ServerMain.cpp's tick loop, for each active bot:
//   simulation::UserCommand botCmd = GenerateBotCommand(botState, botConfig, botPlayerState, currentTick);
//   botPlayerState = StepPlayer(botPlayerState, botCmd, g_collisionWorld, simulation::TICK_DELTA);
// Bots are NOT connected via GameNetworkingSockets — they exist purely
// as server-local PlayerStateHot entries with no corresponding network
// connection, and are included in snapshot broadcasts to real clients
// exactly like any other player, so real clients render/predict-against
// them identically to real players.

} // namespace server
