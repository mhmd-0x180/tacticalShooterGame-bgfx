#pragma once

#include <cstdint>
#include <array>
#include <chrono>
#include <string>
#include <functional>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#endif
#include <steam/steamnetworkingsockets.h>
#include <steam/isteamnetworkingsockets.h>
#include <steam/isteamnetworkingutils.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include "core/BitStream.hpp"
#include "core/RingBuffer.hpp"
#include "simulation/SimulationTypes.hpp"
#include "simulation/CollisionWorld.hpp"
#include "client/PredictionEngine.hpp"
#include "client/RemoteEntityBuffer.hpp"

namespace client {

// -----------------------------------------------------------------------------
// Packet Type Identifiers
// -----------------------------------------------------------------------------
namespace PacketType {
    inline constexpr uint8_t CLIENT_INPUT     = 1;
    inline constexpr uint8_t SERVER_SNAPSHOT  = 2;
}

// -----------------------------------------------------------------------------
// NetworkClient: 128 Hz GNS Client with Redundant Input Packing and Rollback
// -----------------------------------------------------------------------------
class NetworkClient {
public:
    static constexpr size_t CMD_HISTORY_CAPACITY = 256;

    NetworkClient() noexcept = default;
    ~NetworkClient() noexcept;

    // Non-copyable
    NetworkClient(const NetworkClient&) = delete;
    NetworkClient& operator=(const NetworkClient&) = delete;

    enum class ConnectionState {
        Disconnected,
        Connecting,
        Connected,
        Failed
    };

    using StatusChangeCallback = std::function<void(ConnectionState state, const std::string& message)>;

    /// Connects to authoritative dedicated server (e.g. 127.0.0.1:27015).
    bool Connect(const char* ipAddress = "127.0.0.1", uint16_t port = 27015) noexcept;

    /// Disconnects and shuts down connection socket.
    void Disconnect() noexcept;

    /// Registers a listener for network connection status updates.
    void SetStatusCallback(StatusChangeCallback cb) noexcept { m_statusCb = std::move(cb); }

    /// Ingests incoming snapshot packets and triggers prediction reconciliation.
    void PollIncomingPackets() noexcept;

    /// Serializes current UserCommand + 2 redundant historical commands and transmits via UnreliableNoDelay.
    void SendTickInput(const simulation::UserCommand& currentCmd) noexcept;

    /// Sets the collision world used for local client prediction & rollback re-simulation.
    void SetCollisionWorld(const simulation::CollisionWorld* world) noexcept {
        m_predictionEngine.SetCollisionWorld(world);
    }

    [[nodiscard]] bool IsConnected() const noexcept { return m_connectionState == ConnectionState::Connected; }
    [[nodiscard]] bool IsConnecting() const noexcept { return m_connectionState == ConnectionState::Connecting; }
    [[nodiscard]] ConnectionState GetConnectionState() const noexcept { return m_connectionState; }
    void SetConnectionState(ConnectionState state, const std::string& msg = "") noexcept;
    [[nodiscard]] const std::string& GetConnectedIp() const noexcept { return m_connectedIp; }
    [[nodiscard]] uint16_t GetConnectedPort() const noexcept { return m_connectedPort; }
    [[nodiscard]] HSteamNetConnection GetConnection() const noexcept { return m_connection; }
    [[nodiscard]] int GetPingMs() const noexcept { return m_pingMs; }
    [[nodiscard]] uint32_t GetMispredictionCount() const noexcept {
        return m_predictionEngine.GetMispredictionCount();
    }
    /// Inputs predicted ahead of the server: last sent sequence minus last server-acked sequence.
    [[nodiscard]] int32_t GetInputLead() const noexcept {
        return static_cast<int32_t>(static_cast<uint32_t>(m_lastSentSeq) - m_lastAckSeq);
    }
    [[nodiscard]] const simulation::PlayerStateHot& GetPredictedState() const noexcept {
        return m_predictionEngine.GetPredictedState();
    }
    [[nodiscard]] const simulation::PlayerStateHot& GetAuthoritativeState() const noexcept {
        return m_predictionEngine.GetAuthoritativeState();
    }
    [[nodiscard]] const simulation::PlayerStateHot& GetPreviousAuthoritativeState() const noexcept {
        return m_predictionEngine.GetPreviousAuthoritativeState();
    }
    [[nodiscard]] simulation::Vec3 GetInterpolatedAuthoritativePos(float alpha) const noexcept {
        return m_predictionEngine.GetInterpolatedAuthoritativePos(alpha);
    }

    void SetLocalPredictedState(const simulation::PlayerStateHot& state) noexcept {
        m_predictionEngine.Initialize(state);
    }

    /// Advances local prediction for the current tick.
    const simulation::PlayerStateHot& PredictLocalTick(const simulation::UserCommand& cmd) noexcept {
        return m_predictionEngine.PredictTick(cmd);
    }

    /// Updates historical predicted state in PredictionEngine.
    void UpdatePredictedState(uint32_t sequence, const simulation::PlayerStateHot& state) noexcept {
        m_predictionEngine.UpdatePredictedState(sequence, state);
    }

    [[nodiscard]] RemoteEntityManager& GetRemoteEntityManager() noexcept {
        return m_remoteEntityManager;
    }
    [[nodiscard]] uint32_t GetLastServerTick() const noexcept {
        return m_lastServerTick;
    }
    enum class TimelineType : uint8_t {
        SentCmd = 0,
        AckSnapshot,
        Misprediction
    };
    struct TimelineEvent {
        uint32_t sequence{0};
        uint32_t tick{0};
        TimelineType type{TimelineType::SentCmd};
        uint8_t  rollbackDepth{0};
    };

    [[nodiscard]] const core::RingBuffer<TimelineEvent, 64>& GetTimelineEvents() const noexcept {
        return m_timelineEvents;
    }

private:
    void HandleSnapshotPacket(const uint8_t* data, size_t sizeBytes) noexcept;

    HSteamNetConnection                          m_connection{k_HSteamNetConnection_Invalid};
    ISteamNetworkingSockets*                     m_netSockets{nullptr};
    ConnectionState                              m_connectionState{ConnectionState::Disconnected};
    StatusChangeCallback                         m_statusCb{};
    std::string                                  m_connectedIp{"127.0.0.1"};
    uint16_t                                     m_connectedPort{27015};
    int                                          m_pingMs{0};

    PredictionEngine                             m_predictionEngine{};
    RemoteEntityManager                          m_remoteEntityManager{};
    core::RingBuffer<simulation::UserCommand, CMD_HISTORY_CAPACITY> m_cmdHistory{};
    core::RingBuffer<TimelineEvent, 64>          m_timelineEvents{};

    uint32_t m_lastSentSeq{0};
    uint32_t m_lastAckSeq{0};
    uint32_t m_lastServerTick{0};
    uint32_t m_lastLoggedMispredictions{0};
    std::chrono::steady_clock::time_point m_lastPingLogTime{};
};

} // namespace client
