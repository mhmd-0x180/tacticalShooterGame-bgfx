#include "GltfLoader.hpp"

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
