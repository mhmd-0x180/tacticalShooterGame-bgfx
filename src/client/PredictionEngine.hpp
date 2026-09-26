#pragma once

#include <cstdint>
#include <type_traits>

#include "core/RingBuffer.hpp"
#include "simulation/SimulationTypes.hpp"
#include "simulation/PlayerController.hpp"
#include "simulation/CollisionWorld.hpp"

namespace client {

// -----------------------------------------------------------------------------
// History Entry for Unacknowledged Commands and Predicted States
// -----------------------------------------------------------------------------
struct PredictionEntry {
    uint32_t                   sequence{0};
    simulation::UserCommand    cmd{};
    simulation::PlayerStateHot predictedState{};
    bool                       valid{false};
};

static_assert(std::is_standard_layout_v<PredictionEntry> && std::is_trivially_copyable_v<PredictionEntry>,
              "PredictionEntry must be standard layout POD!");

// -----------------------------------------------------------------------------
// Client Prediction & Rollback Reconciliation Engine
// -----------------------------------------------------------------------------
class PredictionEngine {
public:
    static constexpr size_t HISTORY_CAPACITY = 256; // 256 entries (~2.0 seconds at 128 Hz)
    static constexpr float  DRIFT_TOLERANCE_UNITS = 0.01f;
    static constexpr float  DRIFT_TOLERANCE_SQ    = DRIFT_TOLERANCE_UNITS * DRIFT_TOLERANCE_UNITS;

    PredictionEngine() noexcept = default;

    /// Sets the collision world pointer used for local prediction and rollback sweeps.
    void SetCollisionWorld(const simulation::CollisionWorld* world) noexcept {
        m_world = world;
    }

    /// Initializes starting player state (e.g. on spawn or initial connect).
    void Initialize(const simulation::PlayerStateHot& initialState) noexcept;

    /// Runs local client-side prediction for the new UserCommand and records it in the history buffer.
    [[nodiscard]] const simulation::PlayerStateHot& PredictTick(
        const simulation::UserCommand& cmd,
        float dt = simulation::TICK_DELTA
    ) noexcept;

    /// Updates the current predicted state and its historical record (e.g. after weapon prediction adds recoil).
    void UpdatePredictedState(
        uint32_t sequence,
        const simulation::PlayerStateHot& updatedState
    ) noexcept;

    /// Reconciles authoritative server updates:
    /// - Verifies stateHash against server's authoritative state hash and dumps mismatch diff if desynced.
    /// - Evaluates divergence between predicted position at ackSequence and authoritativeState.position.
    /// - If divergence > 0.01 units, snaps to authoritative and re-simulates all pending unacknowledged commands.
    void OnServerSnapshotReceived(
        const simulation::PlayerStateHot& authoritativeState,
        uint32_t ackSequence,
        uint64_t serverStateHash = 0
    ) noexcept;

    [[nodiscard]] const simulation::PlayerStateHot& GetPredictedState() const noexcept {
        return m_predictedState;
    }

    [[nodiscard]] const simulation::PlayerStateHot& GetAuthoritativeState() const noexcept {
        return m_lastAuthoritativeState;
    }

    [[nodiscard]] const simulation::PlayerStateHot& GetPreviousAuthoritativeState() const noexcept {
        return m_prevAuthoritativeState;
    }

    [[nodiscard]] simulation::Vec3 GetInterpolatedAuthoritativePos(float alpha) const noexcept {
        return m_prevAuthoritativeState.position +
            (m_lastAuthoritativeState.position - m_prevAuthoritativeState.position) * alpha;
    }

    [[nodiscard]] uint32_t GetLatestSequence() const noexcept { return m_latestSequence; }
    [[nodiscard]] uint32_t GetLastAckSequence() const noexcept { return m_lastAckSequence; }
    [[nodiscard]] uint32_t GetMispredictionCount() const noexcept { return m_mispredictionCount; }

private:
    core::RingBuffer<PredictionEntry, HISTORY_CAPACITY> m_history{};
    simulation::PlayerStateHot                          m_predictedState{};
    simulation::PlayerStateHot                          m_prevAuthoritativeState{};
    simulation::PlayerStateHot                          m_lastAuthoritativeState{};
    const simulation::CollisionWorld*                   m_world{nullptr};

    uint32_t m_latestSequence{0};
    uint32_t m_lastAckSequence{0};
    uint32_t m_mispredictionCount{0};
    bool     m_initialized{false};
};

} // namespace client
