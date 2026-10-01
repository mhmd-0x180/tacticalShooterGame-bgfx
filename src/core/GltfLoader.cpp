#include "GltfLoader.hpp"
#include "ModelFormat.hpp"
#include "core/vfs/VirtualFileSystem.hpp"
#include <fstream>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_iostream.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <unordered_set>

using namespace core;

namespace {

struct Mat4 { float m[16]; };   // row-major-agnostic: only used via cgltf_node_transform_world + manual multiply

Mat4 Mul(const Mat4& a, const float v[3], float out[3])
{
    // treat a.m as column-major 4x4 (matches cgltf_node_transform_world's glTF convention)
    const float gx = a.m[0]*v[0] + a.m[4]*v[1] + a.m[8]*v[2]  + a.m[12];
    const float gy = a.m[1]*v[0] + a.m[5]*v[1] + a.m[9]*v[2]  + a.m[13];
    const float gz = a.m[2]*v[0] + a.m[6]*v[1] + a.m[10]*v[2] + a.m[14];
    // Convert glTF space (Right-Handed, Y-Up) to Engine space (Right-Handed, Z-Up, Y-Forward):
    out[0] = gx;
    out[1] = -gz;
    out[2] = gy;
    return a;
}

void MulDir(const Mat4& a, const float v[3], float out[3])   // ignores translation, for normals (assumes uniform scale)
{
    const float gx = a.m[0]*v[0] + a.m[4]*v[1] + a.m[8]*v[2];
    const float gy = a.m[1]*v[0] + a.m[5]*v[1] + a.m[9]*v[2];
    const float gz = a.m[2]*v[0] + a.m[6]*v[1] + a.m[10]*v[2];
    // Convert to Engine space:
    const float enx = gx;
    const float eny = -gz;
    const float enz = gy;
    float len = std::sqrt(enx*enx + eny*eny + enz*enz);
    if (len > 1e-8f) { out[0] = enx / len; out[1] = eny / len; out[2] = enz / len; }
    else { out[0] = 0.0f; out[1] = 0.0f; out[2] = 1.0f; }
}

float Det3(const Mat4& a)
{
    return a.m[0]*(a.m[5]*a.m[10]-a.m[6]*a.m[9]) - a.m[4]*(a.m[1]*a.m[10]-a.m[2]*a.m[9]) + a.m[8]*(a.m[1]*a.m[6]-a.m[2]*a.m[5]);
}

bool StartsWithNoCase(const std::string& s, const char* prefix)
{
    size_t n = std::strlen(prefix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower((unsigned char)s[i]) != std::tolower((unsigned char)prefix[i])) return false;
    return true;
}

int GetImage(const cgltf_image* img, const std::string& baseDir, LoadedModel& out,
             std::unordered_map<const cgltf_image*, int>& cache)
{
    auto it = cache.find(img);
    if (it != cache.end()) return it->second;

    SDL_Surface* surface = nullptr;
    if (img->buffer_view) {
        const uint8_t* base = (const uint8_t*)img->buffer_view->buffer->data + img->buffer_view->offset;
        const size_t sz = img->buffer_view->size;
        SDL_IOStream* io = SDL_IOFromConstMem(base, sz);
        if (io) {
            if (sz >= 4 && base[0] == 0x89 && base[1] == 'P' && base[2] == 'N' && base[3] == 'G') {
                surface = SDL_LoadPNG_IO(io, true);
            } else {
                surface = SDL_LoadJPG_IO(io, true);
                if (!surface) {
                    SDL_IOStream* retry = SDL_IOFromConstMem(base, sz);
                    if (retry) {
                        surface = SDL_LoadPNG_IO(retry, true);
                    }
                }
            }
        }
    } else if (img->uri && std::strncmp(img->uri, "data:", 5) != 0) {
        std::string uri = img->uri;
        cgltf_decode_uri(&uri[0]);
        uri.resize(std::strlen(uri.c_str()));
        std::string fullPath = baseDir + uri;
        surface = SDL_LoadPNG(fullPath.c_str());
        if (!surface) {
            surface = SDL_LoadJPG(fullPath.c_str());
        }
    }

    int index = -1;
    if (surface) {
        SDL_Surface* converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(surface);
        if (converted) {
            ImageData d;
            d.width = converted->w;
            d.height = converted->h;
            const size_t byteSize = (size_t)converted->w * (size_t)converted->h * 4;
            d.rgba.resize(byteSize);
            std::memcpy(d.rgba.data(), converted->pixels, byteSize);
            SDL_DestroySurface(converted);
            out.images.push_back(std::move(d));
            index = (int)out.images.size() - 1;
        }
    }
    cache[img] = index;
    return index;
}

} // namespace

