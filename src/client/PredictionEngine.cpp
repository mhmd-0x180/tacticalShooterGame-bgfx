#include "PredictionEngine.hpp"
#include "core/StateVerification.hpp"
#include "core/ConsoleVariables.hpp"
#include <iostream>

namespace client {

namespace {
    const simulation::CollisionWorld& GetWorldOrFallback(const simulation::CollisionWorld* world) noexcept {
        static const auto s_fallback = []() {
            auto w = std::make_unique<simulation::CollisionWorld>();
            w->Initialize();
            return w;
        }();
        return world ? *world : *s_fallback;
    }
} // namespace

void PredictionEngine::Initialize(const simulation::PlayerStateHot& initialState) noexcept {
    m_predictedState         = initialState;
    m_prevAuthoritativeState = initialState;
    m_lastAuthoritativeState = initialState;
    m_latestSequence         = 0;
    m_lastAckSequence        = 0;
    m_mispredictionCount     = 0;
    m_initialized            = true;

    // Reset all history slots
    for (size_t i = 0; i < HISTORY_CAPACITY; ++i) {
        m_history[i] = PredictionEntry{};
    }
}

const simulation::PlayerStateHot& PredictionEngine::PredictTick(
    const simulation::UserCommand& cmd,
    float dt
) noexcept {
    if (!m_initialized) {
        Initialize(simulation::PlayerStateHot{});
    }

    const simulation::CollisionWorld& world = GetWorldOrFallback(m_world);

    // 1. Advance predicted state using pure deterministic simulation
    m_predictedState = simulation::StepPlayer(m_predictedState, cmd, world, dt);

    // 2. Record command and predicted state into the circular history buffer
    PredictionEntry entry;
    entry.sequence       = cmd.sequenceNumber;
    entry.cmd            = cmd;
    entry.predictedState = m_predictedState;
    entry.valid          = true;

    m_history[cmd.sequenceNumber] = entry;
    m_latestSequence = cmd.sequenceNumber;

    return m_predictedState;
}

void PredictionEngine::UpdatePredictedState(
    uint32_t sequence,
    const simulation::PlayerStateHot& updatedState
) noexcept {
    m_predictedState = updatedState;
    PredictionEntry& entry = m_history[sequence];
    if (entry.valid && entry.sequence == sequence) {
        entry.predictedState = updatedState;
    }
}

void PredictionEngine::OnServerSnapshotReceived(
    const simulation::PlayerStateHot& authoritativeState,
    uint32_t ackSequence,
    uint64_t serverStateHash
) noexcept {
    m_prevAuthoritativeState = m_lastAuthoritativeState;
    m_lastAuthoritativeState = authoritativeState;

    if (!m_initialized) {
        Initialize(authoritativeState);
        return;
    }

    if (ackSequence == 0) {
        if (m_latestSequence == 0) {
            m_predictedState = authoritativeState;
        }
        return;
    }

    if (ackSequence > m_latestSequence) {
        return;
    }

    // Locate the historical entry corresponding to the acknowledged command
    PredictionEntry& ackEntry = m_history[ackSequence];
    if (!ackEntry.valid || ackEntry.sequence != ackSequence) {
        // Snapshot is outside the 256-tick window: snap immediately
        m_predictedState  = authoritativeState;
        m_lastAckSequence = ackSequence;
        return;
    }

    m_lastAckSequence = ackSequence;

    // -------------------------------------------------------------------------
    // Verification Hook: Compare predicted state hash against server authoritative hash (only when net_dumptick is enabled)
    // -------------------------------------------------------------------------
    if (serverStateHash != 0 && core::net_dumptick.GetBool()) {
        core::VerifyState(
            ackSequence,
            serverStateHash,
            ackEntry.predictedState,
            authoritativeState
        );
    }

    // Measure position error between local prediction and authoritative server truth
    const simulation::Vec3 posDelta = ackEntry.predictedState.position - authoritativeState.position;
    const float driftDistanceSq = posDelta.LengthSq();

    if (driftDistanceSq > DRIFT_TOLERANCE_SQ) {
        // ---------------------------------------------------------------------
        // Misprediction detected (> 0.01 units position drift).
        // Initiate zero-overhead rollback and deterministic re-simulation.
        // ---------------------------------------------------------------------
        ++m_mispredictionCount;

        // 1. Snap state directly to authoritative baseline
        simulation::PlayerStateHot replayState = authoritativeState;
        ackEntry.predictedState = replayState;

        const simulation::CollisionWorld& world = GetWorldOrFallback(m_world);

        // 2. Re-simulate all pending unacknowledged commands sequentially up to current tick
        for (uint32_t seq = ackSequence + 1; seq <= m_latestSequence; ++seq) {
            PredictionEntry& pending = m_history[seq];
            if (pending.valid && pending.sequence == seq) {
                const float prevRecoilPitch = pending.predictedState.recoilPitch;
                const float prevRecoilYaw   = pending.predictedState.recoilYaw;
                const uint32_t prevFlags    = pending.predictedState.flags;

                replayState = simulation::StepPlayer(
                    replayState,
                    pending.cmd,
                    world,
                    simulation::TICK_DELTA
                );
                replayState.recoilPitch = prevRecoilPitch;
                replayState.recoilYaw   = prevRecoilYaw;
                replayState.flags       = prevFlags;

                // Update historical predicted state for future rollbacks
                pending.predictedState = replayState;
            }
        }

        // 3. Update active predicted state to the re-simulated outcome
        m_predictedState = replayState;
    } else {
        // Within 0.01 unit deadband: smoothly adopt authoritative vitals and flags
        m_predictedState.health = authoritativeState.health;
        m_predictedState.armor  = authoritativeState.armor;
        m_predictedState.flags  = authoritativeState.flags;
    }
}

} // namespace client
