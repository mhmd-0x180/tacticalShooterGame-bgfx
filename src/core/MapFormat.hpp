#pragma once

#include <cstdint>
#include <string_view>

namespace core {

// -----------------------------------------------------------------------------
// Magic Header & Format Version
// -----------------------------------------------------------------------------
// 0x4D434154 == 'T' | ('A' << 8) | ('C' << 16) | ('M' << 24) ("TACM" in ASCII little-endian)
inline constexpr uint32_t MAP_MAGIC   = 0x4D434154;
inline constexpr uint32_t MAP_VERSION = 1;

// -----------------------------------------------------------------------------
// Surface Material Classification (for Ballistics, Decals, & Audio Footsteps)
// -----------------------------------------------------------------------------
enum class SurfaceMaterial : uint8_t {
    Default  = 0,
    Concrete = 1,
    Wood     = 2,
    Metal    = 3,
    Dirt     = 4,
    Glass    = 5,
    Flesh    = 6
};

[[nodiscard]] constexpr std::string_view ToString(SurfaceMaterial mat) noexcept {
    switch (mat) {
        case SurfaceMaterial::Concrete: return "Concrete";
        case SurfaceMaterial::Wood:     return "Wood";
        case SurfaceMaterial::Metal:    return "Metal";
        case SurfaceMaterial::Dirt:     return "Dirt";
        case SurfaceMaterial::Glass:    return "Glass";
        case SurfaceMaterial::Flesh:    return "Flesh";
        case SurfaceMaterial::Default:
        default:                        return "Default";
    }
}

// -----------------------------------------------------------------------------
// Packed Binary Struct Specifications (Strict Alignment, Zero-Copy GPU/CPU Layouts)
// -----------------------------------------------------------------------------
#pragma pack(push, 1)

/// Visual vertex strictly matching bgfx::VertexLayout (Position: 3x Float, Normal: 3x Float, UV0: 2x Float)
/// Stride: 32 bytes (Power-of-two, cache-line friendly)
struct MapVertex {
    float position[3]; // X, Y, Z world space (Right-Handed, Z-Up, Y-Forward)
    float normal[3];   // Nx, Ny, Nz (Normalized direction)
    float uv[2];       // U, V texture coordinates (UV0)
};

/// Submesh draw batch descriptor for efficient frustum culling and minimal state changes
struct DrawBatch {
    uint32_t startIndex;      // Starting element offset in global index buffer
    uint32_t indexCount;      // Number of indices to draw
    uint32_t vertexOffset;    // Base vertex offset in global vertex buffer
    uint32_t materialIndex;   // Material index referencing MaterialEntry table
    float    minBounds[3];    // Submesh local AABB min (X, Y, Z)
    float    maxBounds[3];    // Submesh local AABB max (X, Y, Z)
};

/// Material descriptor with texture bindings and physical surface response properties
struct MaterialEntry {
    char     name[64];            // Material identifier name
    char     diffuseTexture[128]; // Relative path to diffuse/albedo texture file
    float    baseColor[4];        // RGBA tint factor (default 1.0, 1.0, 1.0, 1.0)
    float    metallicFactor;      // PBR metallic factor (0.0 to 1.0)
    float    roughnessFactor;     // PBR roughness factor (0.0 to 1.0)
    uint8_t  surfaceType;         // Maps to SurfaceMaterial enum
    uint8_t  hasAlpha;            // 0 = Opaque, 1 = Alpha Mask / Blended
    uint8_t  padding[2];          // 4-byte boundary padding
};

/// Player spawn location with team assignment and facing yaw
struct SpawnPoint {
    float    position[3];         // X, Y, Z world space
    float    yaw;                 // Facing direction in degrees
    uint8_t  team;                // 0 = Defender (CT), 1 = Attacker (T)
    uint8_t  padding[3];          // 4-byte boundary padding
};

/// Bomb plant site or objective trigger volume AABB
struct BombSiteVolume {
    char     siteName[32];        // E.g. "Site_A", "Site_B"
    float    minBounds[3];        // Axis-aligned bounding box min (X, Y, Z)
    float    maxBounds[3];        // Axis-aligned bounding box max (X, Y, Z)
    uint8_t  siteId;              // 0 = Site A, 1 = Site B
    uint8_t  padding[3];          // 4-byte boundary padding
};

/// Map Header: 128-byte header storing format metadata, bounding boxes, element counts,
/// and direct byte offsets + sizes into the binary payload for instant zero-copy seeking.
struct MapHeader {
    uint32_t magic;               // 0x4D434154 ("TACM")
    uint32_t version;             // MAP_VERSION (1)
    char     mapName[64];         // Human-readable map name (null-terminated)

    // Global map bounding box enclosing all visual geometry
    float    minBounds[3];
    float    maxBounds[3];

    // Element counts
    uint32_t vertexCount;
    uint32_t indexCount;
    uint32_t batchCount;
    uint32_t materialCount;
    uint32_t spawnPointCount;
    uint32_t bombSiteCount;

    // File Offsets & Payload Sizes (Bytes)
    uint64_t vertexDataOffset;    // Offset to MapVertex array
    uint64_t vertexDataSize;      // vertexCount * sizeof(MapVertex)

    uint64_t indexDataOffset;     // Offset to uint32_t index array
    uint64_t indexDataSize;       // indexCount * sizeof(uint32_t)

    uint64_t batchDataOffset;     // Offset to DrawBatch array
    uint64_t batchDataSize;       // batchCount * sizeof(DrawBatch)

    uint64_t materialDataOffset;  // Offset to MaterialEntry array
    uint64_t materialDataSize;    // materialCount * sizeof(MaterialEntry)

    uint64_t spawnDataOffset;     // Offset to SpawnPoint array
    uint64_t spawnDataSize;       // spawnPointCount * sizeof(SpawnPoint)

    uint64_t bombSiteDataOffset;  // Offset to BombSiteVolume array
    uint64_t bombSiteDataSize;    // bombSiteCount * sizeof(BombSiteVolume)

    uint64_t physicsDataOffset;   // Offset to cooked Jolt Physics BVH stream
    uint64_t physicsDataSize;     // Size of Jolt native binary state
};

#pragma pack(pop)

// Static assertions ensuring binary layout integrity
static_assert(sizeof(MapVertex) == 32, "MapVertex must be exactly 32 bytes for bgfx layout compatibility");
static_assert(sizeof(DrawBatch) == 40, "DrawBatch layout mismatch");
static_assert(sizeof(SpawnPoint) == 20, "SpawnPoint layout mismatch");
static_assert(sizeof(BombSiteVolume) == 60, "BombSiteVolume layout mismatch");

} // namespace core
