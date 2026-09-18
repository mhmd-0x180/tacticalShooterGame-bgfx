#include <iostream>
#include <chrono>
#include <thread>
#include <atomic>
#include <csignal>
#include <array>
#include <vector>
#include <cstdint>
#include <cstring>
#include <bit>

#include <filesystem>
#include <algorithm>
#include <cmath>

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

#include "core/CrashHandler.hpp"
#include "core/GltfImporter.hpp"
#include "core/StateVerification.hpp"
#include "core/BitStream.hpp"
#include "core/RingBuffer.hpp"
#include "simulation/SimulationTypes.hpp"
#include "simulation/CollisionWorld.hpp"
#include "simulation/PlayerController.hpp"
#include "server/ServerConsoleInput.hpp"
#include "server/BotController.hpp"

namespace server {

// -----------------------------------------------------------------------------
// Network Protocol Packet Types
// -----------------------------------------------------------------------------
namespace PacketType {
    inline constexpr uint8_t CLIENT_INPUT     = 1;
    inline constexpr uint8_t SERVER_SNAPSHOT  = 2;
}

// -----------------------------------------------------------------------------
// Server Constants & Client Tracking (Zero Dynamic Allocations on Tick Path)
// -----------------------------------------------------------------------------
inline constexpr uint16_t SERVER_PORT   = 27015;
inline constexpr size_t   MAX_CLIENTS   = 16;
inline constexpr size_t   CMD_BUFFER_SZ = 256;

struct ClientSession {
    HSteamNetConnection                                      connection{k_HSteamNetConnection_Invalid};
    bool                                                     active{false};
    uint32_t                                                 lastReceivedSeq{0};
    uint32_t                                                 lastSimulatedSeq{0};
    simulation::PlayerStateHot                               state{};
    core::RingBuffer<simulation::UserCommand, CMD_BUFFER_SZ> commandQueue{};
};

static std::array<ClientSession, MAX_CLIENTS> g_clients{};
static ISteamNetworkingSockets*               g_netSockets{nullptr};
static HSteamListenSocket                     g_listenSocket{k_HSteamListenSocket_Invalid};
static HSteamNetPollGroup                     g_pollGroup{k_HSteamNetPollGroup_Invalid};
static std::atomic<bool>                      g_running{true};
static simulation::CollisionWorld             g_collisionWorld{};

// Bot System: Server-side entities that produce synthetic UserCommands
inline constexpr size_t MAX_BOTS = 4;
struct BotSlot {
    bool                        active{false};
    BotConfig                   config{};
    BotState                    botState{};
    simulation::PlayerStateHot  playerState{};
};
static std::array<BotSlot, MAX_BOTS> g_bots{};

void SignalHandler(int) {
    g_running.store(false, std::memory_order_relaxed);
}

// -----------------------------------------------------------------------------
// Server Physical Arena Setup (Identical to Client glTF Map Geometry)
// -----------------------------------------------------------------------------
void InitializeArenaGeometry() {
    std::vector<float>    physicsVerts;
    std::vector<uint32_t> physicsIndices;

    auto resolveMap = [](const std::string& filename) -> std::string {
        const std::string searchPaths[] = {
            "assets/maps/" + filename,
            "bin/assets/maps/" + filename,
            "../assets/maps/" + filename,
            "../../assets/maps/" + filename,
            "../../../assets/maps/" + filename,
            filename
        };
        for (const auto& sp : searchPaths) {
            if (std::filesystem::exists(sp)) {
                return sp;
            }
        }
        return "";
    };

    struct MapLoadState {
        std::string filename;
        std::string resolvedPath;
        core::ImportedMesh meshData;
        float rawMinX{1e9f}, rawMinY{1e9f}, rawMinZ{1e9f};
        float rawMaxX{-1e9f}, rawMaxY{-1e9f}, rawMaxZ{-1e9f};
        float rawSpanX{0.0f}, rawSpanY{0.0f}, rawSpanZ{0.0f};
        float scaleFactor{1.0f};
        float scaledSpanX{0.0f}, scaledSpanY{0.0f}, scaledSpanZ{0.0f};
        float worldOffsetX{0.0f}, worldOffsetY{0.0f};
        float groundZ{0.0f};
        bool  loaded{false};
    };

    MapLoadState mapTest{"testMap.glb", "", {}, 1e9f, 1e9f, 1e9f, -1e9f, -1e9f, -1e9f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false};
    MapLoadState mapIndustrial{"industrialZone.glb", "", {}, 1e9f, 1e9f, 1e9f, -1e9f, -1e9f, -1e9f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false};

    auto importMapAsset = [&](MapLoadState& state) {
        state.resolvedPath = resolveMap(state.filename);
        if (state.resolvedPath.empty()) {
            std::cout << "[Server] Map file '" << state.filename << "' not found in search paths." << std::endl;
            return;
        }

        state.meshData = core::ImportGltfMeshAll(state.resolvedPath);
        if (!state.meshData.success || state.meshData.vertices.empty()) {
            std::cerr << "[Server] Failed to import map '" << state.resolvedPath << "': " << state.meshData.errorMessage << std::endl;
            return;
        }

        for (const auto& v : state.meshData.vertices) {
            state.rawMinX = std::min(state.rawMinX, v.pos[0]);
            state.rawMinY = std::min(state.rawMinY, v.pos[1]);
            state.rawMinZ = std::min(state.rawMinZ, v.pos[2]);
            state.rawMaxX = std::max(state.rawMaxX, v.pos[0]);
            state.rawMaxY = std::max(state.rawMaxY, v.pos[1]);
            state.rawMaxZ = std::max(state.rawMaxZ, v.pos[2]);
        }

        state.rawSpanX = state.rawMaxX - state.rawMinX;
        state.rawSpanY = state.rawMaxY - state.rawMinY;
        state.rawSpanZ = state.rawMaxZ - state.rawMinZ;

        state.scaleFactor = 1.0f;
        state.groundZ = (state.rawMinZ < -0.1f) ? 0.0f : state.rawMinZ;

        state.scaledSpanX = state.rawSpanX * state.scaleFactor;
        state.scaledSpanY = state.rawSpanY * state.scaleFactor;
        state.scaledSpanZ = state.rawSpanZ * state.scaleFactor;
        state.loaded = true;

        std::cout << "[Server] Imported map '" << state.filename << "' ("
                  << state.scaledSpanX << "m x " << state.scaledSpanY << "m x " << state.scaledSpanZ << "m)" << std::endl;
    };

    importMapAsset(mapTest);
    importMapAsset(mapIndustrial);

    constexpr float MAP_SEPARATION_GAP = 20.0f; // 20 meters
    if (mapTest.loaded && mapIndustrial.loaded) {
        mapTest.worldOffsetX       = -(mapTest.scaledSpanX * 0.5f + MAP_SEPARATION_GAP * 0.5f);
        mapTest.worldOffsetY       = 0.0f;
        mapIndustrial.worldOffsetX = +(mapIndustrial.scaledSpanX * 0.5f + MAP_SEPARATION_GAP * 0.5f);
        mapIndustrial.worldOffsetY = 0.0f;
    } else if (mapTest.loaded) {
        mapTest.worldOffsetX = 0.0f;
        mapTest.worldOffsetY = 0.0f;
    } else if (mapIndustrial.loaded) {
        mapIndustrial.worldOffsetX = 0.0f;
        mapIndustrial.worldOffsetY = 0.0f;
    }

    auto appendMapGeometry = [&](const MapLoadState& state) {
        if (!state.loaded) return;

        const float centerRawX = (state.rawMinX + state.rawMaxX) * 0.5f;
        const float centerRawY = (state.rawMinY + state.rawMaxY) * 0.5f;

        const uint32_t physBase = static_cast<uint32_t>(physicsVerts.size() / 3);

        physicsVerts.reserve(physicsVerts.size() + state.meshData.vertices.size() * 3);

        for (const auto& v : state.meshData.vertices) {
            const float px = (v.pos[0] - centerRawX) * state.scaleFactor + state.worldOffsetX;
            const float py = (v.pos[1] - centerRawY) * state.scaleFactor + state.worldOffsetY;
            const float pz = std::max(0.0f, (v.pos[2] - state.groundZ) * state.scaleFactor);

            physicsVerts.push_back(px);
            physicsVerts.push_back(py);
            physicsVerts.push_back(pz);
        }

        physicsIndices.reserve(physicsIndices.size() + state.meshData.indices.size());

        for (uint32_t idx : state.meshData.indices) {
            physicsIndices.push_back(physBase + idx);
        }
    };

    appendMapGeometry(mapTest);
    appendMapGeometry(mapIndustrial);

    // Physical ground plane: clean, non-overlapping 2x2 grid covering outerSize = 1000m (identical to ClientApp)
    auto addPhysicsQuad = [&](float x0, float y0, float x1, float y1, float z) {
        const uint32_t physBase = static_cast<uint32_t>(physicsVerts.size() / 3);
        const float qv[4][3] = {
            { x0, y0, z },
            { x1, y0, z },
            { x1, y1, z },
            { x0, y1, z }
        };
        for (const auto& p : qv) {
            physicsVerts.push_back(p[0]);
            physicsVerts.push_back(p[1]);
            physicsVerts.push_back(p[2]);
        }
        physicsIndices.push_back(physBase + 0);
        physicsIndices.push_back(physBase + 1);
        physicsIndices.push_back(physBase + 2);
        physicsIndices.push_back(physBase + 2);
        physicsIndices.push_back(physBase + 3);
        physicsIndices.push_back(physBase + 0);
    };

    constexpr float outerSize = 1000.0f;
    constexpr float groundZ   = 0.0f;
    addPhysicsQuad(-outerSize, -outerSize, 0.0f, 0.0f, groundZ);
    addPhysicsQuad(0.0f, -outerSize, outerSize, 0.0f, groundZ);
    addPhysicsQuad(-outerSize, 0.0f, 0.0f, outerSize, groundZ);
    addPhysicsQuad(0.0f, 0.0f, outerSize, outerSize, groundZ);

    g_collisionWorld.LoadStaticMesh(
        physicsVerts.data(),
        physicsVerts.size() / 3,
        physicsIndices.data(),
        physicsIndices.size()
    );

    std::cout << "[Server] Physical arena geometry loaded into Jolt Physics ("
              << (physicsVerts.size() / 3) << " vertices, "
              << (physicsIndices.size() / 3) << " triangles)." << std::endl;
}

// -----------------------------------------------------------------------------
// Connection Management Callbacks
// -----------------------------------------------------------------------------
void OnConnectionStatusChanged(SteamNetConnectionStatusChangedCallback_t* info) {
    if (!info || !g_netSockets) return;

    switch (info->m_info.m_eState) {
        case k_ESteamNetworkingConnectionState_Connecting: {
            std::cout << "[Server] Incoming connection from "
                      << info->m_info.m_szConnectionDescription << std::endl;

            int slot = -1;
            for (size_t i = 0; i < MAX_CLIENTS; ++i) {
                if (!g_clients[i].active) {
                    slot = static_cast<int>(i);
                    break;
                }
            }

            if (slot >= 0) {
                g_netSockets->AcceptConnection(info->m_hConn);
                g_netSockets->SetConnectionPollGroup(info->m_hConn, g_pollGroup);

                ClientSession& client = g_clients[static_cast<size_t>(slot)];
                client.connection = info->m_hConn;
                client.active = true;
                client.lastReceivedSeq = 0;
                client.lastSimulatedSeq = 0;
                client.commandQueue.Clear();

                // Initialize spawn state: offset by slot so multiple clients spawn near each other without intersecting
                client.state = simulation::PlayerStateHot{};
                const float spawnX = (slot == 0) ? -2.5f : (slot == 1) ? 2.5f : static_cast<float>((slot - 1) * 3);
                client.state.position = simulation::Vec3{spawnX, -5.0f, simulation::KinematicConfig::STAND_HALF_H};
                client.state.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
                client.state.viewAngles = simulation::Vec2{0.0f, 90.0f};
                client.state.health   = 100;
                client.state.armor    = 100;
                client.state.onGround = true;

                std::cout << "[Server] Client accepted into slot " << slot
                          << " at spawn (" << spawnX << ", -5.0, " << simulation::KinematicConfig::STAND_HALF_H << ")" << std::endl;
            } else {
                std::cerr << "[Server] Server is full! Rejecting." << std::endl;
                g_netSockets->CloseConnection(info->m_hConn, 1001, "Server full", false);
            }
            break;
        }

        case k_ESteamNetworkingConnectionState_ClosedByPeer:
        case k_ESteamNetworkingConnectionState_ProblemDetectedLocally: {
            std::cout << "[Server] Client disconnected: " << info->m_info.m_szEndDebug << std::endl;
            for (size_t i = 0; i < MAX_CLIENTS; ++i) {
                if (g_clients[i].active && g_clients[i].connection == info->m_hConn) {
                    g_clients[i].active = false;
                    g_clients[i].connection = k_HSteamNetConnection_Invalid;
                    g_clients[i].commandQueue.Clear();
                    std::cout << "[Server] Slot " << i << " released." << std::endl;
                    break;
                }
            }
            g_netSockets->CloseConnection(info->m_hConn, 0, nullptr, false);
            break;
        }

        default:
            break;
    }
}

// -----------------------------------------------------------------------------
// Network Message Polling & Redundant Input Deserialization
// -----------------------------------------------------------------------------
void PollIncomingPackets() {
    if (!g_netSockets || g_pollGroup == k_HSteamNetPollGroup_Invalid) return;

    g_netSockets->RunCallbacks();

    constexpr int MAX_MSGS = 64;
    ISteamNetworkingMessage* messages[MAX_MSGS];

    int numMessages = g_netSockets->ReceiveMessagesOnPollGroup(g_pollGroup, messages, MAX_MSGS);
    for (int i = 0; i < numMessages; ++i) {
        ISteamNetworkingMessage* msg = messages[i];
        if (!msg) continue;

        ClientSession* targetClient = nullptr;
        for (size_t c = 0; c < MAX_CLIENTS; ++c) {
            if (g_clients[c].active && g_clients[c].connection == msg->m_conn) {
                targetClient = &g_clients[c];
                break;
            }
        }

        if (targetClient && msg->m_cbSize > 2) {
            core::BitReader reader(static_cast<const uint8_t*>(msg->m_pData), static_cast<size_t>(msg->m_cbSize));
            const uint8_t packetType = static_cast<uint8_t>(reader.ReadBits(8));

            if (packetType == PacketType::CLIENT_INPUT) {
                const uint8_t cmdCount = static_cast<uint8_t>(reader.ReadBits(8));

                // Process up to 3 commands enclosed in the redundant packet
                for (uint8_t c = 0; c < cmdCount && !reader.HasOverflowed(); ++c) {
                    simulation::UserCommand cmd{};
                    cmd.sequenceNumber = reader.ReadBits(32);
                    cmd.clientTick     = reader.ReadBits(32);
                    cmd.pitch          = static_cast<int16_t>(reader.ReadBits(16));
                    cmd.yaw            = static_cast<int16_t>(reader.ReadBits(16));
                    cmd.buttons        = static_cast<uint8_t>(reader.ReadBits(8));
                    cmd.moveForward    = static_cast<int8_t>(reader.ReadBits(8));
                    cmd.moveRight      = static_cast<int8_t>(reader.ReadBits(8));

                    // Enqueue commands strictly in ascending sequence order
                    if (cmd.sequenceNumber > targetClient->lastReceivedSeq) {
                        targetClient->lastReceivedSeq = cmd.sequenceNumber;
                        targetClient->commandQueue.Push(cmd);
                    }
                }
            }
        }

        msg->Release();
    }
}

// -----------------------------------------------------------------------------
// Fixed 128-Tick Authoritative Simulation & Snapshot Broadcast
// -----------------------------------------------------------------------------

// Helper: Serialize a PlayerStateHot for a remote entity into the snapshot writer
static void WriteRemoteEntity(core::BitWriter& writer, uint32_t entityId, const simulation::PlayerStateHot& state) noexcept {
    writer.WriteBits(entityId, 8);
    writer.WriteBits(std::bit_cast<uint32_t>(state.position.x), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.position.y), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.position.z), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.velocity.x), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.velocity.y), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.velocity.z), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.viewAngles.x), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.viewAngles.y), 32);
    writer.WriteBits(state.flags, 32);
    writer.WriteBits(static_cast<uint16_t>(state.health), 16);
    writer.WriteBits(static_cast<uint16_t>(state.armor), 16);
    writer.WriteFlag(state.onGround);
}

