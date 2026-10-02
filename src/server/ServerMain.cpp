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
#include "core/ConsoleVariables.hpp"
#include "core/BuildVersion.hpp"
#include "core/GltfLoader.hpp"
#include "core/StateVerification.hpp"
#include "core/BitStream.hpp"
#include "core/RingBuffer.hpp"
#include "simulation/SimulationTypes.hpp"
#include "simulation/CollisionWorld.hpp"
#include "simulation/PlayerController.hpp"
#include "simulation/WeaponSystem.hpp"
#include "server/LagCompensator.hpp"
#include "server/HitscanResolver.hpp"
#include "server/ServerConsoleInput.hpp"
#include "server/BotController.hpp"
#include "server/ServerMapLoader.hpp"
#include "core/LanDiscovery.hpp"
#include "core/vfs/VirtualFileSystem.hpp"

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
    simulation::UserCommand                                  lastExecutedCmd{};
    simulation::PlayerStateHot                               state{};
    uint32_t                                                 activeWeaponId{simulation::WeaponId::M4A1};
    simulation::WeaponState                                  weaponState{simulation::CreateInitialWeaponState(simulation::G_WEAPON_M4A1)};
    simulation::Vec3                                         lastFiredDirection{0.0f, 0.0f, 0.0f};
    core::RingBuffer<simulation::UserCommand, CMD_BUFFER_SZ> commandQueue{};
};

static std::array<ClientSession, MAX_CLIENTS> g_clients{};
static ISteamNetworkingSockets*               g_netSockets{nullptr};
static HSteamListenSocket                     g_listenSocket{k_HSteamListenSocket_Invalid};
static HSteamNetPollGroup                     g_pollGroup{k_HSteamNetPollGroup_Invalid};
static std::atomic<bool>                      g_running{true};
static simulation::CollisionWorld             g_collisionWorld{};
static LagCompensator                         g_lagComp{};
static core::LanBeacon                        g_lanBeacon{};

// Bot System: Server-side entities that produce synthetic UserCommands
inline constexpr size_t MAX_BOTS = 4;
struct BotSlot {
    bool                        active{false};
    BotConfig                   config{};
    BotState                    botState{};
    simulation::PlayerStateHot  playerState{};
    simulation::WeaponState     weaponState{simulation::CreateInitialWeaponState(simulation::G_WEAPON_RIFLE)};
    simulation::Vec3            lastFiredDirection{0.0f, 0.0f, 0.0f};
};

static std::array<BotSlot, MAX_BOTS> g_bots{};
static simulation::Vec3 g_mapSpawnPos{0.0f, 0.0f, 0.5f};
static bool g_hasMapSpawn = false;

void SignalHandler(int) {
    g_running.store(false, std::memory_order_relaxed);
}

