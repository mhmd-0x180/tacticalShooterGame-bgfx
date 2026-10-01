// src/core/LanDiscovery.cpp
//
// Cross-platform non-blocking UDP implementation of LAN Discovery Beacon and Scanner.
//

#include "LanDiscovery.hpp"
#include <iostream>

namespace core {

namespace {

inline uint32_t GetCurrentTimestampMs() noexcept {
    using namespace std::chrono;
    static const auto startTime = steady_clock::now();
    return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - startTime).count());
}

bool EnsureWinsockInitialized() noexcept {
#if defined(_WIN32)
    static bool s_wsaInit = false;
    if (!s_wsaInit) {
        WSADATA wsaData;
        if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
            return false;
        }
        s_wsaInit = true;
    }
#endif
    return true;
}

bool SetNonBlocking(socket_t sock) noexcept {
#if defined(_WIN32)
    u_long mode = 1;
    return ioctlsocket(sock, FIONBIO, &mode) == 0;
#else
    int flags = fcntl(sock, F_GETFL, 0);
    if (flags == -1) return false;
    return fcntl(sock, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

void CloseSocket(socket_t sock) noexcept {
    if (sock != INVALID_SOCK) {
#if defined(_WIN32)
        closesocket(sock);
#else
        close(sock);
#endif
    }
}

} // anonymous namespace

// ─────────────────────────────────────────────────────────────────────────────
// LanBeacon Implementation
// ─────────────────────────────────────────────────────────────────────────────

bool LanBeacon::Initialize(uint16_t discoveryPort) noexcept {
    if (m_initialized) return true;
    if (!EnsureWinsockInitialized()) return false;

    m_port = discoveryPort;

    m_socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (m_socket == INVALID_SOCK) {
        return false;
    }

    // Allow socket reuse
    int optReuse = 1;
    setsockopt(m_socket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&optReuse), sizeof(optReuse));

    // Enable Broadcast support
    int optBroadcast = 1;
    setsockopt(m_socket, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&optBroadcast), sizeof(optBroadcast));

    // Bind to INADDR_ANY on discovery port
    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_port = htons(discoveryPort);
    bindAddr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(m_socket, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
        CloseSocket(m_socket);
        m_socket = INVALID_SOCK;
        return false;
    }

    if (!SetNonBlocking(m_socket)) {
        CloseSocket(m_socket);
        m_socket = INVALID_SOCK;
        return false;
    }

    m_responsePacket.magic = LAN_MAGIC_RESPONSE;
    m_responsePacket.protocolVersion = LAN_PROTOCOL_VER;
    m_initialized = true;
    return true;
}

void LanBeacon::Shutdown() noexcept {
    if (m_initialized) {
        CloseSocket(m_socket);
        m_socket = INVALID_SOCK;
        m_initialized = false;
    }
}

void LanBeacon::SetServerInfo(const char* name, const char* map, uint8_t players, uint8_t maxPlayers, uint16_t gamePort) noexcept {
    if (name) {
        std::strncpy(m_responsePacket.serverName, name, sizeof(m_responsePacket.serverName) - 1);
        m_responsePacket.serverName[sizeof(m_responsePacket.serverName) - 1] = '\0';
    }
    if (map) {
        std::strncpy(m_responsePacket.mapName, map, sizeof(m_responsePacket.mapName) - 1);
        m_responsePacket.mapName[sizeof(m_responsePacket.mapName) - 1] = '\0';
    }
    m_responsePacket.activePlayers = players;
    m_responsePacket.maxPlayers = maxPlayers;
    m_responsePacket.gamePort = gamePort;
    m_responsePacket.tickRate = 128;
}

void LanBeacon::Update(uint8_t activePlayers) noexcept {
    m_responsePacket.activePlayers = activePlayers;
}