void ExecuteTick(uint32_t currentTick) {
    // 0. Step all active bots through the same simulation path as real clients
    for (size_t b = 0; b < MAX_BOTS; ++b) {
        BotSlot& bot = g_bots[b];
        if (!bot.active) continue;

        simulation::UserCommand botCmd = GenerateBotCommand(
            bot.botState, bot.config, bot.playerState, currentTick
        );

        bot.playerState = simulation::StepPlayer(
            bot.playerState,
            botCmd,
            g_collisionWorld,
            simulation::TICK_DELTA
        );
    }

    // Expanded snapshot buffer to accommodate remote entities
    uint8_t snapshotPayload[512];

    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        ClientSession& client = g_clients[i];
        if (!client.active) continue;

        // 1. Drain and simulate all pending unacknowledged client commands
        while (!client.commandQueue.Empty()) {
            const simulation::UserCommand cmd = client.commandQueue.Oldest();
            client.commandQueue.Pop();

            // Run deterministic kinematic mover with Jolt swept capsule collision & step-ups
            client.state = simulation::StepPlayer(
                client.state,
                cmd,
                g_collisionWorld,
                simulation::TICK_DELTA
            );
            client.lastSimulatedSeq = cmd.sequenceNumber;
        }

        // 2. Build authoritative snapshot payload
        std::memset(snapshotPayload, 0, sizeof(snapshotPayload));
        core::BitWriter writer(snapshotPayload, sizeof(snapshotPayload));

        writer.WriteBits(PacketType::SERVER_SNAPSHOT, 8);
        writer.WriteBits(client.lastSimulatedSeq, 32);
        writer.WriteBits(currentTick, 32);

        // Bit-pack authoritative PlayerStateHot fields (local client's own state)
        writer.WriteBits(std::bit_cast<uint32_t>(client.state.position.x), 32);
        writer.WriteBits(std::bit_cast<uint32_t>(client.state.position.y), 32);
        writer.WriteBits(std::bit_cast<uint32_t>(client.state.position.z), 32);

        writer.WriteBits(std::bit_cast<uint32_t>(client.state.velocity.x), 32);
        writer.WriteBits(std::bit_cast<uint32_t>(client.state.velocity.y), 32);
        writer.WriteBits(std::bit_cast<uint32_t>(client.state.velocity.z), 32);

        writer.WriteBits(std::bit_cast<uint32_t>(client.state.viewAngles.x), 32);
        writer.WriteBits(std::bit_cast<uint32_t>(client.state.viewAngles.y), 32);

        writer.WriteBits(std::bit_cast<uint32_t>(client.state.inaccuracy), 32);
        writer.WriteBits(std::bit_cast<uint32_t>(client.state.recoilPitch), 32);
        writer.WriteBits(std::bit_cast<uint32_t>(client.state.recoilYaw), 32);

        writer.WriteBits(client.state.flags, 32);
        writer.WriteBits(static_cast<uint16_t>(client.state.health), 16);
        writer.WriteBits(static_cast<uint16_t>(client.state.armor), 16);
        writer.WriteFlag(client.state.onGround);

        // State verification 64-bit hash (FNV-1a)
        const uint64_t stateHash = core::HashPlayerState(client.state);
        writer.WriteBits(static_cast<uint32_t>(stateHash & 0xFFFFFFFFULL), 32);
        writer.WriteBits(static_cast<uint32_t>((stateHash >> 32) & 0xFFFFFFFFULL), 32);

        // 2b. Append remote entities visible to this client
        //     (other real clients + all active bots)
        uint8_t remoteCount = 0;

        // Count remote entities
        for (size_t j = 0; j < MAX_CLIENTS; ++j) {
            if (j != i && g_clients[j].active) ++remoteCount;
        }
        for (size_t b = 0; b < MAX_BOTS; ++b) {
            if (g_bots[b].active) ++remoteCount;
        }

        writer.WriteBits(remoteCount, 8);

        // Write other real clients
        for (size_t j = 0; j < MAX_CLIENTS; ++j) {
            if (j != i && g_clients[j].active) {
                // Entity IDs 0-15 = real clients
                WriteRemoteEntity(writer, static_cast<uint32_t>(j), g_clients[j].state);
            }
        }

        // Write active bots (entity IDs 100+)
        for (size_t b = 0; b < MAX_BOTS; ++b) {
            if (g_bots[b].active) {
                WriteRemoteEntity(writer, static_cast<uint32_t>(100 + b), g_bots[b].playerState);
            }
        }

        writer.WriteAlign();

        // 3. Transmit authoritative snapshot via UnreliableNoDelay
        g_netSockets->SendMessageToConnection(
            client.connection,
            writer.GetData(),
            static_cast<uint32_t>(writer.GetBytesWritten()),
            k_nSteamNetworkingSend_UnreliableNoDelay,
            nullptr
        );
    }
}

} // namespace server

