#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>

namespace core {

// -----------------------------------------------------------------------------
// Engine Runtime Vertex Format (16-byte aligned, identical to MeshBuffer::Vertex)
// -----------------------------------------------------------------------------
struct alignas(16) Vertex {
    float    pos[3]{0.0f, 0.0f, 0.0f};    // Local 3D coordinate (x, y, z)
    float    normal[3]{0.0f, 1.0f, 0.0f}; // Surface normal vector (nx, ny, nz)
    float    uv[2]{0.0f, 0.0f};           // Primary Diffuse Texture coordinates (u, v)
    uint32_t color{0xFFFFFFFFu};          // Packed 8-8-8-8 RGBA (little-endian: R in LSB, A in MSB)
    float    uv2[2]{0.0f, 0.0f};          // Secondary / Normal Map coordinates (u, v)
};

// -----------------------------------------------------------------------------
// Imported Mesh Payload
// -----------------------------------------------------------------------------
struct ImportedMesh {
    std::vector<Vertex>   vertices{};           // Engine Vertex format
    std::vector<uint32_t> indices{};            // 32-bit index stream
    std::string           diffuseTexturePath{}; // Relative path if referenced, empty if none/embedded
    uint32_t              textureWidth{0};      // Decoded texture width in pixels
    uint32_t              textureHeight{0};     // Decoded texture height in pixels
    std::vector<uint8_t>  texturePixels{};      // Decoded 32-bit RGBA pixel payload
    bool                  success{false};       // True if successfully imported
    std::string           errorMessage{};       // Error details if success is false
};

// -----------------------------------------------------------------------------
// Imported Multi-Material Model Payload
// -----------------------------------------------------------------------------
struct ImportedSubmesh {
    std::vector<Vertex>   vertices{};            // Engine Vertex format
    std::vector<uint32_t> indices{};             // 32-bit index stream
    std::string           diffuseTexturePath{};  // Relative path if referenced, empty if none/embedded
    uint32_t              textureWidth{0};       // Decoded diffuse texture width in pixels
    uint32_t              textureHeight{0};      // Decoded diffuse texture height in pixels
    std::vector<uint8_t>  texturePixels{};       // Decoded 32-bit RGBA pixel payload
    std::string           normalTexturePath{};   // Relative path to normal map if referenced
    uint32_t              normalTextureWidth{0}; // Decoded normal map width in pixels
    uint32_t              normalTextureHeight{0};// Decoded normal map height in pixels
    std::vector<uint8_t>  normalTexturePixels{}; // Decoded 32-bit RGBA normal map pixel payload
    bool                  hasAlpha{false};       // True if material has alpha mask / blend
};

struct ImportedModel {
    std::vector<ImportedSubmesh> submeshes{};   // Primitives grouped by unique texture / material
    bool                         success{false}; // True if successfully imported
    std::string                  errorMessage{}; // Error details if success is false
};

/// Imports the first mesh primitive from a binary glTF 2.0 (.glb) file.
/// Decodes positions, normals, UVs, indices, and resolves the base color texture path.
[[nodiscard]] ImportedMesh ImportGltfMesh(const std::string& glbPath, float scale = 1.0f);

/// Imports ALL meshes and primitives from a binary glTF 2.0 (.glb) file,
/// combining them into a single continuous vertex and index buffer.
[[nodiscard]] ImportedMesh ImportGltfMeshAll(const std::string& glbPath, float scale = 1.0f);

/// Imports ALL meshes and primitives from a binary glTF 2.0 (.glb) file,
/// grouping primitives into distinct submeshes by their material texture.
[[nodiscard]] ImportedModel ImportGltfModel(const std::string& glbPath, float scale = 1.0f);

} // namespace core