bool core::LoadGlb(const std::string& path, LoadedModel& out)
{
    // 1. Check if corresponding baked binary model (.tmdl) exists in VFS or Disk
    std::string tmdlPath = path;
    const size_t dot = tmdlPath.find_last_of('.');
    if (dot != std::string::npos) {
        tmdlPath = tmdlPath.substr(0, dot) + ".tmdl";
    } else {
        tmdlPath += ".tmdl";
    }

    if (LoadModelFromBinary(tmdlPath, out)) {
        return (!out.colIndices.empty() || !out.renderChunks.empty());
    }

    // 2. Try VFS if mounted (.glb)
    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(path);
        if (!mem.empty()) {
            std::string baseDir;
            size_t slash = path.find_last_of("/\\");
            if (slash != std::string::npos) baseDir = path.substr(0, slash + 1);
            return LoadGlbFromMemory(mem, out, baseDir);
        }
    }

    // 2. Disk fallback
    cgltf_options opt{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success) {
        std::fprintf(stderr, "[GltfLoader] failed to parse %s\n", path.c_str());
        return false;
    }
    if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) {
        std::fprintf(stderr, "[GltfLoader] failed to load buffers\n");
        cgltf_free(data);
        return false;
    }

    std::string baseDir;
    size_t slash = path.find_last_of("/\\");
    if (slash != std::string::npos) baseDir = path.substr(0, slash + 1);

    std::unordered_map<const cgltf_image*, int>       imageCache;
    std::unordered_map<const cgltf_material*, size_t> chunkOf;

    const float inf = std::numeric_limits<float>::max();
    for (int i = 0; i < 3; ++i) { out.boundsMin[i] = inf; out.boundsMax[i] = -inf; }

    for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
        const cgltf_node* node = &data->nodes[ni];
        std::string name = node->name ? node->name : "";

        Mat4 world;
        cgltf_node_transform_world(node, world.m);

        if (!node->mesh) {
            if (StartsWithNoCase(name, "spawn")) {
                out.hasSpawn = true;
                float zero[3] = {0, 0, 0};
                Mul(world, zero, out.spawn);
            }
            continue;
        }

        const bool colOnly    = StartsWithNoCase(name, "COL_");
        const bool renderOnly = StartsWithNoCase(name, "NOCOL_");
        const bool flip       = Det3(world) < 0.0f;

        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
            const cgltf_primitive& prim = node->mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor *pos = nullptr, *nrm = nullptr, *uv = nullptr;
            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                const cgltf_attribute& a = prim.attributes[ai];
                if (a.index != 0) continue;
                if (a.type == cgltf_attribute_type_position) pos = a.data;
                else if (a.type == cgltf_attribute_type_normal) nrm = a.data;
                else if (a.type == cgltf_attribute_type_texcoord) uv = a.data;
            }
            if (!pos) continue;

            std::vector<Vertex> verts(pos->count);
            for (size_t i = 0; i < pos->count; ++i) {
                float p[3] = {0, 0, 0}, n[3] = {0, 1, 0}, t[2] = {0, 0};
                cgltf_accessor_read_float(pos, i, p, 3);
                if (nrm) cgltf_accessor_read_float(nrm, i, n, 3);
                if (uv)  cgltf_accessor_read_float(uv, i, t, 2);
                Mul(world, p, verts[i].pos);
                MulDir(world, n, verts[i].normal);
                verts[i].uv[0] = t[0]; verts[i].uv[1] = t[1];
            }

            size_t ic = prim.indices ? prim.indices->count : pos->count;
            std::vector<uint32_t> idx(ic);
            for (size_t i = 0; i < ic; ++i)
                idx[i] = prim.indices ? (uint32_t)cgltf_accessor_read_index(prim.indices, i) : (uint32_t)i;
            if (flip)
                for (size_t i = 0; i + 2 < ic; i += 3) std::swap(idx[i + 1], idx[i + 2]);

            if (!renderOnly) {
                uint32_t base = (uint32_t)(out.colPositions.size() / 3);
                for (auto& v : verts) { out.colPositions.push_back(v.pos[0]); out.colPositions.push_back(v.pos[1]); out.colPositions.push_back(v.pos[2]); }
                for (auto i : idx) out.colIndices.push_back(base + i);
            }

            if (!colOnly) {
                for (auto& v : verts)
                    for (int k = 0; k < 3; ++k) {
                        out.boundsMin[k] = std::min(out.boundsMin[k], v.pos[k]);
                        out.boundsMax[k] = std::max(out.boundsMax[k], v.pos[k]);
                    }
                auto found = chunkOf.find(prim.material);
                if (found == chunkOf.end()) {
                    MeshChunk c;
                    if (prim.material && prim.material->has_pbr_metallic_roughness) {
                        const auto& pbr = prim.material->pbr_metallic_roughness;
                        for (int k = 0; k < 4; ++k) c.color[k] = pbr.base_color_factor[k];
                        if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image)
                            c.imageIndex = GetImage(pbr.base_color_texture.texture->image, baseDir, out, imageCache);
                    }
                    if (prim.material) c.hasAlpha = prim.material->alpha_mode != cgltf_alpha_mode_opaque;
                    out.renderChunks.push_back(std::move(c));
                    found = chunkOf.emplace(prim.material, out.renderChunks.size() - 1).first;
                }
                MeshChunk& chunk = out.renderChunks[found->second];
                const uint8_t cr = static_cast<uint8_t>(std::clamp(chunk.color[0] * 255.0f, 0.0f, 255.0f));
                const uint8_t cg = static_cast<uint8_t>(std::clamp(chunk.color[1] * 255.0f, 0.0f, 255.0f));
                const uint8_t cb = static_cast<uint8_t>(std::clamp(chunk.color[2] * 255.0f, 0.0f, 255.0f));
                const uint8_t ca = static_cast<uint8_t>(std::clamp(chunk.color[3] * 255.0f, 0.0f, 255.0f));
                const uint32_t chunkCol = static_cast<uint32_t>(cr | (cg << 8) | (cb << 16) | (ca << 24));
                for (auto& v : verts) {
                    v.color = chunkCol;
                }

                uint32_t base = (uint32_t)chunk.vertices.size();
                chunk.vertices.insert(chunk.vertices.end(), verts.begin(), verts.end());
                for (auto i : idx) chunk.indices.push_back(base + i);
            }
        }
    }

    cgltf_free(data);
    std::printf("[GltfLoader] %zu draw chunks, %zu images, %zu collision tris\n",
                out.renderChunks.size(), out.images.size(), out.colIndices.size() / 3);
    return (!out.colIndices.empty() || !out.renderChunks.empty());
}

