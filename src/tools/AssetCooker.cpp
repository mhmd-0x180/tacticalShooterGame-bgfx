#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wfloat-conversion"
#pragma GCC diagnostic ignored "-Wfloat-equal"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif

#include <cgltf.h>

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/StreamWrapper.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_iostream.h>

#include <bx/allocator.h>
#include <bx/file.h>
#include <bx/readerwriter.h>
#include <bimg/bimg.h>
#include <bimg/encode.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include "core/MapFormat.hpp"
#include "core/ModelFormat.hpp"
#include "core/GltfLoader.hpp"
#include "core/vfs/PakTypes.hpp"
#include "core/Logger.hpp"

#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>
#include <string_view>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>
#include <iomanip>
#include <chrono>

namespace fs = std::filesystem;

namespace {

// Math & Coordinate System Transforms
struct Mat4 {
    float m[16]{1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1};
};

inline void MulPoint(const Mat4& a, const float v[3], float out[3]) noexcept {
    const float gx = a.m[0] * v[0] + a.m[4] * v[1] + a.m[8]  * v[2] + a.m[12];
    const float gy = a.m[1] * v[0] + a.m[5] * v[1] + a.m[9]  * v[2] + a.m[13];
    const float gz = a.m[2] * v[0] + a.m[6] * v[1] + a.m[10] * v[2] + a.m[14];

    out[0] = gx;
    out[1] = -gz;
    out[2] = gy;
}

inline void MulDir(const Mat4& a, const float v[3], float out[3]) noexcept {
    const float gx = a.m[0] * v[0] + a.m[4] * v[1] + a.m[8]  * v[2];
    const float gy = a.m[1] * v[0] + a.m[5] * v[1] + a.m[9]  * v[2];
    const float gz = a.m[2] * v[0] + a.m[6] * v[1] + a.m[10] * v[2];

    const float enx = gx;
    const float eny = -gz;
    const float enz = gy;

    const float len = std::sqrt(enx * enx + eny * eny + enz * enz);
    if (len > 1e-8f) {
        out[0] = enx / len;
        out[1] = eny / len;
        out[2] = enz / len;
    } else {
        out[0] = 0.0f;
        out[1] = 0.0f;
        out[2] = 1.0f;
    }
}

inline float Det3(const Mat4& a) noexcept {
    return a.m[0] * (a.m[5] * a.m[10] - a.m[6] * a.m[9])
         - a.m[4] * (a.m[1] * a.m[10] - a.m[2] * a.m[9])
         + a.m[8] * (a.m[1] * a.m[6]  - a.m[2] * a.m[5]);
}

inline bool StartsWithNoCase(std::string_view str, std::string_view prefix) noexcept {
    if (str.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(str[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) return false;
    }
    return true;
}

inline bool ContainsNoCase(std::string_view str, std::string_view sub) noexcept {
    auto it = std::search(str.begin(), str.end(), sub.begin(), sub.end(),
        [](char ch1, char ch2) {
            return std::tolower(static_cast<unsigned char>(ch1)) ==
                   std::tolower(static_cast<unsigned char>(ch2));
        });
    return it != str.end();
}

inline core::SurfaceMaterial ParseSurfaceMaterial(std::string_view name) noexcept {
    if (ContainsNoCase(name, "concrete")) return core::SurfaceMaterial::Concrete;
    if (ContainsNoCase(name, "wood"))     return core::SurfaceMaterial::Wood;
    if (ContainsNoCase(name, "metal"))    return core::SurfaceMaterial::Metal;
    if (ContainsNoCase(name, "dirt"))     return core::SurfaceMaterial::Dirt;
    if (ContainsNoCase(name, "glass"))    return core::SurfaceMaterial::Glass;
    if (ContainsNoCase(name, "flesh"))    return core::SurfaceMaterial::Flesh;
    return core::SurfaceMaterial::Default;
}

struct MaterialBatchBuilder {
    std::vector<core::MapVertex> vertices{};
    std::vector<uint32_t>        indices{};
    float                        aabbMin[3]{ 1e30f,  1e30f,  1e30f};
    float                        aabbMax[3]{-1e30f, -1e30f, -1e30f};

    void UpdateBounds(const float p[3]) noexcept {
        for (int k = 0; k < 3; ++k) {
            aabbMin[k] = std::min(aabbMin[k], p[k]);
            aabbMax[k] = std::max(aabbMax[k], p[k]);
        }
    }
};

void PrintProgressBar(double current, double total, const std::string& prefix, const std::string& extra = "") {
    const int barWidth = 30;
    const double ratio = (total > 0.0) ? std::clamp(current / total, 0.0, 1.0) : 1.0;
    const int pos = static_cast<int>(barWidth * ratio);

    std::cout << "\r" << prefix << " [";
    for (int i = 0; i < barWidth; ++i) {
        if (i < pos) std::cout << "=";
        else if (i == pos) std::cout << ">";
        else std::cout << " ";
    }
    std::cout << "] " << std::fixed << std::setprecision(1) << (ratio * 100.0) << "% ("
              << static_cast<int>(current) << "/" << static_cast<int>(total) << ") " << extra << "    " << std::flush;
}

} // namespace

// -----------------------------------------------------------------------------
// MAP BAKING SUBROUTINE
// -----------------------------------------------------------------------------
bool BakeMapFile(const fs::path& inputPath, const fs::path& outputPath, const fs::path& mapTexDir) {
    const auto tStart = std::chrono::high_resolution_clock::now();
    std::cout << "\n[Bake Map] Ingesting: " << inputPath.filename().string() << "\n";

    cgltf_options options{};
    cgltf_data* data = nullptr;
    cgltf_result res = cgltf_parse_file(&options, inputPath.string().c_str(), &data);
    if (res != cgltf_result_success || !data) {
        std::cerr << "  [Error] Failed to parse GLB: " << inputPath << "\n";
        return false;
    }

    res = cgltf_load_buffers(&options, data, inputPath.string().c_str());
    if (res != cgltf_result_success) {
        std::cerr << "  [Error] Failed to load GLB buffers: " << inputPath << "\n";
        cgltf_free(data);
        return false;
    }

    std::vector<core::MaterialEntry>         materials;
    std::unordered_map<const cgltf_material*, uint32_t> materialIndexMap;
    std::unordered_map<uint32_t, MaterialBatchBuilder>  materialBatches;

    JPH::VertexList                          joltVertices;
    JPH::IndexedTriangleList                 joltTriangles;

    std::vector<core::SpawnPoint>            spawnPoints;
    std::vector<core::BombSiteVolume>        bombSites;

    float globalMapMin[3] = { 1e30f,  1e30f,  1e30f};
    float globalMapMax[3] = {-1e30f, -1e30f, -1e30f};

    fs::create_directories(mapTexDir);
    std::unordered_map<const cgltf_image*, std::string> extractedImages;

    // Count only unique images referenced by materials so progress bar reflects actual work
    std::unordered_set<const cgltf_image*> referencedImages;
    for (size_t m = 0; m < data->materials_count; ++m) {
        const auto& mat = data->materials[m];
        if (mat.has_pbr_metallic_roughness && mat.pbr_metallic_roughness.base_color_texture.texture &&
            mat.pbr_metallic_roughness.base_color_texture.texture->image) {
            referencedImages.insert(mat.pbr_metallic_roughness.base_color_texture.texture->image);
        }
    }
    const size_t totalImages = referencedImages.empty() ? data->images_count : referencedImages.size();
    size_t processedImages = 0;

    auto ExtractImage = [&](const cgltf_image* img) -> std::string {
        if (!img) return "";
        auto it = extractedImages.find(img);
        if (it != extractedImages.end()) return it->second;

        processedImages++;
        std::string relPath;
        SDL_Surface* surface = nullptr;

        if (img->buffer_view) {
            const uint8_t* base = static_cast<const uint8_t*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
            const size_t sz = img->buffer_view->size;
            SDL_IOStream* io = SDL_IOFromConstMem(base, sz);
            if (io) {
                if (sz >= 4 && base[0] == 0x89 && base[1] == 'P' && base[2] == 'N' && base[3] == 'G') {
                    surface = SDL_LoadPNG_IO(io, true);
                } else {
                    surface = SDL_LoadJPG_IO(io, true);
                    if (!surface) {
                        SDL_IOStream* retry = SDL_IOFromConstMem(base, sz);
                        if (retry) surface = SDL_LoadPNG_IO(retry, true);
                    }
                }
            }
        } else if (img->uri && std::strncmp(img->uri, "data:", 5) != 0) {
            std::string decodedUri = img->uri;
            cgltf_decode_uri(&decodedUri[0]);
            decodedUri.resize(std::strlen(decodedUri.c_str()));
            fs::path extPath = inputPath.parent_path() / decodedUri;
            if (fs::exists(extPath)) {
                surface = SDL_LoadPNG(extPath.string().c_str());
                if (!surface) surface = SDL_LoadJPG(extPath.string().c_str());
            }
        }

        if (!surface) {
            std::cerr << "\n  [Warn] Image failed to decode: "
                      << (img->name ? img->name : "(unnamed)")
                      << " uri=" << (img->uri ? img->uri : "(embedded)")
                      << " mime=" << (img->mime_type ? img->mime_type : "(none)")
                      << " bytes=" << (img->buffer_view ? img->buffer_view->size : 0)
                      << " SDL_Error=" << SDL_GetError() << "\n";
        }

        if (surface) {
            uint32_t imgIdx = static_cast<uint32_t>(extractedImages.size());
            std::string baseFileName = "tex_" + std::to_string(imgIdx);
            std::string pngFileName = baseFileName + ".png";
            std::string ddsFileName = baseFileName + ".dds";

            fs::path pngDiskPath = mapTexDir / pngFileName;
            fs::path ddsDiskPath = mapTexDir / ddsFileName;

            PrintProgressBar(static_cast<double>(processedImages), static_cast<double>(totalImages), "  [Bake Map] Textures (BC1/BC3 + Mips):", baseFileName);

            SDL_Surface* converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
            SDL_DestroySurface(surface);
            surface = nullptr;

            if (converted) {
                const uint32_t width = static_cast<uint32_t>(converted->w);
                const uint32_t height = static_cast<uint32_t>(converted->h);

                bx::DefaultAllocator allocator;
                bimg::ImageContainer* baseImage = bimg::imageAlloc(
                    &allocator,
                    bimg::TextureFormat::RGBA8,
                    static_cast<uint16_t>(width),
                    static_cast<uint16_t>(height),
                    0, 1, false, false, converted->pixels
                );

                if (baseImage) {
                    bool hasAlpha = false;
                    const uint8_t* pix = static_cast<const uint8_t*>(converted->pixels);
                    const size_t totalPixels = static_cast<size_t>(width * height);
                    for (size_t p = 0; p < totalPixels; ++p) {
                        if (pix[p * 4 + 3] < 250) {
                            hasAlpha = true;
                            break;
                        }
                    }

                    bimg::ImageContainer* rgbaImage = bimg::imageGenerateMips(&allocator, *baseImage, false);
                    bimg::imageFree(baseImage);

                    if (rgbaImage) {
                        const bimg::TextureFormat::Enum compFmt = hasAlpha ? bimg::TextureFormat::BC3 : bimg::TextureFormat::BC1;
                        bx::Error err;
                        bimg::ImageContainer* ddsImage = bimg::imageEncode(
                            &allocator,
                            compFmt,
                            bimg::Quality::Fastest,
                            *rgbaImage,
                            &err
                        );

                        if (ddsImage && err.isOk()) {
                            bx::FileWriter writer;
                            bx::FilePath ddsBxPath(ddsDiskPath.string().c_str());
                            if (bx::open(&writer, ddsBxPath, false, &err)) {
                                bimg::imageWriteDds(&writer, *ddsImage, ddsImage->m_data, ddsImage->m_size, &err);
                                bx::close(&writer);
                                if (err.isOk()) {
                                    relPath = "maps/textures/" + inputPath.stem().string() + "/" + ddsFileName;
                                }
                            }
                            bimg::imageFree(ddsImage);
                        }
                        bimg::imageFree(rgbaImage);
                    }
                }

                if (relPath.empty()) {
                    if (SDL_SavePNG(converted, pngDiskPath.string().c_str())) {
                        relPath = "maps/textures/" + inputPath.stem().string() + "/" + pngFileName;
                    }
                }
                SDL_DestroySurface(converted);
            }
        }

        extractedImages[img] = relPath;
        return relPath;
    };

    auto GetOrCreateMaterial = [&](const cgltf_material* mat) -> uint32_t {
        if (mat) {
            auto it = materialIndexMap.find(mat);
            if (it != materialIndexMap.end()) return it->second;
        }

        uint32_t newIndex = static_cast<uint32_t>(materials.size());
        core::MaterialEntry entry{};
        std::memset(&entry, 0, sizeof(entry));

        entry.baseColor[0] = 1.0f;
        entry.baseColor[1] = 1.0f;
        entry.baseColor[2] = 1.0f;
        entry.baseColor[3] = 1.0f;
        entry.metallicFactor = 0.0f;
        entry.roughnessFactor = 0.7f;
        entry.surfaceType = static_cast<uint8_t>(core::SurfaceMaterial::Default);
        entry.hasAlpha = 0;

        if (mat) {
            if (mat->name) {
                std::strncpy(entry.name, mat->name, sizeof(entry.name) - 1);
                entry.surfaceType = static_cast<uint8_t>(ParseSurfaceMaterial(mat->name));
            }
            if (mat->has_pbr_metallic_roughness) {
                const auto& pbr = mat->pbr_metallic_roughness;
                for (int k = 0; k < 4; ++k) entry.baseColor[k] = pbr.base_color_factor[k];
                entry.metallicFactor = pbr.metallic_factor;
                entry.roughnessFactor = pbr.roughness_factor;
                if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image) {
                    std::string texRel = ExtractImage(pbr.base_color_texture.texture->image);
                    if (!texRel.empty()) {
                        std::strncpy(entry.diffuseTexture, texRel.c_str(), sizeof(entry.diffuseTexture) - 1);
                    }
                }
            }
            if (mat->alpha_mode != cgltf_alpha_mode_opaque) {
                entry.hasAlpha = 1;
            }
            materialIndexMap[mat] = newIndex;
        } else {
            std::strncpy(entry.name, "Default_Material", sizeof(entry.name) - 1);
        }

        materials.push_back(entry);
        return newIndex;
    };

