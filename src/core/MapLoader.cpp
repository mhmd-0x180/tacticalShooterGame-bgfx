#include "core/MapLoader.hpp"
#include "core/EntityRegistry.hpp"
#include "core/Logger.hpp"
#include "core/GltfLoader.hpp"
#include "simulation/CollisionWorld.hpp"



#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wshadow"
#endif

#include <nlohmann/json.hpp>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <fstream>
#include <filesystem>
#include <format>
#include <cstring>

namespace core {

namespace {

#pragma pack(push, 1)
struct GeometryFileHeader {
    char     magic[4];     // 'T', 'S', 'G', 'M'
    uint32_t version;      // 1
    uint32_t vertexCount;  // count of 3D vertices
    uint32_t indexCount;   // count of 32-bit indices
};
#pragma pack(pop)

uint32_t ParseTriggerType(std::string_view typeStr) noexcept {
    if (typeStr == "bomb_site_a") return TriggerType::BombSiteA;
    if (typeStr == "bomb_site_b") return TriggerType::BombSiteB;
    if (typeStr == "buy_zone_team0" || typeStr == "buy_zone_defender" || typeStr == "buy_zone") return TriggerType::BuyZone;
    if (typeStr == "buy_zone_team1" || typeStr == "buy_zone_attacker") return TriggerType::BuyZone;
    if (typeStr == "extraction") return TriggerType::Extraction;
    return TriggerType::None;
}

uint32_t ParsePickupType(std::string_view typeStr) noexcept {
    if (typeStr == "weapon_rifle" || typeStr == "rifle") return PickupType::WeaponRifle;
    if (typeStr == "weapon_pistol" || typeStr == "pistol") return PickupType::WeaponPistol;
    if (typeStr == "weapon_sniper" || typeStr == "sniper") return PickupType::WeaponSniper;
    if (typeStr == "weapon_shotgun" || typeStr == "shotgun") return PickupType::WeaponShotgun;
    if (typeStr == "ammo" || typeStr == "ammo_box") return PickupType::AmmoBox;
    if (typeStr == "armor" || typeStr == "armor_vest") return PickupType::ArmorVest;
    if (typeStr == "defusal_kit" || typeStr == "defuser") return PickupType::DefusalKit;
    return PickupType::None;
}

MapLoadResult LoadMapInternal(
    const std::string& mapJsonPath,
    simulation::CollisionWorld& collisionWorld,
    EntityRegistry& registry,
    [[maybe_unused]] ResourceManager* resourceManager
) {
    MapLoadResult result{};
    result.success = false;

    namespace fs = std::filesystem;
    std::error_code ec;

    // 1. Validate map file presence
    if (!fs::exists(mapJsonPath, ec) || fs::is_directory(mapJsonPath, ec)) {
        result.errorMessage = std::format("Map JSON file not found: {}", mapJsonPath);
        LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
        return result;
    }

    std::ifstream file(mapJsonPath);
    if (!file.is_open()) {
        result.errorMessage = std::format("Failed to open map JSON file: {}", mapJsonPath);
        LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
        return result;
    }

    // 2. Parse JSON
    nlohmann::json root = nlohmann::json::parse(file, nullptr, false);
    if (root.is_discarded()) {
        result.errorMessage = std::format("JSON parse syntax error in map file: {}", mapJsonPath);
        LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
        return result;
    }

    // 3. Validate root fields: version, mapName, staticGeometry, entities
    if (!root.contains("version") || !root["version"].is_number_unsigned()) {
        result.errorMessage = "Missing or invalid 'version' field (expected unsigned integer)";
        LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
        return result;
    }

    const uint32_t version = root["version"].get<uint32_t>();
    if (version != kSupportedMapFormatVersion) {
        result.errorMessage = std::format("Unsupported map format version: {} (expected {})", version, kSupportedMapFormatVersion);
        LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
        return result;
    }

    if (!root.contains("mapName") || !root["mapName"].is_string()) {
        result.errorMessage = "Missing or invalid 'mapName' field (expected string)";
        LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
        return result;
    }
    result.mapName = root["mapName"].get<std::string>();

    if (!root.contains("staticGeometry") || !root["staticGeometry"].is_string()) {
        result.errorMessage = "Missing or invalid 'staticGeometry' field (expected file path string)";
        LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
        return result;
    }
    const std::string geomPathStr = root["staticGeometry"].get<std::string>();

    if (!root.contains("entities") || !root["entities"].is_array()) {
        result.errorMessage = "Missing or invalid 'entities' field (expected array)";
        LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
        return result;
    }

    // 4. Resolve static geometry path (relative to map JSON parent directory)
    fs::path mapFilePath(mapJsonPath);
    fs::path mapDir = mapFilePath.parent_path();
    fs::path geomPath = mapDir.empty() ? fs::path(geomPathStr) : (mapDir / geomPathStr);
    std::string resolvedGeom = geomPath.lexically_normal().generic_string();

    // 5. Load collision geometry (support both .glb via LoadGlb and .geom binary)
    std::vector<float> collisionVerts;
    std::vector<uint32_t> collisionIndices;
    bool loadedGeom = false;

    if (geomPath.extension() == ".glb" || geomPath.extension() == ".gltf") {
        LoadedModel glbModel;
        if (LoadGlb(resolvedGeom, glbModel) && !glbModel.colPositions.empty()) {
            collisionVerts   = std::move(glbModel.colPositions);
            collisionIndices = std::move(glbModel.colIndices);
            loadedGeom       = true;
        }
    }

    if (!loadedGeom) {
        std::string geomError;
        if (LoadStaticGeometryBinary(resolvedGeom, collisionVerts, collisionIndices, &geomError)) {
            loadedGeom = true;
        } else {
            // Check for sidecar .glb with same stem
            fs::path glbCandidate = geomPath;
            glbCandidate.replace_extension(".glb");
            std::string resolvedGlb = glbCandidate.lexically_normal().generic_string();
            LoadedModel glbModel;
            if (fs::exists(resolvedGlb, ec) && LoadGlb(resolvedGlb, glbModel) && !glbModel.colPositions.empty()) {
                collisionVerts   = std::move(glbModel.colPositions);
                collisionIndices = std::move(glbModel.colIndices);
                loadedGeom       = true;
            } else {
                result.errorMessage = std::format("Failed loading static geometry '{}': {}", resolvedGeom, geomError);
                LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
                return result;
            }
        }
    }

    const size_t vertCount = collisionVerts.size() / 3;
    collisionWorld.LoadStaticMesh(collisionVerts.data(), vertCount, collisionIndices.data(), collisionIndices.size());

    // 6. Reset entity registry to guarantee clean state
    registry.Clear();

    // 7. Parse entities in strict file order (deterministic EntityId generation)
    const auto& entitiesArray = root["entities"];
    for (size_t i = 0; i < entitiesArray.size(); ++i) {
        const auto& e = entitiesArray[i];
        if (!e.is_object()) {
            result.errorMessage = std::format("Entity at index {} is not a valid JSON object", i);
            LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
            registry.Clear();
            return result;
        }

        if (!e.contains("type") || !e["type"].is_string()) {
            result.errorMessage = std::format("Entity at index {} lacks valid 'type' string", i);
            LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
            registry.Clear();
            return result;
        }
        const std::string typeStr = e["type"].get<std::string>();

        // Parse 3D position
        if (!e.contains("position") || !e["position"].is_array() || e["position"].size() != 3) {
            result.errorMessage = std::format("Entity at index {} ({}) has invalid 'position' (expected [x, y, z])", i, typeStr);
            LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
            registry.Clear();
            return result;
        }
        const float posX = e["position"][0].get<float>();
        const float posY = e["position"][1].get<float>();
        const float posZ = e["position"][2].get<float>();

        // Parse Euler rotation (default [0,0,0] if omitted)
        float rotX = 0.0f;
        float rotY = 0.0f;
        float rotZ = 0.0f;
        if (e.contains("rotation") && e["rotation"].is_array() && e["rotation"].size() == 3) {
            rotX = e["rotation"][0].get<float>();
            rotY = e["rotation"][1].get<float>();
            rotZ = e["rotation"][2].get<float>();
        }

        // Allocate slot in EntityRegistry
        const EntityId id = registry.CreateEntity();
        if (!id.IsValid()) {
            result.errorMessage = std::format("Entity pool exhausted at index {} while spawning {}", i, typeStr);
            LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
            registry.Clear();
            return result;
        }

        // Add standard TransformComponent
        auto* xform = registry.AddComponent<TransformComponent>(id);
        xform->position    = Vec3{ posX, posY, posZ };
        xform->eulerAngles = Vec3{ rotX, rotY, rotZ };

        // Parse and populate type-specific components
        if (typeStr == "spawn_point") {
            if (!e.contains("team") || !e["team"].is_number_unsigned()) {
                result.errorMessage = std::format("Spawn point entity at index {} lacks valid 'team' property", i);
                LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
                registry.Clear();
                return result;
            }
            auto* spawn = registry.AddComponent<SpawnPointComponent>(id);
            spawn->teamId = static_cast<uint8_t>(e["team"].get<uint32_t>());
        } else if (typeStr == "trigger_volume") {
            if (!e.contains("triggerType") || !e["triggerType"].is_string()) {
                result.errorMessage = std::format("Trigger volume at index {} lacks valid 'triggerType'", i);
                LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
                registry.Clear();
                return result;
            }
            if (!e.contains("halfExtents") || !e["halfExtents"].is_array() || e["halfExtents"].size() != 3) {
                result.errorMessage = std::format("Trigger volume at index {} lacks valid 'halfExtents' [hx, hy, hz]", i);
                LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
                registry.Clear();
                return result;
            }
            const std::string tType = e["triggerType"].get<std::string>();
            auto* trig = registry.AddComponent<TriggerVolumeComponent>(id);
            trig->halfExtents = Vec3{
                e["halfExtents"][0].get<float>(),
                e["halfExtents"][1].get<float>(),
                e["halfExtents"][2].get<float>()
            };
            trig->triggerType = ParseTriggerType(tType);
        } else if (typeStr == "pickup") {
            if (!e.contains("itemType") || !e["itemType"].is_string()) {
                result.errorMessage = std::format("Pickup entity at index {} lacks valid 'itemType'", i);
                LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
                registry.Clear();
                return result;
            }
            const std::string iType = e["itemType"].get<std::string>();
            const bool active = e.value("active", true);

            auto* pickup = registry.AddComponent<PickupComponent>(id);
            pickup->itemType = ParsePickupType(iType);
            pickup->isActive = active;
        } else if (typeStr == "static_prop") {
            if (!e.contains("mesh") || !e["mesh"].is_string()) {
                result.errorMessage = std::format("Static prop entity at index {} lacks valid 'mesh' path", i);
                LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
                registry.Clear();
                return result;
            }
            const std::string meshPath = e["mesh"].get<std::string>();
            const std::string texPath  = e.value("texture", "");

            auto* prop = registry.AddComponent<StaticPropComponent>(id);
            (void)meshPath;
            (void)texPath;
            (void)prop;
        } else {
            result.errorMessage = std::format("Entity at index {} has unrecognized type '{}'", i, typeStr);
            LOG_ERROR(::core::LogCategory::Resource, "MapLoader: {}", result.errorMessage);
            registry.Clear();
            return result;
        }
    }

    result.success     = true;
    result.entityCount = static_cast<uint32_t>(entitiesArray.size());
    result.vertexCount = static_cast<uint32_t>(vertCount);
    result.indexCount  = static_cast<uint32_t>(collisionIndices.size());

    LOG_INFO(
        ::core::LogCategory::Resource,
        "MapLoader: Successfully loaded map '{}' (name: '{}', entities: {}, collision verts: {}, indices: {})",
        mapJsonPath,
        result.mapName,
        result.entityCount,
        result.vertexCount,
        result.indexCount
    );

    return result;
}

} // anonymous namespace

bool LoadStaticGeometryBinary(
    const std::string& path,
    std::vector<float>& outVerts,
    std::vector<uint32_t>& outIndices,
    std::string* outErrorMessage
) {
    namespace fs = std::filesystem;
    std::error_code ec;

    if (!fs::exists(path, ec) || fs::is_directory(path, ec)) {
        if (outErrorMessage) *outErrorMessage = std::format("Geometry file not found: {}", path);
        return false;
    }

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        if (outErrorMessage) *outErrorMessage = std::format("Failed to open geometry file: {}", path);
        return false;
    }

