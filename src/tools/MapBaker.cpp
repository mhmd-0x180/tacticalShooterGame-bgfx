// #if defined(__GNUC__) || defined(__clang__)
// #pragma GCC diagnostic push
// #pragma GCC diagnostic ignored "-Wconversion"
// #pragma GCC diagnostic ignored "-Wsign-conversion"
// #pragma GCC diagnostic ignored "-Wshadow"
// #pragma GCC diagnostic ignored "-Wpedantic"
// #pragma GCC diagnostic ignored "-Wunused-parameter"
// #pragma GCC diagnostic ignored "-Wunused-variable"
// #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
// #pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
// #endif

// #define CGLTF_IMPLEMENTATION
// #include <cgltf.h>

// #include <Jolt/Jolt.h>
// #include <Jolt/RegisterTypes.h>
// #include <Jolt/Core/Factory.h>
// #include <Jolt/Core/StreamWrapper.h>
// #include <Jolt/Physics/Collision/Shape/MeshShape.h>
// #include <SDL3/SDL_surface.h>
// #include <SDL3/SDL_iostream.h>

// #include <bx/allocator.h>
// #include <bx/file.h>
// #include <bx/readerwriter.h>
// #include <bimg/bimg.h>
// #include <bimg/encode.h>

// #if defined(__GNUC__) || defined(__clang__)
// #pragma GCC diagnostic pop
// #endif

// #include "core/MapFormat.hpp"

// #include <iostream>
// #include <fstream>
// #include <sstream>
// #include <vector>
// #include <string>
// #include <string_view>
// #include <algorithm>
// #include <cmath>
// #include <cstring>
// #include <filesystem>
// #include <unordered_map>
// #include <iomanip>

// namespace {

// // -----------------------------------------------------------------------------
// // Math & Coordinate System Transforms
// // glTF: Right-Handed, Y-Up
// // Engine: Right-Handed, Z-Up, Y-Forward
// // (gx, gy, gz) -> (gx, -gz, gy)
// // -----------------------------------------------------------------------------
// struct Mat4 {
//     float m[16]{1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1};
// };

// inline void MulPoint(const Mat4& a, const float v[3], float out[3]) noexcept {
//     const float gx = a.m[0] * v[0] + a.m[4] * v[1] + a.m[8]  * v[2] + a.m[12];
//     const float gy = a.m[1] * v[0] + a.m[5] * v[1] + a.m[9]  * v[2] + a.m[13];
//     const float gz = a.m[2] * v[0] + a.m[6] * v[1] + a.m[10] * v[2] + a.m[14];

//     out[0] = gx;
//     out[1] = -gz;
//     out[2] = gy;
// }

// inline void MulDir(const Mat4& a, const float v[3], float out[3]) noexcept {
//     const float gx = a.m[0] * v[0] + a.m[4] * v[1] + a.m[8]  * v[2];
//     const float gy = a.m[1] * v[0] + a.m[5] * v[1] + a.m[9]  * v[2];
//     const float gz = a.m[2] * v[0] + a.m[6] * v[1] + a.m[10] * v[2];

//     const float enx = gx;
//     const float eny = -gz;
//     const float enz = gy;

//     const float len = std::sqrt(enx * enx + eny * eny + enz * enz);
//     if (len > 1e-8f) {
//         out[0] = enx / len;
//         out[1] = eny / len;
//         out[2] = enz / len;
//     } else {
//         out[0] = 0.0f;
//         out[1] = 0.0f;
//         out[2] = 1.0f;
//     }
// }

// inline float Det3(const Mat4& a) noexcept {
//     return a.m[0] * (a.m[5] * a.m[10] - a.m[6] * a.m[9])
//          - a.m[4] * (a.m[1] * a.m[10] - a.m[2] * a.m[9])
//          + a.m[8] * (a.m[1] * a.m[6]  - a.m[2] * a.m[5]);
// }

// // -----------------------------------------------------------------------------
// // String Utilities
// // -----------------------------------------------------------------------------
// inline bool StartsWithNoCase(std::string_view str, std::string_view prefix) noexcept {
//     if (str.size() < prefix.size()) return false;
//     for (size_t i = 0; i < prefix.size(); ++i) {
//         if (std::tolower(static_cast<unsigned char>(str[i])) !=
//             std::tolower(static_cast<unsigned char>(prefix[i]))) return false;
//     }
//     return true;
// }

// inline bool ContainsNoCase(std::string_view str, std::string_view sub) noexcept {
//     auto it = std::search(str.begin(), str.end(), sub.begin(), sub.end(),
//         [](char ch1, char ch2) {
//             return std::tolower(static_cast<unsigned char>(ch1)) ==
//                    std::tolower(static_cast<unsigned char>(ch2));
//         });
//     return it != str.end();
// }