    // Guarantee default material at index 0
    GetOrCreateMaterial(nullptr);

    for (size_t n = 0; n < data->nodes_count; ++n) {
        const cgltf_node* node = &data->nodes[n];
        Mat4 world;
        float localM[16]{1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1};
        cgltf_node_transform_world(node, localM);
        std::memcpy(world.m, localM, sizeof(world.m));

        std::string_view nodeName = node->name ? node->name : "";
        if (StartsWithNoCase(nodeName, "Spawn_") || StartsWithNoCase(nodeName, "SpawnPoint_")) {
            core::SpawnPoint sp{};
            std::memset(&sp, 0, sizeof(sp));
            float zero[3] = {0, 0, 0};
            MulPoint(world, zero, sp.position);
            sp.yaw = 0.0f;
            sp.team = ContainsNoCase(nodeName, "CT") ? 1 : 0;
            spawnPoints.push_back(sp);
            continue;
        }

        if (StartsWithNoCase(nodeName, "BombSite_") || StartsWithNoCase(nodeName, "Site_") || StartsWithNoCase(nodeName, "Bomb_")) {
            core::BombSiteVolume bsv{};
            std::memset(&bsv, 0, sizeof(bsv));
            bsv.siteId = ContainsNoCase(nodeName, "B") ? 1 : 0;
            const size_t copyLen = std::min(nodeName.size(), sizeof(bsv.siteName) - 1);
            std::memcpy(bsv.siteName, nodeName.data(), copyLen);
            bsv.siteName[copyLen] = '\0';

            float minB[3] = { 1e30f,  1e30f,  1e30f};
            float maxB[3] = {-1e30f, -1e30f, -1e30f};

            if (node->mesh) {
                for (size_t p = 0; p < node->mesh->primitives_count; ++p) {
                    const cgltf_primitive& prim = node->mesh->primitives[p];
                    const cgltf_accessor* pos = nullptr;
                    for (size_t a = 0; a < prim.attributes_count; ++a) {
                        if (prim.attributes[a].type == cgltf_attribute_type_position) {
                            pos = prim.attributes[a].data;
                            break;
                        }
                    }
                    if (pos) {
                        for (size_t i = 0; i < pos->count; ++i) {
                            float pt[3] = {0, 0, 0};
                            float ep[3] = {0, 0, 0};
                            cgltf_accessor_read_float(pos, i, pt, 3);
                            MulPoint(world, pt, ep);
                            for (int k = 0; k < 3; ++k) {
                                minB[k] = std::min(minB[k], ep[k]);
                                maxB[k] = std::max(maxB[k], ep[k]);
                            }
                        }
                    }
                }
            } else {
                float center[3] = {0, 0, 0};
                float zero[3] = {0, 0, 0};
                MulPoint(world, zero, center);
                for (int k = 0; k < 3; ++k) {
                    minB[k] = center[k] - 2.5f;
                    maxB[k] = center[k] + 2.5f;
                }
            }

            for (int k = 0; k < 3; ++k) {
                bsv.minBounds[k] = minB[k];
                bsv.maxBounds[k] = maxB[k];
            }
            bombSites.push_back(bsv);
            continue;
        }

        if (!node->mesh) continue;

        const bool isCollision = StartsWithNoCase(nodeName, "Col_") || StartsWithNoCase(nodeName, "Collision_") ||
                                 StartsWithNoCase(nodeName, "UCX_") || StartsWithNoCase(nodeName, "M_Col_");
        const core::SurfaceMaterial surfMat = ParseSurfaceMaterial(nodeName);
        const bool flipWinding = (Det3(world) < 0.0f);

        for (size_t p = 0; p < node->mesh->primitives_count; ++p) {
            const cgltf_primitive& prim = node->mesh->primitives[p];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor* pos = nullptr;
            const cgltf_accessor* norm = nullptr;
            const cgltf_accessor* tex = nullptr;

            for (size_t a = 0; a < prim.attributes_count; ++a) {
                const cgltf_attribute& attr = prim.attributes[a];
                if (attr.index != 0) continue; // Strictly sample TEXCOORD_0 / NORMAL_0 / POSITION_0
                if (attr.type == cgltf_attribute_type_position)  pos  = attr.data;
                if (attr.type == cgltf_attribute_type_normal)    norm = attr.data;
                if (attr.type == cgltf_attribute_type_texcoord)  tex  = attr.data;
            }
            if (!pos) continue;

            if (isCollision) {
                const uint32_t baseVert = static_cast<uint32_t>(joltVertices.size());
                for (size_t i = 0; i < pos->count; ++i) {
                    float pRaw[3] = {0, 0, 0};
                    float pEngine[3] = {0, 0, 0};
                    cgltf_accessor_read_float(pos, i, pRaw, 3);
                    MulPoint(world, pRaw, pEngine);
                    joltVertices.push_back(JPH::Float3(pEngine[0], pEngine[1], pEngine[2]));
                }
                const size_t indexCount = prim.indices ? prim.indices->count : pos->count;
                for (size_t i = 0; i < indexCount; i += 3) {
                    uint32_t i0 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 0)) : static_cast<uint32_t>(i + 0);
                    uint32_t i1 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 1)) : static_cast<uint32_t>(i + 1);
                    uint32_t i2 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 2)) : static_cast<uint32_t>(i + 2);

                    if (flipWinding) std::swap(i1, i2);
                    joltTriangles.push_back(JPH::IndexedTriangle(
                        baseVert + i0, baseVert + i1, baseVert + i2,
                        0, static_cast<uint32_t>(surfMat)
                    ));
                }
                continue;
            }

            const uint32_t matIndex = GetOrCreateMaterial(prim.material);
            MaterialBatchBuilder& batch = materialBatches[matIndex];
            const uint32_t batchBaseVert = static_cast<uint32_t>(batch.vertices.size());

            for (size_t i = 0; i < pos->count; ++i) {
                core::MapVertex v{};
                float pRaw[3] = {0, 0, 0};
                cgltf_accessor_read_float(pos, i, pRaw, 3);
                MulPoint(world, pRaw, v.position);

                if (norm) {
                    float nRaw[3] = {0, 0, 0};
                    cgltf_accessor_read_float(norm, i, nRaw, 3);
                    MulDir(world, nRaw, v.normal);
                } else {
                    v.normal[0] = 0.0f; v.normal[1] = 0.0f; v.normal[2] = 1.0f;
                }

                if (tex) {
                    cgltf_accessor_read_float(tex, i, v.uv, 2);
                } else {
                    v.uv[0] = 0.0f; v.uv[1] = 0.0f;
                }

                batch.UpdateBounds(v.position);
                for (int k = 0; k < 3; ++k) {
                    globalMapMin[k] = std::min(globalMapMin[k], v.position[k]);
                    globalMapMax[k] = std::max(globalMapMax[k], v.position[k]);
                }
                batch.vertices.push_back(v);
            }

            const size_t indexCount = prim.indices ? prim.indices->count : pos->count;
            batch.indices.reserve(batch.indices.size() + indexCount);

            for (size_t i = 0; i < indexCount; i += 3) {
                uint32_t i0 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 0)) : static_cast<uint32_t>(i + 0);
                uint32_t i1 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 1)) : static_cast<uint32_t>(i + 1);
                uint32_t i2 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 2)) : static_cast<uint32_t>(i + 2);

                if (flipWinding) std::swap(i1, i2);
                batch.indices.push_back(batchBaseVert + i0);
                batch.indices.push_back(batchBaseVert + i1);
                batch.indices.push_back(batchBaseVert + i2);
            }
        }
    }

    cgltf_free(data);

    if (joltTriangles.empty() && !materialBatches.empty()) {
        for (auto& [matIdx, batch] : materialBatches) {
            const uint32_t baseVert = static_cast<uint32_t>(joltVertices.size());
            for (const auto& v : batch.vertices) {
                joltVertices.push_back(JPH::Float3(v.position[0], v.position[1], v.position[2]));
            }
            for (size_t i = 0; i < batch.indices.size(); i += 3) {
                joltTriangles.push_back(JPH::IndexedTriangle(
                    baseVert + batch.indices[i + 0],
                    baseVert + batch.indices[i + 1],
                    baseVert + batch.indices[i + 2],
                    0,
                    static_cast<uint32_t>(core::SurfaceMaterial::Concrete)
                ));
            }
        }
    }

    std::vector<uint8_t> cookedPhysicsBlob;
    if (!joltTriangles.empty()) {
        JPH::MeshShapeSettings meshSettings(joltVertices, joltTriangles);
        meshSettings.mMaxTrianglesPerLeaf = 4;
        JPH::ShapeSettings::ShapeResult result = meshSettings.Create();
        if (result.IsValid()) {
            JPH::Ref<JPH::Shape> shape = result.Get();
            std::stringstream ss;
            JPH::StreamOutWrapper streamWrapper(ss);
            shape->SaveBinaryState(streamWrapper);
            std::string str = ss.str();
            cookedPhysicsBlob.assign(str.begin(), str.end());
        }
    }

    std::vector<core::MapVertex> finalVertices;
    std::vector<uint32_t>        finalIndices;
    std::vector<core::DrawBatch> finalBatches;

    for (auto& [matIdx, batch] : materialBatches) {
        if (batch.indices.empty() || batch.vertices.empty()) continue;

        core::DrawBatch db{};
        db.startIndex = static_cast<uint32_t>(finalIndices.size());
        db.indexCount = static_cast<uint32_t>(batch.indices.size());
        db.vertexOffset = static_cast<uint32_t>(finalVertices.size());
        db.materialIndex = matIdx;
        std::memcpy(db.minBounds, batch.aabbMin, sizeof(db.minBounds));
        std::memcpy(db.maxBounds, batch.aabbMax, sizeof(db.maxBounds));

        finalBatches.push_back(db);
        finalVertices.insert(finalVertices.end(), batch.vertices.begin(), batch.vertices.end());
        finalIndices.reserve(finalIndices.size() + batch.indices.size());
        for (uint32_t idx : batch.indices) {
            finalIndices.push_back(db.vertexOffset + idx);
        }
    }

    fs::create_directories(outputPath.parent_path());
    std::ofstream outFile(outputPath, std::ios::binary | std::ios::trunc);
    if (!outFile.is_open()) {
        std::cerr << "\n  [Error] Failed to write map binary: " << outputPath << "\n";
        return false;
    }

    core::MapHeader header{};
    header.magic   = core::MAP_MAGIC;
    header.version = core::MAP_VERSION;
    std::strncpy(header.mapName, inputPath.stem().string().c_str(), sizeof(header.mapName) - 1);
    for (int k = 0; k < 3; ++k) {
        header.minBounds[k] = globalMapMin[k];
        header.maxBounds[k] = globalMapMax[k];
    }
    header.vertexCount      = static_cast<uint32_t>(finalVertices.size());
    header.indexCount       = static_cast<uint32_t>(finalIndices.size());
    header.batchCount       = static_cast<uint32_t>(finalBatches.size());
    header.materialCount    = static_cast<uint32_t>(materials.size());
    header.spawnPointCount  = static_cast<uint32_t>(spawnPoints.size());
    header.bombSiteCount    = static_cast<uint32_t>(bombSites.size());

    outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));

    auto Align16 = [](std::ofstream& s) {
        uint64_t pos = static_cast<uint64_t>(s.tellp());
        if (pos % 16 != 0) {
            size_t pad = 16 - (pos % 16);
            char zero[16]{};
            s.write(zero, static_cast<std::streamsize>(pad));
        }
    };

    Align16(outFile);
    header.vertexDataOffset = static_cast<uint64_t>(outFile.tellp());
    header.vertexDataSize   = finalVertices.size() * sizeof(core::MapVertex);
    if (!finalVertices.empty()) {
        outFile.write(reinterpret_cast<const char*>(finalVertices.data()), static_cast<std::streamsize>(header.vertexDataSize));
    }

    Align16(outFile);
    header.indexDataOffset = static_cast<uint64_t>(outFile.tellp());
    header.indexDataSize   = finalIndices.size() * sizeof(uint32_t);
    if (!finalIndices.empty()) {
        outFile.write(reinterpret_cast<const char*>(finalIndices.data()), static_cast<std::streamsize>(header.indexDataSize));
    }

    Align16(outFile);
    header.batchDataOffset = static_cast<uint64_t>(outFile.tellp());
    header.batchDataSize   = finalBatches.size() * sizeof(core::DrawBatch);
    if (!finalBatches.empty()) {
        outFile.write(reinterpret_cast<const char*>(finalBatches.data()), static_cast<std::streamsize>(header.batchDataSize));
    }

    Align16(outFile);
    header.materialDataOffset = static_cast<uint64_t>(outFile.tellp());
    header.materialDataSize   = materials.size() * sizeof(core::MaterialEntry);
    if (!materials.empty()) {
        outFile.write(reinterpret_cast<const char*>(materials.data()), static_cast<std::streamsize>(header.materialDataSize));
    }

    Align16(outFile);
    header.spawnDataOffset = static_cast<uint64_t>(outFile.tellp());
    header.spawnDataSize   = spawnPoints.size() * sizeof(core::SpawnPoint);
    if (!spawnPoints.empty()) {
        outFile.write(reinterpret_cast<const char*>(spawnPoints.data()), static_cast<std::streamsize>(header.spawnDataSize));
    }

    Align16(outFile);
    header.bombSiteDataOffset = static_cast<uint64_t>(outFile.tellp());
    header.bombSiteDataSize   = bombSites.size() * sizeof(core::BombSiteVolume);
    if (!bombSites.empty()) {
        outFile.write(reinterpret_cast<const char*>(bombSites.data()), static_cast<std::streamsize>(header.bombSiteDataSize));
    }

    Align16(outFile);
    header.physicsDataOffset = static_cast<uint64_t>(outFile.tellp());
    header.physicsDataSize   = cookedPhysicsBlob.size();
    if (!cookedPhysicsBlob.empty()) {
        outFile.write(reinterpret_cast<const char*>(cookedPhysicsBlob.data()), static_cast<std::streamsize>(header.physicsDataSize));
    }

    const uint64_t totalFileSize = static_cast<uint64_t>(outFile.tellp());
    outFile.seekp(0, std::ios::beg);
    outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));
    outFile.close();

    const double elapsed = std::chrono::duration<double, std::milli>(std::chrono::high_resolution_clock::now() - tStart).count();
    std::cout << "\r  [Done Map] " << inputPath.stem().string() << " -> " << (static_cast<double>(totalFileSize) / (1024.0 * 1024.0))
              << " MB (" << header.vertexCount << " verts, " << materials.size() << " materials, "
              << (static_cast<double>(header.physicsDataSize) / 1024.0) << " KB BVH) in " << std::fixed << std::setprecision(1) << elapsed << " ms       \n";

    return true;
}