    const std::streamsize fileSize = file.tellg();
    file.seekg(0, std::ios::beg);

    if (fileSize < static_cast<std::streamsize>(sizeof(GeometryFileHeader))) {
        if (outErrorMessage) *outErrorMessage = std::format("Geometry file '{}' too small ({} bytes)", path, fileSize);
        return false;
    }

    GeometryFileHeader header{};
    if (!file.read(reinterpret_cast<char*>(&header), sizeof(GeometryFileHeader))) {
        if (outErrorMessage) *outErrorMessage = std::format("Failed to read header from '{}'", path);
        return false;
    }

    // Validate magic bytes: "TSGM"
    if (header.magic[0] != 'T' || header.magic[1] != 'S' || header.magic[2] != 'G' || header.magic[3] != 'M') {
        if (outErrorMessage) *outErrorMessage = std::format("Invalid magic in geometry file '{}' (expected 'TSGM')", path);
        return false;
    }

    if (header.version != 1) {
        if (outErrorMessage) *outErrorMessage = std::format("Unsupported geometry file version: {} (expected 1)", header.version);
        return false;
    }

    const size_t vertexFloats = static_cast<size_t>(header.vertexCount) * 3u;
    const size_t vertBytes    = vertexFloats * sizeof(float);
    const size_t indexBytes   = static_cast<size_t>(header.indexCount) * sizeof(uint32_t);
    const size_t expectedSize = sizeof(GeometryFileHeader) + vertBytes + indexBytes;