// inline core::SurfaceMaterial ParseSurfaceMaterial(std::string_view name) noexcept {
//     if (ContainsNoCase(name, "concrete")) return core::SurfaceMaterial::Concrete;
//     if (ContainsNoCase(name, "wood"))     return core::SurfaceMaterial::Wood;
//     if (ContainsNoCase(name, "metal"))    return core::SurfaceMaterial::Metal;
//     if (ContainsNoCase(name, "dirt"))     return core::SurfaceMaterial::Dirt;
//     if (ContainsNoCase(name, "glass"))    return core::SurfaceMaterial::Glass;
//     if (ContainsNoCase(name, "flesh"))    return core::SurfaceMaterial::Flesh;
//     return core::SurfaceMaterial::Default;
// }

// // -----------------------------------------------------------------------------
// // Visual Batch Grouping
// // -----------------------------------------------------------------------------
// struct MaterialBatchBuilder {
//     std::vector<core::MapVertex> vertices{};
//     std::vector<uint32_t>        indices{};
//     float                        aabbMin[3]{ 1e30f,  1e30f,  1e30f};
//     float                        aabbMax[3]{-1e30f, -1e30f, -1e30f};

//     void UpdateBounds(const float p[3]) noexcept {
//         for (int k = 0; k < 3; ++k) {
//             aabbMin[k] = std::min(aabbMin[k], p[k]);
//             aabbMax[k] = std::max(aabbMax[k], p[k]);
//         }
//     }
// };

// } // namespace

// int main(int argc, char* argv[]) {
//     std::cout << "========================================================\n"
//               << "       TACM Map Baker - Offline Binary Map Pipeline     \n"
//               << "========================================================\n";

//     if (argc < 2) {
//         std::cerr << "Usage: MapBaker <input.glb> [output.bin]\n";
//         return 1;
//     }

//     const std::filesystem::path inputPath(argv[1]);
//     if (!std::filesystem::exists(inputPath)) {
//         std::cerr << "[Error] Input file not found: " << inputPath << "\n";
//         return 1;
//     }

//     std::filesystem::path outputPath;
//     if (argc >= 3) {
//         outputPath = argv[2];
//     } else {
//         outputPath = inputPath;
//         outputPath.replace_extension(".bin");
//     }

//     std::cout << "[Baker] Ingesting GLTF: " << inputPath << "\n";
//     std::cout << "[Baker] Target Binary:  " << outputPath << "\n";

//     // 1. Initialize Jolt Physics Factory & Subsystems for Shape Baking
//     JPH::RegisterDefaultAllocator();
//     JPH::Factory::sInstance = new JPH::Factory();
//     JPH::RegisterTypes();

//     // 2. Parse GLTF/GLB via cgltf
//     cgltf_options opt{};
//     cgltf_data* data = nullptr;
//     cgltf_result res = cgltf_parse_file(&opt, inputPath.string().c_str(), &data);
//     if (res != cgltf_result_success) {
//         std::cerr << "[Error] Failed to parse GLB file: " << inputPath << " (code " << res << ")\n";
//         return 1;
//     }

//     res = cgltf_load_buffers(&opt, data, inputPath.string().c_str());
//     if (res != cgltf_result_success) {
//         std::cerr << "[Error] Failed to load GLB buffers (code " << res << ")\n";
//         cgltf_free(data);
//         return 1;
//     }

//     std::cout << "[Baker] [1/5] GLB Parsing & Metadata extraction ("
//               << data->nodes_count << " nodes, "
//               << data->materials_count << " materials, "
//               << data->images_count << " textures)...\n";

//     // Data structures for final serialization
//     std::vector<core::MaterialEntry>         materials;
//     std::unordered_map<const cgltf_material*, uint32_t> materialIndexMap;
//     std::unordered_map<uint32_t, MaterialBatchBuilder>  materialBatches;

//     JPH::VertexList                          joltVertices;
//     JPH::IndexedTriangleList                 joltTriangles;

//     std::vector<core::SpawnPoint>            spawnPoints;
//     std::vector<core::BombSiteVolume>        bombSites;

//     float globalMapMin[3] = { 1e30f,  1e30f,  1e30f};
//     float globalMapMax[3] = {-1e30f, -1e30f, -1e30f};

//     // Texture extraction directory: assets/baked/maps/textures/<mapName>/
//     const std::filesystem::path mapTexDir = std::filesystem::path("assets") / "baked" / "maps" / "textures" / inputPath.stem();
//     std::filesystem::create_directories(mapTexDir);