void LanBeacon::PollAndRespond() noexcept {
    if (!m_initialized || m_socket == INVALID_SOCK) return;

    LanQueryPacket query{};
    sockaddr_in clientAddr{};
    int clientAddrLen = sizeof(clientAddr);

    while (true) {
        int bytes = recvfrom(
            m_socket,
            reinterpret_cast<char*>(&query),
            sizeof(query),
            0,
            reinterpret_cast<sockaddr*>(&clientAddr),
#if defined(_WIN32)
            &clientAddrLen
#else
            reinterpret_cast<socklen_t*>(&clientAddrLen)
#endif
        );

        if (bytes <= 0) break;

        // Verify valid query packet
        if (static_cast<size_t>(bytes) >= sizeof(LanQueryPacket) &&
            query.magic == LAN_MAGIC_QUERY &&
            query.protocolVersion == LAN_PROTOCOL_VER) {

            // Echo client timestamp for ping measurement
            m_responsePacket.clientTimestampMs = query.clientTimestampMs;

            // Send response back directly to sender
            sendto(
                m_socket,
                reinterpret_cast<const char*>(&m_responsePacket),
                sizeof(m_responsePacket),
                0,
                reinterpret_cast<sockaddr*>(&clientAddr),
                sizeof(clientAddr)
            );
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// LanScanner Implementation
// ─────────────────────────────────────────────────────────────────────────────

bool LanScanner::Initialize() noexcept {
    if (m_initialized) return true;
    if (!EnsureWinsockInitialized()) return false;

    m_socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (m_socket == INVALID_SOCK) return false;

    // Enable Broadcast permission
    int optBroadcast = 1;
    setsockopt(m_socket, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&optBroadcast), sizeof(optBroadcast));

    // Bind to ephemeral port on INADDR_ANY
    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_port = htons(0);
    bindAddr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(m_socket, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
        CloseSocket(m_socket);
        m_socket = INVALID_SOCK;
        return false;
    }

    if (!SetNonBlocking(m_socket)) {
        CloseSocket(m_socket);
        m_socket = INVALID_SOCK;
        return false;
    }

    m_initialized = true;
    return true;
}

void LanScanner::Shutdown() noexcept {
    if (m_initialized) {
        CloseSocket(m_socket);
        m_socket = INVALID_SOCK;
        m_initialized = false;
    }
}

void LanScanner::Clear() noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_servers.clear();
}

void LanScanner::Refresh(uint16_t discoveryPort) noexcept {
    if (!m_initialized && !Initialize()) return;

    LanQueryPacket query{};
    query.magic = LAN_MAGIC_QUERY;
    query.protocolVersion = LAN_PROTOCOL_VER;
    query.clientTimestampMs = GetCurrentTimestampMs();

    sockaddr_in broadcastAddr{};
    broadcastAddr.sin_family = AF_INET;
    broadcastAddr.sin_port = htons(discoveryPort);
    broadcastAddr.sin_addr.s_addr = htonl(INADDR_BROADCAST); // 255.255.255.255

    sendto(
        m_socket,
        reinterpret_cast<const char*>(&query),
        sizeof(query),
        0,
        reinterpret_cast<sockaddr*>(&broadcastAddr),
        sizeof(broadcastAddr)
    );

    // Also send to localhost in case OS suppresses broadcast on loopback
    sockaddr_in loopbackAddr{};
    loopbackAddr.sin_family = AF_INET;
    loopbackAddr.sin_port = htons(discoveryPort);
#if defined(_WIN32)
    loopbackAddr.sin_addr.s_addr = inet_addr("127.0.0.1");
#else
    inet_pton(AF_INET, "127.0.0.1", &loopbackAddr.sin_addr);
#endif

    sendto(
        m_socket,
        reinterpret_cast<const char*>(&query),
        sizeof(query),
        0,
        reinterpret_cast<sockaddr*>(&loopbackAddr),
        sizeof(loopbackAddr)
    );

    m_lastRefreshTime = std::chrono::steady_clock::now();
}

void LanScanner::PollResponses() noexcept {
    if (!m_initialized || m_socket == INVALID_SOCK) return;

    LanResponsePacket resp{};
    sockaddr_in fromAddr{};
    int fromAddrLen = sizeof(fromAddr);

    const uint32_t nowMs = GetCurrentTimestampMs();

    while (true) {
        int bytes = recvfrom(
            m_socket,
            reinterpret_cast<char*>(&resp),
            sizeof(resp),
            0,
            reinterpret_cast<sockaddr*>(&fromAddr),
#if defined(_WIN32)
            &fromAddrLen
#else
            reinterpret_cast<socklen_t*>(&fromAddrLen)
#endif
        );

        if (bytes <= 0) break;

        if (static_cast<size_t>(bytes) >= sizeof(LanResponsePacket) &&
            resp.magic == LAN_MAGIC_RESPONSE &&
            resp.protocolVersion == LAN_PROTOCOL_VER) {

            char ipStr[INET_ADDRSTRLEN]{"127.0.0.1"};
            inet_ntop(AF_INET, &fromAddr.sin_addr, ipStr, sizeof(ipStr));

            int ping = static_cast<int>(nowMs - resp.clientTimestampMs);
            if (ping < 0) ping = 0;

            DiscoveredServer srv{};
            srv.ipAddress = ipStr;
            srv.gamePort = resp.gamePort;
            srv.serverName = resp.serverName;
            srv.mapName = resp.mapName;
            srv.activePlayers = resp.activePlayers;
            srv.maxPlayers = resp.maxPlayers;
            srv.tickRate = resp.tickRate;
            srv.pingMs = ping;
            srv.lastSeen = std::chrono::steady_clock::now();

            std::lock_guard<std::mutex> lock(m_mutex);
            bool found = false;
            for (auto& existing : m_servers) {
                // Deduplicate by IP:Port OR by ServerName:GamePort (to avoid dual local loopback + LAN broadcast duplicates)
                if ((existing.ipAddress == srv.ipAddress && existing.gamePort == srv.gamePort) ||
                    (existing.serverName == srv.serverName && existing.gamePort == srv.gamePort)) {
                    // Prefer LAN IP over 127.0.0.1 if both respond
                    if (existing.ipAddress == "127.0.0.1" && srv.ipAddress != "127.0.0.1") {
                        existing.ipAddress = srv.ipAddress;
                    }
                    existing.pingMs = srv.pingMs;
                    existing.activePlayers = srv.activePlayers;
                    existing.maxPlayers = srv.maxPlayers;
                    existing.mapName = srv.mapName;
                    existing.lastSeen = srv.lastSeen;
                    found = true;
                    break;
                }
            }
            if (!found) {
                m_servers.push_back(srv);
            }
        }
    }
}

std::vector<DiscoveredServer> LanScanner::GetDiscoveredServers() const noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_servers;
}

} // namespace core
