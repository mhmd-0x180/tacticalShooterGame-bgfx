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
bool ExtractPrimitiveTransformed(
    const cgltf_primitive& prim,
    const float* worldMatrix, // 16 floats (column-major)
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

    // 3. Pre-decode and resolve base color texture if present on this primitive
    const uint8_t* texPixels = nullptr;
    uint32_t texW = 0, texH = 0;

    if (prim.material && prim.material->has_pbr_metallic_roughness) {
        const cgltf_texture* baseTex = prim.material->pbr_metallic_roughness.base_color_texture.texture;
        if (baseTex && baseTex->image) {
            const cgltf_image* img = baseTex->image;

            DecodedImage* decPtr = nullptr;
            if (imageCache) {
                auto it = imageCache->find(img);
                if (it != imageCache->end()) {
                    decPtr = &it->second;
                }
            }

            if (!decPtr) {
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

            if (decPtr && !decPtr->pixels.empty()) {
                texPixels = decPtr->pixels.data();
                texW = decPtr->width;
                texH = decPtr->height;

                if (outTexturePixels.empty()) {
                    outTextureWidth  = texW;
                    outTextureHeight = texH;
                    outTexturePixels = decPtr->pixels;
                }
            }
        }
    }

    // 4. Precalculate 3x3 normal transformation matrix (cofactor of upper-left 3x3 of worldMatrix)
    // to handle non-uniform scale and rotation accurately:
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
    const uint32_t baseVertex = static_cast<uint32_t>(outVertices.size());
    const size_t oldVertexSize = outVertices.size();
    outVertices.resize(oldVertexSize + vertexCount);

    const cgltf_accessor* normAccessor = FindAttributeAccessor(prim, cgltf_attribute_type_normal);
    const cgltf_accessor* uvAccessor   = FindAttributeAccessor(prim, cgltf_attribute_type_texcoord, 0);
    const cgltf_accessor* colAccessor  = FindAttributeAccessor(prim, cgltf_attribute_type_color);

    if (!normAccessor && verboseWarnings) {
        LOG_WARN(::core::LogCategory::Resource, "GltfImporter: Missing NORMAL attribute in '{}', defaulting to upward", glbPath);
    }

    for (size_t i = 0; i < vertexCount; ++i) {
        auto& vert = outVertices[oldVertexSize + i];

        // Read local glTF vertex position
        float localPos[3] = {0.0f, 0.0f, 0.0f};
        cgltf_accessor_read_float(posAccessor, i, localPos, 3);

        // Transform by node world matrix
        const float gx = worldMatrix[0] * localPos[0] + worldMatrix[4] * localPos[1] + worldMatrix[8]  * localPos[2] + worldMatrix[12];
        const float gy = worldMatrix[1] * localPos[0] + worldMatrix[5] * localPos[1] + worldMatrix[9]  * localPos[2] + worldMatrix[13];
        const float gz = worldMatrix[2] * localPos[0] + worldMatrix[6] * localPos[1] + worldMatrix[10] * localPos[2] + worldMatrix[14];

        // Convert glTF space (Right-Handed, Y-Up) to Engine space (Right-Handed, Z-Up):
        // X_engine = X_gltf
        // Y_engine = -Z_gltf
        // Z_engine = Y_gltf
        vert.pos[0] = gx * scale;
        vert.pos[1] = -gz * scale;
        vert.pos[2] = gy * scale;

        // Normal transformation
        float localNorm[3] = {0.0f, 1.0f, 0.0f};
        if (normAccessor && normAccessor->count == vertexCount) {
            cgltf_accessor_read_float(normAccessor, i, localNorm, 3);
        }

        const float gnx = C00 * localNorm[0] + C10 * localNorm[1] + C20 * localNorm[2];
        const float gny = C01 * localNorm[0] + C11 * localNorm[1] + C21 * localNorm[2];
        const float gnz = C02 * localNorm[0] + C12 * localNorm[1] + C22 * localNorm[2];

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

        // UV
        if (uvAccessor && uvAccessor->count == vertexCount) {
            cgltf_accessor_read_float(uvAccessor, i, vert.uv, 2);
        } else {
            vert.uv[0] = 0.0f;
            vert.uv[1] = 0.0f;
        }

        // Texture color sampling directly onto vertex
        if (texPixels && texW > 0 && texH > 0 && uvAccessor) {
            float u = vert.uv[0];
            float v = vert.uv[1];
            u = u - std::floor(u);
            v = v - std::floor(v);
            if (u < 0.0f) u += 1.0f;
            if (v < 0.0f) v += 1.0f;

            const uint32_t px = std::clamp(static_cast<uint32_t>(u * static_cast<float>(texW - 1) + 0.5f), 0u, texW - 1);
            const uint32_t py = std::clamp(static_cast<uint32_t>(v * static_cast<float>(texH - 1) + 0.5f), 0u, texH - 1);
            const size_t pIdx = (static_cast<size_t>(py) * texW + px) * 4;

            const uint8_t tr = static_cast<uint8_t>(std::clamp(static_cast<float>(texPixels[pIdx + 0]) * factorR, 0.0f, 255.0f));
            const uint8_t tg = static_cast<uint8_t>(std::clamp(static_cast<float>(texPixels[pIdx + 1]) * factorG, 0.0f, 255.0f));
            const uint8_t tb = static_cast<uint8_t>(std::clamp(static_cast<float>(texPixels[pIdx + 2]) * factorB, 0.0f, 255.0f));
            const uint8_t ta = static_cast<uint8_t>(std::clamp(static_cast<float>(texPixels[pIdx + 3]) * factorA, 0.0f, 255.0f));

            vert.color = static_cast<uint32_t>(tr) |
                        (static_cast<uint32_t>(tg) << 8) |
                        (static_cast<uint32_t>(tb) << 16) |
                        (static_cast<uint32_t>(ta) << 24);
        } else if (colAccessor && colAccessor->count == vertexCount) {
            // Modulate with optional COLOR_0 vertex color attribute if present
            float vc[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            cgltf_accessor_read_float(colAccessor, i, vc, 4);
            const uint8_t cr = static_cast<uint8_t>(std::clamp(vc[0] * 255.0f, 0.0f, 255.0f));
            const uint8_t cg = static_cast<uint8_t>(std::clamp(vc[1] * 255.0f, 0.0f, 255.0f));
            const uint8_t cb = static_cast<uint8_t>(std::clamp(vc[2] * 255.0f, 0.0f, 255.0f));
            const uint8_t ca = static_cast<uint8_t>(std::clamp(vc[3] * 255.0f, 0.0f, 255.0f));
            vert.color = static_cast<uint32_t>(cr) | (static_cast<uint32_t>(cg) << 8) | (static_cast<uint32_t>(cb) << 16) | (static_cast<uint32_t>(ca) << 24);
        } else if (factorR < 0.999f || factorG < 0.999f || factorB < 0.999f) {
            // Apply base color factor if non-white
            vert.color = baseColor;
        } else {
            vert.color = 0xFFFFFFFFu;
        }
    }

    // 5. Extract or generate index buffer (offset by baseVertex)
    if (prim.indices) {
        const size_t indexCount = prim.indices->count;
        const size_t oldIndexSize = outIndices.size();
        outIndices.resize(oldIndexSize + indexCount);
        for (size_t i = 0; i < indexCount; ++i) {
            const uint32_t rawIndex = static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i));
            outIndices[oldIndexSize + i] = baseVertex + rawIndex;
        }
    } else {
        const size_t oldIndexSize = outIndices.size();
        outIndices.resize(oldIndexSize + vertexCount);
        for (size_t i = 0; i < vertexCount; ++i) {
            outIndices[oldIndexSize + i] = baseVertex + static_cast<uint32_t>(i);
        }
    }

    return true;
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

ImportedMesh ImportGltfMeshAll(const std::string& glbPath, float scale) {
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

    // 4. Gather all nodes belonging to active scene hierarchy
    std::vector<const cgltf_node*> sceneNodes;
    auto collectRecursive = [&](auto& self, const cgltf_node* node) -> void {
        if (!node) return;
        sceneNodes.push_back(node);
        for (cgltf_size i = 0; i < node->children_count; ++i) {
            self(self, node->children[i]);
        }
    };

    const cgltf_scene* targetScene = data->scene;
    if (!targetScene && data->scenes_count > 0) {
        targetScene = &data->scenes[0];
    }

    if (targetScene) {
        for (cgltf_size i = 0; i < targetScene->nodes_count; ++i) {
            collectRecursive(collectRecursive, targetScene->nodes[i]);
        }
    }

    // Fallback: If targetScene had 0 nodes or no scene was marked, check all data->nodes
    if (sceneNodes.empty()) {
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            sceneNodes.push_back(&data->nodes[i]);
        }
    }

    size_t combinedNodes = 0;
    size_t combinedPrimitives = 0;
    std::unordered_map<const cgltf_image*, DecodedImage> imageCache;

    // 5. Traverse nodes, calculate world transforms, and extract mesh instances
    for (const cgltf_node* node : sceneNodes) {
        if (!node || !node->mesh) continue;

        float nodeWorldMatrix[16];
        cgltf_node_transform_world(node, nodeWorldMatrix);

        // Check for GPU instancing extension (EXT_mesh_gpu_instancing)
        if (node->has_mesh_gpu_instancing && node->mesh_gpu_instancing.attributes_count > 0) {
            const cgltf_accessor* tAcc = nullptr;
            const cgltf_accessor* rAcc = nullptr;
            const cgltf_accessor* sAcc = nullptr;

            for (cgltf_size a = 0; a < node->mesh_gpu_instancing.attributes_count; ++a) {
                const char* attrName = node->mesh_gpu_instancing.attributes[a].name;
                if (attrName) {
                    if (std::strcmp(attrName, "TRANSLATION") == 0) {
                        tAcc = node->mesh_gpu_instancing.attributes[a].data;
                    } else if (std::strcmp(attrName, "ROTATION") == 0) {
                        rAcc = node->mesh_gpu_instancing.attributes[a].data;
                    } else if (std::strcmp(attrName, "SCALE") == 0) {
                        sAcc = node->mesh_gpu_instancing.attributes[a].data;
                    }
                }
            }

            cgltf_size instCount = 0;
            if (tAcc) instCount = tAcc->count;
            else if (rAcc) instCount = rAcc->count;
            else if (sAcc) instCount = sAcc->count;

            for (cgltf_size inst = 0; inst < instCount; ++inst) {
                float instT[3] = {0.0f, 0.0f, 0.0f};
                float instR[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                float instS[3] = {1.0f, 1.0f, 1.0f};

                if (tAcc) cgltf_accessor_read_float(tAcc, inst, instT, 3);
                if (rAcc) cgltf_accessor_read_float(rAcc, inst, instR, 4);
                if (sAcc) cgltf_accessor_read_float(sAcc, inst, instS, 3);

                // Compute local instance matrix from translation, rotation quaternion, and scale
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

                // Multiply nodeWorldMatrix * localInstM (column-major)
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
                    if (!ExtractPrimitiveTransformed(
                            node->mesh->primitives[p],
                            finalM,
                            glbPath,
                            result.vertices,
                            result.indices,
                            result.diffuseTexturePath,
                            result.textureWidth,
                            result.textureHeight,
                            result.texturePixels,
                            result.errorMessage,
                            /*verboseWarnings=*/false,
                            &imageCache,
                            scale)) {
                        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: Failed to extract instanced primitive: {}", result.errorMessage);
                        cgltf_free(data);
                        return result;
                    }
                    ++combinedPrimitives;
                }
            }
        } else {
            // Standard node instance: transform all primitives by nodeWorldMatrix
            for (cgltf_size p = 0; p < node->mesh->primitives_count; ++p) {
                if (!ExtractPrimitiveTransformed(
                        node->mesh->primitives[p],
                        nodeWorldMatrix,
                        glbPath,
                        result.vertices,
                        result.indices,
                        result.diffuseTexturePath,
                        result.textureWidth,
                        result.textureHeight,
                        result.texturePixels,
                        result.errorMessage,
                        /*verboseWarnings=*/false,
                        &imageCache,
                        scale)) {
                    LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: Failed to extract node primitive: {}", result.errorMessage);
                    cgltf_free(data);
                    return result;
                }
                ++combinedPrimitives;
            }
        }
        ++combinedNodes;
    }

    // 6. Fallback: If no scene nodes had meshes (e.g. flat glTF mesh library), iterate data->meshes directly
    if (combinedPrimitives == 0 && data->meshes_count > 0) {
        constexpr float identityMatrix[16] = {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f
        };
        for (cgltf_size m = 0; m < data->meshes_count; ++m) {
            const cgltf_mesh& mesh = data->meshes[m];
            for (cgltf_size p = 0; p < mesh.primitives_count; ++p) {
                if (!ExtractPrimitiveTransformed(
                        mesh.primitives[p],
                        identityMatrix,
                        glbPath,
                        result.vertices,
                        result.indices,
                        result.diffuseTexturePath,
                        result.textureWidth,
                        result.textureHeight,
                        result.texturePixels,
                        result.errorMessage,
                        /*verboseWarnings=*/false,
                        &imageCache,
                        scale)) {
                    LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: Failed fallback mesh primitive extraction: {}", result.errorMessage);
                    cgltf_free(data);
                    return result;
                }
                ++combinedPrimitives;
            }
            ++combinedNodes;
        }
    }

    // 7. External texture fallback if not embedded in buffer views
    if (result.texturePixels.empty() && !result.diffuseTexturePath.empty() && fs::exists(result.diffuseTexturePath)) {
        if (DecodeImageFromFile(result.diffuseTexturePath.c_str(), result.textureWidth, result.textureHeight, result.texturePixels)) {
            LOG_INFO(::core::LogCategory::Resource, "GltfImporter: Decoded external texture '{}' ({}x{} RGBA)", result.diffuseTexturePath, result.textureWidth, result.textureHeight);
        }
    }

    cgltf_free(data);

    if (result.vertices.empty()) {
        result.errorMessage = std::format("GLB file '{}' contained no geometry in any primitive", glbPath);
        LOG_ERROR(::core::LogCategory::Resource, "GltfImporter: {}", result.errorMessage);
        return result;
    }

    result.success = true;
    LOG_INFO(
        ::core::LogCategory::Resource,
        "GltfImporter: Successfully imported all scene instances in '{}' ({} nodes/meshes, {} primitives, {} vertices, {} indices, diffuse: '{}')",
        glbPath,
        combinedNodes,
        combinedPrimitives,
        result.vertices.size(),
        result.indices.size(),
        result.diffuseTexturePath.empty() ? "<none>" : result.diffuseTexturePath
    );

    return result;
}

} // namespace core