// -----------------------------------------------------------------------------
// MODEL BAKING SUBROUTINES
// -----------------------------------------------------------------------------
static fs::path GetBakedModelPath(const fs::path& glbPath, const std::string& newExt) {
    std::string relStr = glbPath.generic_string();
    if (relStr.find("assets/models/") != std::string::npos) {
        std::string sub = relStr.substr(relStr.find("assets/models/") + 14); // e.g. "characters/character.glb"
        fs::path p = fs::path("assets") / "baked" / "models" / sub;
        fs::path dir = p.parent_path();
        std::string stem = p.stem().string();
        fs::path outP = dir / (stem + newExt);
        fs::create_directories(outP.parent_path());
        return outP;
    }
    // Fallback: assets/baked/models/<filename>
    fs::path p = fs::path("assets") / "baked" / "models" / (glbPath.stem().string() + newExt);
    fs::create_directories(p.parent_path());
    return p;
}

bool BakeModelFile(const fs::path& glbPath) {
    const fs::path tmdlPath = GetBakedModelPath(glbPath, ".tmdl");
    core::LoadedModel model{};
    if (!core::LoadGlb(glbPath.string(), model)) {
        std::cerr << "  [Error] Failed to parse GLB: " << glbPath << "\n";
        return false;
    }
    if (!core::SaveModelToBinary(tmdlPath.string(), model)) {
        std::cerr << "  [Error] Failed to write binary model: " << tmdlPath << "\n";
        return false;
    }
    return true;
}

