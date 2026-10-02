#include "ServerMapLoader.hpp"
#include "core/EntityRegistry.hpp"
#include "core/Logger.hpp"
#include "simulation/CollisionWorld.hpp"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/StreamIn.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <fstream>
#include <filesystem>
#include <format>
#include <mutex>
#include <cstring>

namespace server {

namespace {

static std::once_flag g_joltInitOnce;

static void EnsureJoltInitialized() {
    std::call_once(g_joltInitOnce, []() {
        if (JPH::Factory::sInstance == nullptr) {
            JPH::RegisterDefaultAllocator();
            JPH::Factory::sInstance = new JPH::Factory();
            JPH::RegisterTypes();
        }
    });
}

// -----------------------------------------------------------------------------
// Non-allocating JPH::StreamIn wrapper over raw memory slice
// Follows std::basic_ios::eof semantics: IsEOF() is only true when an attempt
// was made to read past the end of the stream.
// -----------------------------------------------------------------------------
class MemoryStreamIn : public JPH::StreamIn {
public:
    explicit MemoryStreamIn(const void* data, size_t size) noexcept
        : m_data(static_cast<const uint8_t*>(data)), m_size(size) {}

    void ReadBytes(void* outData, size_t inNumBytes) override {
        if (inNumBytes == 0) return;
        if (m_offset + inNumBytes > m_size) {
            m_eof = true;
            m_failed = true;
            size_t available = (m_size > m_offset) ? (m_size - m_offset) : 0;
            if (available > 0) {
                std::memcpy(outData, m_data + m_offset, available);
                m_offset = m_size;
            }
            return;
        }
        std::memcpy(outData, m_data + m_offset, inNumBytes);
        m_offset += inNumBytes;
    }

    [[nodiscard]] bool IsEOF() const override {
        return m_eof;
    }

