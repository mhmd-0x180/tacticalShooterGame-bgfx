#pragma once

#include <cstdint>
#include <string_view>

namespace core {

// -----------------------------------------------------------------------------
// Magic Headers for Binary Models & Hitbox Mesh Cache
// -----------------------------------------------------------------------------
// 0x4C444D54 == 'T' | ('M' << 8) | ('D' << 16) | ('L' << 24) ("TMDL" in ASCII little-endian)
inline constexpr uint32_t MODEL_MAGIC   = 0x4C444D54;
inline constexpr uint32_t MODEL_VERSION = 1;

// 0x54494854 == 'T' | ('H' << 8) | ('I' << 16) | ('T' << 24) ("THIT" in ASCII little-endian)
inline constexpr uint32_t HITBOX_MAGIC   = 0x54494854;
inline constexpr uint32_t HITBOX_VERSION = 1;

#pragma pack(push, 1)

/// Header for single Baked Binary Model (.tmdl)
struct ModelBinaryHeader {
    uint32_t magic;              // MODEL_MAGIC ("TMDL")
    uint32_t version;            // MODEL_VERSION (1)
    float    boundsMin[3];
    float    boundsMax[3];
    float    spawn[3];
    uint8_t  hasSpawn;
    uint8_t  padding[3];

    uint32_t chunkCount;
    uint32_t imageCount;
    uint32_t colPositionsCount;  // float count
    uint32_t colIndicesCount;

    uint64_t chunkDataOffset;
    uint64_t chunkDataSize;

    uint64_t imageDataOffset;
    uint64_t imageDataSize;

    uint64_t colPositionsOffset;
    uint64_t colPositionsSize;

    uint64_t colIndicesOffset;
    uint64_t colIndicesSize;
};

/// Per-chunk descriptor in .tmdl
struct ModelChunkHeader {
    uint32_t vertexCount;
    uint32_t indexCount;
    float    color[4];
    int32_t  imageIndex;
    uint8_t  hasAlpha;
    uint8_t  padding[3];
};

/// Header for Baked Hitbox Mesh Cache (.thit)
struct HitboxBinaryHeader {
    uint32_t magic;              // HITBOX_MAGIC ("THIT")
    uint32_t version;            // HITBOX_VERSION (1)
    float    characterScale;
    uint32_t partCount;
    uint64_t dataOffset;
    uint64_t dataSize;
};

struct HitboxPartHeader {
    char     name[64];
    uint8_t  boneId;
    uint8_t  padding[3];
    float    boundsMin[3];
    float    boundsMax[3];
    uint32_t vertexFloatCount;
    uint32_t indexCount;
    uint32_t wireframeEdgeCount;
};

#pragma pack(pop)

static_assert(sizeof(ModelBinaryHeader) == 128, "ModelBinaryHeader packing mismatch");
static_assert(sizeof(ModelChunkHeader) == 32, "ModelChunkHeader packing mismatch");
static_assert(sizeof(HitboxBinaryHeader) == 32, "HitboxBinaryHeader packing mismatch");
static_assert(sizeof(HitboxPartHeader) == 104, "HitboxPartHeader packing mismatch");

} // namespace core