    if (static_cast<size_t>(fileSize) < expectedSize) {
        if (outErrorMessage) *outErrorMessage = std::format("Geometry file '{}' truncated (expected {} bytes, got {})", path, expectedSize, fileSize);
        return false;
    }

    outVerts.resize(vertexFloats);
    if (vertBytes > 0) {
        if (!file.read(reinterpret_cast<char*>(outVerts.data()), static_cast<std::streamsize>(vertBytes))) {
            if (outErrorMessage) *outErrorMessage = std::format("Failed to read vertex positions from '{}'", path);
            return false;
        }
    }

    outIndices.resize(header.indexCount);
    if (indexBytes > 0) {
        if (!file.read(reinterpret_cast<char*>(outIndices.data()), static_cast<std::streamsize>(indexBytes))) {
            if (outErrorMessage) *outErrorMessage = std::format("Failed to read index stream from '{}'", path);
            return false;
        }
    }

    return true;
}

MapLoadResult LoadMapServer(
    const std::string& mapJsonPath,
    simulation::CollisionWorld& collisionWorld,
    EntityRegistry& registry
) {
    return LoadMapInternal(mapJsonPath, collisionWorld, registry, nullptr);
}

MapLoadResult LoadMapClient(
    const std::string& mapJsonPath,
    simulation::CollisionWorld& collisionWorld,
    EntityRegistry& registry,
    ResourceManager& resourceManager
) {
#ifndef HEADLESS_SERVER
    return LoadMapInternal(mapJsonPath, collisionWorld, registry, &resourceManager);
#else
    (void)resourceManager;
    return LoadMapInternal(mapJsonPath, collisionWorld, registry, nullptr);
#endif
}

} // namespace core