//     std::unordered_map<const cgltf_image*, std::string> extractedImages;
//     const size_t totalImages = data->images_count;
//     size_t processedImages = 0;

//     auto ExtractImage = [&](const cgltf_image* img) -> std::string {
//         if (!img) return "";
//         auto it = extractedImages.find(img);
//         if (it != extractedImages.end()) return it->second;

//         processedImages++;
//         std::string relPath;
//         SDL_Surface* surface = nullptr;

//         if (img->buffer_view) {
//             const uint8_t* base = static_cast<const uint8_t*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
//             const size_t sz = img->buffer_view->size;
//             SDL_IOStream* io = SDL_IOFromConstMem(base, sz);
//             if (io) {
//                 if (sz >= 4 && base[0] == 0x89 && base[1] == 'P' && base[2] == 'N' && base[3] == 'G') {
//                     surface = SDL_LoadPNG_IO(io, true);
//                 } else {
//                     surface = SDL_LoadJPG_IO(io, true);
//                     if (!surface) {
//                         SDL_IOStream* retry = SDL_IOFromConstMem(base, sz);
//                         if (retry) surface = SDL_LoadPNG_IO(retry, true);
//                     }
//                 }
//             }
//         } else if (img->uri && std::strncmp(img->uri, "data:", 5) != 0) {
//             std::filesystem::path extPath = inputPath.parent_path() / img->uri;
//             if (std::filesystem::exists(extPath)) {
//                 surface = SDL_LoadPNG(extPath.string().c_str());
//                 if (!surface) surface = SDL_LoadJPG(extPath.string().c_str());
//             }
//         }

//         if (surface) {
//             uint32_t imgIdx = static_cast<uint32_t>(extractedImages.size());
//             std::string baseFileName = "tex_" + std::to_string(imgIdx);
//             std::string pngFileName = baseFileName + ".png";
//             std::string ddsFileName = baseFileName + ".dds";

//             std::filesystem::path pngDiskPath = mapTexDir / pngFileName;
//             std::filesystem::path ddsDiskPath = mapTexDir / ddsFileName;

//             std::cout << "  [Baker:Tex] [" << processedImages << "/" << (totalImages > 0 ? totalImages : 1)
//                       << "] Encoding " << baseFileName << " (" << surface->w << "x" << surface->h << ") to DDS+Mips..." << std::flush;

//             const auto tTexStart = std::chrono::high_resolution_clock::now();

//             // 1. Convert SDL Surface to RGBA32
//             SDL_Surface* converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
//             SDL_DestroySurface(surface);
//             surface = nullptr;

//             if (converted) {
//                 const uint32_t width = static_cast<uint32_t>(converted->w);
//                 const uint32_t height = static_cast<uint32_t>(converted->h);

//                 // 2. Allocate base level RGBA8 ImageContainer
//                 bx::DefaultAllocator allocator;
//                 bimg::ImageContainer* baseImage = bimg::imageAlloc(
//                     &allocator,
//                     bimg::TextureFormat::RGBA8,
//                     static_cast<uint16_t>(width),
//                     static_cast<uint16_t>(height),
//                     0, 1, false, false, converted->pixels
//                 );

//                 if (baseImage) {
//                     // Check if texture has non-opaque alpha
//                     bool hasAlpha = false;
//                     const uint8_t* pix = static_cast<const uint8_t*>(converted->pixels);
//                     const size_t totalPixels = static_cast<size_t>(width * height);
//                     for (size_t p = 0; p < totalPixels; ++p) {
//                         if (pix[p * 4 + 3] < 250) {
//                             hasAlpha = true;
//                             break;
//                         }
//                     }

//                     // Generate complete, properly padded mip chain via bimg
//                     bimg::ImageContainer* rgbaImage = bimg::imageGenerateMips(&allocator, *baseImage, false);
//                     bimg::imageFree(baseImage);

//                     if (rgbaImage) {
//                         // 3. Ultra-fast GPU-ready compression (BC3 for alpha, BC1 for opaque)
//                         const bimg::TextureFormat::Enum compFmt = hasAlpha ? bimg::TextureFormat::BC3 : bimg::TextureFormat::BC1;

//                         bx::Error err;
//                         bimg::ImageContainer* ddsImage = bimg::imageEncode(
//                             &allocator,
//                             compFmt,
//                             bimg::Quality::Fastest,
//                             *rgbaImage,
//                             &err
//                         );

