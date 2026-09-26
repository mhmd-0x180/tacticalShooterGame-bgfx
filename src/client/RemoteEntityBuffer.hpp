#pragma once

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include <array>
#include <type_traits>

#include "core/RingBuffer.hpp"
#include "simulation/SimulationTypes.hpp"

namespace client {

// -----------------------------------------------------------------------------
// Shortest-Path Angle Interpolation Primitives
// -----------------------------------------------------------------------------

/// Computes the minimal signed angular delta (in degrees) wrapped to [-180, +180].
[[nodiscard]] inline float ShortestAngleDelta(float fromDeg, float toDeg) noexcept {
    float diff = std::fmod(toDeg - fromDeg, 360.0f);
    if (diff < -180.0f) diff += 360.0f;
    if (diff > 180.0f)  diff -= 360.0f;
    return diff;
}

/// Interpolates between two Euler angles along the shortest circular arc.
[[nodiscard]] inline float LerpAngle(float fromDeg, float toDeg, float alpha) noexcept {
    return fromDeg + ShortestAngleDelta(fromDeg, toDeg) * alpha;
}

// -----------------------------------------------------------------------------
// Remote Entity Snapshot Structure
// -----------------------------------------------------------------------------
struct RemoteEntitySnapshot {
    uint32_t                   serverTick{0};
    float                      timestamp{0.0f}; // Timestamp in seconds (serverTick * TICK_DELTA)
    simulation::Vec3           position{0.0f, 0.0f, 0.0f};
    simulation::Vec3           velocity{0.0f, 0.0f, 0.0f};
    simulation::Vec2           viewAngles{0.0f, 0.0f}; // Pitch, Yaw in degrees
    uint32_t                   flags{0};
    int16_t                    health{100};
    int16_t                    armor{0};
    bool                       onGround{false};
    bool                       valid{false};
};

static_assert(std::is_standard_layout_v<RemoteEntitySnapshot> &&
              std::is_trivially_copyable_v<RemoteEntitySnapshot>,
              "RemoteEntitySnapshot must be standard layout POD!");

// -----------------------------------------------------------------------------
// Remote Entity Interpolated Render State
// -----------------------------------------------------------------------------
struct RemoteEntityInterpolatedState {
    simulation::Vec3 position{0.0f, 0.0f, 0.0f};
    simulation::Vec3 velocity{0.0f, 0.0f, 0.0f};
    simulation::Vec2 viewAngles{0.0f, 0.0f};
    uint32_t         flags{0};
    int16_t          health{100};
    int16_t          armor{0};
    bool             onGround{false};
    bool             extrapolated{false};
    bool             valid{false};
};

// -----------------------------------------------------------------------------
// RemoteEntityBuffer: Per-Entity Snapshot Ring Buffer with Interpolation & Clamped Extrapolation
// -----------------------------------------------------------------------------
class RemoteEntityBuffer {
public:
    static constexpr size_t BUFFER_CAPACITY = 64; // 64 entries = 500 ms at 128 Hz
    static constexpr float  INTERP_DELAY_TICKS = 2.0f; // T_render = T_server - 2 * TICK_DELTA
    static constexpr float  INTERP_DELAY_SECONDS = INTERP_DELAY_TICKS * simulation::TICK_DELTA; // 15.625 ms
    static constexpr float  MAX_EXTRAPOLATION_TIME = 0.100f; // 100 ms max velocity extrapolation clamp
    static constexpr float  TELEPORT_THRESHOLD_SQ = 256.0f * 256.0f; // 256 units (~6.4m) teleport threshold

    RemoteEntityBuffer() noexcept = default;

    /// Clears all snapshot history.
    void Reset() noexcept;

    /// Pushes a new raw snapshot into the circular buffer.
    void PushSnapshot(const RemoteEntitySnapshot& snapshot) noexcept;

    /// Pushes a server snapshot from PlayerStateHot.
    void PushSnapshot(uint32_t serverTick, const simulation::PlayerStateHot& state) noexcept;

    /// Evaluates the interpolated state at the specified render time:
    /// T_render = T_server - 2 * TICK_DELTA.
    [[nodiscard]] bool Evaluate(float renderTime, RemoteEntityInterpolatedState& outState) const noexcept;

