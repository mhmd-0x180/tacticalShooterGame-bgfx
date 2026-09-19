#include "core/GltfImporter.hpp"
#include "core/Logger.hpp"

#include <filesystem>
#include <format>
#include <algorithm>
#include <cmath>
#include <vector>
#include <unordered_map>
#include <cstring>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_iostream.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace core {

namespace {

bool DecodeImageFromMemory(
    const void* data,
    size_t size,
    uint32_t& outWidth,
    uint32_t& outHeight,
    std::vector<uint8_t>& outPixels
) {
    if (!data || size == 0) return false;

    SDL_IOStream* io = SDL_IOFromConstMem(data, size);
    if (!io) return false;

    const auto* bytes = static_cast<const uint8_t*>(data);
    SDL_Surface* surface = nullptr;
    if (size >= 4 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G') {
        surface = SDL_LoadPNG_IO(io, true);
    } else {
        surface = SDL_LoadJPG_IO(io, true);
        if (!surface) {
            SDL_IOStream* retry = SDL_IOFromConstMem(data, size);
            if (retry) {
                surface = SDL_LoadPNG_IO(retry, true);
            }
        }
    }

    if (!surface) return false;

    SDL_Surface* converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(surface);
    if (!converted) return false;

    outWidth = static_cast<uint32_t>(converted->w);
    outHeight = static_cast<uint32_t>(converted->h);
    const size_t byteSize = static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight) * 4;
    outPixels.resize(byteSize);
    std::memcpy(outPixels.data(), converted->pixels, byteSize);

    SDL_DestroySurface(converted);
    return true;
}

bool DecodeImageFromFile(
    const char* filePath,
    uint32_t& outWidth,
    uint32_t& outHeight,
    std::vector<uint8_t>& outPixels
) {
    if (!filePath) return false;

    SDL_Surface* surface = SDL_LoadPNG(filePath);
    if (!surface) {
        surface = SDL_LoadJPG(filePath);
    }
    if (!surface) return false;

    SDL_Surface* converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(surface);
    if (!converted) return false;

    outWidth = static_cast<uint32_t>(converted->w);
    outHeight = static_cast<uint32_t>(converted->h);
    const size_t byteSize = static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight) * 4;
    outPixels.resize(byteSize);
    std::memcpy(outPixels.data(), converted->pixels, byteSize);

    SDL_DestroySurface(converted);
    return true;
}

/// Helper to find a specific vertex attribute accessor in a primitive
[[nodiscard]] const cgltf_accessor* FindAttributeAccessor(
    const cgltf_primitive& prim,
    cgltf_attribute_type type,
    int index = 0
) noexcept {
    for (cgltf_size i = 0; i < prim.attributes_count; ++i) {
        if (prim.attributes[i].type == type && prim.attributes[i].index == index) {
            return prim.attributes[i].data;
        }
    }
    return nullptr;
}

struct DecodedImage {
    uint32_t width{0};
    uint32_t height{0};
    std::vector<uint8_t> pixels{};
};