// -----------------------------------------------------------------------------
// Dedicated Server Entry Point
// -----------------------------------------------------------------------------
int main(int argc, char* argv[]) {
    // 0. Initialize comprehensive Windows crash and minidump handler
    core::CrashHandler::Init();

    (void)argc;
    (void)argv;

    std::signal(SIGINT, server::SignalHandler);
    std::signal(SIGTERM, server::SignalHandler);

    std::cout << "==========================================================" << std::endl;
    std::cout << "  Tactical Shooter Dedicated Server (128 Hz Monotonic)    " << std::endl;
    std::cout << "==========================================================" << std::endl;

    // 1. Initialize GameNetworkingSockets
    SteamDatagramErrMsg errMsg;
    if (!GameNetworkingSockets_Init(nullptr, errMsg)) {
        std::cerr << "[Fatal] GameNetworkingSockets_Init failed: " << errMsg << std::endl;
        return 1;
    }

    server::g_netSockets = SteamNetworkingSockets();
    if (!server::g_netSockets) {
        std::cerr << "[Fatal] Unable to acquire SteamNetworkingSockets interface!" << std::endl;
        GameNetworkingSockets_Kill();
        return 1;
    }

    // 2. Initialize Authoritative Jolt Collision World
    if (!server::g_collisionWorld.Initialize()) {
        std::cerr << "[Fatal] Failed to initialize Jolt CollisionWorld!" << std::endl;
        GameNetworkingSockets_Kill();
        return 1;
    }
    server::InitializeArenaGeometry();

    // 3. Bind UDP listening socket on port 27015
    SteamNetworkingIPAddr listenAddr;
    listenAddr.Clear();
    listenAddr.m_port = server::SERVER_PORT;

    SteamNetworkingConfigValue_t opt;
    opt.SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged,
               reinterpret_cast<void*>(server::OnConnectionStatusChanged));

    server::g_listenSocket = server::g_netSockets->CreateListenSocketIP(listenAddr, 1, &opt);
    if (server::g_listenSocket == k_HSteamListenSocket_Invalid) {
        std::cerr << "[Fatal] Failed to bind listen socket on port " << server::SERVER_PORT << std::endl;
        GameNetworkingSockets_Kill();
        return 1;
    }

    server::g_pollGroup = server::g_netSockets->CreatePollGroup();
    if (server::g_pollGroup == k_HSteamNetPollGroup_Invalid) {
        std::cerr << "[Fatal] Failed to create poll group!" << std::endl;
        server::g_netSockets->CloseListenSocket(server::g_listenSocket);
        GameNetworkingSockets_Kill();
        return 1;
    }

    std::cout << "[Server] Listening on UDP 127.0.0.1:" << server::SERVER_PORT << "..." << std::endl;
    std::cout << "[Server] Authoritative simulation running at " << simulation::TICK_RATE << " Hz." << std::endl;

    server::StartConsoleInput();

    // 4. Fixed 128 Hz Monotonic Clock Loop
    using Clock = std::chrono::steady_clock;
    using Nanoseconds = std::chrono::nanoseconds;

    constexpr Nanoseconds TICK_DURATION = Nanoseconds(7812500); // 7.8125 ms
    constexpr Nanoseconds MAX_FRAME_TIME = std::chrono::milliseconds(100);

    auto prevTime = Clock::now();
    Nanoseconds accumulator{0};
    uint32_t serverTick = 0;

    while (server::g_running.load(std::memory_order_relaxed)) {
        const auto currentTime = Clock::now();
        Nanoseconds frameTime = std::chrono::duration_cast<Nanoseconds>(currentTime - prevTime);
        prevTime = currentTime;

        if (frameTime > MAX_FRAME_TIME) {
            frameTime = MAX_FRAME_TIME;
        }
        accumulator += frameTime;

        // Poll incoming network packets
        server::PollIncomingPackets();

        // Drain console input lines and dispatch commands
        server::PollConsoleInput();

        // Drain fixed 128 Hz ticks
        while (accumulator >= TICK_DURATION) {
            server::ExecuteTick(serverTick);
            ++serverTick;
            accumulator -= TICK_DURATION;
        }

        // Sub-millisecond sleep to yield CPU slice
        const auto postTickTime = Clock::now();
        const auto elapsedInTick = std::chrono::duration_cast<Nanoseconds>(postTickTime - currentTime);
        if (elapsedInTick < TICK_DURATION) {
            const auto sleepDuration = (TICK_DURATION - elapsedInTick) / 2;
            if (sleepDuration > std::chrono::microseconds(250)) {
                std::this_thread::sleep_for(sleepDuration);
            }
        }
    }

    server::StopConsoleInput();
    std::cout << "[Server] Initiating graceful shutdown..." << std::endl;

    for (size_t i = 0; i < server::MAX_CLIENTS; ++i) {
        if (server::g_clients[i].active) {
            server::g_netSockets->CloseConnection(server::g_clients[i].connection, 0, "Server shutting down", true);
            server::g_clients[i].active = false;
        }
    }

    if (server::g_pollGroup != k_HSteamNetPollGroup_Invalid) {
        server::g_netSockets->DestroyPollGroup(server::g_pollGroup);
    }
    if (server::g_listenSocket != k_HSteamListenSocket_Invalid) {
        server::g_netSockets->CloseListenSocket(server::g_listenSocket);
    }

    server::g_collisionWorld.Shutdown();
    GameNetworkingSockets_Kill();

    std::cout << "[Server] Dedicated server shutdown complete." << std::endl;
    return 0;
}
