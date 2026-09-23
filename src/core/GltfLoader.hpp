#pragma once
// Replaces GltfImporter.hpp. Same cgltf backend, but bakes node world transforms
// into the vertices at import time and also emits collision-ready triangle soup,
// so LoadMapClient/LoadMapServer no longer need a separate .geom bake step for
// anything driven straight off the .glb (props still fine via your existing path).

#include <cstdint>
#include <string>
#include <vector>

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

// Node name prefixes (case-insensitive), same convention as before:
//   COL_*   -> collision only, not rendered
//   NOCOL_* -> rendered only, no collision
//   spawn*  -> empty node marking player spawn
//   other   -> rendered AND collidable
[[nodiscard]] bool LoadGlb(const std::string& path, LoadedModel& out);

} // namespace core