//                         if (ddsImage && err.isOk()) {
//                             bx::FileWriter writer;
//                             bx::FilePath ddsBxPath(ddsDiskPath.string().c_str());
//                             if (bx::open(&writer, ddsBxPath, false, &err)) {
//                                 bimg::imageWriteDds(&writer, *ddsImage, ddsImage->m_data, ddsImage->m_size, &err);
//                                 bx::close(&writer);
//                                 if (err.isOk()) {
//                                     relPath = "maps/textures/" + inputPath.stem().string() + "/" + ddsFileName;
//                                 }
//                             }
//                             bimg::imageFree(ddsImage);
//                         } else {
//                             std::cerr << "\n[Baker] Warning: DDS encode failed for " << baseFileName << ": " << err.getMessage().getCPtr() << "\n";
//                         }

//                         bimg::imageFree(rgbaImage);
//                     }
//                 }

//                 // Fallback: Also save standard PNG if DDS wasn't emitted or for compatibility
//                 if (relPath.empty()) {
//                     if (SDL_SavePNG(converted, pngDiskPath.string().c_str())) {
//                         relPath = "maps/textures/" + inputPath.stem().string() + "/" + pngFileName;
//                     }
//                 }

//                 const double elapsed = std::chrono::duration<double, std::milli>(std::chrono::high_resolution_clock::now() - tTexStart).count();
//                 std::cout << " done in " << std::fixed << std::setprecision(1) << elapsed << " ms\n";

//                 SDL_DestroySurface(converted);
//             }
//         }

//         extractedImages[img] = relPath;
//         return relPath;
//     };

//     // Helper: Material Registration
//     auto GetOrCreateMaterial = [&](const cgltf_material* mat) -> uint32_t {
//         if (mat) {
//             auto it = materialIndexMap.find(mat);
//             if (it != materialIndexMap.end()) return it->second;
//         }

//         uint32_t newIndex = static_cast<uint32_t>(materials.size());
//         core::MaterialEntry entry{};
//         std::memset(&entry, 0, sizeof(entry));

//         // Default base color: White (1, 1, 1, 1)
//         entry.baseColor[0] = 1.0f;
//         entry.baseColor[1] = 1.0f;
//         entry.baseColor[2] = 1.0f;
//         entry.baseColor[3] = 1.0f;
//         entry.metallicFactor = 0.0f;
//         entry.roughnessFactor = 0.7f;
//         entry.surfaceType = static_cast<uint8_t>(core::SurfaceMaterial::Default);
//         entry.hasAlpha = 0;

//         if (mat) {
//             if (mat->name) {
//                 std::strncpy(entry.name, mat->name, sizeof(entry.name) - 1);
//                 entry.surfaceType = static_cast<uint8_t>(ParseSurfaceMaterial(mat->name));
//             }

//             if (mat->has_pbr_metallic_roughness) {
//                 const auto& pbr = mat->pbr_metallic_roughness;
//                 for (int k = 0; k < 4; ++k) {
//                     entry.baseColor[k] = pbr.base_color_factor[k];
//                 }
//                 entry.metallicFactor = pbr.metallic_factor;
//                 entry.roughnessFactor = pbr.roughness_factor;

//                 if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image) {
//                     std::string texPath = ExtractImage(pbr.base_color_texture.texture->image);
//                     if (!texPath.empty()) {
//                         std::strncpy(entry.diffuseTexture, texPath.c_str(), sizeof(entry.diffuseTexture) - 1);
//                     }
//                 }
//             }

//             if (mat->alpha_mode != cgltf_alpha_mode_opaque) {
//                 entry.hasAlpha = 1;
//             }

//             materialIndexMap[mat] = newIndex;
//         }

//         materials.push_back(entry);
//         return newIndex;
//     };

//     // Guarantee default material at index 0
//     GetOrCreateMaterial(nullptr);

//     // 3. Process all GLTF nodes
//     std::cout << "[Baker] [2/5] Processing " << data->nodes_count << " scene nodes & geometry...\n";
//     for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
//         const cgltf_node* node = &data->nodes[ni];
//         const std::string name = node->name ? node->name : "";

//         Mat4 world;
//         cgltf_node_transform_world(node, world.m);

//         // 3a. Nodes named Spawn_*
//         if (StartsWithNoCase(name, "spawn_") || StartsWithNoCase(name, "spawn")) {
//             core::SpawnPoint sp{};
//             std::memset(&sp, 0, sizeof(sp));

//             float origin[3] = {0.0f, 0.0f, 0.0f};
//             MulPoint(world, origin, sp.position);

//             // Determine Attacker vs Defender
//             if (ContainsNoCase(name, "att") || ContainsNoCase(name, "t_") || ContainsNoCase(name, "team1") || ContainsNoCase(name, "red")) {
//                 sp.team = 1; // Attacker
//             } else {
//                 sp.team = 0; // Defender
//             }

