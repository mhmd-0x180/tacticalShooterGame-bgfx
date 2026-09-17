#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <cstdint>

namespace simulation {
    class CollisionWorld;
}

namespace core {

class EntityRegistry;
class ResourceManager;

inline constexpr uint32_t kSupportedMapFormatVersion = 1;

// -----------------------------------------------------------------------------
// Map Load Result
// -----------------------------------------------------------------------------
struct MapLoadResult {
    bool        success{false};
    std::string errorMessage{};
    std::string mapName{};
    uint32_t    entityCount{0};
    uint32_t    vertexCount{0};
    uint32_t    indexCount{0};
};

/// Reads static collision geometry from a .geom binary file.
/// Validates magic ("TSGM"), version, and array bounds.
bool LoadStaticGeometryBinary(
    const std::string& path,
    std::vector<float>& outVerts,
    std::vector<uint32_t>& outIndices,
    std::string* outErrorMessage = nullptr
);

/// Server-side map loader: loads binary collision geometry into CollisionWorld
/// and creates world entities in EntityRegistry. Performs zero GPU resource allocations.
MapLoadResult LoadMapServer(
    const std::string& mapJsonPath,
    simulation::CollisionWorld& collisionWorld,
    EntityRegistry& registry
);

/// Client-side map loader: performs everything the server does, plus asynchronous
/// mesh and texture loading for static props through ResourceManager.
MapLoadResult LoadMapClient(
    const std::string& mapJsonPath,
    simulation::CollisionWorld& collisionWorld,
    EntityRegistry& registry,
    ResourceManager& resourceManager
);

} // namespace core
