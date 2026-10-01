#include "NetworkClient.hpp"
#include "core/ConsoleVariables.hpp"

#include <iostream>
#include <cstring>
#include <bit>
#include <cmath>

namespace client {

namespace {
    NetworkClient* s_networkClientInstance = nullptr;

    void ConnectionStatusChangedCallback(SteamNetConnectionStatusChangedCallback_t* pInfo) {
        if (!s_networkClientInstance) return;

        switch (pInfo->m_info.m_eState) {
            case k_ESteamNetworkingConnectionState_Connecting:
                std::cout << "[NetworkClient] Connection handshake initiated..." << std::endl;
                s_networkClientInstance->SetConnectionState(NetworkClient::ConnectionState::Connecting, "Initiating handshake...");
                break;
            case k_ESteamNetworkingConnectionState_Connected:
                std::cout << "[NetworkClient] Successfully connected to dedicated server!" << std::endl;
                s_networkClientInstance->SetConnectionState(NetworkClient::ConnectionState::Connected, "Connected");
                break;
            case k_ESteamNetworkingConnectionState_ProblemDetectedLocally:
            case k_ESteamNetworkingConnectionState_ClosedByPeer: {
                std::string reason = (pInfo->m_info.m_szEndDebug[0] != '\0') ? pInfo->m_info.m_szEndDebug : "Server offline or unreachable";
                std::cout << "[NetworkClient] Dedicated server connection failed (" << reason << "). Running in offline mode." << std::endl;
                s_networkClientInstance->SetConnectionState(NetworkClient::ConnectionState::Failed, "Connection failed: " + reason);
                s_networkClientInstance->Disconnect();
                break;
            }
            default:
                break;
        }
    }
} // anonymous namespace

NetworkClient::~NetworkClient() noexcept {
    Disconnect();
}

void NetworkClient::SetConnectionState(ConnectionState state, const std::string& msg) noexcept {
    m_connectionState = state;
    if (m_statusCb) {
        m_statusCb(state, msg);
    }
}

bool NetworkClient::Connect(const char* ipAddress, uint16_t port) noexcept {
    SteamDatagramErrMsg errMsg;
    if (!GameNetworkingSockets_Init(nullptr, errMsg)) {
        std::cerr << "[NetworkClient] GameNetworkingSockets_Init failed: " << errMsg << std::endl;
        SetConnectionState(ConnectionState::Failed, std::string("Init failed: ") + errMsg);
        return false;
    }

    m_netSockets = SteamNetworkingSockets();
    if (!m_netSockets) {
        std::cerr << "[NetworkClient] Failed to acquire SteamNetworkingSockets interface!" << std::endl;
        SetConnectionState(ConnectionState::Failed, "Sockets interface unavailable");
        return false;
    }

    s_networkClientInstance = this;
    SetConnectionState(ConnectionState::Connecting, "Connecting...");

    SteamNetworkingIPAddr serverAddr;
    serverAddr.Clear();
    serverAddr.ParseString(ipAddress);
    serverAddr.m_port = port;

    m_connectedIp = ipAddress ? std::string(ipAddress) : std::string("127.0.0.1");
    m_connectedPort = port;

    SteamNetworkingConfigValue_t opt;
    opt.SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged, reinterpret_cast<void*>(ConnectionStatusChangedCallback));

    m_connection = m_netSockets->ConnectByIPAddress(serverAddr, 1, &opt);

    if (m_connection == k_HSteamNetConnection_Invalid) {
        std::cerr << "[NetworkClient] Failed to initiate connection to " << ipAddress << ":" << port << std::endl;
        SetConnectionState(ConnectionState::Failed, "Invalid address or socket error");
        return false;
    }

    m_lastPingLogTime = std::chrono::steady_clock::now();
    std::cout << "[NetworkClient] Connecting to dedicated server at " << ipAddress << ":" << port << "..." << std::endl;
    return true;
}

void NetworkClient::Disconnect() noexcept {
    if (m_netSockets && m_connection != k_HSteamNetConnection_Invalid) {
        m_netSockets->CloseConnection(m_connection, 0, "Client disconnecting", false);
        m_connection = k_HSteamNetConnection_Invalid;
    }
    if (m_connectionState != ConnectionState::Failed) {
        m_connectionState = ConnectionState::Disconnected;
    }
}

