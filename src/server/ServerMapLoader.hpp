#pragma once

#include "core/MapFormat.hpp"

#include <string>
#include <vector>
#include <span>
#include <cstdint>

// Forward declarations to avoid leaking physics or engine types into callers
namespace JPH {
    class PhysicsSystem;
    class BodyID;
    class Shape;
    template <typename T> class Ref;
}

namespace core {
    class EntityRegistry;
}

namespace simulation {
    class CollisionWorld;
}

namespace server {

// -----------------------------------------------------------------------------
// Server Map Load Payload
// -----------------------------------------------------------------------------
struct ServerMapData {
    bool                              success{false};
    std::string                       errorMessage{};
    std::string                       mapName{};
    float                             minBounds[3]{0.0f, 0.0f, 0.0f};
    float                             maxBounds[3]{0.0f, 0.0f, 0.0f};
    uint32_t                          staticBodyId{0xFFFFFFFFu};
    std::vector<core::SpawnPoint>     spawnPoints{};
    std::vector<core::BombSiteVolume> bombSites{};
};

// -----------------------------------------------------------------------------
// Dedicated Server Map Loader
// Headless: Strictly zero graphics/bgfx dependencies.
// -----------------------------------------------------------------------------
class ServerMapLoader {
public:
    /// Loads a cooked binary map file (.bin) from disk into JPH::PhysicsSystem.
    static bool LoadMap(
        const std::string& binaryMapPath,
        JPH::PhysicsSystem& physicsSystem,
        ServerMapData& outData,
        core::EntityRegistry* registry = nullptr
    );

    /// Overload for engines using simulation::CollisionWorld
    static bool LoadMap(
        const std::string& binaryMapPath,
        simulation::CollisionWorld& collisionWorld,
        ServerMapData& outData,
        core::EntityRegistry* registry = nullptr
    );

    /// Loads map directly from a contiguous memory buffer (e.g. from VirtualFileSystem)
    static bool LoadMapFromMemory(
        std::span<const uint8_t> buffer,
        JPH::PhysicsSystem& physicsSystem,
        ServerMapData& outData,
        core::EntityRegistry* registry = nullptr
    );

    /// Overload of LoadMapFromMemory for engines using simulation::CollisionWorld
    static bool LoadMapFromMemory(
        std::span<const uint8_t> buffer,
        simulation::CollisionWorld& collisionWorld,
        ServerMapData& outData,
        core::EntityRegistry* registry = nullptr
    );
};

} // namespace server