//             // Facing Yaw in Engine Space: Forward is (0, 0, -1) in GLTF
//             float fwd[3] = {0.0f, 0.0f, 0.0f};
//             const float gltfFwd[3] = {0.0f, 0.0f, -1.0f};
//             MulDir(world, gltfFwd, fwd);
//             sp.yaw = std::atan2(fwd[0], fwd[1]) * (180.0f / 3.14159265f);

//             spawnPoints.push_back(sp);
//             std::cout << "  [Spawn] Found " << (sp.team ? "Attacker" : "Defender")
//                       << " spawn at (" << sp.position[0] << ", " << sp.position[1] << ", " << sp.position[2]
//                       << "), yaw " << sp.yaw << " deg\n";
//             continue;
//         }

//         // 3b. Nodes named Site_* / Volume_*
//         if (StartsWithNoCase(name, "site_") || StartsWithNoCase(name, "volume_") || StartsWithNoCase(name, "site") || StartsWithNoCase(name, "volume")) {
//             core::BombSiteVolume bsv{};
//             std::memset(&bsv, 0, sizeof(bsv));
//             std::strncpy(bsv.siteName, name.c_str(), sizeof(bsv.siteName) - 1);

//             bsv.siteId = (ContainsNoCase(name, "b") || ContainsNoCase(name, "siteb")) ? 1 : 0;

//             float minB[3] = { 1e30f,  1e30f,  1e30f};
//             float maxB[3] = {-1e30f, -1e30f, -1e30f};

//             if (node->mesh) {
//                 for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
//                     const cgltf_primitive& prim = node->mesh->primitives[pi];
//                     const cgltf_accessor* pos = nullptr;
//                     for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
//                         if (prim.attributes[ai].type == cgltf_attribute_type_position) {
//                             pos = prim.attributes[ai].data;
//                             break;
//                         }
//                     }
//                     if (pos) {
//                         for (size_t i = 0; i < pos->count; ++i) {
//                             float p[3] = {0, 0, 0};
//                             float ep[3] = {0, 0, 0};
//                             cgltf_accessor_read_float(pos, i, p, 3);
//                             MulPoint(world, p, ep);
//                             for (int k = 0; k < 3; ++k) {
//                                 minB[k] = std::min(minB[k], ep[k]);
//                                 maxB[k] = std::max(maxB[k], ep[k]);
//                             }
//                         }
//                     }
//                 }
//             } else {
//                 // Empty node fallback: use translation +/- 2m half-extents
//                 float center[3] = {0, 0, 0};
//                 float zero[3] = {0, 0, 0};
//                 MulPoint(world, zero, center);
//                 for (int k = 0; k < 3; ++k) {
//                     minB[k] = center[k] - 2.5f;
//                     maxB[k] = center[k] + 2.5f;
//                 }
//             }

//             for (int k = 0; k < 3; ++k) {
//                 bsv.minBounds[k] = minB[k];
//                 bsv.maxBounds[k] = maxB[k];
//             }

//             bombSites.push_back(bsv);
//             std::cout << "  [Volume] Registered " << bsv.siteName << " (Site " << (bsv.siteId == 0 ? "A" : "B")
//                       << ") Bounds: [" << minB[0] << ", " << minB[1] << ", " << minB[2] << "] to ["
//                       << maxB[0] << ", " << maxB[1] << ", " << maxB[2] << "]\n";
//             continue;
//         }

//         if (!node->mesh) continue;

//         // Determine node role: Collision vs Visual
//         const bool isCollisionNode = StartsWithNoCase(name, "col_") || StartsWithNoCase(name, "col");
//         const bool flipWinding = Det3(world) < 0.0f;

//         // 3c. Nodes named Col_*: Extracted to triangle soup with SurfaceMaterial
//         if (isCollisionNode) {
//             const core::SurfaceMaterial surfaceMat = ParseSurfaceMaterial(name);

//             for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
//                 const cgltf_primitive& prim = node->mesh->primitives[pi];
//                 if (prim.type != cgltf_primitive_type_triangles) continue;

//                 const cgltf_accessor* pos = nullptr;
//                 for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
//                     if (prim.attributes[ai].type == cgltf_attribute_type_position) {
//                         pos = prim.attributes[ai].data;
//                         break;
//                     }
//                 }
//                 if (!pos) continue;

//                 const uint32_t baseVert = static_cast<uint32_t>(joltVertices.size());
//                 joltVertices.reserve(joltVertices.size() + pos->count);

//                 for (size_t i = 0; i < pos->count; ++i) {
//                     float p[3] = {0, 0, 0};
//                     float ep[3] = {0, 0, 0};
//                     cgltf_accessor_read_float(pos, i, p, 3);
//                     MulPoint(world, p, ep);
//                     joltVertices.push_back(JPH::Float3(ep[0], ep[1], ep[2]));
//                 }