bool core::LoadGlbFromMemory(std::span<const uint8_t> buffer, LoadedModel& out, const std::string& baseDir)
{
    cgltf_options opt{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opt, buffer.data(), buffer.size(), &data) != cgltf_result_success) {
        std::fprintf(stderr, "[GltfLoader] failed to parse glb from memory\n");
        return false;
    }
    if (cgltf_load_buffers(&opt, data, nullptr) != cgltf_result_success) {
        std::fprintf(stderr, "[GltfLoader] failed to load glb buffers from memory\n");
        cgltf_free(data);
        return false;
    }

    std::unordered_map<const cgltf_image*, int>       imageCache;
    std::unordered_map<const cgltf_material*, size_t> chunkOf;

    const float inf = std::numeric_limits<float>::max();
    for (int i = 0; i < 3; ++i) { out.boundsMin[i] = inf; out.boundsMax[i] = -inf; }

    for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
        const cgltf_node* node = &data->nodes[ni];
        std::string name = node->name ? node->name : "";

        Mat4 world;
        cgltf_node_transform_world(node, world.m);

        if (!node->mesh) {
            if (StartsWithNoCase(name, "spawn")) {
                out.hasSpawn = true;
                float zero[3] = {0, 0, 0};
                Mul(world, zero, out.spawn);
            }
            continue;
        }

        const bool colOnly    = StartsWithNoCase(name, "COL_");
        const bool renderOnly = StartsWithNoCase(name, "NOCOL_");
        const bool flip       = Det3(world) < 0.0f;

        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
            const cgltf_primitive& prim = node->mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor *pos = nullptr, *nrm = nullptr, *uv = nullptr;
            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                const cgltf_attribute& a = prim.attributes[ai];
                if (a.index != 0) continue;
                if (a.type == cgltf_attribute_type_position) pos = a.data;
                else if (a.type == cgltf_attribute_type_normal) nrm = a.data;
                else if (a.type == cgltf_attribute_type_texcoord) uv = a.data;
            }
            if (!pos) continue;

            std::vector<Vertex> verts(pos->count);
            for (size_t i = 0; i < pos->count; ++i) {
                float p[3] = {0, 0, 0}, n[3] = {0, 1, 0}, t[2] = {0, 0};
                cgltf_accessor_read_float(pos, i, p, 3);
                if (nrm) cgltf_accessor_read_float(nrm, i, n, 3);
                if (uv)  cgltf_accessor_read_float(uv, i, t, 2);
                Mul(world, p, verts[i].pos);
                MulDir(world, n, verts[i].normal);
                verts[i].uv[0] = t[0]; verts[i].uv[1] = t[1];
            }

            size_t ic = prim.indices ? prim.indices->count : pos->count;
            std::vector<uint32_t> idx(ic);
            for (size_t i = 0; i < ic; ++i)
                idx[i] = prim.indices ? (uint32_t)cgltf_accessor_read_index(prim.indices, i) : (uint32_t)i;
            if (flip)
                for (size_t i = 0; i + 2 < ic; i += 3) std::swap(idx[i + 1], idx[i + 2]);

            if (!renderOnly) {
                uint32_t base = (uint32_t)(out.colPositions.size() / 3);
                for (auto& v : verts) { out.colPositions.push_back(v.pos[0]); out.colPositions.push_back(v.pos[1]); out.colPositions.push_back(v.pos[2]); }
                for (auto i : idx) out.colIndices.push_back(base + i);
            }

            if (!colOnly) {
                for (auto& v : verts)
                    for (int k = 0; k < 3; ++k) {
                        out.boundsMin[k] = std::min(out.boundsMin[k], v.pos[k]);
                        out.boundsMax[k] = std::max(out.boundsMax[k], v.pos[k]);
                    }
                auto found = chunkOf.find(prim.material);
                if (found == chunkOf.end()) {
                    MeshChunk c;
                    if (prim.material && prim.material->has_pbr_metallic_roughness) {
                        const auto& pbr = prim.material->pbr_metallic_roughness;
                        for (int k = 0; k < 4; ++k) c.color[k] = pbr.base_color_factor[k];
                        if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image)
                            c.imageIndex = GetImage(pbr.base_color_texture.texture->image, baseDir, out, imageCache);
                    }
                    if (prim.material) c.hasAlpha = prim.material->alpha_mode != cgltf_alpha_mode_opaque;
                    out.renderChunks.push_back(std::move(c));
                    found = chunkOf.emplace(prim.material, out.renderChunks.size() - 1).first;
                }
                MeshChunk& chunk = out.renderChunks[found->second];
                const uint8_t cr = static_cast<uint8_t>(std::clamp(chunk.color[0] * 255.0f, 0.0f, 255.0f));
                const uint8_t cg = static_cast<uint8_t>(std::clamp(chunk.color[1] * 255.0f, 0.0f, 255.0f));
                const uint8_t cb = static_cast<uint8_t>(std::clamp(chunk.color[2] * 255.0f, 0.0f, 255.0f));
                const uint8_t ca = static_cast<uint8_t>(std::clamp(chunk.color[3] * 255.0f, 0.0f, 255.0f));
                const uint32_t chunkCol = static_cast<uint32_t>(cr | (cg << 8) | (cb << 16) | (ca << 24));
                for (auto& v : verts) {
                    v.color = chunkCol;
                }

                uint32_t base = (uint32_t)chunk.vertices.size();
                chunk.vertices.insert(chunk.vertices.end(), verts.begin(), verts.end());
                for (auto i : idx) chunk.indices.push_back(base + i);
            }
        }
    }

    cgltf_free(data);
    std::printf("[GltfLoader] Loaded from memory: %zu draw chunks, %zu images, %zu collision tris\n",
                out.renderChunks.size(), out.images.size(), out.colIndices.size() / 3);
    return (!out.colIndices.empty() || !out.renderChunks.empty());
}

static uint8_t ClassifyCharacterBone(const std::string& name, float centerY, float centerZ) {
    (void)centerY;
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)std::tolower(c); });

    // Direct match with Blender object mesh names:
    if (lower.find("head") != std::string::npos) {
        return 0; // Head
    }
    if (lower.find("hand") != std::string::npos) {
        return 2; // Hands
    }
    if (lower.find("arm") != std::string::npos) {
        return 3; // Arms
    }
    if (lower.find("leg") != std::string::npos || lower.find("feet") != std::string::npos || lower.find("foot") != std::string::npos) {
        return 4; // Legs
    }
    if (lower.find("gun") != std::string::npos || lower.find("pistol") != std::string::npos || lower.find("weapon") != std::string::npos) {
        return 255; // Gun (No collision)
    }
    if (lower.find("body") != std::string::npos || lower.find("torso") != std::string::npos) {
        return 1; // Body
    }

    // Heuristic fallback only if node name was unassigned:
    if (centerZ > 1.45f) {
        return 0; // Head
    }
    if (centerZ > 0.85f) {
        return 1; // Body
    }
    return 4; // Legs
}

