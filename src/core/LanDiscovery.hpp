#pragma once
// src/core/LanDiscovery.hpp
//
// Cross-platform zero-dependency UDP LAN Beacon & Discovery Scanner for TacticalShooterGame.
// Allows dedicated servers to announce their presence on LAN subnets (255.255.255.255)
// and clients to discover active local matches, retrieve map/player status, and ping.
//

#include <cstdint>
#include <string>
#include <vector>
#include <chrono>
#include <cstring>
#include <atomic>
#include <mutex>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
inline constexpr socket_t INVALID_SOCK = INVALID_SOCKET;
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
using socket_t = int;
inline constexpr socket_t INVALID_SOCK = -1;
#endif

namespace core {

inline constexpr uint16_t LAN_DISCOVERY_PORT = 27014;
inline constexpr uint32_t LAN_MAGIC_QUERY    = 0x54414351; // 'TACQ' - Tactical Query
inline constexpr uint32_t LAN_MAGIC_RESPONSE = 0x54414352; // 'TACR' - Tactical Response
inline constexpr uint32_t LAN_PROTOCOL_VER   = 1;

#pragma pack(push, 1)
struct LanQueryPacket {
    uint32_t magic{LAN_MAGIC_QUERY};
    uint32_t protocolVersion{LAN_PROTOCOL_VER};
    uint32_t clientTimestampMs{0};
};

struct LanResponsePacket {
    uint32_t magic{LAN_MAGIC_RESPONSE};
    uint32_t protocolVersion{LAN_PROTOCOL_VER};
    uint32_t clientTimestampMs{0};   // Echoed back for precise RTT ping measurement
    uint16_t gamePort{27015};        // SteamNetworkingSockets port
    uint8_t  activePlayers{0};
    uint8_t  maxPlayers{16};
    uint8_t  tickRate{128};
    char     serverName[64]{"Tactical Dedicated Server"};
    char     mapName[32]{"new_dust2"};
};
#pragma pack(pop)

/// Metadata for a discovered LAN server displayed in the Server Browser
struct DiscoveredServer {
    std::string ipAddress{"127.0.0.1"};
    uint16_t    gamePort{27015};
    std::string serverName{"Tactical Dedicated Server"};
    std::string mapName{"new_dust2"};
    uint8_t     activePlayers{0};
    uint8_t     maxPlayers{16};
    uint8_t     tickRate{128};
    int         pingMs{0};
    std::chrono::steady_clock::time_point lastSeen{};
};

// ─────────────────────────────────────────────────────────────────────────────
// Server-Side: LanBeacon
// Runs non-blocking on dedicated server, responding to discovery query broadcasts.
// ─────────────────────────────────────────────────────────────────────────────
class LanBeacon {
public:
    LanBeacon() noexcept = default;
    ~LanBeacon() noexcept { Shutdown(); }

    bool Initialize(uint16_t discoveryPort = LAN_DISCOVERY_PORT) noexcept;
    void Shutdown() noexcept;

    void SetServerInfo(const char* name, const char* map, uint8_t players, uint8_t maxPlayers, uint16_t gamePort) noexcept;
    void Update(uint8_t activePlayers) noexcept;

    /// Polls for incoming client broadcast queries and immediately responds
    void PollAndRespond() noexcept;

private:
    socket_t            m_socket{INVALID_SOCK};
    uint16_t            m_port{LAN_DISCOVERY_PORT};
    LanResponsePacket   m_responsePacket{};
    bool                m_initialized{false};
};

// ─────────────────────────────────────────────────────────────────────────────
// Client-Side: LanScanner
// Broadcasts discovery packets on LAN and collects replies to populate server list.
// ─────────────────────────────────────────────────────────────────────────────
class LanScanner {
public:
    LanScanner() noexcept = default;
    ~LanScanner() noexcept { Shutdown(); }

    bool Initialize() noexcept;
    void Shutdown() noexcept;

    /// Sends broadcast probe to 255.255.255.255:discoveryPort
    void Refresh(uint16_t discoveryPort = LAN_DISCOVERY_PORT) noexcept;

    /// Polls for incoming server replies (call every frame)
    void PollResponses() noexcept;

    /// Returns the currently discovered servers
    [[nodiscard]] std::vector<DiscoveredServer> GetDiscoveredServers() const noexcept;

    /// Clears cached server list
    void Clear() noexcept;

private:
    socket_t                        m_socket{INVALID_SOCK};
    bool                            m_initialized{false};
    mutable std::mutex              m_mutex{};
    std::vector<DiscoveredServer>   m_servers{};
    std::chrono::steady_clock::time_point m_lastRefreshTime{};
};

} // namespace core