bool BakeCharacterFile(const fs::path& glbPath) {
    bool ok = true;
    core::CharacterRenderModel renderModel{};
    if (core::LoadCharacterRenderModel(glbPath.string(), renderModel)) {
        const fs::path bodyPath = GetBakedModelPath(glbPath, "_body.tmdl");
        const fs::path headPath = GetBakedModelPath(glbPath, "_head.tmdl");
        if (!core::SaveModelToBinary(bodyPath.string(), renderModel.bodyModel)) {
            ok = false;
        }
        if (renderModel.hasSeparateHead) {
            if (!core::SaveModelToBinary(headPath.string(), renderModel.headModel)) {
                ok = false;
            }
        }
    }
    core::CharacterMeshSet meshSet{};
    if (core::LoadCharacterMeshes(glbPath.string(), meshSet)) {
        const fs::path thitPath = GetBakedModelPath(glbPath, ".thit");
        if (!core::SaveCharacterMeshesToBinary(thitPath.string(), meshSet)) {
            ok = false;
        }
    }
    return ok;
}

// -----------------------------------------------------------------------------
// PAK PACKAGING SUBROUTINE
// -----------------------------------------------------------------------------
static const std::unordered_set<std::string> RUNTIME_ASSET_EXTENSIONS = {
    ".tmdl", ".thit", ".bin", ".dds", ".png", ".jpg", ".jpeg",
    ".rml", ".rcss", ".ttf", ".otf", ".mp3", ".wav", ".ogg", ".flac",
    ".json", ".ini"
};