bool core::LoadCharacterMeshes(const std::string& path, CharacterMeshSet& out) {
    out.parts.clear();
    out.loaded = false;

    // 1. Check if corresponding baked hitbox cache (.thit) exists
    std::string thitPath = path;
    const size_t dot = thitPath.find_last_of('.');
    if (dot != std::string::npos) {
        thitPath = thitPath.substr(0, dot) + ".thit";
    } else {
        thitPath += ".thit";
    }

    if (LoadCharacterMeshesFromBinary(thitPath, out)) {
        return out.loaded;
    }

    // 2. Try VFS if mounted
    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(path);
        if (!mem.empty()) {
            return LoadCharacterMeshesFromMemory(mem, out);
        }
    }

    // 2. Disk fallback
    cgltf_options opt{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success) {
        std::fprintf(stderr, "[GltfLoader] LoadCharacterMeshes: failed to parse %s\n", path.c_str());
        return false;
    }
    if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) {
        std::fprintf(stderr, "[GltfLoader] LoadCharacterMeshes: failed to load buffers\n");
        cgltf_free(data);
        return false;
    }

    // Pass 1: compute overall character raw bounding height to normalize to 1.80m
    float minZ = 1e9f;
    float maxZ = -1e9f;

    struct TempNodeData {
        std::string name;
        std::vector<float> positions;
        std::vector<uint32_t> indices;
        float boundsMin[3]{1e9f, 1e9f, 1e9f};
        float boundsMax[3]{-1e9f, -1e9f, -1e9f};
    };
    std::vector<TempNodeData> tempNodes;

    for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
        const cgltf_node* node = &data->nodes[ni];
        if (!node->mesh) continue;

        std::string nodeName = node->name ? node->name : (node->mesh->name ? node->mesh->name : "mesh");
        Mat4 world;
        cgltf_node_transform_world(node, world.m);
        const bool flip = Det3(world) < 0.0f;

        TempNodeData td;
        td.name = nodeName;

        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
            const cgltf_primitive& prim = node->mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor* posAcc = nullptr;
            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                if (prim.attributes[ai].type == cgltf_attribute_type_position) {
                    posAcc = prim.attributes[ai].data;
                    break;
                }
            }
            if (!posAcc) continue;

            const uint32_t baseIdx = static_cast<uint32_t>(td.positions.size() / 3);
            for (size_t i = 0; i < posAcc->count; ++i) {
                float rawP[3]{0, 0, 0};
                cgltf_accessor_read_float(posAcc, i, rawP, 3);
                float engP[3]{0, 0, 0};
                Mul(world, rawP, engP);

                td.positions.push_back(engP[0]);
                td.positions.push_back(engP[1]);
                td.positions.push_back(engP[2]);

                minZ = std::min(minZ, engP[2]);
                maxZ = std::max(maxZ, engP[2]);

                for (int k = 0; k < 3; ++k) {
                    td.boundsMin[k] = std::min(td.boundsMin[k], engP[k]);
                    td.boundsMax[k] = std::max(td.boundsMax[k], engP[k]);
                }
            }

            const size_t ic = prim.indices ? prim.indices->count : posAcc->count;
            for (size_t i = 0; i < ic; ++i) {
                const uint32_t rawIdx = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i)) : static_cast<uint32_t>(i);
                td.indices.push_back(baseIdx + rawIdx);
            }
            if (flip) {
                for (size_t i = baseIdx; i + 2 < td.indices.size(); i += 3) {
                    std::swap(td.indices[i + 1], td.indices[i + 2]);
                }
            }
        }

        if (!td.positions.empty() && !td.indices.empty()) {
            tempNodes.push_back(std::move(td));
        }
    }

    cgltf_free(data);

    out.characterScale = 1.0f;

    for (auto& td : tempNodes) {
        CharacterMeshPart part;
        part.name = td.name;
        part.indices = std::move(td.indices);

        float center[3]{0, 0, 0};
        const size_t vertCount = td.positions.size() / 3;
        part.vertices = std::move(td.positions);

        for (int k = 0; k < 3; ++k) {
            part.boundsMin[k] = 1e9f;
            part.boundsMax[k] = -1e9f;
        }

        for (size_t i = 0; i < vertCount; ++i) {
            const float x = part.vertices[i * 3 + 0];
            const float y = part.vertices[i * 3 + 1];
            const float z = part.vertices[i * 3 + 2];

            center[0] += x;
            center[1] += y;
            center[2] += z;

            part.boundsMin[0] = std::min(part.boundsMin[0], x);
            part.boundsMin[1] = std::min(part.boundsMin[1], y);
            part.boundsMin[2] = std::min(part.boundsMin[2], z);

            part.boundsMax[0] = std::max(part.boundsMax[0], x);
            part.boundsMax[1] = std::max(part.boundsMax[1], y);
            part.boundsMax[2] = std::max(part.boundsMax[2], z);
        }

        if (vertCount > 0) {
            center[0] /= static_cast<float>(vertCount);
            center[1] /= static_cast<float>(vertCount);
            center[2] /= static_cast<float>(vertCount);
        }

        part.boneId = ClassifyCharacterBone(part.name, center[1], center[2]);

        // Precompute unique undirected edges (i0 < i1) to eliminate duplicate line draws
        std::unordered_set<uint64_t> uniqueEdges;
        const size_t numTris = part.indices.size() / 3;
        for (size_t t = 0; t < numTris; ++t) {
            uint32_t tri[3] = { part.indices[t * 3 + 0], part.indices[t * 3 + 1], part.indices[t * 3 + 2] };
            for (int e = 0; e < 3; ++e) {
                uint32_t u = tri[e];
                uint32_t v = tri[(e + 1) % 3];
                if (u > v) std::swap(u, v);
                uint64_t key = (static_cast<uint64_t>(u) << 32) | static_cast<uint64_t>(v);
                if (uniqueEdges.insert(key).second) {
                    part.wireframeEdges.push_back(u);
                    part.wireframeEdges.push_back(v);
                }
            }
        }

        out.parts.push_back(std::move(part));
    }

    out.loaded = !out.parts.empty();
    std::printf("[GltfLoader] Loaded character mesh: %zu parts, scale=%.4f, total triangles=%zu\n",
                out.parts.size(), out.characterScale,
                [&]() { size_t sum = 0; for (const auto& p : out.parts) sum += p.indices.size() / 3; return sum; }());
    return out.loaded;
}