/// Internal helper: extracts a single cgltf_primitive transformed by a 4x4 matrix and converts
/// glTF Y-Up right-handed coordinates into TacticalShooterGame Z-Up right-handed coordinates.
bool ExtractPrimitiveToSubmesh(
    const cgltf_primitive& prim,
    const float* worldMatrix, // 16 floats (column-major)
    const std::string& glbPath,
    ImportedSubmesh& submesh,
    std::string& outErrorMessage,
    bool verboseWarnings = false,
    float scale = 1.0f
) {
    // 1. POSITION attribute is mandatory
    const cgltf_accessor* posAccessor = FindAttributeAccessor(prim, cgltf_attribute_type_position);
    if (!posAccessor || posAccessor->count == 0) {
        outErrorMessage = std::format("GLB primitive in '{}' lacks required POSITION attribute", glbPath);
        return false;
    }

    // 2. Resolve material properties & base color factor
    float factorR = 1.0f;
    float factorG = 1.0f;
    float factorB = 1.0f;
    float factorA = 1.0f;

    if (prim.material && prim.material->has_pbr_metallic_roughness) {
        const float* f = prim.material->pbr_metallic_roughness.base_color_factor;
        factorR = f[0];
        factorG = f[1];
        factorB = f[2];
        factorA = f[3];
    }

    const uint8_t baseR = static_cast<uint8_t>(std::clamp(factorR * 255.0f, 0.0f, 255.0f));
    const uint8_t baseG = static_cast<uint8_t>(std::clamp(factorG * 255.0f, 0.0f, 255.0f));
    const uint8_t baseB = static_cast<uint8_t>(std::clamp(factorB * 255.0f, 0.0f, 255.0f));
    const uint8_t baseA = static_cast<uint8_t>(std::clamp(factorA * 255.0f, 0.0f, 255.0f));
    const uint32_t baseColor = static_cast<uint32_t>(baseR) |
                              (static_cast<uint32_t>(baseG) << 8) |
                              (static_cast<uint32_t>(baseB) << 16) |
                              (static_cast<uint32_t>(baseA) << 24);

    // 3. Precalculate 3x3 normal transformation matrix (cofactor of upper-left 3x3 of worldMatrix)
    const float C00 = worldMatrix[5] * worldMatrix[10] - worldMatrix[9] * worldMatrix[6];
    const float C01 = worldMatrix[9] * worldMatrix[2]  - worldMatrix[1] * worldMatrix[10];
    const float C02 = worldMatrix[1] * worldMatrix[6]  - worldMatrix[5] * worldMatrix[2];

    const float C10 = worldMatrix[8] * worldMatrix[6]  - worldMatrix[4] * worldMatrix[10];
    const float C11 = worldMatrix[0] * worldMatrix[10] - worldMatrix[8] * worldMatrix[2];
    const float C12 = worldMatrix[4] * worldMatrix[2]  - worldMatrix[0] * worldMatrix[6];

    const float C20 = worldMatrix[4] * worldMatrix[9]  - worldMatrix[8] * worldMatrix[5];
    const float C21 = worldMatrix[8] * worldMatrix[1]  - worldMatrix[0] * worldMatrix[9];
    const float C22 = worldMatrix[0] * worldMatrix[5]  - worldMatrix[4] * worldMatrix[1];

    const size_t vertexCount = posAccessor->count;
    const uint32_t baseVertex = static_cast<uint32_t>(submesh.vertices.size());
    const size_t oldVertexSize = submesh.vertices.size();
    submesh.vertices.resize(oldVertexSize + vertexCount);

    const cgltf_accessor* normAccessor = FindAttributeAccessor(prim, cgltf_attribute_type_normal);
    const cgltf_accessor* uvAccessor0  = FindAttributeAccessor(prim, cgltf_attribute_type_texcoord, 0);
    const cgltf_accessor* uvAccessor1  = FindAttributeAccessor(prim, cgltf_attribute_type_texcoord, 1);
    const cgltf_accessor* colAccessor  = FindAttributeAccessor(prim, cgltf_attribute_type_color);

    bool hasTransform = false;
    float uvOffset[2] = {0.0f, 0.0f};
    float uvScale[2]  = {1.0f, 1.0f};
    float uvRotation  = 0.0f;

    if (prim.material) {
        if (prim.material->normal_texture.texture) {
            if (prim.material->normal_texture.has_transform) {
                hasTransform = true;
                uvOffset[0] = prim.material->normal_texture.transform.offset[0];
                uvOffset[1] = prim.material->normal_texture.transform.offset[1];
                uvScale[0]  = prim.material->normal_texture.transform.scale[0];
                uvScale[1]  = prim.material->normal_texture.transform.scale[1];
                uvRotation  = prim.material->normal_texture.transform.rotation;
            }
        } else if (prim.material->has_pbr_metallic_roughness && prim.material->pbr_metallic_roughness.base_color_texture.texture) {
            if (prim.material->pbr_metallic_roughness.base_color_texture.has_transform) {
                hasTransform = true;
                uvOffset[0] = prim.material->pbr_metallic_roughness.base_color_texture.transform.offset[0];
                uvOffset[1] = prim.material->pbr_metallic_roughness.base_color_texture.transform.offset[1];
                uvScale[0]  = prim.material->pbr_metallic_roughness.base_color_texture.transform.scale[0];
                uvScale[1]  = prim.material->pbr_metallic_roughness.base_color_texture.transform.scale[1];
                uvRotation  = prim.material->pbr_metallic_roughness.base_color_texture.transform.rotation;
            }
        }
    }


    if (!normAccessor && verboseWarnings) {
        LOG_WARN(::core::LogCategory::Resource, "GltfImporter: Missing NORMAL attribute in '{}', defaulting to upward", glbPath);
    }

    float minU = 1e9f, maxU = -1e9f, minV = 1e9f, maxV = -1e9f;

    for (size_t i = 0; i < vertexCount; ++i) {
        auto& vert = submesh.vertices[oldVertexSize + i];

        // Read local glTF vertex position
        float localPos[3] = {0.0f, 0.0f, 0.0f};
        cgltf_accessor_read_float(posAccessor, i, localPos, 3);

        // Transform by node world matrix
        const float gx = worldMatrix[0] * localPos[0] + worldMatrix[4] * localPos[1] + worldMatrix[8]  * localPos[2] + worldMatrix[12];
        const float gy = worldMatrix[1] * localPos[0] + worldMatrix[5] * localPos[1] + worldMatrix[9]  * localPos[2] + worldMatrix[13];
        const float gz = worldMatrix[2] * localPos[0] + worldMatrix[6] * localPos[1] + worldMatrix[10] * localPos[2] + worldMatrix[14];

        // Convert glTF space (Right-Handed, Y-Up) to Engine space (Right-Handed, Z-Up):
        vert.pos[0] = gx * scale;
        vert.pos[1] = -gz * scale;
        vert.pos[2] = gy * scale;

        // Normal transformation
        float localNorm[3] = {0.0f, 1.0f, 0.0f};
        if (normAccessor && normAccessor->count == vertexCount) {
            cgltf_accessor_read_float(normAccessor, i, localNorm, 3);
        }

        const float gnx = C00 * localNorm[0] + C01 * localNorm[1] + C02 * localNorm[2];
        const float gny = C10 * localNorm[0] + C11 * localNorm[1] + C12 * localNorm[2];
        const float gnz = C20 * localNorm[0] + C21 * localNorm[1] + C22 * localNorm[2];

        // Convert normal into Engine space:
        float enx = gnx;
        float eny = -gnz;
        float enz = gny;

        const float lenSq = enx * enx + eny * eny + enz * enz;
        if (lenSq > 1e-12f) {
            const float invLen = 1.0f / std::sqrt(lenSq);
            vert.normal[0] = enx * invLen;
            vert.normal[1] = eny * invLen;
            vert.normal[2] = enz * invLen;
        } else {
            vert.normal[0] = 0.0f;
            vert.normal[1] = 0.0f;
            vert.normal[2] = 1.0f;
        }

        // UV0 (Primary Diffuse UV)
        if (uvAccessor0 && uvAccessor0->count == vertexCount) {
            cgltf_accessor_read_float(uvAccessor0, i, vert.uv, 2);
            minU = std::min(minU, vert.uv[0]);
            maxU = std::max(maxU, vert.uv[0]);
            minV = std::min(minV, vert.uv[1]);
            maxV = std::max(maxV, vert.uv[1]);
        } else {
            vert.uv[0] = 0.0f;
            vert.uv[1] = 0.0f;
        }

        // UV2 (Secondary / Normal Map UV)
        if (uvAccessor1 && uvAccessor1->count == vertexCount) {
            cgltf_accessor_read_float(uvAccessor1, i, vert.uv2, 2);
        } else {
            vert.uv2[0] = vert.uv[0];
            vert.uv2[1] = vert.uv[1];
        }

        // Resolve vertex color (modulated with material base color factor if present)
        if (colAccessor && colAccessor->count == vertexCount) {
            float vc[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            cgltf_accessor_read_float(colAccessor, i, vc, 4);
            const uint8_t cr = static_cast<uint8_t>(std::clamp(vc[0] * factorR * 255.0f, 0.0f, 255.0f));
            const uint8_t cg = static_cast<uint8_t>(std::clamp(vc[1] * factorG * 255.0f, 0.0f, 255.0f));
            const uint8_t cb = static_cast<uint8_t>(std::clamp(vc[2] * factorB * 255.0f, 0.0f, 255.0f));
            const uint8_t ca = static_cast<uint8_t>(std::clamp(vc[3] * factorA * 255.0f, 0.0f, 255.0f));
            vert.color = static_cast<uint32_t>(cr) | (static_cast<uint32_t>(cg) << 8) | (static_cast<uint32_t>(cb) << 16) | (static_cast<uint32_t>(ca) << 24);
        } else {
            vert.color = baseColor;
        }
    }

    // If UVs are collapsed (e.g. low-poly palette swatch mapped to a single subpixel)
    // and this primitive has a normal map, generate continuous metric planar UVs for vert.uv2
    // leaving the diffuse vert.uv palette swatch completely untouched!
    const bool isPaletteCollapsed = ((maxU - minU) < 0.005f && (maxV - minV) < 0.005f);
    const bool hasNormalTexture = (prim.material && prim.material->normal_texture.texture);

    for (size_t i = 0; i < vertexCount; ++i) {
        auto& vert = submesh.vertices[oldVertexSize + i];
        if (hasNormalTexture && isPaletteCollapsed) {
            const float nx = vert.normal[0];
            const float ny = vert.normal[1];
            const float nz = vert.normal[2];
            // Continuous metric tiling for normal map (0.5 = 2 meters per tile repeat)
            if (std::abs(nz) > 0.6f) {
                vert.uv2[0] = vert.pos[0] * 0.5f;
                vert.uv2[1] = vert.pos[1] * 0.5f;
            } else if (std::abs(ny) > std::abs(nx)) {
                vert.uv2[0] = vert.pos[0] * 0.5f;
                vert.uv2[1] = vert.pos[2] * 0.5f;
            } else {
                vert.uv2[0] = vert.pos[1] * 0.5f;
                vert.uv2[1] = vert.pos[2] * 0.5f;
            }
        } else if (hasTransform) {
            const float u = vert.uv2[0];
            const float v = vert.uv2[1];
            const float cosR = std::cos(uvRotation);
            const float sinR = std::sin(uvRotation);
            vert.uv2[0] = u * uvScale[0] * cosR - v * uvScale[1] * sinR + uvOffset[0];
            vert.uv2[1] = u * uvScale[0] * sinR + v * uvScale[1] * cosR + uvOffset[1];
        }
    }

    // 4. Extract or generate index buffer (offset by baseVertex)
    if (prim.indices) {
        const size_t indexCount = prim.indices->count;
        const size_t oldIndexSize = submesh.indices.size();
        submesh.indices.resize(oldIndexSize + indexCount);
        for (size_t i = 0; i < indexCount; ++i) {
            const uint32_t rawIndex = static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i));
            submesh.indices[oldIndexSize + i] = baseVertex + rawIndex;
        }
    } else {
        const size_t oldIndexSize = submesh.indices.size();
        submesh.indices.resize(oldIndexSize + vertexCount);
        for (size_t i = 0; i < vertexCount; ++i) {
            submesh.indices[oldIndexSize + i] = baseVertex + static_cast<uint32_t>(i);
        }
    }

    return true;
}