    [[nodiscard]] uint32_t GetLatestTick() const noexcept { return m_latestTick; }
    [[nodiscard]] float    GetLatestTimestamp() const noexcept { return m_latestTimestamp; }
    [[nodiscard]] size_t   GetSnapshotCount() const noexcept { return m_snapshots.Size(); }
    [[nodiscard]] bool     HasData() const noexcept { return !m_snapshots.Empty(); }

private:
    core::RingBuffer<RemoteEntitySnapshot, BUFFER_CAPACITY> m_snapshots{};
    uint32_t                                                m_latestTick{0};
    float                                                   m_latestTimestamp{0.0f};
};

// -----------------------------------------------------------------------------
// Remote Entity Shot Event
// -----------------------------------------------------------------------------
struct RemoteShotEvent {
    uint32_t         entityId{0};
    uint32_t         serverTick{0};
    simulation::Vec3 position{0.0f, 0.0f, 0.0f};
    simulation::Vec2 viewAngles{0.0f, 0.0f};
    simulation::Vec2 fireAngles{0.0f, 0.0f};
    float            recoilPitch{0.0f};
    float            recoilYaw{0.0f};
    uint32_t         flags{0};
};

// -----------------------------------------------------------------------------
// RemoteEntityManager: Multi-Entity Coordinator & Time Synchronizer
// -----------------------------------------------------------------------------
class RemoteEntityManager {
public:
    static constexpr size_t MAX_REMOTE_ENTITIES = 16;
    static constexpr size_t MAX_PENDING_SHOTS   = 32;

    RemoteEntityManager() noexcept = default;

    /// Ingests a new authoritative tick snapshot for a specific remote entity.
    void IngestSnapshot(
        uint32_t entityId,
        uint32_t serverTick,
        const simulation::PlayerStateHot& state
    ) noexcept;

    /// Advances continuous client-side estimated server time across the 240 FPS render loop.
    void AdvanceTime(float deltaTime) noexcept;

    /// Directly sets the server time baseline (e.g. from incoming packet header).
    void SetServerTime(float serverTime) noexcept;

    /// Returns the target interpolation render time: T_render = T_server - 2 * TICK_DELTA.
    [[nodiscard]] float GetRenderTime() const noexcept {
        return m_estimatedServerTime - RemoteEntityBuffer::INTERP_DELAY_SECONDS;
    }

    [[nodiscard]] float GetServerTime() const noexcept {
        return m_estimatedServerTime;
    }

    /// Evaluates and retrieves the smoothly interpolated state for a given entity at current render time.
    [[nodiscard]] bool GetInterpolatedState(
        uint32_t entityId,
        RemoteEntityInterpolatedState& outState
    ) const noexcept;

    /// Removes an entity from active tracking (e.g. on disconnect or deadzone).
    void RemoveEntity(uint32_t entityId) noexcept;

    /// Resets all buffers and clocks.
    void Reset() noexcept;

    [[nodiscard]] size_t GetActiveEntityCount() const noexcept;

    /// Iterates all active remote entities with their current interpolated state.
    template <typename Func>
    void ForEachActiveEntity(Func&& func) const {
        const float renderTime = GetRenderTime();
        for (const auto& slot : m_slots) {
            if (slot.active) {
                RemoteEntityInterpolatedState state;
                if (slot.buffer.Evaluate(renderTime, state)) {
                    func(slot.entityId, state);
                }
            }
        }
    }

    /// Consumes all pending shot events and clears the queue
    template <typename Func>
    void ConsumePendingShots(Func&& func) {
        for (size_t i = 0; i < m_pendingShotCount; ++i) {
            func(m_pendingShots[i]);
        }
        m_pendingShotCount = 0;
    }

    /// Read-only access to entity slots
    template <typename Func>
    void ForEachSlot(Func&& func) {
        for (auto& slot : m_slots) {
            if (slot.active) {
                func(slot.entityId, slot.buffer);
            }
        }
    }

private:
    struct EntitySlot {
        uint32_t           entityId{0};
        bool               active{false};
        uint32_t           lastFiredTick{0};
        RemoteEntityBuffer buffer{};
    };

    std::array<EntitySlot, MAX_REMOTE_ENTITIES>       m_slots{};
    std::array<RemoteShotEvent, MAX_PENDING_SHOTS>   m_pendingShots{};
    size_t                                           m_pendingShotCount{0};
    float                                            m_estimatedServerTime{0.0f};
    bool                                             m_timeInitialized{false};
};

} // namespace client
