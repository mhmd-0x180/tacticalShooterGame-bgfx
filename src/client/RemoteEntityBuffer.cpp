#include "RemoteEntityBuffer.hpp"

namespace client {

// -----------------------------------------------------------------------------
// RemoteEntityBuffer Implementation
// -----------------------------------------------------------------------------

void RemoteEntityBuffer::Reset() noexcept {
    m_snapshots.Clear();
    m_latestTick = 0;
    m_latestTimestamp = 0.0f;
}

void RemoteEntityBuffer::PushSnapshot(const RemoteEntitySnapshot& snapshot) noexcept {
    if (snapshot.serverTick >= m_latestTick) {
        m_latestTick = snapshot.serverTick;
        m_latestTimestamp = snapshot.timestamp;
    }
    m_snapshots.Push(snapshot);
}

void RemoteEntityBuffer::PushSnapshot(uint32_t serverTick, const simulation::PlayerStateHot& state) noexcept {
    RemoteEntitySnapshot snap;
    snap.serverTick = serverTick;
    snap.timestamp  = static_cast<float>(serverTick) * simulation::TICK_DELTA;
    snap.position   = state.position;
    snap.velocity   = state.velocity;
    snap.viewAngles = state.viewAngles;
    snap.flags      = state.flags;
    snap.health     = state.health;
    snap.armor      = state.armor;
    snap.onGround   = state.onGround;
    snap.valid      = true;

    PushSnapshot(snap);
}

bool RemoteEntityBuffer::Evaluate(float renderTime, RemoteEntityInterpolatedState& outState) const noexcept {
    const size_t count = m_snapshots.Size();
    if (count == 0) {
        outState.valid = false;
        return false;
    }

    const RemoteEntitySnapshot& newest = m_snapshots.Latest();
    const RemoteEntitySnapshot& oldest = m_snapshots.Oldest();

    if (!newest.valid) {
        outState.valid = false;
        return false;
    }

    // Only 1 snapshot available: return exact state
    if (count == 1 || oldest.timestamp >= newest.timestamp) {
        outState.position     = newest.position;
        outState.velocity     = newest.velocity;
        outState.viewAngles   = newest.viewAngles;
        outState.flags        = newest.flags;
        outState.health       = newest.health;
        outState.armor        = newest.armor;
        outState.onGround     = newest.onGround;
        outState.extrapolated = false;
        outState.valid        = true;
        return true;
    }

    // Case 1: renderTime is in the future beyond latest snapshot -> CLAMPED VELOCITY EXTRAPOLATION
    if (renderTime > newest.timestamp) {
        const float extraTime = std::min(renderTime - newest.timestamp, MAX_EXTRAPOLATION_TIME);
        outState.position     = newest.position + newest.velocity * extraTime;
        outState.velocity     = newest.velocity;
        outState.viewAngles   = newest.viewAngles;
        outState.flags        = newest.flags;
        outState.health       = newest.health;
        outState.armor        = newest.armor;
        outState.onGround     = newest.onGround;
        outState.extrapolated = true;
        outState.valid        = true;
        return true;
    }

    // Case 2: renderTime is older than our oldest snapshot in buffer -> CLAMP TO OLDEST
    if (renderTime <= oldest.timestamp) {
        outState.position     = oldest.position;
        outState.velocity     = oldest.velocity;
        outState.viewAngles   = oldest.viewAngles;
        outState.flags        = oldest.flags;
        outState.health       = oldest.health;
        outState.armor        = oldest.armor;
        outState.onGround     = oldest.onGround;
        outState.extrapolated = false;
        outState.valid        = true;
        return true;
    }

    // Case 3: renderTime is comfortably bracketed -> TEMPORAL INTERPOLATION
    const RemoteEntitySnapshot* snapOlder = nullptr;
    const RemoteEntitySnapshot* snapNewer = nullptr;

    const size_t head = m_snapshots.HeadIndex();
    for (size_t i = 0; i < count; ++i) {
        const size_t idx = head - 1 - i;
        const RemoteEntitySnapshot& snap = m_snapshots[idx];
        if (!snap.valid) continue;

        if (snap.timestamp <= renderTime) {
            snapOlder = &snap;
            if (i > 0) {
                snapNewer = &m_snapshots[idx + 1];
            } else {
                snapNewer = &newest;
            }
            break;
        }
    }

    if (!snapOlder) {
        snapOlder = &oldest;
        snapNewer = &newest;
    }
    if (!snapNewer) {
        snapNewer = snapOlder;
    }

    const float duration = snapNewer->timestamp - snapOlder->timestamp;
    const float alpha = (duration > 0.00001f)
        ? std::clamp((renderTime - snapOlder->timestamp) / duration, 0.0f, 1.0f)
        : 0.0f;

    // Teleportation / large jump check: if position delta exceeds threshold, snap immediately without stretching
    if ((snapNewer->position - snapOlder->position).LengthSq() > TELEPORT_THRESHOLD_SQ) {
        outState.position = (alpha < 0.5f) ? snapOlder->position : snapNewer->position;
    } else {
        outState.position = snapOlder->position + (snapNewer->position - snapOlder->position) * alpha;
    }

    outState.velocity = snapOlder->velocity + (snapNewer->velocity - snapOlder->velocity) * alpha;

    // Shortest-path angular lerping for Euler view angles
    outState.viewAngles.x = std::lerp(snapOlder->viewAngles.x, snapNewer->viewAngles.x, alpha);
    outState.viewAngles.y = LerpAngle(snapOlder->viewAngles.y, snapNewer->viewAngles.y, alpha);

    outState.flags        = (alpha < 0.5f) ? snapOlder->flags : snapNewer->flags;
    outState.health       = (alpha < 0.5f) ? snapOlder->health : snapNewer->health;
    outState.armor        = (alpha < 0.5f) ? snapOlder->armor : snapNewer->armor;
    outState.onGround     = (alpha < 0.5f) ? snapOlder->onGround : snapNewer->onGround;
    outState.extrapolated = false;
    outState.valid        = true;

    return true;
}

// -----------------------------------------------------------------------------
// RemoteEntityManager Implementation
// -----------------------------------------------------------------------------

void RemoteEntityManager::IngestSnapshot(
    uint32_t entityId,
    uint32_t serverTick,
    const simulation::PlayerStateHot& state
) noexcept {
    EntitySlot* targetSlot = nullptr;

    // 1. Look for existing slot with matching entityId
    for (auto& slot : m_slots) {
        if (slot.active && slot.entityId == entityId) {
            targetSlot = &slot;
            break;
        }
    }

    // 2. Allocate free slot if not yet registered
    if (!targetSlot) {
        for (auto& slot : m_slots) {
            if (!slot.active) {
                slot.entityId = entityId;
                slot.active   = true;
                slot.buffer.Reset();
                targetSlot = &slot;
                break;
            }
        }
    }

    if (targetSlot) {
        targetSlot->buffer.PushSnapshot(serverTick, state);

        // Detect remote firing event on new server ticks
        if ((state.flags & simulation::PlayerFlags::FIRING) != 0) {
            if (serverTick > targetSlot->lastFiredTick) {
                targetSlot->lastFiredTick = serverTick;
                if (m_pendingShotCount < MAX_PENDING_SHOTS) {
                    const simulation::Vec2 fireAngles{
                        state.recoilPitch,
                        state.recoilYaw
                    };
                    m_pendingShots[m_pendingShotCount++] = RemoteShotEvent{
                        .entityId = entityId,
                        .serverTick = serverTick,
                        .position = state.position,
                        .viewAngles = state.viewAngles,
                        .fireAngles = fireAngles,
                        .recoilPitch = state.recoilPitch,
                        .recoilYaw = state.recoilYaw,
                        .flags = state.flags
                    };
                }
            }
        }
    }

    // 3. Align server time baseline
    const float snapshotTime = static_cast<float>(serverTick) * simulation::TICK_DELTA;
    if (!m_timeInitialized || snapshotTime > m_estimatedServerTime) {
        m_estimatedServerTime = snapshotTime;
        m_timeInitialized     = true;
    }
}

void RemoteEntityManager::AdvanceTime(float deltaTime) noexcept {
    if (m_timeInitialized) {
        m_estimatedServerTime += deltaTime;
    }
}

void RemoteEntityManager::SetServerTime(float serverTime) noexcept {
    m_estimatedServerTime = serverTime;
    m_timeInitialized     = true;
}

bool RemoteEntityManager::GetInterpolatedState(
    uint32_t entityId,
    RemoteEntityInterpolatedState& outState
) const noexcept {
    for (const auto& slot : m_slots) {
        if (slot.active && slot.entityId == entityId) {
            return slot.buffer.Evaluate(GetRenderTime(), outState);
        }
    }
    outState.valid = false;
    return false;
}

void RemoteEntityManager::RemoveEntity(uint32_t entityId) noexcept {
    for (auto& slot : m_slots) {
        if (slot.active && slot.entityId == entityId) {
            slot.active = false;
            slot.entityId = 0;
            slot.lastFiredTick = 0;
            slot.buffer.Reset();
            break;
        }
    }
}

void RemoteEntityManager::Reset() noexcept {
    for (auto& slot : m_slots) {
        slot.active = false;
        slot.entityId = 0;
        slot.lastFiredTick = 0;
        slot.buffer.Reset();
    }
    m_pendingShotCount    = 0;
    m_estimatedServerTime = 0.0f;
    m_timeInitialized     = false;
}

size_t RemoteEntityManager::GetActiveEntityCount() const noexcept {
    size_t count = 0;
    for (const auto& slot : m_slots) {
        if (slot.active) {
            ++count;
        }
    }
    return count;
}

} // namespace client