bool core::LoadCharacterRenderModel(const std::string& path, CharacterRenderModel& out) {
    out.hasSeparateHead = false;

    // 1. Check if corresponding baked binary models exist (e.g., character_body.tmdl & character_head.tmdl)
    std::string basePath = path;
    const size_t dot = basePath.find_last_of('.');
    if (dot != std::string::npos) {
        basePath = basePath.substr(0, dot);
    }
    const std::string bodyTmdl = basePath + "_body.tmdl";
    const std::string headTmdl = basePath + "_head.tmdl";

    if (LoadModelFromBinary(bodyTmdl, out.bodyModel)) {
        if (LoadModelFromBinary(headTmdl, out.headModel)) {
            out.hasSeparateHead = true;
        }
        return true;
    }

    // 2. Try VFS if mounted
    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(path);
        if (!mem.empty()) {
            return LoadCharacterRenderModelFromMemory(mem, out);
        }
    }

    // 2. Disk fallback
    cgltf_options opt{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success) {
        return false;
    }
    if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) {
        cgltf_free(data);
        return false;
    }

    std::string baseDir;
    size_t slash = path.find_last_of("/\\");
    if (slash != std::string::npos) baseDir = path.substr(0, slash + 1);

    std::unordered_map<const cgltf_image*, int> imageCacheBody;
    std::unordered_map<const cgltf_image*, int> imageCacheHead;
    std::unordered_map<const cgltf_material*, size_t> chunkOfBody;
    std::unordered_map<const cgltf_material*, size_t> chunkOfHead;

    for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
        const cgltf_node* node = &data->nodes[ni];
        if (!node->mesh) continue;

        std::string nodeName = node->name ? node->name : (node->mesh->name ? node->mesh->name : "");
        std::string lower = nodeName;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)std::tolower(c); });

        const bool isHead = (lower.find("head") != std::string::npos);
        if (isHead) out.hasSeparateHead = true;

        LoadedModel& targetModel = isHead ? out.headModel : out.bodyModel;
        auto& targetChunkMap = isHead ? chunkOfHead : chunkOfBody;
        auto& targetImageCache = isHead ? imageCacheHead : imageCacheBody;

        Mat4 world;
        cgltf_node_transform_world(node, world.m);
        const bool flip = Det3(world) < 0.0f;

        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
            const cgltf_primitive& prim = node->mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor *pos = nullptr, *nrm = nullptr, *uv = nullptr;
            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                const cgltf_attribute& a = prim.attributes[ai];
                if (a.index != 0) continue;
                if (a.type == cgltf_attribute_type_position) pos = a.data;
                else if (a.type == cgltf_attribute_type_normal) nrm = a.data;
                else if (a.type == cgltf_attribute_type_texcoord) uv = a.data;
            }
            if (!pos) continue;

            std::vector<Vertex> verts(pos->count);
            for (size_t i = 0; i < pos->count; ++i) {
                float p[3] = {0, 0, 0}, n[3] = {0, 1, 0}, t[2] = {0, 0};
                cgltf_accessor_read_float(pos, i, p, 3);
                if (nrm) cgltf_accessor_read_float(nrm, i, n, 3);
                if (uv)  cgltf_accessor_read_float(uv, i, t, 2);
                Mul(world, p, verts[i].pos);
                MulDir(world, n, verts[i].normal);
                verts[i].uv[0] = t[0]; verts[i].uv[1] = t[1];
            }

            size_t ic = prim.indices ? prim.indices->count : pos->count;
            std::vector<uint32_t> idx(ic);
            for (size_t i = 0; i < ic; ++i)
                idx[i] = prim.indices ? (uint32_t)cgltf_accessor_read_index(prim.indices, i) : (uint32_t)i;
            if (flip)
                for (size_t i = 0; i + 2 < ic; i += 3) std::swap(idx[i + 1], idx[i + 2]);

            auto found = targetChunkMap.find(prim.material);
            if (found == targetChunkMap.end()) {
                MeshChunk c;
                if (prim.material && prim.material->has_pbr_metallic_roughness) {
                    const auto& pbr = prim.material->pbr_metallic_roughness;
                    for (int k = 0; k < 4; ++k) c.color[k] = pbr.base_color_factor[k];
                    if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image)
                        c.imageIndex = GetImage(pbr.base_color_texture.texture->image, baseDir, targetModel, targetImageCache);
                }
                if (prim.material) c.hasAlpha = prim.material->alpha_mode != cgltf_alpha_mode_opaque;
                targetModel.renderChunks.push_back(std::move(c));
                found = targetChunkMap.emplace(prim.material, targetModel.renderChunks.size() - 1).first;
            }
            MeshChunk& chunk = targetModel.renderChunks[found->second];
            const uint8_t cr = static_cast<uint8_t>(std::clamp(chunk.color[0] * 255.0f, 0.0f, 255.0f));
            const uint8_t cg = static_cast<uint8_t>(std::clamp(chunk.color[1] * 255.0f, 0.0f, 255.0f));
            const uint8_t cb = static_cast<uint8_t>(std::clamp(chunk.color[2] * 255.0f, 0.0f, 255.0f));
            const uint8_t ca = static_cast<uint8_t>(std::clamp(chunk.color[3] * 255.0f, 0.0f, 255.0f));
            const uint32_t chunkCol = static_cast<uint32_t>(cr | (cg << 8) | (cb << 16) | (ca << 24));
            for (auto& v : verts) {
                v.color = chunkCol;
            }

            uint32_t base = (uint32_t)chunk.vertices.size();
            chunk.vertices.insert(chunk.vertices.end(), verts.begin(), verts.end());
            for (auto i : idx) chunk.indices.push_back(base + i);
        }
    }

    cgltf_free(data);
    return (!out.bodyModel.renderChunks.empty() || !out.headModel.renderChunks.empty());
}

bool core::LoadCharacterMeshesFromMemory(std::span<const uint8_t> buffer, CharacterMeshSet& out) {
    out.parts.clear();
    out.loaded = false;

    cgltf_options opt{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opt, buffer.data(), buffer.size(), &data) != cgltf_result_success) {
        return false;
    }
    if (cgltf_load_buffers(&opt, data, nullptr) != cgltf_result_success) {
        cgltf_free(data);
        return false;
    }

    struct TempNodeData {
        std::string name;
        std::vector<float> positions;
        std::vector<uint32_t> indices;
        float boundsMin[3]{1e9f, 1e9f, 1e9f};
        float boundsMax[3]{-1e9f, -1e9f, -1e9f};
    };
    std::vector<TempNodeData> tempNodes;

    for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
        const cgltf_node* node = &data->nodes[ni];
        if (!node->mesh) continue;

        std::string nodeName = node->name ? node->name : (node->mesh->name ? node->mesh->name : "mesh");
        Mat4 world;
        cgltf_node_transform_world(node, world.m);
        const bool flip = Det3(world) < 0.0f;

        TempNodeData td;
        td.name = nodeName;

        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
            const cgltf_primitive& prim = node->mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor* posAcc = nullptr;
            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                if (prim.attributes[ai].type == cgltf_attribute_type_position) {
                    posAcc = prim.attributes[ai].data;
                    break;
                }
            }
            if (!posAcc) continue;

            const size_t vStart = td.positions.size() / 3;
            td.positions.reserve(td.positions.size() + posAcc->count * 3);

            for (size_t i = 0; i < posAcc->count; ++i) {
                float p[3] = {0, 0, 0};
                cgltf_accessor_read_float(posAcc, i, p, 3);
                float wp[3] = {0, 0, 0};
                Mul(world, p, wp);

                td.positions.push_back(wp[0]);
                td.positions.push_back(wp[1]);
                td.positions.push_back(wp[2]);
            }

            const size_t idxCount = prim.indices ? prim.indices->count : posAcc->count;
            const size_t iStart = td.indices.size();
            td.indices.reserve(iStart + idxCount);

            for (size_t i = 0; i < idxCount; ++i) {
                uint32_t idx = prim.indices ? (uint32_t)cgltf_accessor_read_index(prim.indices, i) : (uint32_t)i;
                td.indices.push_back(static_cast<uint32_t>(vStart + idx));
            }

            if (flip) {
                for (size_t i = iStart; i + 2 < td.indices.size(); i += 3) {
                    std::swap(td.indices[i + 1], td.indices[i + 2]);
                }
            }
        }

        if (!td.positions.empty() && !td.indices.empty()) {
            tempNodes.push_back(std::move(td));
        }
    }

    cgltf_free(data);

    out.characterScale = 1.0f;

    for (auto& td : tempNodes) {
        CharacterMeshPart part;
        part.name = td.name;
        part.indices = std::move(td.indices);

        float center[3]{0, 0, 0};
        const size_t vertCount = td.positions.size() / 3;
        part.vertices = std::move(td.positions);

        for (int k = 0; k < 3; ++k) {
            part.boundsMin[k] = 1e9f;
            part.boundsMax[k] = -1e9f;
        }

        for (size_t i = 0; i < vertCount; ++i) {
            const float x = part.vertices[i * 3 + 0];
            const float y = part.vertices[i * 3 + 1];
            const float z = part.vertices[i * 3 + 2];

            center[0] += x;
            center[1] += y;
            center[2] += z;

            part.boundsMin[0] = std::min(part.boundsMin[0], x);
            part.boundsMin[1] = std::min(part.boundsMin[1], y);
            part.boundsMin[2] = std::min(part.boundsMin[2], z);

            part.boundsMax[0] = std::max(part.boundsMax[0], x);
            part.boundsMax[1] = std::max(part.boundsMax[1], y);
            part.boundsMax[2] = std::max(part.boundsMax[2], z);
        }

        if (vertCount > 0) {
            center[0] /= static_cast<float>(vertCount);
            center[1] /= static_cast<float>(vertCount);
            center[2] /= static_cast<float>(vertCount);
        }

        part.boneId = ClassifyCharacterBone(part.name, center[1], center[2]);

        std::unordered_set<uint64_t> uniqueEdges;
        const size_t numTris = part.indices.size() / 3;
        for (size_t t = 0; t < numTris; ++t) {
            uint32_t tri[3] = { part.indices[t * 3 + 0], part.indices[t * 3 + 1], part.indices[t * 3 + 2] };
            for (int e = 0; e < 3; ++e) {
                uint32_t u = tri[e];
                uint32_t v = tri[(e + 1) % 3];
                if (u > v) std::swap(u, v);
                uint64_t key = (static_cast<uint64_t>(u) << 32) | static_cast<uint64_t>(v);
                if (uniqueEdges.insert(key).second) {
                    part.wireframeEdges.push_back(u);
                    part.wireframeEdges.push_back(v);
                }
            }
        }

        out.parts.push_back(std::move(part));
    }

    out.loaded = !out.parts.empty();
    return out.loaded;
}

