#pragma once
// High-performance glTF / GLB loader using cgltf. Bakes node transforms
// into world-space vertices and emits collision-ready triangle soups.

#include <cstdint>
#include <string>
#include <vector>
#include <span>

namespace core {

struct Vertex {
    float pos[3]{0, 0, 0};
    float normal[3]{0, 1, 0};
    float uv[2]{0, 0};
    uint32_t color{0xFFFFFFFFu};
};

struct ImageData { std::vector<uint8_t> rgba; int width = 0, height = 0; };

// One draw call worth of geometry (all primitives sharing a material, world-space).
struct MeshChunk {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    float color[4]{1, 1, 1, 1};
    int   imageIndex = -1;          // index into LoadedModel::images, -1 = untextured
    bool  hasAlpha = false;
};

struct LoadedModel {
    std::vector<MeshChunk> renderChunks;
    std::vector<ImageData> images;

    // World-space triangle soup for physics (feed straight into your Jolt MeshShape builder).
    std::vector<float>    colPositions;   // xyz xyz xyz ...
    std::vector<uint32_t> colIndices;

    float boundsMin[3]{0, 0, 0}, boundsMax[3]{0, 0, 0};
    bool  hasSpawn = false;
    float spawn[3]{0, 0, 0};
};

struct CharacterMeshPart {
    std::string           name;
    uint8_t               boneId{0};      // Maps to simulation::HitboxBone
    std::vector<float>    vertices;       // x, y, z model-space coordinates (normalized to 1.80m height)
    std::vector<uint32_t> indices;        // Triangle indices (3 per triangle)
    std::vector<uint32_t> wireframeEdges; // Unique vertex index pairs (i0, i1) for zero-duplicate wireframe lines
    float                 boundsMin[3]{0, 0, 0};
    float                 boundsMax[3]{0, 0, 0};
};

struct CharacterMeshSet {
    std::vector<CharacterMeshPart> parts;
    float                          characterScale{1.0f};
    bool                           loaded{false};
};

struct CharacterRenderModel {
    LoadedModel bodyModel;
    LoadedModel headModel;
    bool        hasSeparateHead{false};
};

// Node name prefixes (case-insensitive), same convention as before:
//   COL_*   -> collision only, not rendered
//   NOCOL_* -> rendered only, no collision
//   spawn*  -> empty node marking player spawn
[[nodiscard]] bool LoadGlb(const std::string& path, LoadedModel& out);
[[nodiscard]] bool LoadGlbFromMemory(std::span<const uint8_t> buffer, LoadedModel& out, const std::string& baseDir = "");

/// Extracts distinct sub-meshes and individual triangle geometry from character.glb
/// categorizing parts (head, body, hands/arms, legs/feet) for true per-triangle collision.
[[nodiscard]] bool LoadCharacterMeshes(const std::string& path, CharacterMeshSet& out);
[[nodiscard]] bool LoadCharacterMeshesFromMemory(std::span<const uint8_t> buffer, CharacterMeshSet& out);

/// Loads character model split into head and body render models for real-time head pitch articulation.
[[nodiscard]] bool LoadCharacterRenderModel(const std::string& path, CharacterRenderModel& out);
[[nodiscard]] bool LoadCharacterRenderModelFromMemory(std::span<const uint8_t> buffer, CharacterRenderModel& out);

// -----------------------------------------------------------------------------
// Pre-Baked Binary Model & Hitbox Serializers / Deserializers
// -----------------------------------------------------------------------------
[[nodiscard]] bool SaveModelToBinary(const std::string& outPath, const LoadedModel& model);
[[nodiscard]] bool LoadModelFromBinary(const std::string& path, LoadedModel& out);
[[nodiscard]] bool LoadModelFromBinaryMemory(std::span<const uint8_t> buffer, LoadedModel& out);

[[nodiscard]] bool SaveCharacterMeshesToBinary(const std::string& outPath, const CharacterMeshSet& set);
[[nodiscard]] bool LoadCharacterMeshesFromBinary(const std::string& path, CharacterMeshSet& out);
[[nodiscard]] bool LoadCharacterMeshesFromBinaryMemory(std::span<const uint8_t> buffer, CharacterMeshSet& out);

} // namespace core