//                 const size_t indexCount = prim.indices ? prim.indices->count : pos->count;
//                 joltTriangles.reserve(joltTriangles.size() + (indexCount / 3));

//                 for (size_t i = 0; i < indexCount; i += 3) {
//                     uint32_t i0 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 0)) : static_cast<uint32_t>(i + 0);
//                     uint32_t i1 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 1)) : static_cast<uint32_t>(i + 1);
//                     uint32_t i2 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 2)) : static_cast<uint32_t>(i + 2);

//                     if (flipWinding) std::swap(i1, i2);

//                     joltTriangles.push_back(JPH::IndexedTriangle(
//                         baseVert + i0,
//                         baseVert + i1,
//                         baseVert + i2,
//                         0,                                        // Material index
//                         static_cast<uint32_t>(surfaceMat)         // UserData: physical surface material
//                     ));
//                 }
//             }
//             continue;
//         }

//         // 3d. Nodes named Vis_* (or generic visual geometry)
//         for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
//             const cgltf_primitive& prim = node->mesh->primitives[pi];
//             if (prim.type != cgltf_primitive_type_triangles) continue;

//             const cgltf_accessor *pos = nullptr, *nrm = nullptr, *uv = nullptr;
//             for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
//                 const cgltf_attribute& a = prim.attributes[ai];
//                 if (a.index != 0) continue;
//                 if (a.type == cgltf_attribute_type_position) pos = a.data;
//                 else if (a.type == cgltf_attribute_type_normal) nrm = a.data;
//                 else if (a.type == cgltf_attribute_type_texcoord) uv = a.data;
//             }
//             if (!pos) continue;

//             const uint32_t matIdx = GetOrCreateMaterial(prim.material);
//             MaterialBatchBuilder& batch = materialBatches[matIdx];

//             const uint32_t batchBaseVert = static_cast<uint32_t>(batch.vertices.size());
//             batch.vertices.reserve(batch.vertices.size() + pos->count);

//             for (size_t i = 0; i < pos->count; ++i) {
//                 float p[3] = {0, 0, 0};
//                 float n[3] = {0, 1, 0};
//                 float t[2] = {0, 0};

//                 cgltf_accessor_read_float(pos, i, p, 3);
//                 if (nrm) cgltf_accessor_read_float(nrm, i, n, 3);
//                 if (uv)  cgltf_accessor_read_float(uv, i, t, 2);

//                 core::MapVertex v{};
//                 MulPoint(world, p, v.position);
//                 MulDir(world, n, v.normal);
//                 v.uv[0] = t[0];
//                 v.uv[1] = t[1];

//                 batch.UpdateBounds(v.position);

//                 for (int k = 0; k < 3; ++k) {
//                     globalMapMin[k] = std::min(globalMapMin[k], v.position[k]);
//                     globalMapMax[k] = std::max(globalMapMax[k], v.position[k]);
//                 }

//                 batch.vertices.push_back(v);
//             }

//             const size_t indexCount = prim.indices ? prim.indices->count : pos->count;
//             batch.indices.reserve(batch.indices.size() + indexCount);

//             for (size_t i = 0; i < indexCount; i += 3) {
//                 uint32_t i0 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 0)) : static_cast<uint32_t>(i + 0);
//                 uint32_t i1 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 1)) : static_cast<uint32_t>(i + 1);
//                 uint32_t i2 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i + 2)) : static_cast<uint32_t>(i + 2);

//                 if (flipWinding) std::swap(i1, i2);

//                 batch.indices.push_back(batchBaseVert + i0);
//                 batch.indices.push_back(batchBaseVert + i1);
//                 batch.indices.push_back(batchBaseVert + i2);
//             }
//         }
//     }

//     cgltf_free(data);

//     // If no collision nodes were present in the GLB, synthesize collision from visual geometry
//     if (joltTriangles.empty() && !materialBatches.empty()) {
//         std::cout << "[Baker] Note: No Col_* nodes found; generating collision hull from visual geometry...\n";
//         for (auto& [matIdx, batch] : materialBatches) {
//             const uint32_t baseVert = static_cast<uint32_t>(joltVertices.size());
//             for (const auto& v : batch.vertices) {
//                 joltVertices.push_back(JPH::Float3(v.position[0], v.position[1], v.position[2]));
//             }
//             for (size_t i = 0; i < batch.indices.size(); i += 3) {
//                 joltTriangles.push_back(JPH::IndexedTriangle(
//                     baseVert + batch.indices[i + 0],
//                     baseVert + batch.indices[i + 1],
//                     baseVert + batch.indices[i + 2],
//                     0,
//                     static_cast<uint32_t>(core::SurfaceMaterial::Concrete)
//                 ));
//             }
//         }
//     }