bool core::LoadCharacterRenderModelFromMemory(std::span<const uint8_t> buffer, CharacterRenderModel& out) {
    cgltf_options opt{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opt, buffer.data(), buffer.size(), &data) != cgltf_result_success) {
        return false;
    }
    if (cgltf_load_buffers(&opt, data, nullptr) != cgltf_result_success) {
        cgltf_free(data);
        return false;
    }

    std::unordered_map<const cgltf_image*, int> imageCacheBody;
    std::unordered_map<const cgltf_image*, int> imageCacheHead;
    std::unordered_map<const cgltf_material*, size_t> chunkOfBody;
    std::unordered_map<const cgltf_material*, size_t> chunkOfHead;

    out.hasSeparateHead = false;

    for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
        const cgltf_node* node = &data->nodes[ni];
        if (!node->mesh) continue;

        std::string nodeName = node->name ? node->name : (node->mesh->name ? node->mesh->name : "");
        std::string lower = nodeName;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)std::tolower(c); });

        const bool isHead = (lower.find("head") != std::string::npos);
        if (isHead) out.hasSeparateHead = true;

        LoadedModel& targetModel = isHead ? out.headModel : out.bodyModel;
        auto& targetChunkMap = isHead ? chunkOfHead : chunkOfBody;
        auto& targetImageCache = isHead ? imageCacheHead : imageCacheBody;

        Mat4 world;
        cgltf_node_transform_world(node, world.m);
        const bool flip = Det3(world) < 0.0f;

        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
            const cgltf_primitive& prim = node->mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor *pos = nullptr, *nrm = nullptr, *uv = nullptr;
            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                const cgltf_attribute& a = prim.attributes[ai];
                if (a.index != 0) continue;
                if (a.type == cgltf_attribute_type_position) pos = a.data;
                else if (a.type == cgltf_attribute_type_normal) nrm = a.data;
                else if (a.type == cgltf_attribute_type_texcoord) uv = a.data;
            }
            if (!pos) continue;

            std::vector<Vertex> verts(pos->count);
            for (size_t i = 0; i < pos->count; ++i) {
                float p[3] = {0, 0, 0}, n[3] = {0, 1, 0}, t[2] = {0, 0};
                cgltf_accessor_read_float(pos, i, p, 3);
                if (nrm) cgltf_accessor_read_float(nrm, i, n, 3);
                if (uv)  cgltf_accessor_read_float(uv, i, t, 2);
                Mul(world, p, verts[i].pos);
                MulDir(world, n, verts[i].normal);
                verts[i].uv[0] = t[0]; verts[i].uv[1] = t[1];
            }

            size_t ic = prim.indices ? prim.indices->count : pos->count;
            std::vector<uint32_t> idx(ic);
            for (size_t i = 0; i < ic; ++i)
                idx[i] = prim.indices ? (uint32_t)cgltf_accessor_read_index(prim.indices, i) : (uint32_t)i;
            if (flip)
                for (size_t i = 0; i + 2 < ic; i += 3) std::swap(idx[i + 1], idx[i + 2]);

            auto found = targetChunkMap.find(prim.material);
            if (found == targetChunkMap.end()) {
                MeshChunk c;
                if (prim.material && prim.material->has_pbr_metallic_roughness) {
                    const auto& pbr = prim.material->pbr_metallic_roughness;
                    for (int k = 0; k < 4; ++k) c.color[k] = pbr.base_color_factor[k];
                    if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image)
                        c.imageIndex = GetImage(pbr.base_color_texture.texture->image, "", targetModel, targetImageCache);
                }
                if (prim.material) c.hasAlpha = prim.material->alpha_mode != cgltf_alpha_mode_opaque;
                targetModel.renderChunks.push_back(std::move(c));
                found = targetChunkMap.emplace(prim.material, targetModel.renderChunks.size() - 1).first;
            }
            MeshChunk& chunk = targetModel.renderChunks[found->second];
            const uint8_t cr = static_cast<uint8_t>(std::clamp(chunk.color[0] * 255.0f, 0.0f, 255.0f));
            const uint8_t cg = static_cast<uint8_t>(std::clamp(chunk.color[1] * 255.0f, 0.0f, 255.0f));
            const uint8_t cb = static_cast<uint8_t>(std::clamp(chunk.color[2] * 255.0f, 0.0f, 255.0f));
            const uint8_t ca = static_cast<uint8_t>(std::clamp(chunk.color[3] * 255.0f, 0.0f, 255.0f));
            const uint32_t chunkCol = static_cast<uint32_t>(cr | (cg << 8) | (cb << 16) | (ca << 24));
            for (auto& v : verts) {
                v.color = chunkCol;
            }

            uint32_t base = (uint32_t)chunk.vertices.size();
            chunk.vertices.insert(chunk.vertices.end(), verts.begin(), verts.end());
            for (auto i : idx) chunk.indices.push_back(base + i);
        }
    }

    cgltf_free(data);
    return (!out.bodyModel.renderChunks.empty() || !out.headModel.renderChunks.empty());
}