struct FileToPack {
    fs::path diskPath;
    std::string relativePath;
    uint64_t pathHash{0};
    uint64_t fileSize{0};
};

bool PackDirectoryToPak(const fs::path& inputDir, const fs::path& outputPak) {
    if (outputPak.has_parent_path()) {
        fs::create_directories(outputPak.parent_path());
    }

    std::vector<FileToPack> files;
    const std::string dirName = inputDir.filename().generic_string();
    const bool isRootLike = (dirName == "assets" || dirName == "baked");

    for (const auto& entry : fs::recursive_directory_iterator(inputDir)) {
        if (entry.is_regular_file()) {
            std::string ext = entry.path().extension().generic_string();
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

            if (!RUNTIME_ASSET_EXTENSIONS.contains(ext)) continue;

            std::string relStr;
            if (isRootLike) {
                relStr = fs::relative(entry.path(), inputDir).generic_string();
            } else {
                relStr = dirName + "/" + fs::relative(entry.path(), inputDir).generic_string();
            }

            const uint64_t hash = core::vfs::HashPath(relStr);
            const uint64_t sz = static_cast<uint64_t>(entry.file_size());

            files.push_back({entry.path(), relStr, hash, sz});
        }
    }

    std::sort(files.begin(), files.end(), [](const FileToPack& a, const FileToPack& b) {
        return a.pathHash < b.pathHash;
    });

    std::ofstream out(outputPak, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        std::cerr << "  [Error] Failed to open output pak file: " << outputPak << "\n";
        return false;
    }

    core::vfs::PakHeader header{};
    header.magic = core::vfs::PAK_MAGIC;
    header.version = core::vfs::PAK_VERSION;
    header.entryCount = static_cast<uint64_t>(files.size());
    header.tocOffset = 0;
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));

    std::vector<core::vfs::PakEntry> entries;
    entries.reserve(files.size());
    std::vector<uint8_t> buffer;
    const size_t totalFiles = files.size();

    for (size_t i = 0; i < files.size(); ++i) {
        const auto& f = files[i];

        uint64_t currentPos = static_cast<uint64_t>(out.tellp());
        if (currentPos % core::vfs::PAK_ALIGNMENT != 0) {
            size_t padBytes = core::vfs::PAK_ALIGNMENT - (currentPos % core::vfs::PAK_ALIGNMENT);
            const uint8_t zeroPadding[64]{};
            out.write(reinterpret_cast<const char*>(zeroPadding), static_cast<std::streamsize>(padBytes));
            currentPos += padBytes;
        }

        core::vfs::PakEntry entry{};
        entry.pathHash = f.pathHash;
        entry.byteOffset = currentPos;
        entry.compressedSize = f.fileSize;
        entry.uncompressedSize = f.fileSize;
        entry.compression = static_cast<uint8_t>(core::vfs::CompressionType::None);

        if (f.fileSize > 0) {
            std::ifstream in(f.diskPath, std::ios::binary);
            if (!in.is_open()) {
                std::cerr << "\n  [Error] Failed to read source file: " << f.diskPath << "\n";
                return false;
            }
            buffer.resize(static_cast<size_t>(f.fileSize));
            in.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(f.fileSize));
            out.write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::streamsize>(f.fileSize));
        }

        entries.push_back(entry);

        // Clean double progress display: Bar + Percent + Current File (without spamming 300 lines)
        PrintProgressBar(static_cast<double>(i + 1), static_cast<double>(totalFiles), "  [Packing]", f.relativePath);
    }

    uint64_t tocPos = static_cast<uint64_t>(out.tellp());
    if (tocPos % core::vfs::PAK_ALIGNMENT != 0) {
        size_t padBytes = core::vfs::PAK_ALIGNMENT - (tocPos % core::vfs::PAK_ALIGNMENT);
        const uint8_t zeroPadding[64]{};
        out.write(reinterpret_cast<const char*>(zeroPadding), static_cast<std::streamsize>(padBytes));
        tocPos += padBytes;
    }

    header.tocOffset = tocPos;
    out.write(reinterpret_cast<const char*>(entries.data()),
              static_cast<std::streamsize>(entries.size() * sizeof(core::vfs::PakEntry)));

    out.seekp(0, std::ios::beg);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.close();

    // Build category breakdown and list key non-texture files grouped by category
    struct SummaryItem {
        std::string path;
        uint64_t size;
    };
    std::vector<SummaryItem> nonTextureItems;
    size_t textureCount = 0;
    uint64_t textureBytes = 0;

    for (const auto& f : files) {
        if (f.relativePath.find("textures/") != std::string::npos ||
            f.relativePath.ends_with(".dds")) {
            textureCount++;
            textureBytes += f.fileSize;
        } else {
            nonTextureItems.push_back({f.relativePath, f.fileSize});
        }
    }

    // Helper for category prioritization: Maps, Models/Characters, UI, Shaders, Audio, Fonts, Other
    auto GetCategoryRank = [](const std::string& p) -> int {
        if (p.starts_with("maps/")) return 1;
        if (p.starts_with("models/")) return 2;
        if (p.starts_with("ui/")) return 3;
        if (p.starts_with("shaders/")) return 4;
        if (p.starts_with("audio/")) return 5;
        if (p.starts_with("fonts/")) return 6;
        return 7;
    };

    std::sort(nonTextureItems.begin(), nonTextureItems.end(), [&](const SummaryItem& a, const SummaryItem& b) {
        int rankA = GetCategoryRank(a.path);
        int rankB = GetCategoryRank(b.path);
        if (rankA != rankB) return rankA < rankB;
        return a.path < b.path;
    });

    std::cout << "\n\n  --- Packed Content Summary ---\n";
    std::string currentCategory = "";
    for (const auto& item : nonTextureItems) {
        std::string catName = "Other";
        if (item.path.starts_with("maps/")) catName = "Maps";
        else if (item.path.starts_with("models/characters/")) catName = "Characters";
        else if (item.path.starts_with("models/")) catName = "Models";
        else if (item.path.starts_with("ui/")) catName = "UI & Stylesheets";
        else if (item.path.starts_with("shaders/")) catName = "Shaders";
        else if (item.path.starts_with("audio/")) catName = "Audio & SFX";
        else if (item.path.starts_with("fonts/")) catName = "Fonts";

        if (catName != currentCategory) {
            currentCategory = catName;
            std::cout << "  [" << currentCategory << "]\n";
        }

        const double mb = static_cast<double>(item.size) / (1024.0 * 1024.0);
        const double kb = static_cast<double>(item.size) / 1024.0;
        std::ostringstream ss;
        ss << "    - " << std::left << std::setw(44) << item.path << " [";
        if (item.size >= 1024 * 1024) {
            ss << std::fixed << std::setprecision(2) << mb << " MB]";
        } else {
            ss << std::fixed << std::setprecision(1) << kb << " KB]";
        }
        std::cout << ss.str() << "\n";
    }

    if (textureCount > 0) {
        std::cout << "  [Textures]\n";
        std::cout << "    - " << std::left << std::setw(44) << ("textures/* (" + std::to_string(textureCount) + " DDS files)")
                  << " [" << std::fixed << std::setprecision(2) << (static_cast<double>(textureBytes) / (1024.0 * 1024.0)) << " MB]\n";
    }

    const uintmax_t finalSize = fs::file_size(outputPak);
    std::cout << "  --------------------------------------------------------\n";
    std::cout << "  Archive Total: " << outputPak.string() << " (" << files.size()
              << " assets, " << std::fixed << std::setprecision(2)
              << (static_cast<double>(finalSize) / (1024.0 * 1024.0)) << " MB)\n";

    return true;
}