void NetworkClient::SendTickInput(const simulation::UserCommand& currentCmd) noexcept {
    if (!m_netSockets || m_connection == k_HSteamNetConnection_Invalid || !IsConnected()) {
        return;
    }

    // Store in historical buffer
    m_cmdHistory[currentCmd.sequenceNumber] = currentCmd;
    m_lastSentSeq = currentCmd.sequenceNumber;

    // Pack up to 2 preceding unacknowledged commands plus current command (chronological ascending order: [N-2, N-1, N])
    simulation::UserCommand commandsToSend[3];
    uint8_t count = 0;

    if (currentCmd.sequenceNumber > 2) {
        commandsToSend[count++] = m_cmdHistory[currentCmd.sequenceNumber - 2];
    }
    if (currentCmd.sequenceNumber > 1) {
        commandsToSend[count++] = m_cmdHistory[currentCmd.sequenceNumber - 1];
    }
    commandsToSend[count++] = currentCmd;

    // Serialize into stack buffer (zero dynamic allocations)
    uint8_t payload[128];
    core::BitWriter writer(payload, sizeof(payload));

    writer.WriteBits(PacketType::CLIENT_INPUT, 8);
    writer.WriteBits(count, 8);

    for (uint8_t i = 0; i < count; ++i) {
        const auto& cmd = commandsToSend[i];
        writer.WriteBits(cmd.sequenceNumber, 32);
        writer.WriteBits(cmd.clientTick, 32);
        writer.WriteBits(std::bit_cast<uint32_t>(cmd.pitch), 32);
        writer.WriteBits(std::bit_cast<uint32_t>(cmd.yaw), 32);
        writer.WriteBits(cmd.buttons, 8);
        writer.WriteBits(static_cast<uint8_t>(cmd.moveForward), 8);
        writer.WriteBits(static_cast<uint8_t>(cmd.moveRight), 8);
        writer.WriteBits(cmd.selectedWeaponId, 8);
    }
    writer.WriteAlign();

    m_netSockets->SendMessageToConnection(
        m_connection,
        writer.GetData(),
        static_cast<uint32_t>(writer.GetBytesWritten()),
        k_nSteamNetworkingSend_UnreliableNoDelay,
        nullptr
    );
}

void NetworkClient::PollIncomingPackets() noexcept {
    if (!m_netSockets) {
        return;
    }

    m_netSockets->RunCallbacks();

    if (m_connection == k_HSteamNetConnection_Invalid || !IsConnected()) {
        return;
    }

    constexpr int MAX_MESSAGES = 32;
    ISteamNetworkingMessage* messages[MAX_MESSAGES];

    const int numMessages = m_netSockets->ReceiveMessagesOnConnection(m_connection, messages, MAX_MESSAGES);
    for (int i = 0; i < numMessages; ++i) {
        ISteamNetworkingMessage* msg = messages[i];
        if (msg && msg->m_cbSize > 1) {
            const uint8_t* data = static_cast<const uint8_t*>(msg->m_pData);
            if (data[0] == PacketType::SERVER_SNAPSHOT) {
                HandleSnapshotPacket(data, static_cast<size_t>(msg->m_cbSize));
            }
        }
        if (msg) {
            msg->Release();
        }
    }

    // Dynamically configure artificial simulated lag & loss if CVars change
    // FakePacketLag_Send delays outbound packets by fakePing / 2 ms, and Recv delays inbound packets by fakePing / 2 ms.
    // Together, this produces an exact round-trip ping (RTT) equal to fakePing ms.
    if (auto* utils = SteamNetworkingUtils()) {
        const float fakePing = core::net_fakeping.GetFloat();
        const float fakeLoss = core::net_fakeloss.GetFloat();
        const int32_t oneWayLagMs = static_cast<int32_t>(std::max(0.0f, fakePing * 0.5f));
        const float lossPct = std::clamp(fakeLoss, 0.0f, 100.0f);

        utils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_FakePacketLag_Send, oneWayLagMs);
        utils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_FakePacketLag_Recv, oneWayLagMs);
        utils->SetGlobalConfigValueFloat(k_ESteamNetworkingConfig_FakePacketLoss_Send, lossPct);
        utils->SetGlobalConfigValueFloat(k_ESteamNetworkingConfig_FakePacketLoss_Recv, lossPct);
    }

    // Query round-trip latency (ping)
    SteamNetConnectionRealTimeStatus_t status;
    if (m_netSockets->GetConnectionRealTimeStatus(m_connection, &status, 0, nullptr)) {
        m_pingMs = status.m_nPing;
    }

    // Periodic telemetry log (every 2.0s) confirming rollback corrections and measured ping
    const auto now = std::chrono::steady_clock::now();
    if (now - m_lastPingLogTime >= std::chrono::seconds(2)) {
        m_lastPingLogTime = now;
        const uint32_t mispredictions = m_predictionEngine.GetMispredictionCount();
        const int leadTicks = static_cast<int>(m_lastSentSeq - m_lastAckSeq);
        std::cout << "[Live GNS 128Hz] Ping: " << m_pingMs << " ms | Lead: " << leadTicks
                  << " ticks | Rollbacks: " << mispredictions
                  << (mispredictions == 0 ? " (zero drift)" : " (PREDICTION DRIFT)") << '\n';
    }
}