// -----------------------------------------------------------------------------
// Pre-Baked Binary Model (.tmdl) Serialization / Deserialization
// -----------------------------------------------------------------------------
bool core::SaveModelToBinary(const std::string& outPath, const LoadedModel& model) {
    std::ofstream out(outPath, std::ios::binary);
    if (!out.is_open()) return false;

    ModelBinaryHeader hdr{};
    hdr.magic = MODEL_MAGIC;
    hdr.version = MODEL_VERSION;
    std::memcpy(hdr.boundsMin, model.boundsMin, sizeof(hdr.boundsMin));
    std::memcpy(hdr.boundsMax, model.boundsMax, sizeof(hdr.boundsMax));
    std::memcpy(hdr.spawn, model.spawn, sizeof(hdr.spawn));
    hdr.hasSpawn = model.hasSpawn ? 1 : 0;
    hdr.chunkCount = static_cast<uint32_t>(model.renderChunks.size());
    hdr.imageCount = static_cast<uint32_t>(model.images.size());
    hdr.colPositionsCount = static_cast<uint32_t>(model.colPositions.size());
    hdr.colIndicesCount = static_cast<uint32_t>(model.colIndices.size());

    // Reserve header space
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));

    // 1. Write Chunks metadata & geometry
    hdr.chunkDataOffset = static_cast<uint64_t>(out.tellp());
    for (const auto& c : model.renderChunks) {
        ModelChunkHeader ch{};
        ch.vertexCount = static_cast<uint32_t>(c.vertices.size());
        ch.indexCount = static_cast<uint32_t>(c.indices.size());
        std::memcpy(ch.color, c.color, sizeof(ch.color));
        ch.imageIndex = c.imageIndex;
        ch.hasAlpha = c.hasAlpha ? 1 : 0;
        out.write(reinterpret_cast<const char*>(&ch), sizeof(ch));
        if (!c.vertices.empty()) {
            out.write(reinterpret_cast<const char*>(c.vertices.data()), static_cast<std::streamsize>(c.vertices.size() * sizeof(Vertex)));
        }
        if (!c.indices.empty()) {
            out.write(reinterpret_cast<const char*>(c.indices.data()), static_cast<std::streamsize>(c.indices.size() * sizeof(uint32_t)));
        }
    }
    hdr.chunkDataSize = static_cast<uint64_t>(out.tellp()) - hdr.chunkDataOffset;

    // 2. Write Images
    hdr.imageDataOffset = static_cast<uint64_t>(out.tellp());
    for (const auto& img : model.images) {
        const int32_t w = img.width;
        const int32_t h = img.height;
        const uint64_t byteSize = img.rgba.size();
        out.write(reinterpret_cast<const char*>(&w), sizeof(w));
        out.write(reinterpret_cast<const char*>(&h), sizeof(h));
        out.write(reinterpret_cast<const char*>(&byteSize), sizeof(byteSize));
        if (!img.rgba.empty()) {
            out.write(reinterpret_cast<const char*>(img.rgba.data()), static_cast<std::streamsize>(byteSize));
        }
    }
    hdr.imageDataSize = static_cast<uint64_t>(out.tellp()) - hdr.imageDataOffset;

    // 3. Collision positions
    hdr.colPositionsOffset = static_cast<uint64_t>(out.tellp());
    hdr.colPositionsSize = model.colPositions.size() * sizeof(float);
    if (!model.colPositions.empty()) {
        out.write(reinterpret_cast<const char*>(model.colPositions.data()), static_cast<std::streamsize>(hdr.colPositionsSize));
    }

    // 4. Collision indices
    hdr.colIndicesOffset = static_cast<uint64_t>(out.tellp());
    hdr.colIndicesSize = model.colIndices.size() * sizeof(uint32_t);
    if (!model.colIndices.empty()) {
        out.write(reinterpret_cast<const char*>(model.colIndices.data()), static_cast<std::streamsize>(hdr.colIndicesSize));
    }

    // Overwrite header with computed offsets
    out.seekp(0, std::ios::beg);
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    out.close();
    return true;
}

bool core::LoadModelFromBinaryMemory(std::span<const uint8_t> buffer, LoadedModel& out) {
    if (buffer.size() < sizeof(ModelBinaryHeader)) return false;

    ModelBinaryHeader hdr{};
    std::memcpy(&hdr, buffer.data(), sizeof(hdr));
    if (hdr.magic != MODEL_MAGIC || hdr.version != MODEL_VERSION) return false;

    out.renderChunks.clear();
    out.images.clear();
    out.colPositions.clear();
    out.colIndices.clear();

    std::memcpy(out.boundsMin, hdr.boundsMin, sizeof(out.boundsMin));
    std::memcpy(out.boundsMax, hdr.boundsMax, sizeof(out.boundsMax));
    std::memcpy(out.spawn, hdr.spawn, sizeof(out.spawn));
    out.hasSpawn = (hdr.hasSpawn != 0);

    // Read chunks
    if (hdr.chunkCount > 0 && hdr.chunkDataOffset < buffer.size()) {
        const uint8_t* ptr = buffer.data() + hdr.chunkDataOffset;
        const uint8_t* end = buffer.data() + buffer.size();

        out.renderChunks.reserve(hdr.chunkCount);
        for (uint32_t i = 0; i < hdr.chunkCount; ++i) {
            if (ptr + sizeof(ModelChunkHeader) > end) return false;
            ModelChunkHeader ch{};
            std::memcpy(&ch, ptr, sizeof(ch));
            ptr += sizeof(ch);

            MeshChunk chunk{};
            std::memcpy(chunk.color, ch.color, sizeof(chunk.color));
            chunk.imageIndex = ch.imageIndex;
            chunk.hasAlpha = (ch.hasAlpha != 0);

            const size_t vBytes = ch.vertexCount * sizeof(Vertex);
            if (ptr + vBytes > end) return false;
            chunk.vertices.resize(ch.vertexCount);
            if (vBytes > 0) {
                std::memcpy(chunk.vertices.data(), ptr, vBytes);
                ptr += vBytes;
            }

            const size_t iBytes = ch.indexCount * sizeof(uint32_t);
            if (ptr + iBytes > end) return false;
            chunk.indices.resize(ch.indexCount);
            if (iBytes > 0) {
                std::memcpy(chunk.indices.data(), ptr, iBytes);
                ptr += iBytes;
            }

            out.renderChunks.push_back(std::move(chunk));
        }
    }

    // Read images
    if (hdr.imageCount > 0 && hdr.imageDataOffset < buffer.size()) {
        const uint8_t* ptr = buffer.data() + hdr.imageDataOffset;
        const uint8_t* end = buffer.data() + buffer.size();

        out.images.reserve(hdr.imageCount);
        for (uint32_t i = 0; i < hdr.imageCount; ++i) {
            if (ptr + sizeof(int32_t) * 2 + sizeof(uint64_t) > end) return false;
            int32_t w = 0, h = 0;
            uint64_t byteSize = 0;
            std::memcpy(&w, ptr, sizeof(w)); ptr += sizeof(w);
            std::memcpy(&h, ptr, sizeof(h)); ptr += sizeof(h);
            std::memcpy(&byteSize, ptr, sizeof(byteSize)); ptr += sizeof(byteSize);

            if (ptr + byteSize > end) return false;
            ImageData img{};
            img.width = w;
            img.height = h;
            img.rgba.resize(byteSize);
            if (byteSize > 0) {
                std::memcpy(img.rgba.data(), ptr, byteSize);
                ptr += byteSize;
            }
            out.images.push_back(std::move(img));
        }
    }

    // Read collision positions
    if (hdr.colPositionsCount > 0 && hdr.colPositionsOffset + hdr.colPositionsSize <= buffer.size()) {
        out.colPositions.resize(hdr.colPositionsCount);
        std::memcpy(out.colPositions.data(), buffer.data() + hdr.colPositionsOffset, hdr.colPositionsSize);
    }

    // Read collision indices
    if (hdr.colIndicesCount > 0 && hdr.colIndicesOffset + hdr.colIndicesSize <= buffer.size()) {
        out.colIndices.resize(hdr.colIndicesCount);
        std::memcpy(out.colIndices.data(), buffer.data() + hdr.colIndicesOffset, hdr.colIndicesSize);
    }

    return true;
}