bool ExtractPrimitiveTransformed(
    const cgltf_primitive& prim,
    const float* worldMatrix,
    const std::string& glbPath,
    std::vector<Vertex>& outVertices,
    std::vector<uint32_t>& outIndices,
    std::string& outDiffuseTexturePath,
    uint32_t& outTextureWidth,
    uint32_t& outTextureHeight,
    std::vector<uint8_t>& outTexturePixels,
    std::string& outErrorMessage,
    bool verboseWarnings = false,
    std::unordered_map<const cgltf_image*, DecodedImage>* imageCache = nullptr,
    float scale = 1.0f
) {
    namespace fs = std::filesystem;
    if (prim.material && prim.material->has_pbr_metallic_roughness) {
        const cgltf_texture* baseTex = prim.material->pbr_metallic_roughness.base_color_texture.texture;
        if (baseTex && baseTex->image) {
            const cgltf_image* img = baseTex->image;
            DecodedImage* decPtr = nullptr;
            if (imageCache) {
                auto it = imageCache->find(img);
                if (it != imageCache->end()) decPtr = &it->second;
            }
            if (!decPtr) {
                DecodedImage dec{};
                if (img->buffer_view) {
                    const uint8_t* rawBuffer = nullptr;
                    if (img->buffer_view->data) rawBuffer = static_cast<const uint8_t*>(img->buffer_view->data);
                    else if (img->buffer_view->buffer && img->buffer_view->buffer->data) rawBuffer = static_cast<const uint8_t*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
                    if (rawBuffer && img->buffer_view->size > 0) {
                        DecodeImageFromMemory(rawBuffer, img->buffer_view->size, dec.width, dec.height, dec.pixels);
                    }
                } else if (img->uri) {
                    const fs::path glbFilePath(glbPath);
                    const fs::path glbDir = glbFilePath.parent_path();
                    const fs::path texRel = glbDir.empty() ? fs::path(img->uri) : (glbDir / img->uri);
                    DecodeImageFromFile(texRel.string().c_str(), dec.width, dec.height, dec.pixels);
                    if (outDiffuseTexturePath.empty()) {
                        outDiffuseTexturePath = texRel.lexically_normal().generic_string();
                    }
                }
                if (imageCache) {
                    auto inserted = imageCache->emplace(img, std::move(dec));
                    decPtr = &inserted.first->second;
                } else if (!dec.pixels.empty()) {
                    static DecodedImage s_temp;
                    s_temp = std::move(dec);
                    decPtr = &s_temp;
                }
            }
            if (decPtr && !decPtr->pixels.empty() && outTexturePixels.empty()) {
                outTextureWidth  = decPtr->width;
                outTextureHeight = decPtr->height;
                outTexturePixels = decPtr->pixels;
            }
        }
    }

    ImportedSubmesh tempSubmesh;
    tempSubmesh.vertices = std::move(outVertices);
    tempSubmesh.indices = std::move(outIndices);
    bool ok = ExtractPrimitiveToSubmesh(prim, worldMatrix, glbPath, tempSubmesh, outErrorMessage, verboseWarnings, scale);
    outVertices = std::move(tempSubmesh.vertices);
    outIndices = std::move(tempSubmesh.indices);
    return ok;
}

} // anonymous namespace

