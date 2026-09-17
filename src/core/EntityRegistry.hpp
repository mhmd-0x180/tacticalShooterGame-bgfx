#pragma once

#include "core/ResourceHandle.hpp"
#include "simulation/SimulationTypes.hpp"

#include <cstdint>
#include <cstddef>
#include <array>
#include <bitset>
#include <functional>
#include <type_traits>

namespace core {

// Bring simulation vector types into core namespace for convenient usage
using Vec3 = simulation::Vec3;
using Vec2 = simulation::Vec2;

// -----------------------------------------------------------------------------
// 1. Opaque, Generational Entity Identity
// -----------------------------------------------------------------------------
struct EntityId {
    static constexpr uint32_t INVALID_INDEX = 0xFFFFFFFFu;

    uint32_t index{INVALID_INDEX};
    uint32_t generation{0};

    [[nodiscard]] constexpr bool IsValid() const noexcept {
        return index != INVALID_INDEX;
    }

    constexpr bool operator==(const EntityId& other) const noexcept = default;
};

// -----------------------------------------------------------------------------
// 2. Component Definitions (Plain Old Data)
// -----------------------------------------------------------------------------

/// World position and Euler rotation (Pitch, Yaw, Roll in degrees)
struct TransformComponent {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 eulerAngles{0.0f, 0.0f, 0.0f};
};

/// Designated team spawn location
namespace TeamId {
    inline constexpr uint8_t Defender  = 0;
    inline constexpr uint8_t Attacker  = 1;
    inline constexpr uint8_t Spectator = 2;
}

struct SpawnPointComponent {
    uint8_t teamId{TeamId::Defender};
};

/// Axis-aligned trigger volume (e.g. Bomb Site, Buy Zone)
namespace TriggerType {
    inline constexpr uint32_t None       = 0;
    inline constexpr uint32_t BombSiteA  = 1;
    inline constexpr uint32_t BombSiteB  = 2;
    inline constexpr uint32_t BuyZone    = 3;
    inline constexpr uint32_t Extraction = 4;
}

struct TriggerVolumeComponent {
    Vec3     halfExtents{0.0f, 0.0f, 0.0f};
    uint32_t triggerType{TriggerType::None};
};

/// Interactive world pickup (weapons, equipment, ammo)
namespace PickupType {
    inline constexpr uint32_t None          = 0;
    inline constexpr uint32_t WeaponRifle   = 1;
    inline constexpr uint32_t WeaponPistol  = 2;
    inline constexpr uint32_t WeaponSniper  = 3;
    inline constexpr uint32_t WeaponShotgun = 4;
    inline constexpr uint32_t AmmoBox       = 5;
    inline constexpr uint32_t ArmorVest     = 6;
    inline constexpr uint32_t DefusalKit    = 7;
}

struct PickupComponent {
    uint32_t itemType{PickupType::None};
    bool     isActive{true};
};

/// Static environment mesh & texture renderable markers
struct StaticPropComponent {
    ResourceHandle meshHandle{};
    ResourceHandle textureHandle{};
};

/// Interactive map door
struct DoorComponent {
    float    openAngle{90.0f};
    float    currentAngle{0.0f};
    bool     isOpen{false};
    uint32_t doorId{0};
};

// -----------------------------------------------------------------------------
// Component Type Traits & Bitmask Mapping
// -----------------------------------------------------------------------------
inline constexpr size_t MAX_COMPONENTS = 8;
using ComponentMask = std::bitset<MAX_COMPONENTS>;

template <typename T>
struct ComponentTrait;

template <>
struct ComponentTrait<TransformComponent> {
    static constexpr size_t Index = 0;
};

template <>
struct ComponentTrait<SpawnPointComponent> {
    static constexpr size_t Index = 1;
};

template <>
struct ComponentTrait<TriggerVolumeComponent> {
    static constexpr size_t Index = 2;
};

template <>
struct ComponentTrait<PickupComponent> {
    static constexpr size_t Index = 3;
};

template <>
struct ComponentTrait<StaticPropComponent> {
    static constexpr size_t Index = 4;
};

template <>
struct ComponentTrait<DoorComponent> {
    static constexpr size_t Index = 5;
};

// -----------------------------------------------------------------------------
// 3. Shared Entity Registry
// -----------------------------------------------------------------------------
class EntityRegistry {
public:
    static constexpr uint32_t MAX_ENTITIES = 1024;