bool core::LoadModelFromBinary(const std::string& path, LoadedModel& out) {
    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(path);
        if (!mem.empty()) {
            return LoadModelFromBinaryMemory(mem, out);
        }
    }

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) return false;
    const std::streamsize sz = file.tellg();
    if (sz <= 0) return false;
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> buffer(static_cast<size_t>(sz));
    file.read(reinterpret_cast<char*>(buffer.data()), sz);
    return LoadModelFromBinaryMemory(buffer, out);
}

// -----------------------------------------------------------------------------
// Pre-Baked Hitbox Mesh (.thit) Serialization / Deserialization
// -----------------------------------------------------------------------------
bool core::SaveCharacterMeshesToBinary(const std::string& outPath, const CharacterMeshSet& set) {
    std::ofstream out(outPath, std::ios::binary);
    if (!out.is_open()) return false;

    HitboxBinaryHeader hdr{};
    hdr.magic = HITBOX_MAGIC;
    hdr.version = HITBOX_VERSION;
    hdr.characterScale = set.characterScale;
    hdr.partCount = static_cast<uint32_t>(set.parts.size());
    hdr.dataOffset = sizeof(hdr);

    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));

    for (const auto& p : set.parts) {
        HitboxPartHeader ph{};
        std::memset(ph.name, 0, sizeof(ph.name));
        std::strncpy(ph.name, p.name.c_str(), sizeof(ph.name) - 1);
        ph.boneId = p.boneId;
        std::memcpy(ph.boundsMin, p.boundsMin, sizeof(ph.boundsMin));
        std::memcpy(ph.boundsMax, p.boundsMax, sizeof(ph.boundsMax));
        ph.vertexFloatCount = static_cast<uint32_t>(p.vertices.size());
        ph.indexCount = static_cast<uint32_t>(p.indices.size());
        ph.wireframeEdgeCount = static_cast<uint32_t>(p.wireframeEdges.size());

        out.write(reinterpret_cast<const char*>(&ph), sizeof(ph));
        if (!p.vertices.empty()) {
            out.write(reinterpret_cast<const char*>(p.vertices.data()), static_cast<std::streamsize>(p.vertices.size() * sizeof(float)));
        }
        if (!p.indices.empty()) {
            out.write(reinterpret_cast<const char*>(p.indices.data()), static_cast<std::streamsize>(p.indices.size() * sizeof(uint32_t)));
        }
        if (!p.wireframeEdges.empty()) {
            out.write(reinterpret_cast<const char*>(p.wireframeEdges.data()), static_cast<std::streamsize>(p.wireframeEdges.size() * sizeof(uint32_t)));
        }
    }

    hdr.dataSize = static_cast<uint64_t>(out.tellp()) - hdr.dataOffset;
    out.seekp(0, std::ios::beg);
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    out.close();
    return true;
}

bool core::LoadCharacterMeshesFromBinaryMemory(std::span<const uint8_t> buffer, CharacterMeshSet& out) {
    if (buffer.size() < sizeof(HitboxBinaryHeader)) return false;

    HitboxBinaryHeader hdr{};
    std::memcpy(&hdr, buffer.data(), sizeof(hdr));
    if (hdr.magic != HITBOX_MAGIC || hdr.version != HITBOX_VERSION) return false;

    out.parts.clear();
    out.characterScale = hdr.characterScale;

    if (hdr.partCount > 0 && hdr.dataOffset < buffer.size()) {
        const uint8_t* ptr = buffer.data() + hdr.dataOffset;
        const uint8_t* end = buffer.data() + buffer.size();

        out.parts.reserve(hdr.partCount);
        for (uint32_t i = 0; i < hdr.partCount; ++i) {
            if (ptr + sizeof(HitboxPartHeader) > end) return false;
            HitboxPartHeader ph{};
            std::memcpy(&ph, ptr, sizeof(ph));
            ptr += sizeof(ph);

            CharacterMeshPart part{};
            part.name = ph.name;
            part.boneId = ph.boneId;
            std::memcpy(part.boundsMin, ph.boundsMin, sizeof(part.boundsMin));
            std::memcpy(part.boundsMax, ph.boundsMax, sizeof(part.boundsMax));

            const size_t vBytes = ph.vertexFloatCount * sizeof(float);
            if (ptr + vBytes > end) return false;
            part.vertices.resize(ph.vertexFloatCount);
            if (vBytes > 0) {
                std::memcpy(part.vertices.data(), ptr, vBytes);
                ptr += vBytes;
            }

            const size_t iBytes = ph.indexCount * sizeof(uint32_t);
            if (ptr + iBytes > end) return false;
            part.indices.resize(ph.indexCount);
            if (iBytes > 0) {
                std::memcpy(part.indices.data(), ptr, iBytes);
                ptr += iBytes;
            }

            const size_t eBytes = ph.wireframeEdgeCount * sizeof(uint32_t);
            if (ptr + eBytes > end) return false;
            part.wireframeEdges.resize(ph.wireframeEdgeCount);
            if (eBytes > 0) {
                std::memcpy(part.wireframeEdges.data(), ptr, eBytes);
                ptr += eBytes;
            }

            out.parts.push_back(std::move(part));
        }
    }

    out.loaded = !out.parts.empty();
    return out.loaded;
}

bool core::LoadCharacterMeshesFromBinary(const std::string& path, CharacterMeshSet& out) {
    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(path);
        if (!mem.empty()) {
            return LoadCharacterMeshesFromBinaryMemory(mem, out);
        }
    }

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) return false;
    const std::streamsize sz = file.tellg();
    if (sz <= 0) return false;
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> buffer(static_cast<size_t>(sz));
    file.read(reinterpret_cast<char*>(buffer.data()), sz);
    return LoadCharacterMeshesFromBinaryMemory(buffer, out);
}