// -----------------------------------------------------------------------------
// Server Physical Arena Setup (Identical to Client glTF Map Geometry)
// -----------------------------------------------------------------------------
void InitializeArenaGeometry() {
    bool mapLoaded = false;
    std::string mapPathToLoad = "maps/new_dust2.bin";
    std::string mapNameToLoad = "new_dust2.bin";

    std::string cvarMap(core::r_map_name.GetStringView());
    if (!cvarMap.empty()) {
        if (!cvarMap.ends_with(".bin")) {
            cvarMap += ".bin";
        }
        if (!cvarMap.starts_with("maps/")) {
            mapPathToLoad = "maps/" + cvarMap;
        } else {
            mapPathToLoad = cvarMap;
        }
        mapNameToLoad = cvarMap.substr(cvarMap.find_last_of("/\\") != std::string::npos ? cvarMap.find_last_of("/\\") + 1 : 0);
    }

    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        auto mapSpan = core::vfs::VirtualFileSystem::Get().ReadFile(mapPathToLoad);
        if (mapSpan.empty()) {
            mapSpan = core::vfs::VirtualFileSystem::Get().ReadFile(mapNameToLoad);
        }
        if (mapSpan.empty()) {
            const std::vector<std::string> fallbacks = {"maps/de_mirage_d.bin", "maps/new_dust2.bin", "maps/de_dust2.bin"};
            for (const auto& fb : fallbacks) {
                mapSpan = core::vfs::VirtualFileSystem::Get().ReadFile(fb);
                if (!mapSpan.empty()) {
                    mapPathToLoad = fb;
                    mapNameToLoad = fb.substr(fb.find_last_of("/\\") + 1);
                    break;
                }
            }
        }

        if (!mapSpan.empty()) {
            server::ServerMapData mapData{};
            if (server::ServerMapLoader::LoadMapFromMemory(mapSpan, g_collisionWorld, mapData)) {
                mapLoaded = true;
                if (!mapData.spawnPoints.empty()) {
                    g_mapSpawnPos = simulation::Vec3{
                        mapData.spawnPoints[0].position[0],
                        mapData.spawnPoints[0].position[1],
                        mapData.spawnPoints[0].position[2] + simulation::KinematicConfig::STAND_HALF_H + 0.5f
                    };
                    g_hasMapSpawn = true;
                } else {
                    const float spanZ = mapData.maxBounds[2] - mapData.minBounds[2];
                    g_mapSpawnPos = simulation::Vec3{
                        (mapData.minBounds[0] + mapData.maxBounds[0]) * 0.5f,
                        (mapData.minBounds[1] + mapData.maxBounds[1]) * 0.5f,
                        mapData.minBounds[2] + spanZ * 0.2f + simulation::KinematicConfig::STAND_HALF_H + 0.5f
                    };
                }

                simulation::RaycastHit spawnHit{};
                if (g_collisionWorld.Raycast(
                    simulation::Vec3{g_mapSpawnPos.x, g_mapSpawnPos.y, g_mapSpawnPos.z + 10.0f},
                    simulation::Vec3{0.0f, 0.0f, -1.0f},
                    50.0f,
                    spawnHit
                )) {
                    g_mapSpawnPos.z = spawnHit.hitPoint.z + simulation::KinematicConfig::STAND_HALF_H + 0.05f;
                }

                std::cout << "[Server] Loaded binary TACM map '" << mapNameToLoad << "' from VFS into Jolt Physics." << std::endl;
            }
        }
    }

    if (!mapLoaded) {
        std::cerr << "[Server] Fatal: Map '" << mapPathToLoad << "' not found in mounted .pak archives!" << std::endl;
    }

    // Load character hitbox mesh strictly from VFS
    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        auto hitSpan = core::vfs::VirtualFileSystem::Get().ReadFile("models/characters/character.thit");
        if (!hitSpan.empty()) {
            auto charMeshSet = std::make_shared<core::CharacterMeshSet>();
            if (core::LoadCharacterMeshesFromBinaryMemory(hitSpan, *charMeshSet)) {
                g_lagComp.SetCharacterMesh(charMeshSet);
                std::cout << "[Server] Loaded character hitbox mesh 'character.thit' from VFS ("
                          << charMeshSet->parts.size() << " parts)." << std::endl;
            }
        }
    }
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
                client.activeWeaponId = simulation::WeaponId::M4A1;
                client.weaponState = simulation::CreateInitialWeaponState(simulation::G_WEAPON_M4A1);
                client.commandQueue.Clear();

                // Initialize spawn state matching exact map spawn coordinates
                client.state = simulation::PlayerStateHot{};
                const float spawnOffset = (slot == 0) ? 0.0f : static_cast<float>(slot) * 1.5f;
                client.state.position = simulation::Vec3{
                    g_mapSpawnPos.x + spawnOffset,
                    g_mapSpawnPos.y,
                    g_mapSpawnPos.z
                };
                client.state.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
                client.state.viewAngles = simulation::Vec2{0.0f, 90.0f};
                client.state.health   = 100;
                client.state.armor    = 100;
                client.state.onGround = true;

                std::cout << "[Server] Client accepted into slot " << slot
                          << " at spawn (" << client.state.position.x << ", "
                          << client.state.position.y << ", " << client.state.position.z << ")" << std::endl;

                uint8_t count = 0;
                for (const auto& c : g_clients) { if (c.active) ++count; }
                g_lanBeacon.Update(count);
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
            uint8_t count = 0;
            for (const auto& c : g_clients) { if (c.active) ++count; }
            g_lanBeacon.Update(count);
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
                    cmd.sequenceNumber   = reader.ReadBits(32);
                    cmd.clientTick       = reader.ReadBits(32);
                    cmd.pitch            = std::bit_cast<float>(reader.ReadBits(32));
                    cmd.yaw              = std::bit_cast<float>(reader.ReadBits(32));
                    cmd.buttons          = static_cast<uint8_t>(reader.ReadBits(8));
                    cmd.moveForward      = static_cast<int8_t>(reader.ReadBits(8));
                    cmd.moveRight        = static_cast<int8_t>(reader.ReadBits(8));
                    cmd.selectedWeaponId = static_cast<uint8_t>(reader.ReadBits(8));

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
static void WriteRemoteEntity(
    core::BitWriter& writer,
    uint32_t entityId,
    const simulation::PlayerStateHot& state,
    const simulation::Vec3& fireDir = simulation::Vec3{0.0f, 0.0f, 0.0f}
) noexcept {
    writer.WriteBits(entityId, 8);
    writer.WriteBits(std::bit_cast<uint32_t>(state.position.x), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.position.y), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.position.z), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.velocity.x), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.velocity.y), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.velocity.z), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.viewAngles.x), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(state.viewAngles.y), 32);

    float recP = state.recoilPitch;
    float recY = state.recoilYaw;

    // When actively firing this tick, transmit the exact true 3D fire direction angles (recoil + spread)
    // so remote clients reconstruct the identical bullet trajectory vector.
    if ((state.flags & simulation::PlayerFlags::FIRING) != 0 && fireDir.LengthSq() > 0.001f) {
        constexpr float RAD2DEG = 180.0f / 3.14159265358979323846f;
        const float firePitchDeg = std::asin(std::clamp(fireDir.z, -1.0f, 1.0f)) * RAD2DEG;
        const float fireYawDeg   = std::atan2(fireDir.y, fireDir.x) * RAD2DEG;

        recP = firePitchDeg;
        recY = fireYawDeg;
    }

    writer.WriteBits(std::bit_cast<uint32_t>(recP), 32);
    writer.WriteBits(std::bit_cast<uint32_t>(recY), 32);
    writer.WriteBits(state.flags, 32);
    writer.WriteBits(static_cast<uint16_t>(state.health), 16);
    writer.WriteBits(static_cast<uint16_t>(state.armor), 16);
    writer.WriteFlag(state.onGround);
}