ImportedMesh ImportGltfMesh(const std::string& glbPath, float scale) {
    ImportedMesh result{};
    result.success = false;

    // 1. Validate file existence
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(glbPath, ec) || fs::is_directory(glbPath, ec)) {
        result.errorMessage = std::format("GLB file not found: {}", glbPath);
        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: {}", result.errorMessage);
        return result;
    }

    // 2. Parse glTF/GLB structure
    cgltf_options options{};
    cgltf_data* data = nullptr;

    cgltf_result parseRes = cgltf_parse_file(&options, glbPath.c_str(), &data);
    if (parseRes != cgltf_result_success || !data) {
        result.errorMessage = std::format("Failed to parse GLB file '{}' (error code: {})", glbPath, static_cast<int>(parseRes));
        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: {}", result.errorMessage);
        if (data) {
            cgltf_free(data);
        }
        return result;
    }

    // 3. Load binary buffers
    cgltf_result bufRes = cgltf_load_buffers(&options, data, glbPath.c_str());
    if (bufRes != cgltf_result_success) {
        result.errorMessage = std::format("Failed to load binary buffers for GLB file '{}' (error code: {})", glbPath, static_cast<int>(bufRes));
        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: {}", result.errorMessage);
        cgltf_free(data);
        return result;
    }

    // 4. Locate first mesh and primitive
    if (data->meshes_count == 0 || data->meshes[0].primitives_count == 0) {
        result.errorMessage = std::format("GLB file '{}' contains no meshes or primitives", glbPath);
        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: {}", result.errorMessage);
        cgltf_free(data);
        return result;
    }

    // 5. Extract primitive with identity transform
    constexpr float identityMatrix[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    const cgltf_primitive& prim = data->meshes[0].primitives[0];
    if (!ExtractPrimitiveTransformed(
            prim,
            identityMatrix,
            glbPath,
            result.vertices,
            result.indices,
            result.diffuseTexturePath,
            result.textureWidth,
            result.textureHeight,
            result.texturePixels,
            result.errorMessage,
            /*verboseWarnings=*/true,
            nullptr,
            scale)) {
        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: {}", result.errorMessage);
        cgltf_free(data);
        return result;
    }

    // Decode external texture file if referenced and not yet decoded
    if (result.texturePixels.empty() && !result.diffuseTexturePath.empty() && fs::exists(result.diffuseTexturePath)) {
        DecodeImageFromFile(result.diffuseTexturePath.c_str(), result.textureWidth, result.textureHeight, result.texturePixels);
    }

    cgltf_free(data);

    result.success = true;
    LOG_INFO(
        ::core::LogCategory::Resource,
        "GltfImporter: Successfully imported '{}' ({} vertices, {} indices, diffuse: '{}')",
        glbPath,
        result.vertices.size(),
        result.indices.size(),
        result.diffuseTexturePath.empty() ? "<none>" : result.diffuseTexturePath
    );

    return result;
}