// -----------------------------------------------------------------------------
// MAIN ENTRY POINT
// -----------------------------------------------------------------------------
int main(int argc, char* argv[]) {
    std::cout << "========================================================\n"
              << "     AssetCooker - Unified Offline Baking & Packaging   \n"
              << "========================================================\n";

    // Initialize Jolt for physics BVH generation
    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();

    const fs::path assetsDir = "assets";
    const fs::path bakedDir  = assetsDir / "baked";
    fs::path outputPak = "build/bin/paks/base.pak";
    bool forceRebake = false;

    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "--force" || arg == "-f") {
            forceRebake = true;
        } else if (!arg.starts_with("-")) {
            outputPak = argv[i];
        }
    }

    const auto tGlobalStart = std::chrono::high_resolution_clock::now();

    // 1. Sync Static Authored & Compiled Assets (audio, fonts, ui, shaders) into assets/baked/
    std::cout << "[Step 1/4] Syncing Static Assets (audio, fonts, ui, shaders)...\n";
    const std::vector<std::string> staticFolders = {"audio", "fonts", "ui", "shaders"};
    for (const auto& folder : staticFolders) {
        fs::path src = assetsDir / folder;
        fs::path dst = bakedDir / folder;
        if (fs::exists(src)) {
            fs::create_directories(dst);
            for (const auto& entry : fs::recursive_directory_iterator(src)) {
                if (entry.is_regular_file()) {
                    fs::path rel = fs::relative(entry.path(), src);
                    fs::path targetPath = dst / rel;
                    fs::create_directories(targetPath.parent_path());
                    if (!fs::exists(targetPath) || fs::last_write_time(entry.path()) > fs::last_write_time(targetPath)) {
                        fs::copy_file(entry.path(), targetPath, fs::copy_options::overwrite_existing);
                    }
                }
            }
        }
    }

    // 2. Bake All 3D Models in assets/models/
    std::cout << "\n[Step 2/4] Checking & Baking Models...\n";
    fs::path modelsDir = assetsDir / "models";
    if (fs::exists(modelsDir)) {
        std::vector<fs::path> modelGlbs;
        for (const auto& entry : fs::recursive_directory_iterator(modelsDir)) {
            if (entry.is_regular_file()) {
                std::string ext = entry.path().extension().string();
                if (ext == ".glb" || ext == ".GLB") {
                    modelGlbs.push_back(entry.path());
                }
            }
        }

        for (size_t i = 0; i < modelGlbs.size(); ++i) {
            const auto& glb = modelGlbs[i];
            const std::string fn = glb.filename().string();
            PrintProgressBar(static_cast<double>(i + 1), static_cast<double>(modelGlbs.size()), "  [Bake Models]", fn);

            if (fn.find("character") != std::string::npos) {
                BakeCharacterFile(glb);
            } else if (fn.find("new_dust2") == std::string::npos) {
                BakeModelFile(glb);
            }
        }
        std::cout << "\n";
    }

    // 3. Bake All Maps in assets/maps/
    std::cout << "[Step 3/4] Checking & Baking Maps...\n";
    fs::path mapsDir = assetsDir / "maps";
    if (fs::exists(mapsDir)) {
        for (const auto& entry : fs::recursive_directory_iterator(mapsDir)) {
            if (entry.is_regular_file()) {
                std::string ext = entry.path().extension().string();
                if (ext == ".glb" || ext == ".GLB" || ext == ".gltf" || ext == ".GLTF") {
                    // Ignore physics collider meshes (they are baked into or alongside the main map)
                    if (entry.path().stem().string().find("_physics") != std::string::npos) {
                        continue;
                    }

                    fs::path mapBin = bakedDir / "maps" / (entry.path().stem().string() + ".bin");
                    fs::path mapTexDir = bakedDir / "maps" / "textures" / entry.path().stem();
                    const bool needsBake = forceRebake || !fs::exists(mapBin) || (fs::last_write_time(entry.path()) > fs::last_write_time(mapBin));
                    if (needsBake) {
                        BakeMapFile(entry.path(), mapBin, mapTexDir);
                    } else {
                        std::cout << "  [Map Up-to-date] " << mapBin.filename().string() << "\n";
                    }
                }
            }
        }
    }

    // 4. Pack into target PAK archive
    std::cout << "\n[Step 4/4] Packing Runtime Archive...\n";
    PackDirectoryToPak(bakedDir, outputPak);

    const double totalElapsed = std::chrono::duration<double, std::milli>(std::chrono::high_resolution_clock::now() - tGlobalStart).count();
    std::cout << "\n========================================================\n"
              << "[Success] All Assets Baked and Packed in " << std::fixed << std::setprecision(2)
              << (totalElapsed / 1000.0) << " seconds!\n"
              << "Destination: " << outputPak.string() << "\n"
              << "========================================================\n";

    return 0;
}