    [[nodiscard]] bool IsFailed() const override {
        return m_failed;
    }

private:
    const uint8_t* m_data{nullptr};
    size_t         m_size{0};
    size_t         m_offset{0};
    bool           m_eof{false};
    bool           m_failed{false};
};

} // namespace

bool ServerMapLoader::LoadMap(
    const std::string& binaryMapPath,
    JPH::PhysicsSystem& physicsSystem,
    ServerMapData& outData,
    core::EntityRegistry* registry
) {
    outData = ServerMapData{};
    outData.success = false;

    // Verify file exists
    std::error_code ec;
    if (!std::filesystem::exists(binaryMapPath, ec) || std::filesystem::is_directory(binaryMapPath, ec)) {
        outData.errorMessage = std::format("ServerMapLoader: Binary map file not found: {}", binaryMapPath);
        LOG_ERROR(core::LogCategory::Resource, "{}", outData.errorMessage);
        return false;
    }

    std::ifstream file(binaryMapPath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        outData.errorMessage = std::format("ServerMapLoader: Failed to open map '{}'", binaryMapPath);
        LOG_ERROR(core::LogCategory::Resource, "{}", outData.errorMessage);
        return false;
    }

    const std::streamsize size = file.tellg();
    if (size <= 0) {
        outData.errorMessage = std::format("ServerMapLoader: Map file is empty: {}", binaryMapPath);
        LOG_ERROR(core::LogCategory::Resource, "{}", outData.errorMessage);
        return false;
    }

    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> buffer(static_cast<size_t>(size));
    file.read(reinterpret_cast<char*>(buffer.data()), size);

    return LoadMapFromMemory(buffer, physicsSystem, outData, registry);
}

bool ServerMapLoader::LoadMap(
    const std::string& binaryMapPath,
    simulation::CollisionWorld& collisionWorld,
    ServerMapData& outData,
    core::EntityRegistry* registry
) {
    JPH::PhysicsSystem* physicsSystem = collisionWorld.GetPhysicsSystem();
    if (!physicsSystem) {
        outData = ServerMapData{};
        outData.success = false;
        outData.errorMessage = "ServerMapLoader: CollisionWorld has null JPH::PhysicsSystem";
        LOG_ERROR(core::LogCategory::Physics, "{}", outData.errorMessage);
        return false;
    }

    return LoadMap(binaryMapPath, *physicsSystem, outData, registry);
}

bool ServerMapLoader::LoadMapFromMemory(
    std::span<const uint8_t> buffer,
    JPH::PhysicsSystem& physicsSystem,
    ServerMapData& outData,
    core::EntityRegistry* registry
) {
    outData = ServerMapData{};
    outData.success = false;

    EnsureJoltInitialized();

    if (buffer.size() < sizeof(core::MapHeader)) {
        outData.errorMessage = "ServerMapLoader: Buffer too small for MapHeader";
        LOG_ERROR(core::LogCategory::Resource, "{}", outData.errorMessage);
        return false;
    }

    // 1. Read MapHeader
    core::MapHeader header{};
    std::memcpy(&header, buffer.data(), sizeof(header));

    if (header.magic != core::MAP_MAGIC) {
        outData.errorMessage = std::format("ServerMapLoader: Invalid TACM magic (0x{:08X})", header.magic);
        LOG_ERROR(core::LogCategory::Resource, "{}", outData.errorMessage);
        return false;
    }

    if (header.version != core::MAP_VERSION) {
        outData.errorMessage = std::format("ServerMapLoader: Version mismatch (got {}, expected {})",
                                           header.version, core::MAP_VERSION);
        LOG_ERROR(core::LogCategory::Resource, "{}", outData.errorMessage);
        return false;
    }

    outData.mapName = header.mapName;
    std::memcpy(outData.minBounds, header.minBounds, sizeof(outData.minBounds));
    std::memcpy(outData.maxBounds, header.maxBounds, sizeof(outData.maxBounds));

    // 2. Deserialize Pre-Cooked Jolt Physics Shape directly via MemoryStreamIn
    if (header.physicsDataSize > 0 && header.physicsDataOffset > 0) {
        if (header.physicsDataOffset + header.physicsDataSize > buffer.size()) {
            outData.errorMessage = "ServerMapLoader: Physics data exceeds buffer boundary";
            LOG_ERROR(core::LogCategory::Resource, "{}", outData.errorMessage);
            return false;
        }

        EnsureJoltInitialized();

        const uint8_t* physPtr = buffer.data() + header.physicsDataOffset;
        MemoryStreamIn memStream(physPtr, static_cast<size_t>(header.physicsDataSize));

        JPH::Shape::ShapeResult shapeResult = JPH::Shape::sRestoreFromBinaryState(memStream);
        if (shapeResult.HasError()) {
            outData.errorMessage = std::format("ServerMapLoader: Failed to restore Jolt shape: {}",
                                               shapeResult.GetError().c_str());
            LOG_ERROR(core::LogCategory::Physics, "{}", outData.errorMessage);
            return false;
        }

        JPH::Ref<JPH::Shape> staticShape = shapeResult.Get();
        if (!staticShape) {
            outData.errorMessage = "ServerMapLoader: Restored Jolt shape is null";
            LOG_ERROR(core::LogCategory::Physics, "{}", outData.errorMessage);
            return false;
        }

        // Create Static Body in Jolt Physics
        JPH::BodyInterface& bodyInterface = physicsSystem.GetBodyInterface();

        // If a static body already existed from a previous load, remove and destroy it
        if (outData.staticBodyId != 0xFFFFFFFFu) {
            JPH::BodyID oldBodyId(outData.staticBodyId);
            if (!oldBodyId.IsInvalid()) {
                bodyInterface.RemoveBody(oldBodyId);
                bodyInterface.DestroyBody(oldBodyId);
            }
            outData.staticBodyId = 0xFFFFFFFFu;
        }

        JPH::BodyCreationSettings bodySettings(
            staticShape,
            JPH::RVec3::sZero(),
            JPH::Quat::sIdentity(),
            JPH::EMotionType::Static,
            simulation::Layers::NON_MOVING
        );
        bodySettings.mFriction = 0.0f;
        bodySettings.mRestitution = 0.0f;

        JPH::Body* staticBody = bodyInterface.CreateBody(bodySettings);
        if (!staticBody) {
            outData.errorMessage = "ServerMapLoader: Failed to create static body in Jolt PhysicsSystem";
            LOG_ERROR(core::LogCategory::Physics, "{}", outData.errorMessage);
            return false;
        }

        bodyInterface.AddBody(staticBody->GetID(), JPH::EActivation::DontActivate);
        physicsSystem.OptimizeBroadPhase();
        outData.staticBodyId = staticBody->GetID().GetIndexAndSequenceNumber();

        LOG_INFO(core::LogCategory::Physics,
                 "ServerMapLoader: Static mesh registered with Jolt (BodyID=0x{:08X}, BVH size={:.1f} KB)",
                 outData.staticBodyId, static_cast<double>(header.physicsDataSize) / 1024.0);
    }

    // 3. Deserialize Spawn Points
    if (header.spawnPointCount > 0 && header.spawnDataOffset > 0) {
        if (header.spawnDataOffset + header.spawnDataSize <= buffer.size()) {
            outData.spawnPoints.resize(header.spawnPointCount);
            std::memcpy(outData.spawnPoints.data(),
                        buffer.data() + header.spawnDataOffset,
                        static_cast<size_t>(header.spawnDataSize));

            LOG_INFO(core::LogCategory::Resource, "ServerMapLoader: Loaded {} spawn points", outData.spawnPoints.size());

            if (registry) {
                for (const auto& sp : outData.spawnPoints) {
                    core::EntityId entity = registry->CreateEntity();
                    registry->EmplaceComponent<core::TransformComponent>(
                        entity,
                        core::Vec3{sp.position[0], sp.position[1], sp.position[2]},
                        core::Vec3{0.0f, sp.yaw, 0.0f}
                    );
                    registry->EmplaceComponent<core::SpawnPointComponent>(
                        entity,
                        sp.team
                    );
                }
            }
        }
    }

    // 4. Deserialize Bomb Site & Trigger Volumes
    if (header.bombSiteCount > 0 && header.bombSiteDataOffset > 0) {
        if (header.bombSiteDataOffset + header.bombSiteDataSize <= buffer.size()) {
            outData.bombSites.resize(header.bombSiteCount);
            std::memcpy(outData.bombSites.data(),
                        buffer.data() + header.bombSiteDataOffset,
                        static_cast<size_t>(header.bombSiteDataSize));

            LOG_INFO(core::LogCategory::Resource, "ServerMapLoader: Loaded {} bomb site volumes", outData.bombSites.size());

            if (registry) {
                for (const auto& site : outData.bombSites) {
                    core::EntityId entity = registry->CreateEntity();
                    const core::Vec3 center{
                        (site.minBounds[0] + site.maxBounds[0]) * 0.5f,
                        (site.minBounds[1] + site.maxBounds[1]) * 0.5f,
                        (site.minBounds[2] + site.maxBounds[2]) * 0.5f
                    };
                    const core::Vec3 halfExtents{
                        (site.maxBounds[0] - site.minBounds[0]) * 0.5f,
                        (site.maxBounds[1] - site.minBounds[1]) * 0.5f,
                        (site.maxBounds[2] - site.minBounds[2]) * 0.5f
                    };

                    registry->EmplaceComponent<core::TransformComponent>(
                        entity,
                        center,
                        core::Vec3{0.0f, 0.0f, 0.0f}
                    );

                    const uint32_t triggerType = (site.siteId == 0)
                        ? core::TriggerType::BombSiteA
                        : core::TriggerType::BombSiteB;

                    registry->EmplaceComponent<core::TriggerVolumeComponent>(
                        entity,
                        halfExtents,
                        triggerType
                    );
                }
            }
        }
    }

    outData.success = true;
    return true;
}

bool ServerMapLoader::LoadMapFromMemory(
    std::span<const uint8_t> buffer,
    simulation::CollisionWorld& collisionWorld,
    ServerMapData& outData,
    core::EntityRegistry* registry
) {
    collisionWorld.ClearStaticMap();

    if (buffer.size() < sizeof(core::MapHeader)) {
        outData = ServerMapData{};
        outData.success = false;
        outData.errorMessage = "ServerMapLoader: Buffer too small for MapHeader";
        LOG_ERROR(core::LogCategory::Resource, "{}", outData.errorMessage);
        return false;
    }

    core::MapHeader header{};
    std::memcpy(&header, buffer.data(), sizeof(header));

    if (header.physicsDataSize > 0 && header.physicsDataOffset > 0 &&
        header.physicsDataOffset + header.physicsDataSize <= buffer.size()) {
        EnsureJoltInitialized();
        const uint8_t* physPtr = buffer.data() + header.physicsDataOffset;
        MemoryStreamIn memStream(physPtr, static_cast<size_t>(header.physicsDataSize));

        JPH::Shape::ShapeResult shapeResult = JPH::Shape::sRestoreFromBinaryState(memStream);
        if (!shapeResult.HasError() && shapeResult.Get()) {
            collisionWorld.LoadStaticShape(shapeResult.Get().GetPtr());
        }
    }

    JPH::PhysicsSystem* physicsSystem = collisionWorld.GetPhysicsSystem();
    if (!physicsSystem) {
        outData = ServerMapData{};
        outData.success = false;
        outData.errorMessage = "ServerMapLoader: CollisionWorld has null JPH::PhysicsSystem";
        LOG_ERROR(core::LogCategory::Physics, "{}", outData.errorMessage);
        return false;
    }

    // Call base without re-adding physics body since LoadStaticShape handled it
    outData = ServerMapData{};
    outData.mapName = header.mapName;
    std::memcpy(outData.minBounds, header.minBounds, sizeof(outData.minBounds));
    std::memcpy(outData.maxBounds, header.maxBounds, sizeof(outData.maxBounds));

    // Spawn points & trigger volumes
    if (header.spawnPointCount > 0 && header.spawnDataOffset > 0 &&
        header.spawnDataOffset + header.spawnDataSize <= buffer.size()) {
        outData.spawnPoints.resize(header.spawnPointCount);
        std::memcpy(outData.spawnPoints.data(),
                    buffer.data() + header.spawnDataOffset,
                    static_cast<size_t>(header.spawnDataSize));

        if (registry) {
            for (const auto& sp : outData.spawnPoints) {
                core::EntityId entity = registry->CreateEntity();
                registry->EmplaceComponent<core::TransformComponent>(
                    entity,
                    core::Vec3{sp.position[0], sp.position[1], sp.position[2]},
                    core::Vec3{0.0f, sp.yaw, 0.0f}
                );
                registry->EmplaceComponent<core::SpawnPointComponent>(
                    entity,
                    sp.team
                );
            }
        }
    }

    if (header.bombSiteCount > 0 && header.bombSiteDataOffset > 0 &&
        header.bombSiteDataOffset + header.bombSiteDataSize <= buffer.size()) {
        outData.bombSites.resize(header.bombSiteCount);
        std::memcpy(outData.bombSites.data(),
                    buffer.data() + header.bombSiteDataOffset,
                    static_cast<size_t>(header.bombSiteDataSize));
    }

    outData.success = true;
    return true;
}

} // namespace server