ImportedModel ImportGltfModel(const std::string& glbPath, float scale) {
    ImportedModel result{};
    result.success = false;

    // 1. Validate file existence
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(glbPath, ec) || fs::is_directory(glbPath, ec)) {
        result.errorMessage = std::format("GLB file not found: {}", glbPath);
        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: {}", result.errorMessage);
        return result;
    }

    // 2. Parse glTF/GLB structure
    cgltf_options options{};
    cgltf_data* data = nullptr;

    cgltf_result parseRes = cgltf_parse_file(&options, glbPath.c_str(), &data);
    if (parseRes != cgltf_result_success || !data) {
        result.errorMessage = std::format("Failed to parse GLB file '{}' (error code: {})", glbPath, static_cast<int>(parseRes));
        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: {}", result.errorMessage);
        if (data) cgltf_free(data);
        return result;
    }

    // 3. Load binary buffers
    cgltf_result bufRes = cgltf_load_buffers(&options, data, glbPath.c_str());
    if (bufRes != cgltf_result_success) {
        result.errorMessage = std::format("Failed to load binary buffers for GLB file '{}' (error code: {})", glbPath, static_cast<int>(bufRes));
        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: {}", result.errorMessage);
        cgltf_free(data);
        return result;
    }

    // 4. Gather all nodes belonging to active scene hierarchy
    std::vector<const cgltf_node*> sceneNodes;
    auto collectRecursive = [&](auto& self, const cgltf_node* node) -> void {
        if (!node) return;
        sceneNodes.push_back(node);
        for (cgltf_size i = 0; i < node->children_count; ++i) {
            self(self, node->children[i]);
        }
    };

    const cgltf_scene* targetScene = data->scene ? data->scene : (data->scenes_count > 0 ? &data->scenes[0] : nullptr);
    if (targetScene) {
        for (cgltf_size i = 0; i < targetScene->nodes_count; ++i) {
            collectRecursive(collectRecursive, targetScene->nodes[i]);
        }
    }
    if (sceneNodes.empty()) {
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            sceneNodes.push_back(&data->nodes[i]);
        }
    }

    struct MaterialKey {
        const cgltf_image* diffuseImg{nullptr};
        const cgltf_image* normalImg{nullptr};

        bool operator==(const MaterialKey& o) const {
            return diffuseImg == o.diffuseImg && normalImg == o.normalImg;
        }
    };

    struct MaterialKeyHash {
        std::size_t operator()(const MaterialKey& k) const {
            return std::hash<const void*>()(k.diffuseImg) ^ (std::hash<const void*>()(k.normalImg) << 1);
        }
    };

    std::unordered_map<const cgltf_image*, DecodedImage> imageCache;
    std::unordered_map<MaterialKey, size_t, MaterialKeyHash> matToSubmesh;

    auto decodeImageCached = [&](const cgltf_image* img, std::string& outPath) -> const DecodedImage* {
        if (!img) return nullptr;
        auto cit = imageCache.find(img);
        if (cit != imageCache.end()) {
            return &cit->second;
        }

        DecodedImage dec{};
        if (img->buffer_view) {
            const uint8_t* rawBuffer = nullptr;
            if (img->buffer_view->data) {
                rawBuffer = static_cast<const uint8_t*>(img->buffer_view->data);
            } else if (img->buffer_view->buffer && img->buffer_view->buffer->data) {
                rawBuffer = static_cast<const uint8_t*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
            }
            if (rawBuffer && img->buffer_view->size > 0) {
                DecodeImageFromMemory(rawBuffer, img->buffer_view->size, dec.width, dec.height, dec.pixels);
            }
        } else if (img->uri) {
            const fs::path glbFilePath(glbPath);
            const fs::path glbDir = glbFilePath.parent_path();
            const fs::path texRel = glbDir.empty() ? fs::path(img->uri) : (glbDir / img->uri);
            DecodeImageFromFile(texRel.string().c_str(), dec.width, dec.height, dec.pixels);
            outPath = texRel.lexically_normal().generic_string();
        }

        auto inserted = imageCache.emplace(img, std::move(dec));
        return &inserted.first->second;
    };

    auto getSubmeshForPrimitive = [&](const cgltf_primitive& prim) -> ImportedSubmesh& {
        MaterialKey key{};
        bool hasAlpha = false;

        if (prim.material) {
            if (prim.material->alpha_mode != cgltf_alpha_mode_opaque) {
                hasAlpha = true;
            }
            if (prim.material->has_pbr_metallic_roughness) {
                const cgltf_texture* baseTex = prim.material->pbr_metallic_roughness.base_color_texture.texture;
                if (baseTex && baseTex->image) {
                    key.diffuseImg = baseTex->image;
                }
            }
            const cgltf_texture* normTex = prim.material->normal_texture.texture;
            if (normTex && normTex->image) {
                key.normalImg = normTex->image;
            }
        }

        auto it = matToSubmesh.find(key);
        if (it != matToSubmesh.end()) {
            if (hasAlpha) result.submeshes[it->second].hasAlpha = true;
            return result.submeshes[it->second];
        }

        ImportedSubmesh submesh{};
        submesh.hasAlpha = hasAlpha;

        if (key.diffuseImg) {
            const DecodedImage* diffDec = decodeImageCached(key.diffuseImg, submesh.diffuseTexturePath);
            if (diffDec && !diffDec->pixels.empty()) {
                submesh.textureWidth  = diffDec->width;
                submesh.textureHeight = diffDec->height;
                submesh.texturePixels = diffDec->pixels;
            }
        }

        if (key.normalImg) {
            const DecodedImage* normDec = decodeImageCached(key.normalImg, submesh.normalTexturePath);
            if (normDec && !normDec->pixels.empty()) {
                submesh.normalTextureWidth  = normDec->width;
                submesh.normalTextureHeight = normDec->height;
                submesh.normalTexturePixels = normDec->pixels;
            }
        }

        size_t idx = result.submeshes.size();
        result.submeshes.push_back(std::move(submesh));
        matToSubmesh[key] = idx;
        return result.submeshes[idx];
    };

    auto processPrimitive = [&](const cgltf_primitive& prim, const float* transform) -> bool {
        ImportedSubmesh& sub = getSubmeshForPrimitive(prim);
        return ExtractPrimitiveToSubmesh(prim, transform, glbPath, sub, result.errorMessage, false, scale);
    };

    for (const cgltf_node* node : sceneNodes) {
        if (!node || !node->mesh) continue;

        float nodeWorldMatrix[16];
        cgltf_node_transform_world(node, nodeWorldMatrix);

        if (node->has_mesh_gpu_instancing && node->mesh_gpu_instancing.attributes_count > 0) {
            const cgltf_accessor* tAcc = nullptr;
            const cgltf_accessor* rAcc = nullptr;
            const cgltf_accessor* sAcc = nullptr;

            for (cgltf_size a = 0; a < node->mesh_gpu_instancing.attributes_count; ++a) {
                const char* attrName = node->mesh_gpu_instancing.attributes[a].name;
                if (attrName) {
                    if (std::strcmp(attrName, "TRANSLATION") == 0) tAcc = node->mesh_gpu_instancing.attributes[a].data;
                    else if (std::strcmp(attrName, "ROTATION") == 0) rAcc = node->mesh_gpu_instancing.attributes[a].data;
                    else if (std::strcmp(attrName, "SCALE") == 0) sAcc = node->mesh_gpu_instancing.attributes[a].data;
                }
            }

            cgltf_size instCount = tAcc ? tAcc->count : (rAcc ? rAcc->count : (sAcc ? sAcc->count : 0));
            for (cgltf_size inst = 0; inst < instCount; ++inst) {
                float instT[3] = {0.0f, 0.0f, 0.0f};
                float instR[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                float instS[3] = {1.0f, 1.0f, 1.0f};
                if (tAcc) cgltf_accessor_read_float(tAcc, inst, instT, 3);
                if (rAcc) cgltf_accessor_read_float(rAcc, inst, instR, 4);
                if (sAcc) cgltf_accessor_read_float(sAcc, inst, instS, 3);

                const float qx = instR[0], qy = instR[1], qz = instR[2], qw = instR[3];
                const float sx = instS[0], sy = instS[1], sz = instS[2];
                float localInstM[16];
                localInstM[0] = (1.0f - 2.0f * qy*qy - 2.0f * qz*qz) * sx;
                localInstM[1] = (2.0f * qx*qy + 2.0f * qz*qw) * sx;
                localInstM[2] = (2.0f * qx*qz - 2.0f * qy*qw) * sx;
                localInstM[3] = 0.0f;
                localInstM[4] = (2.0f * qx*qy - 2.0f * qz*qw) * sy;
                localInstM[5] = (1.0f - 2.0f * qx*qx - 2.0f * qz*qz) * sy;
                localInstM[6] = (2.0f * qy*qz + 2.0f * qx*qw) * sy;
                localInstM[7] = 0.0f;
                localInstM[8] = (2.0f * qx*qz + 2.0f * qy*qw) * sz;
                localInstM[9] = (2.0f * qy*qz - 2.0f * qx*qw) * sz;
                localInstM[10] = (1.0f - 2.0f * qx*qx - 2.0f * qy*qy) * sz;
                localInstM[11] = 0.0f;
                localInstM[12] = instT[0];
                localInstM[13] = instT[1];
                localInstM[14] = instT[2];
                localInstM[15] = 1.0f;

                float finalM[16];
                for (int c = 0; c < 4; ++c) {
                    for (int r = 0; r < 4; ++r) {
                        finalM[c * 4 + r] = nodeWorldMatrix[0 * 4 + r] * localInstM[c * 4 + 0] +
                                            nodeWorldMatrix[1 * 4 + r] * localInstM[c * 4 + 1] +
                                            nodeWorldMatrix[2 * 4 + r] * localInstM[c * 4 + 2] +
                                            nodeWorldMatrix[3 * 4 + r] * localInstM[c * 4 + 3];
                    }
                }

                for (cgltf_size p = 0; p < node->mesh->primitives_count; ++p) {
                    if (!processPrimitive(node->mesh->primitives[p], finalM)) {
                        cgltf_free(data);
                        return result;
                    }
                }
            }
        } else {
            for (cgltf_size p = 0; p < node->mesh->primitives_count; ++p) {
                if (!processPrimitive(node->mesh->primitives[p], nodeWorldMatrix)) {
                    cgltf_free(data);
                    return result;
                }
            }
        }
    }

    // Fallback: If no scene nodes had meshes, iterate data->meshes directly
    if (result.submeshes.empty() && data->meshes_count > 0) {
        constexpr float identityMatrix[16] = {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        };
        for (cgltf_size m = 0; m < data->meshes_count; ++m) {
            const cgltf_mesh& mesh = data->meshes[m];
            for (cgltf_size p = 0; p < mesh.primitives_count; ++p) {
                if (!processPrimitive(mesh.primitives[p], identityMatrix)) {
                    cgltf_free(data);
                    return result;
                }
            }
        }
    }

    cgltf_free(data);
    result.success = !result.submeshes.empty();
    return result;
}

ImportedMesh ImportGltfMeshAll(const std::string& glbPath, float scale) {
    ImportedModel model = ImportGltfModel(glbPath, scale);
    ImportedMesh result{};
    result.success = model.success;
    result.errorMessage = model.errorMessage;
    if (!model.success) return result;

    for (const auto& sub : model.submeshes) {
        const uint32_t baseVertex = static_cast<uint32_t>(result.vertices.size());
        result.vertices.insert(result.vertices.end(), sub.vertices.begin(), sub.vertices.end());
        for (uint32_t idx : sub.indices) {
            result.indices.push_back(baseVertex + idx);
        }
        if (result.texturePixels.empty() && !sub.texturePixels.empty()) {
            result.textureWidth = sub.textureWidth;
            result.textureHeight = sub.textureHeight;
            result.texturePixels = sub.texturePixels;
            result.diffuseTexturePath = sub.diffuseTexturePath;
        }
    }
    return result;
}

} // namespace core