    EntityRegistry() noexcept;
    ~EntityRegistry() noexcept = default;

    // Non-copyable, movable
    EntityRegistry(const EntityRegistry&) = delete;
    EntityRegistry& operator=(const EntityRegistry&) = delete;
    EntityRegistry(EntityRegistry&&) noexcept = default;
    EntityRegistry& operator=(EntityRegistry&&) noexcept = default;

    /// Allocates an entity from the pool. Returns invalid EntityId if exhausted.
    [[nodiscard]] EntityId CreateEntity() noexcept;

    /// Destroys the entity, resets its components, and increments slot generation.
    void DestroyEntity(EntityId id) noexcept;

    /// Returns true if the entity handle is currently valid and active.
    [[nodiscard]] bool IsValid(EntityId id) const noexcept;

    /// Destroys all active entities and invalidates all existing handles.
    void Clear() noexcept;

    /// Returns the number of currently active entities.
    [[nodiscard]] uint32_t GetActiveEntityCount() const noexcept;

    // -------------------------------------------------------------------------
    // Component Management API
    // -------------------------------------------------------------------------

    /// Adds component T to the entity. Returns pointer to newly created component, or nullptr if id is invalid.
    template <typename T>
    T* AddComponent(EntityId id) noexcept {
        if (!IsValid(id)) {
            return nullptr;
        }
        constexpr size_t compIdx = ComponentTrait<T>::Index;
        m_componentMasks[id.index].set(compIdx);
        auto& arr = GetComponentArray<T>();
        arr[id.index] = T{};
        return &arr[id.index];
    }

    /// Emplaces component T with arguments.
    template <typename T, typename... Args>
    T* EmplaceComponent(EntityId id, Args&&... args) noexcept {
        if (!IsValid(id)) {
            return nullptr;
        }
        constexpr size_t compIdx = ComponentTrait<T>::Index;
        m_componentMasks[id.index].set(compIdx);
        auto& arr = GetComponentArray<T>();
        arr[id.index] = T{ std::forward<Args>(args)... };
        return &arr[id.index];
    }

    /// Retrieves pointer to component T, or nullptr if entity lacks it.
    template <typename T>
    [[nodiscard]] T* GetComponent(EntityId id) noexcept {
        if (!HasComponent<T>(id)) {
            return nullptr;
        }
        return &GetComponentArray<T>()[id.index];
    }

    /// Retrieves const pointer to component T, or nullptr if entity lacks it.
    template <typename T>
    [[nodiscard]] const T* GetComponent(EntityId id) const noexcept {
        if (!HasComponent<T>(id)) {
            return nullptr;
        }
        return &GetComponentArray<T>()[id.index];
    }

    /// Removes component T from the entity.
    template <typename T>
    void RemoveComponent(EntityId id) noexcept {
        if (!IsValid(id)) {
            return;
        }
        constexpr size_t compIdx = ComponentTrait<T>::Index;
        m_componentMasks[id.index].reset(compIdx);
    }

    /// Checks if the entity has component T.
    template <typename T>
    [[nodiscard]] bool HasComponent(EntityId id) const noexcept {
        if (!IsValid(id)) {
            return false;
        }
        constexpr size_t compIdx = ComponentTrait<T>::Index;
        return m_componentMasks[id.index].test(compIdx);
    }

    // -------------------------------------------------------------------------
    // Deterministic Iteration (Ascending EntityId.index order, zero heap allocation)
    // -------------------------------------------------------------------------