//     // 4. Cook Jolt Physics Collision Shape
//     std::string cookedPhysicsBlob;
//     if (!joltTriangles.empty()) {
//         std::cout << "[Baker] [3/5] Cooking Jolt Physics BVH (" << joltVertices.size() << " verts, "
//                   << joltTriangles.size() << " triangles)...\n";

//         JPH::MeshShapeSettings meshSettings(joltVertices, joltTriangles);
//         JPH::ShapeSettings::ShapeResult shapeResult = meshSettings.Create();

//         if (shapeResult.IsValid()) {
//             JPH::Ref<JPH::Shape> shape = shapeResult.Get();
//             std::ostringstream physStream(std::ios::binary);
//             JPH::StreamOutWrapper streamWrapper(physStream);
//             shape->SaveBinaryState(streamWrapper);
//             cookedPhysicsBlob = physStream.str();
//             std::cout << "  [Baker:Physics] Cooked Jolt BVH size: "
//                       << std::fixed << std::setprecision(2)
//                       << (cookedPhysicsBlob.size() / 1024.0f) << " KB\n";
//         } else {
//             std::cerr << "[Error] Failed to build JPH::MeshShape: " << shapeResult.GetError().c_str() << "\n";
//             return 1;
//         }
//     } else {
//         std::cerr << "[Warning] Map contains zero collision geometry!\n";
//     }

//     // 5. Combine and Linearize Visual Batches for Direct GPU Upload
//     std::cout << "[Baker] [4/5] Linearizing GPU vertex and index buffers across " << materialBatches.size() << " material batches...\n";
//     std::vector<core::MapVertex> finalVertices;
//     std::vector<uint32_t>        finalIndices;
//     std::vector<core::DrawBatch> finalBatches;

//     for (auto& [matIdx, batch] : materialBatches) {
//         if (batch.indices.empty()) continue;

//         core::DrawBatch db{};
//         db.startIndex = static_cast<uint32_t>(finalIndices.size());
//         db.indexCount = static_cast<uint32_t>(batch.indices.size());
//         db.vertexOffset = static_cast<uint32_t>(finalVertices.size());
//         db.materialIndex = matIdx;

//         for (int k = 0; k < 3; ++k) {
//             db.minBounds[k] = batch.aabbMin[k];
//             db.maxBounds[k] = batch.aabbMax[k];
//         }

//         finalBatches.push_back(db);

//         // Append vertices
//         finalVertices.insert(finalVertices.end(), batch.vertices.begin(), batch.vertices.end());

//         // Append indices (offset by vertexOffset so index buffer points to correct vertices)
//         finalIndices.reserve(finalIndices.size() + batch.indices.size());
//         for (uint32_t idx : batch.indices) {
//             finalIndices.push_back(db.vertexOffset + idx);
//         }
//     }

//     std::cout << "  [Baker:Geometry] Summary: " << finalVertices.size() << " vertices, "
//               << (finalIndices.size() / 3) << " triangles, " << finalBatches.size()
//               << " batches, " << materials.size() << " materials\n";

//     // 6. Serialize Entire Map Dataset into Flat Binary File
//     std::cout << "[Baker] [5/5] Serializing flat binary map dataset to " << outputPath.filename().string() << "...\n";
//     std::ofstream outFile(outputPath, std::ios::binary);
//     if (!outFile.is_open()) {
//         std::cerr << "[Error] Failed to open output file for writing: " << outputPath << "\n";
//         return 1;
//     }

//     core::MapHeader header{};
//     std::memset(&header, 0, sizeof(header));
//     header.magic   = core::MAP_MAGIC;
//     header.version = core::MAP_VERSION;

//     const std::string stem = inputPath.stem().string();
//     std::strncpy(header.mapName, stem.c_str(), sizeof(header.mapName) - 1);

//     for (int k = 0; k < 3; ++k) {
//         header.minBounds[k] = globalMapMin[k] > globalMapMax[k] ? 0.0f : globalMapMin[k];
//         header.maxBounds[k] = globalMapMin[k] > globalMapMax[k] ? 0.0f : globalMapMax[k];
//     }

//     header.vertexCount     = static_cast<uint32_t>(finalVertices.size());
//     header.indexCount      = static_cast<uint32_t>(finalIndices.size());
//     header.batchCount      = static_cast<uint32_t>(finalBatches.size());
//     header.materialCount   = static_cast<uint32_t>(materials.size());
//     header.spawnPointCount = static_cast<uint32_t>(spawnPoints.size());
//     header.bombSiteCount   = static_cast<uint32_t>(bombSites.size());

