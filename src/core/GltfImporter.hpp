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
    float    uv[2]{0.0f, 0.0f};           // Texture coordinates (u, v)
    uint32_t color{0xFFFFFFFFu};          // Packed 8-8-8-8 RGBA (little-endian: R in LSB, A in MSB)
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

/// Imports the first mesh primitive from a binary glTF 2.0 (.glb) file.
/// Decodes positions, normals, UVs, indices, and resolves the base color texture path.
[[nodiscard]] ImportedMesh ImportGltfMesh(const std::string& glbPath, float scale = 1.0f);

/// Imports ALL meshes and primitives from a binary glTF 2.0 (.glb) file,
/// combining them into a single continuous vertex and index buffer.
[[nodiscard]] ImportedMesh ImportGltfMeshAll(const std::string& glbPath, float scale = 1.0f);

} // namespace core