    /// Iterates through all entities possessing component T in strictly ascending index order.
    template <typename T>
    void ForEach(std::function<void(EntityId, T&)> fn) {
        if (!fn) return;
        constexpr size_t compIdx = ComponentTrait<T>::Index;
        auto& arr = GetComponentArray<T>();
        for (uint32_t i = 0; i < m_highWaterMark; ++i) {
            if (m_active[i] && m_componentMasks[i].test(compIdx)) {
                fn(EntityId{ i, m_generations[i] }, arr[i]);
            }
        }
    }

    /// Const version of ForEach for read-only inspection.
    template <typename T>
    void ForEach(std::function<void(EntityId, const T&)> fn) const {
        if (!fn) return;
        constexpr size_t compIdx = ComponentTrait<T>::Index;
        const auto& arr = GetComponentArray<T>();
        for (uint32_t i = 0; i < m_highWaterMark; ++i) {
            if (m_active[i] && m_componentMasks[i].test(compIdx)) {
                fn(EntityId{ i, m_generations[i] }, arr[i]);
            }
        }
    }

private:
    // Internal type-indexed parallel array accessors
    template <typename T>
    [[nodiscard]] auto& GetComponentArray() noexcept {
        if constexpr (std::is_same_v<T, TransformComponent>) return m_transforms;
        else if constexpr (std::is_same_v<T, SpawnPointComponent>) return m_spawnPoints;
        else if constexpr (std::is_same_v<T, TriggerVolumeComponent>) return m_triggerVolumes;
        else if constexpr (std::is_same_v<T, PickupComponent>) return m_pickups;
        else if constexpr (std::is_same_v<T, StaticPropComponent>) return m_staticProps;
        else if constexpr (std::is_same_v<T, DoorComponent>) return m_doors;
    }

    template <typename T>
    [[nodiscard]] const auto& GetComponentArray() const noexcept {
        if constexpr (std::is_same_v<T, TransformComponent>) return m_transforms;
        else if constexpr (std::is_same_v<T, SpawnPointComponent>) return m_spawnPoints;
        else if constexpr (std::is_same_v<T, TriggerVolumeComponent>) return m_triggerVolumes;
        else if constexpr (std::is_same_v<T, PickupComponent>) return m_pickups;
        else if constexpr (std::is_same_v<T, StaticPropComponent>) return m_staticProps;
        else if constexpr (std::is_same_v<T, DoorComponent>) return m_doors;
    }

    // Entity lifecycle tracking
    std::array<uint32_t, MAX_ENTITIES>      m_generations{};
    std::array<bool, MAX_ENTITIES>          m_active{};
    std::array<ComponentMask, MAX_ENTITIES> m_componentMasks{};

    // Free slot management
    std::array<uint32_t, MAX_ENTITIES>      m_freeList{};
    uint32_t                                m_freeListCount{0};
    uint32_t                                m_activeCount{0};
    uint32_t                                m_highWaterMark{0};

    // Component parallel flat arrays
    std::array<TransformComponent, MAX_ENTITIES>     m_transforms{};
    std::array<SpawnPointComponent, MAX_ENTITIES>    m_spawnPoints{};
    std::array<TriggerVolumeComponent, MAX_ENTITIES> m_triggerVolumes{};
    std::array<PickupComponent, MAX_ENTITIES>        m_pickups{};
    std::array<StaticPropComponent, MAX_ENTITIES>    m_staticProps{};
    std::array<DoorComponent, MAX_ENTITIES>          m_doors{};
};

} // namespace core

// -----------------------------------------------------------------------------
// std::hash Specialization for core::EntityId
// -----------------------------------------------------------------------------
template <>
struct std::hash<core::EntityId> {
    size_t operator()(const core::EntityId& id) const noexcept {
        return (static_cast<size_t>(id.index) << 32) ^ static_cast<size_t>(id.generation);
    }
};