//     // Helper for 16-byte alignment of payload segments
//     auto Align16 = [](std::ofstream& stream) {
//         uint64_t pos = static_cast<uint64_t>(stream.tellp());
//         uint64_t rem = pos % 16;
//         if (rem != 0) {
//             uint64_t pad = 16 - rem;
//             char zeros[16] = {0};
//             stream.write(zeros, static_cast<std::streamsize>(pad));
//         }
//     };

//     // Write placeholder header
//     outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));

//     // 6a. Vertices
//     Align16(outFile);
//     header.vertexDataOffset = static_cast<uint64_t>(outFile.tellp());
//     header.vertexDataSize   = finalVertices.size() * sizeof(core::MapVertex);
//     if (!finalVertices.empty()) {
//         outFile.write(reinterpret_cast<const char*>(finalVertices.data()), static_cast<std::streamsize>(header.vertexDataSize));
//     }

//     // 6b. Indices
//     Align16(outFile);
//     header.indexDataOffset = static_cast<uint64_t>(outFile.tellp());
//     header.indexDataSize   = finalIndices.size() * sizeof(uint32_t);
//     if (!finalIndices.empty()) {
//         outFile.write(reinterpret_cast<const char*>(finalIndices.data()), static_cast<std::streamsize>(header.indexDataSize));
//     }

//     // 6c. Draw Batches
//     Align16(outFile);
//     header.batchDataOffset = static_cast<uint64_t>(outFile.tellp());
//     header.batchDataSize   = finalBatches.size() * sizeof(core::DrawBatch);
//     if (!finalBatches.empty()) {
//         outFile.write(reinterpret_cast<const char*>(finalBatches.data()), static_cast<std::streamsize>(header.batchDataSize));
//     }

//     // 6d. Materials
//     Align16(outFile);
//     header.materialDataOffset = static_cast<uint64_t>(outFile.tellp());
//     header.materialDataSize   = materials.size() * sizeof(core::MaterialEntry);
//     if (!materials.empty()) {
//         outFile.write(reinterpret_cast<const char*>(materials.data()), static_cast<std::streamsize>(header.materialDataSize));
//     }

//     // 6e. Spawns
//     Align16(outFile);
//     header.spawnDataOffset = static_cast<uint64_t>(outFile.tellp());
//     header.spawnDataSize   = spawnPoints.size() * sizeof(core::SpawnPoint);
//     if (!spawnPoints.empty()) {
//         outFile.write(reinterpret_cast<const char*>(spawnPoints.data()), static_cast<std::streamsize>(header.spawnDataSize));
//     }

//     // 6f. Bomb Sites
//     Align16(outFile);
//     header.bombSiteDataOffset = static_cast<uint64_t>(outFile.tellp());
//     header.bombSiteDataSize   = bombSites.size() * sizeof(core::BombSiteVolume);
//     if (!bombSites.empty()) {
//         outFile.write(reinterpret_cast<const char*>(bombSites.data()), static_cast<std::streamsize>(header.bombSiteDataSize));
//     }

//     // 6g. Cooked Jolt Physics BVH
//     Align16(outFile);
//     header.physicsDataOffset = static_cast<uint64_t>(outFile.tellp());
//     header.physicsDataSize   = cookedPhysicsBlob.size();
//     if (!cookedPhysicsBlob.empty()) {
//         outFile.write(cookedPhysicsBlob.data(), static_cast<std::streamsize>(header.physicsDataSize));
//     }

//     // Overwrite header with finalized offsets and bounds
//     const uint64_t totalFileSize = static_cast<uint64_t>(outFile.tellp());
//     outFile.seekp(0, std::ios::beg);
//     outFile.write(reinterpret_cast<const char*>(&header), sizeof(header));
//     outFile.close();

//     std::cout << "========================================================\n"
//               << "       Map Baking Complete Successfully!                \n"
//               << "========================================================\n"
//               << "  File:         " << outputPath.filename() << "\n"
//               << "  Total Size:   " << std::fixed << std::setprecision(2)
//               << (totalFileSize / 1024.0f) << " KB (" << (totalFileSize / (1024.0f * 1024.0f)) << " MB)\n"
//               << "  Vertices:     " << header.vertexCount << "\n"
//               << "  Indices:      " << header.indexCount << "\n"
//               << "  Batches:      " << header.batchCount << "\n"
//               << "  Materials:    " << header.materialCount << "\n"
//               << "  Spawns:       " << header.spawnPointCount << "\n"
//               << "  Sites:        " << header.bombSiteCount << "\n"
//               << "  Cooked BVH:   " << (header.physicsDataSize / 1024.0f) << " KB\n"
//               << "========================================================\n";

//     return 0;
// }