void NetworkClient::HandleSnapshotPacket(const uint8_t* data, size_t sizeBytes) noexcept {
    core::BitReader reader(data, sizeBytes);

    const uint8_t packetType = static_cast<uint8_t>(reader.ReadBits(8));
    if (packetType != PacketType::SERVER_SNAPSHOT) return;

    const uint32_t lastAckSeq = reader.ReadBits(32);
    m_lastAckSeq = lastAckSeq;
    const uint32_t serverTick = reader.ReadBits(32);
    m_lastServerTick = serverTick;

    // Decode authoritative PlayerStateHot fields
    simulation::PlayerStateHot authState{};

    const uint32_t posXBits = reader.ReadBits(32);
    const uint32_t posYBits = reader.ReadBits(32);
    const uint32_t posZBits = reader.ReadBits(32);
    authState.position = simulation::Vec3(
        std::bit_cast<float>(posXBits),
        std::bit_cast<float>(posYBits),
        std::bit_cast<float>(posZBits)
    );

    const uint32_t velXBits = reader.ReadBits(32);
    const uint32_t velYBits = reader.ReadBits(32);
    const uint32_t velZBits = reader.ReadBits(32);
    authState.velocity = simulation::Vec3(
        std::bit_cast<float>(velXBits),
        std::bit_cast<float>(velYBits),
        std::bit_cast<float>(velZBits)
    );

    const uint32_t pitchBits = reader.ReadBits(32);
    const uint32_t yawBits   = reader.ReadBits(32);
    authState.viewAngles = simulation::Vec2(
        std::bit_cast<float>(pitchBits),
        std::bit_cast<float>(yawBits)
    );

    const uint32_t inaccBits = reader.ReadBits(32);
    authState.inaccuracy     = std::bit_cast<float>(inaccBits);

    const uint32_t recPBits  = reader.ReadBits(32);
    authState.recoilPitch    = std::bit_cast<float>(recPBits);

    const uint32_t recYBits  = reader.ReadBits(32);
    authState.recoilYaw      = std::bit_cast<float>(recYBits);

    authState.flags    = reader.ReadBits(32);
    authState.health   = static_cast<int16_t>(reader.ReadBits(16));
    authState.armor    = static_cast<int16_t>(reader.ReadBits(16));
    authState.onGround = reader.ReadFlag();

    // Read authoritative 64-bit stateHash if sent by server
    uint64_t serverStateHash = 0;
    if (reader.GetRemainingBits() >= 64) {
        const uint32_t hashLow = reader.ReadBits(32);
        const uint32_t hashHigh = reader.ReadBits(32);
        serverStateHash = (static_cast<uint64_t>(hashHigh) << 32) | static_cast<uint64_t>(hashLow);
    }

    // Reconcile and trigger rollback / verification
    const uint32_t mispredictsBefore = m_predictionEngine.GetMispredictionCount();
    m_predictionEngine.OnServerSnapshotReceived(authState, lastAckSeq, serverStateHash);
    const uint32_t mispredictsAfter = m_predictionEngine.GetMispredictionCount();

    // Record timeline snapshot event
    TimelineEvent ev{};
    ev.sequence = lastAckSeq;
    ev.tick = serverTick;
    if (mispredictsAfter > mispredictsBefore) {
        ev.type = TimelineType::Misprediction;
        ev.rollbackDepth = static_cast<uint8_t>(std::min<uint32_t>(255u, m_lastSentSeq > lastAckSeq ? (m_lastSentSeq - lastAckSeq) : 1u));
    } else {
        ev.type = TimelineType::AckSnapshot;
    }
    m_timelineEvents.Push(ev);

    // Parse remote entities appended after state hash
    if (reader.GetRemainingBits() >= 8) {
        const uint8_t remoteCount = static_cast<uint8_t>(reader.ReadBits(8));

        for (uint8_t r = 0; r < remoteCount && !reader.HasOverflowed(); ++r) {
            const uint32_t entityId = reader.ReadBits(8);

            simulation::PlayerStateHot remoteState{};
            remoteState.position.x = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.position.y = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.position.z = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.velocity.x = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.velocity.y = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.velocity.z = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.viewAngles.x = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.viewAngles.y = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.recoilPitch  = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.recoilYaw    = std::bit_cast<float>(reader.ReadBits(32));
            remoteState.flags    = reader.ReadBits(32);
            remoteState.health   = static_cast<int16_t>(reader.ReadBits(16));
            remoteState.armor    = static_cast<int16_t>(reader.ReadBits(16));
            remoteState.onGround = reader.ReadFlag();

            m_remoteEntityManager.IngestSnapshot(entityId, serverTick, remoteState);
        }
    }

    // Update server time baseline for remote entity interpolation (T_render = T_server - 2 * TICK_DELTA)
    m_remoteEntityManager.SetServerTime(static_cast<float>(serverTick) * simulation::TICK_DELTA);
}

} // namespace client