void ExecuteTick(uint32_t currentTick) {
    // 0a. Step all active bots through the full simulation + weapon pipeline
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

        const simulation::FireResult botFire = simulation::StepWeapon(
            bot.weaponState,
            simulation::G_WEAPON_RIFLE,
            botCmd,
            bot.playerState,
            currentTick
        );

        // Write FIRING flag into playerState so snapshot broadcasts it to clients
        if (botFire.didFire) {
            bot.playerState.flags |= simulation::PlayerFlags::FIRING;
            bot.playerState.recoilPitch += botFire.recoilPitchDelta;
            bot.playerState.recoilYaw   += botFire.recoilYawDelta;
            bot.lastFiredDirection = botFire.finalFireDirection;

            const HitscanResult botHit = ResolveHitscan(
                botFire,
                simulation::G_WEAPON_RIFLE,
                static_cast<uint32_t>(100 + b),
                g_collisionWorld,
                g_lagComp,
                botCmd.clientTick
            );

            if (botHit.hitPlayer) {
                const uint32_t targetId = botHit.hitPlayerId;
                if (targetId < MAX_CLIENTS && g_clients[targetId].active) {
                    auto& tgt = g_clients[targetId].state;
                    tgt.health = static_cast<int16_t>(std::max(0,
                        static_cast<int>(tgt.health) - static_cast<int>(botHit.damageDealt)));
                    if (tgt.health <= 0) {
                        tgt.health = 100; tgt.armor = 100;
                        tgt.flags &= ~simulation::PlayerFlags::DEAD;
                        const float off = static_cast<float>(targetId) * 1.5f;
                        tgt.position = simulation::Vec3{g_mapSpawnPos.x + off, g_mapSpawnPos.y, g_mapSpawnPos.z};
                        tgt.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
                    }
                } else if (targetId >= 100 && (targetId - 100) < MAX_BOTS) {
                    const size_t ti = targetId - 100;
                    if (g_bots[ti].active) {
                        auto& tgt = g_bots[ti].playerState;
                        tgt.health = static_cast<int16_t>(std::max(0,
                            static_cast<int>(tgt.health) - static_cast<int>(botHit.damageDealt)));
                        if (tgt.health <= 0) {
                            tgt.health = 100; tgt.armor = 100;
                            tgt.flags &= ~simulation::PlayerFlags::DEAD;
                            tgt.position = simulation::Vec3{g_mapSpawnPos.x + static_cast<float>(ti + 1) * 2.0f,
                                                            g_mapSpawnPos.y, g_mapSpawnPos.z};
                            tgt.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
                        }
                    }
                }
            }
        } else {
            // Clear FIRING flag when bot is not actively shooting this tick
            bot.playerState.flags &= ~simulation::PlayerFlags::FIRING;
        }

        simulation::ApplyRecoilRecovery(bot.playerState, bot.weaponState, simulation::G_WEAPON_RIFLE, currentTick, simulation::TICK_DELTA);

        // Record bot snapshot into LagCompensator (Entity ID 100 + b)
        g_lagComp.RecordSnapshot(currentTick, static_cast<uint32_t>(100 + b), bot.playerState);
    }

    // 0b. Record snapshots for all active clients before processing new tick inputs
    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        if (g_clients[i].active) {
            g_lagComp.RecordSnapshot(currentTick, static_cast<uint32_t>(i), g_clients[i].state);
        }
    }

    // Expanded snapshot buffer to accommodate remote entities
    uint8_t snapshotPayload[512];

    // 1. Process deterministic inputs & simulate weapon steps for ALL active clients
    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        ClientSession& client = g_clients[i];
        if (!client.active) continue;

        if (!client.commandQueue.Empty()) {
            const size_t maxSteps = (client.commandQueue.Size() > 4) ? 2 : 1;
            for (size_t step = 0; step < maxSteps && !client.commandQueue.Empty(); ++step) {
                const simulation::UserCommand cmd = client.commandQueue.Oldest();
                client.commandQueue.Pop();

                client.state = simulation::StepPlayer(
                    client.state,
                    cmd,
                    g_collisionWorld,
                    simulation::TICK_DELTA
                );

                const uint32_t activeWeaponId = (cmd.selectedWeaponId != 0) ? cmd.selectedWeaponId : simulation::WeaponId::M4A1;
                const simulation::WeaponDef* weaponDefPtr = simulation::FindWeaponDefById(activeWeaponId);
                const simulation::WeaponDef& weaponDef = weaponDefPtr ? *weaponDefPtr : simulation::G_WEAPON_M4A1;

                // If weapon switch occurred, initialize fresh weapon state for new weapon
                if (client.activeWeaponId != activeWeaponId) {
                    client.activeWeaponId = activeWeaponId;
                    client.weaponState = simulation::CreateInitialWeaponState(weaponDef);
                }

                // Authoritative Weapon Step: Pass cmd.clientTick to guarantee identical deterministic RNG spread & shot timings
                const simulation::FireResult fire = simulation::StepWeapon(
                    client.weaponState,
                    weaponDef,
                    cmd,
                    client.state,
                    cmd.clientTick
                );

                if (fire.didFire) {
                    client.state.flags |= simulation::PlayerFlags::FIRING;
                    client.state.recoilPitch += fire.recoilPitchDelta;
                    client.state.recoilYaw   += fire.recoilYawDelta;
                    client.lastFiredDirection = fire.finalFireDirection;

                    const HitscanResult hitResult = ResolveHitscan(
                        fire,
                        weaponDef,
                        static_cast<uint32_t>(i),
                        g_collisionWorld,
                        g_lagComp,
                        cmd.clientTick
                    );

                    if (hitResult.hitPlayer) {
                        const uint32_t targetId = hitResult.hitPlayerId;
                        if (targetId < MAX_CLIENTS && g_clients[targetId].active) {
                            auto& target = g_clients[targetId].state;
                            target.health = static_cast<int16_t>(std::max(0, static_cast<int>(target.health) - static_cast<int>(hitResult.damageDealt)));
                            if (target.health <= 0) {
                                // Respawn target player
                                target.health = 100;
                                target.armor = 100;
                                target.flags &= ~simulation::PlayerFlags::DEAD;
                                const float respawnOffset = (targetId == 0) ? 0.0f : static_cast<float>(targetId) * 1.5f;
                                target.position = simulation::Vec3{g_mapSpawnPos.x + respawnOffset, g_mapSpawnPos.y, g_mapSpawnPos.z};
                                target.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
                            }
                        } else if (targetId >= 100 && (targetId - 100) < MAX_BOTS) {
                            const size_t botIdx = targetId - 100;
                            if (g_bots[botIdx].active) {
                                auto& target = g_bots[botIdx].playerState;
                                target.health = static_cast<int16_t>(std::max(0, static_cast<int>(target.health) - static_cast<int>(hitResult.damageDealt)));
                                if (target.health <= 0) {
                                    // Respawn target bot
                                    target.health = 100;
                                    target.armor = 100;
                                    target.flags &= ~simulation::PlayerFlags::DEAD;
                                    const float respawnOffset = static_cast<float>(botIdx + 1) * 2.0f;
                                    target.position = simulation::Vec3{g_mapSpawnPos.x + respawnOffset, g_mapSpawnPos.y, g_mapSpawnPos.z};
                                    target.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
                                }
                            }
                        }
                    }
                } else {
                    client.state.flags &= ~simulation::PlayerFlags::FIRING;
                }

                simulation::ApplyRecoilRecovery(
                    client.state,
                    client.weaponState,
                    weaponDef,
                    cmd.clientTick,
                    simulation::TICK_DELTA
                );

                client.lastSimulatedSeq = cmd.sequenceNumber;
                client.lastExecutedCmd = cmd;
            }
        }
    }

    // 2. Build and transmit authoritative snapshots to all connected clients
    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        ClientSession& client = g_clients[i];
        if (!client.active) continue;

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
                WriteRemoteEntity(writer, static_cast<uint32_t>(j), g_clients[j].state, g_clients[j].lastFiredDirection);
            }
        }

        // Write active bots (entity IDs 100+)
        for (size_t b = 0; b < MAX_BOTS; ++b) {
            if (g_bots[b].active) {
                WriteRemoteEntity(writer, static_cast<uint32_t>(100 + b), g_bots[b].playerState, g_bots[b].lastFiredDirection);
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

    // 4. Clear per-tick FIRING flags after snapshot broadcast so single shots don't linger across idle ticks
    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        if (g_clients[i].active) {
            g_clients[i].state.flags &= ~simulation::PlayerFlags::FIRING;
        }
    }
    for (size_t b = 0; b < MAX_BOTS; ++b) {
        if (g_bots[b].active) {
            g_bots[b].playerState.flags &= ~simulation::PlayerFlags::FIRING;
        }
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
    std::cout << "  Version: " << core::version::GetFullString() << std::endl;
    std::cout << "==========================================================" << std::endl;

    // Mount all asset archives from paks/ container directory (or standalone .pak fallback)
    const std::string pakDirs[] = {
        "paks",
        "bin/paks",
        "build/bin/paks",
        "../paks",
        "../bin/paks",
        "../../paks",
        "../../bin/paks"
    };
    for (const auto& dir : pakDirs) {
        if (std::filesystem::exists(dir) && std::filesystem::is_directory(dir)) {
            core::vfs::VirtualFileSystem::Get().MountDirectory(dir);
            break;
        }
    }

    // Fallback: Check individual data.pak / base.pak if paks/ directory is not used
    if (!core::vfs::VirtualFileSystem::Get().IsMounted()) {
        const std::string pakCandidates[] = {
            "data.pak",
            "base.pak",
            "bin/data.pak",
            "bin/base.pak",
            "build/bin/data.pak",
            "build/bin/base.pak",
            "../data.pak",
            "../bin/data.pak",
            "../../data.pak",
            "../../bin/data.pak"
        };
        for (const auto& pak : pakCandidates) {
            if (std::filesystem::exists(pak)) {
                core::vfs::VirtualFileSystem::Get().Mount(pak);
                break;
            }
        }
    }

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

    // Initialize LAN UDP Discovery Beacon (Port 27014)
    server::g_lanBeacon.Initialize(core::LAN_DISCOVERY_PORT);
    server::g_lanBeacon.SetServerInfo("Tactical Dedicated Server #1", "new_dust2", 0, static_cast<uint8_t>(server::MAX_CLIENTS), server::SERVER_PORT);

    std::cout << "[Server] Listening on UDP 127.0.0.1:" << server::SERVER_PORT << "..." << std::endl;
    std::cout << "[Server] LAN Discovery Beacon active on UDP port " << core::LAN_DISCOVERY_PORT << "..." << std::endl;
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

        // Poll LAN Discovery Beacon queries
        server::g_lanBeacon.PollAndRespond();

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
