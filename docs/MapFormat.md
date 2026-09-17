# Tactical Shooter Engine - Map File Format Specification

**Document Version**: 1.0.0  
**Format Version**: `1`  
**Target Systems**: Client (Renderer + Simulation + Audio), Dedicated Server (Headless Simulation + Networking)

---

## 1. Overview & Architecture

The Tactical Shooter map system uses a **decoupled, hybrid layout**:
1. **Map Manifest (`.json`)**: A human-readable, version-controlled JSON descriptor defining level metadata, entity placement (spawns, bomb sites, buy zones, weapon pickups, static props), and relative paths to geometry.
2. **Static Collision Geometry (`.geom`)**: A high-performance, compact binary file storing unindexed or indexed 3D triangle geometry used directly by the server and client physics worlds ([CollisionWorld](file:///c:/Users/PC/Desktop/TacticalShooterGame/src/simulation/CollisionWorld.hpp)) for kinematic player sweeps and hitscan bullet collision.
3. **Visual Renderable Meshes (`.glb`)**: High-fidelity visual assets referenced by `static_prop` entities, loaded asynchronously by the client's [ResourceManager](file:///c:/Users/PC/Desktop/TacticalShooterGame/src/core/ResourceManager.hpp) and [GltfImporter](file:///c:/Users/PC/Desktop/TacticalShooterGame/src/core/GltfImporter.hpp).

This separation ensures:
- **Headless Server Independence**: The dedicated server never parses renderable models or allocates GPU textures; it parses only the manifest and binary collision mesh.
- **Deterministic Entity Allocation**: Entities in the manifest are spawned in exact file order, guaranteeing identical [EntityId](file:///c:/Users/PC/Desktop/TacticalShooterGame/src/core/EntityRegistry.hpp) indices on both server and client.
- **Fast Iteration**: Level designers can tweak spawn locations, trigger volume extents, and item placements directly in JSON without recompiling binaries.

---

## 2. Map Manifest Specification (`.json`)

Map manifests are encoded in UTF-8 JSON.

### 2.1 Top-Level Schema

| Field | Type | Required | Description |
| :--- | :--- | :--- | :--- |
| `version` | `uint32` | Yes | Map format version. Currently must be `1`. |
| `mapName` | `string` | Yes | Display name / identifier of the map (e.g. `"de_tactical"`). |
| `staticGeometry` | `string` | Yes | Path to the collision binary mesh (`.geom`), resolved relative to the `.json` file's directory. |
| `entities` | `array` | Yes | Ordered array of entity definition objects. |

### 2.2 Common Entity Fields

Every entry inside the `"entities"` array must contain the following common properties:

| Field | Type | Description |
| :--- | :--- | :--- |
| `type` | `string` | Entity category: `"spawn_point"`, `"trigger_volume"`, `"pickup"`, or `"static_prop"`. |
| `position` | `[float, float, float]` | 3D world space coordinate `[X, Y, Z]` in meters. |
| `rotation` | `[float, float, float]` | Euler rotation `[Pitch, Yaw, Roll]` in degrees. |

---

## 3. Entity Types & Component Mapping

Entities in the JSON map file map directly to POD components in the [EntityRegistry](file:///c:/Users/PC/Desktop/TacticalShooterGame/src/core/EntityRegistry.hpp):

### 3.1 `spawn_point`
Defines designated team player spawn positions.

```json
{
  "type": "spawn_point",
  "position": [-12.5, 5.0, 0.0],
  "rotation": [0.0, 90.0, 0.0],
  "team": 0
}
```
- **Component Added**: `SpawnPointComponent`
- **Fields**:
  - `team` (`uint8`): `0` = Defender (Counter-Terrorist), `1` = Attacker (Terrorist), `2` = Spectator.

### 3.2 `trigger_volume`
Defines axis-aligned bounding volumes for game mode objectives and zones.

```json
{
  "type": "trigger_volume",
  "position": [24.0, 18.0, 1.0],
  "rotation": [0.0, 0.0, 0.0],
  "triggerType": "bomb_site_a",
  "halfExtents": [6.0, 6.0, 2.5]
}
```
- **Component Added**: `TriggerVolumeComponent`
- **Fields**:
  - `triggerType` (`string`):
    - `"bomb_site_a"` $\rightarrow$ `TriggerType::BombSiteA` (ID 1)
    - `"bomb_site_b"` $\rightarrow$ `TriggerType::BombSiteB` (ID 2)
    - `"buy_zone_team0"` / `"buy_zone_defender"` $\rightarrow$ `TriggerType::BuyZone` (ID 3)
    - `"buy_zone_team1"` / `"buy_zone_attacker"` $\rightarrow$ `TriggerType::BuyZone` (ID 3)
    - `"extraction"` $\rightarrow$ `TriggerType::Extraction` (ID 4)
  - `halfExtents` (`[float, float, float]`): Half-box dimensions `[hx, hy, hz]` in meters.

### 3.3 `pickup`
Defines interactive world items (ground weapons, ammo caches, armor, defusal kits).

```json
{
  "type": "pickup",
  "position": [2.0, 0.5, 0.25],
  "rotation": [0.0, 45.0, 0.0],
  "itemType": "weapon_rifle",
  "active": true
}
```
- **Component Added**: `PickupComponent`
- **Fields**:
  - `itemType` (`string`):
    - `"weapon_rifle"` / `"rifle"` $\rightarrow$ `PickupType::WeaponRifle` (ID 1)
    - `"weapon_pistol"` / `"pistol"` $\rightarrow$ `PickupType::WeaponPistol` (ID 2)
    - `"weapon_sniper"` / `"sniper"` $\rightarrow$ `PickupType::WeaponSniper` (ID 3)
    - `"weapon_shotgun"` / `"shotgun"` $\rightarrow$ `PickupType::WeaponShotgun` (ID 4)
    - `"ammo"` / `"ammo_box"` $\rightarrow$ `PickupType::AmmoBox` (ID 5)
    - `"armor"` / `"armor_vest"` $\rightarrow$ `PickupType::ArmorVest` (ID 6)
    - `"defusal_kit"` / `"defuser"` $\rightarrow$ `PickupType::DefusalKit` (ID 7)
  - `active` (`bool`): Initial pickup availability state.

### 3.4 `static_prop`
Defines world decorative or tactical cover geometry (crates, barrels, barriers).

```json
{
  "type": "static_prop",
  "position": [10.0, -4.0, 0.0],
  "rotation": [0.0, 30.0, 0.0],
  "mesh": "assets/models/crates/military_crate.glb",
  "texture": "assets/models/crates/military_crate_diffuse.png"
}
```
- **Component Added**: `StaticPropComponent`
- **Fields**:
  - `mesh` (`string`): Path to visual 3D asset (e.g. `.glb` or `.obj`).
  - `texture` (`string`, optional): Path to override diffuse texture. If omitted or empty, the base color texture specified in the `.glb` will be used automatically.

---

## 4. Static Geometry Binary Format (`.geom`)

Collision meshes are packed in a dense, unpadded binary file layout for instant streaming directly into Jolt Physics.

### 4.1 Header Layout (16 bytes, Little-Endian)

```c
#pragma pack(push, 1)
struct GeometryFileHeader {
    char     magic[4];     // Magic identifier: "TSGM" (0x4D475354)
    uint32_t version;      // Format version (must equal 1)
    uint32_t vertexCount;  // Total number of 3D vertices
    uint32_t indexCount;   // Total number of 32-bit indices (must be divisible by 3)
};
#pragma pack(pop)
```

### 4.2 Body Layout

Immediately following the 16-byte header:
1. **Vertex Buffer**: Array of `vertexCount * 3` single-precision IEEE 754 floats ($12 \times \text{vertexCount}$ bytes).
   - Sequentially stores `[x0, y0, z0, x1, y1, z1, ...]`.
2. **Index Buffer**: Array of `indexCount` unsigned 32-bit integers ($4 \times \text{indexCount}$ bytes).
   - Sequentially stores triangle index triplets `[t0_v0, t0_v1, t0_v2, t1_v0, ...]`.

### 4.3 Total File Size Formula

$$\text{Expected Size} = 16 + (\text{vertexCount} \times 12) + (\text{indexCount} \times 4)$$

Files not matching this exact size are rejected as malformed or truncated.

---

## 5. Complete Example: `assets/maps/de_tactical.json`

```json
{
  "version": 1,
  "mapName": "de_tactical",
  "staticGeometry": "de_tactical.geom",
  "entities": [
    {
      "type": "spawn_point",
      "position": [-20.0, 0.0, 1.0],
      "rotation": [0.0, 90.0, 0.0],
      "team": 0
    },
    {
      "type": "spawn_point",
      "position": [20.0, 0.0, 1.0],
      "rotation": [0.0, 270.0, 0.0],
      "team": 1
    },
    {
      "type": "trigger_volume",
      "position": [-5.0, 15.0, 1.0],
      "rotation": [0.0, 0.0, 0.0],
      "triggerType": "bomb_site_a",
      "halfExtents": [4.0, 4.0, 2.0]
    },
    {
      "type": "trigger_volume",
      "position": [5.0, -15.0, 1.0],
      "rotation": [0.0, 0.0, 0.0],
      "triggerType": "bomb_site_b",
      "halfExtents": [4.0, 4.0, 2.0]
    },
    {
      "type": "pickup",
      "position": [0.0, 0.0, 0.5],
      "rotation": [0.0, 0.0, 0.0],
      "itemType": "weapon_rifle",
      "active": true
    },
    {
      "type": "static_prop",
      "position": [-3.0, 8.0, 0.0],
      "rotation": [0.0, 15.0, 0.0],
      "mesh": "assets/models/props/tactical_crate.glb",
      "texture": ""
    }
  ]
}
```

---

## 6. Execution Flow (Server vs Client)

```mermaid
sequenceDiagram
    participant M as MapLoader
    participant F as File System
    participant P as CollisionWorld (Jolt)
    participant E as EntityRegistry (ECS)
    participant R as ResourceManager (Vulkan/VMA)

    Note over M: LoadMapServer / LoadMapClient
    M->>F: Read & validate map JSON
    M->>F: Read & validate static geometry binary (.geom)
    M->>P: LoadStaticMesh(verts, indices)
    
    loop Each entity in JSON (file order)
        M->>E: CreateEntity()
        M->>E: AddComponent<TransformComponent>()
        alt type == spawn_point
            M->>E: AddComponent<SpawnPointComponent>()
        else type == trigger_volume
            M->>E: AddComponent<TriggerVolumeComponent>()
        else type == pickup
            M->>E: AddComponent<PickupComponent>()
        else type == static_prop
            M->>E: AddComponent<StaticPropComponent>()
            opt Client Mode (ResourceManager present)
                M->>R: LoadMesh(prop.mesh)
                M->>R: LoadTexture(prop.texture)
            end
        end
    end
```
