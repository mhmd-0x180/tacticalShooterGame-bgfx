#include "core/ResourceManager.hpp"
#include "core/GltfImporter.hpp"
#include "core/Logger.hpp"

#include <iostream>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstring>
#include <thread>
#include <filesystem>

namespace core {

namespace {

// -----------------------------------------------------------------------------
// CPU Image Loading Helper (Uncompressed BMP/TGA with procedural fallback)
// -----------------------------------------------------------------------------
bool LoadImageFromFile(
    const std::string& fullPath,
    uint32_t& outWidth,
    uint32_t& outHeight,
    VkFormat& outFormat,
    std::vector<uint8_t>& outPixels
) noexcept {
    namespace fs = std::filesystem;
    std::error_code ec;

    if (!fs::exists(fullPath, ec) || fs::is_directory(fullPath, ec)) {
        LOG_ERROR(::core::LogCategory::Resource, "Texture file not found: {}", fullPath);
        return false;
    }

    std::ifstream file(fullPath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        LOG_ERROR(::core::LogCategory::Resource, "Failed to open texture file: {}", fullPath);
        return false;
    }

    const std::streamsize fileSize = file.tellg();
    file.seekg(0, std::ios::beg);

    if (fileSize < 18) {
        LOG_ERROR(::core::LogCategory::Resource, "Malformed texture file (too small): {}", fullPath);
        return false;
    }

    std::vector<uint8_t> buffer(static_cast<size_t>(fileSize));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), fileSize)) {
        LOG_ERROR(::core::LogCategory::Resource, "Failed to read texture file data: {}", fullPath);
        return false;
    }

    // 1. Check for standard Windows BMP ('BM')
    if (buffer[0] == 'B' && buffer[1] == 'M' && fileSize >= 54) {
        uint32_t dataOffset = 0;
        int32_t  bmpWidth   = 0;
        int32_t  bmpHeight  = 0;
        uint16_t bpp        = 0;

        std::memcpy(&dataOffset, buffer.data() + 10, sizeof(uint32_t));
        std::memcpy(&bmpWidth,   buffer.data() + 18, sizeof(int32_t));
        std::memcpy(&bmpHeight,  buffer.data() + 22, sizeof(int32_t));
        std::memcpy(&bpp,        buffer.data() + 28, sizeof(uint16_t));

        if (bmpWidth > 0 && bmpHeight != 0 && (bpp == 24 || bpp == 32) && dataOffset < buffer.size()) {
            const bool flipY = (bmpHeight > 0);
            const uint32_t w = static_cast<uint32_t>(bmpWidth);
            const uint32_t h = static_cast<uint32_t>(std::abs(bmpHeight));

            outWidth  = w;
            outHeight = h;
            outFormat = VK_FORMAT_R8G8B8A8_UNORM;
            outPixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);

            const uint32_t rowPitch = (w * (bpp / 8u) + 3u) & ~3u;
            const uint8_t* srcData  = buffer.data() + dataOffset;

            for (uint32_t y = 0; y < h; ++y) {
                const uint32_t srcY = flipY ? (h - 1u - y) : y;
                const uint8_t* srcRow = srcData + static_cast<size_t>(srcY) * rowPitch;
                uint8_t* dstRow = outPixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;

                for (uint32_t x = 0; x < w; ++x) {
                    if (bpp == 32) {
                        dstRow[x * 4 + 0] = srcRow[x * 4 + 2]; // R
                        dstRow[x * 4 + 1] = srcRow[x * 4 + 1]; // G
                        dstRow[x * 4 + 2] = srcRow[x * 4 + 0]; // B
                        dstRow[x * 4 + 3] = srcRow[x * 4 + 3]; // A
                    } else {
                        dstRow[x * 4 + 0] = srcRow[x * 3 + 2]; // R
                        dstRow[x * 4 + 1] = srcRow[x * 3 + 1]; // G
                        dstRow[x * 4 + 2] = srcRow[x * 3 + 0]; // B
                        dstRow[x * 4 + 3] = 255;               // A
                    }
                }
            }
            return true;
        }
    }

    // 2. Check for Truevision TGA uncompressed
    const uint8_t imageType = buffer[2];
    if ((imageType == 2 || imageType == 3) && fileSize >= 18) {
        uint16_t tgaWidth  = 0;
        uint16_t tgaHeight = 0;
        uint8_t  bpp       = buffer[17];

        std::memcpy(&tgaWidth,  buffer.data() + 12, sizeof(uint16_t));
        std::memcpy(&tgaHeight, buffer.data() + 14, sizeof(uint16_t));

        if (tgaWidth > 0 && tgaHeight > 0 && (bpp == 24 || bpp == 32)) {
            const uint32_t w = tgaWidth;
            const uint32_t h = tgaHeight;
            const uint32_t idLength = buffer[0];
            const size_t dataOffset = 18 + idLength;

            if (dataOffset < buffer.size()) {
                outWidth  = w;
                outHeight = h;
                outFormat = VK_FORMAT_R8G8B8A8_UNORM;
                outPixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);

                const uint8_t* srcData = buffer.data() + dataOffset;
                const size_t bytesPerPixel = static_cast<size_t>(bpp / 8u);

                for (size_t i = 0; i < static_cast<size_t>(w) * static_cast<size_t>(h); ++i) {
                    outPixels[i * 4 + 0] = srcData[i * bytesPerPixel + 2]; // R
                    outPixels[i * 4 + 1] = srcData[i * bytesPerPixel + 1]; // G
                    outPixels[i * 4 + 2] = srcData[i * bytesPerPixel + 0]; // B
                    outPixels[i * 4 + 3] = (bpp == 32) ? srcData[i * bytesPerPixel + 3] : 255;
                }
                return true;
            }
        }
    }

    // 3. Fallback stub for other formats (PNG/KTX/placeholder) if file exists
    // Produces a clean 64x64 tactical test checkerboard pattern
    constexpr uint32_t kFallbackDim = 64;
    outWidth  = kFallbackDim;
    outHeight = kFallbackDim;
    outFormat = VK_FORMAT_R8G8B8A8_UNORM;
    outPixels.resize(kFallbackDim * kFallbackDim * 4);

    for (uint32_t y = 0; y < kFallbackDim; ++y) {
        for (uint32_t x = 0; x < kFallbackDim; ++x) {
            const bool check = ((x / 8) + (y / 8)) % 2 == 0;
            const size_t idx = (static_cast<size_t>(y) * kFallbackDim + x) * 4;
            outPixels[idx + 0] = check ? 220 : 35;  // R
            outPixels[idx + 1] = check ? 220 : 45;  // G
            outPixels[idx + 2] = check ? 220 : 60;  // B
            outPixels[idx + 3] = 255;               // A
        }
    }

    return true;
}

// -----------------------------------------------------------------------------
// CPU Mesh Loading Helper (Standard Wavefront OBJ Parser with fallback)
// -----------------------------------------------------------------------------
bool LoadMeshFromFile(
    const std::string& fullPath,
    std::vector<client::renderer::Vertex>& outVertices,
    std::vector<uint32_t>& outIndices
) noexcept {
    namespace fs = std::filesystem;
    std::error_code ec;

    if (!fs::exists(fullPath, ec) || fs::is_directory(fullPath, ec)) {
        LOG_ERROR(::core::LogCategory::Resource, "Mesh file not found: {}", fullPath);
        return false;
    }

    std::ifstream file(fullPath);
    if (!file.is_open()) {
        LOG_ERROR(::core::LogCategory::Resource, "Failed to open mesh file: {}", fullPath);
        return false;
    }

    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> normals;
    std::vector<std::array<float, 2>> texcoords;

    std::string line;
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#') continue;

        std::istringstream iss(line);
        std::string prefix;
        iss >> prefix;

        if (prefix == "v") {
            std::array<float, 3> pos{0.0f, 0.0f, 0.0f};
            iss >> pos[0] >> pos[1] >> pos[2];
            positions.push_back(pos);
        } else if (prefix == "vn") {
            std::array<float, 3> norm{0.0f, 1.0f, 0.0f};
            iss >> norm[0] >> norm[1] >> norm[2];
            normals.push_back(norm);
        } else if (prefix == "vt") {
            std::array<float, 2> uv{0.0f, 0.0f};
            iss >> uv[0] >> uv[1];
            texcoords.push_back(uv);
        } else if (prefix == "f") {
            std::vector<std::string> faceTokens;
            std::string token;
            while (iss >> token) {
                faceTokens.push_back(token);
            }

            if (faceTokens.size() < 3) continue;

            // Simple fan triangulation for polygons
            for (size_t i = 1; i + 1 < faceTokens.size(); ++i) {
                const std::string* triTokens[3] = { &faceTokens[0], &faceTokens[i], &faceTokens[i + 1] };

                for (size_t v = 0; v < 3; ++v) {
                    const std::string& tokenStr = *triTokens[v];
                    int pIdx = 0;
                    int uvIdx = 0;
                    int nIdx = 0;

                    const size_t slash1 = tokenStr.find('/');
                    if (slash1 == std::string::npos) {
                        char* end = nullptr;
                        pIdx = static_cast<int>(std::strtol(tokenStr.c_str(), &end, 10));
                    } else {
                        char* end = nullptr;
                        pIdx = static_cast<int>(std::strtol(tokenStr.c_str(), &end, 10));
                        if (slash1 + 1 < tokenStr.size() && tokenStr[slash1 + 1] == '/') {
                            // "v//vn"
                            nIdx = static_cast<int>(std::strtol(tokenStr.c_str() + slash1 + 2, &end, 10));
                        } else {
                            // "v/vt" or "v/vt/vn"
                            uvIdx = static_cast<int>(std::strtol(tokenStr.c_str() + slash1 + 1, &end, 10));
                            const size_t slash2 = tokenStr.find('/', slash1 + 1);
                            if (slash2 != std::string::npos && slash2 + 1 < tokenStr.size()) {
                                nIdx = static_cast<int>(std::strtol(tokenStr.c_str() + slash2 + 1, &end, 10));
                            }
                        }
                    }

                    client::renderer::Vertex vert{};
                    vert.color = client::renderer::PackRGBA(200, 200, 200, 255);

                    if (pIdx > 0 && static_cast<size_t>(pIdx) <= positions.size()) {
                        vert.pos[0] = positions[static_cast<size_t>(pIdx - 1)][0];
                        vert.pos[1] = positions[static_cast<size_t>(pIdx - 1)][1];
                        vert.pos[2] = positions[static_cast<size_t>(pIdx - 1)][2];
                    } else if (pIdx < 0 && static_cast<size_t>(-pIdx) <= positions.size()) {
                        const size_t relIdx = positions.size() - static_cast<size_t>(-pIdx);
                        vert.pos[0] = positions[relIdx][0];
                        vert.pos[1] = positions[relIdx][1];
                        vert.pos[2] = positions[relIdx][2];
                    }

                    if (nIdx > 0 && static_cast<size_t>(nIdx) <= normals.size()) {
                        vert.normal[0] = normals[static_cast<size_t>(nIdx - 1)][0];
                        vert.normal[1] = normals[static_cast<size_t>(nIdx - 1)][1];
                        vert.normal[2] = normals[static_cast<size_t>(nIdx - 1)][2];
                    } else if (nIdx < 0 && static_cast<size_t>(-nIdx) <= normals.size()) {
                        const size_t relIdx = normals.size() - static_cast<size_t>(-nIdx);
                        vert.normal[0] = normals[relIdx][0];
                        vert.normal[1] = normals[relIdx][1];
                        vert.normal[2] = normals[relIdx][2];
                    } else {
                        vert.normal[1] = 1.0f; // Default upward normal
                    }

                    if (uvIdx > 0 && static_cast<size_t>(uvIdx) <= texcoords.size()) {
                        vert.uv[0] = texcoords[static_cast<size_t>(uvIdx - 1)][0];
                        vert.uv[1] = texcoords[static_cast<size_t>(uvIdx - 1)][1];
                    } else if (uvIdx < 0 && static_cast<size_t>(-uvIdx) <= texcoords.size()) {
                        const size_t relIdx = texcoords.size() - static_cast<size_t>(-uvIdx);
                        vert.uv[0] = texcoords[relIdx][0];
                        vert.uv[1] = texcoords[relIdx][1];
                    }

                    outIndices.push_back(static_cast<uint32_t>(outVertices.size()));
                    outVertices.push_back(vert);
                }
            }
        }
    }

    if (!outVertices.empty()) {
        return true;
    }

    // If file exists but had no valid OBJ vertices, create a fallback cube mesh
    const client::renderer::Vertex cubeVerts[8] = {
        { {-1.0f, -1.0f,  1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, client::renderer::PackRGBA(180, 180, 180) },
        { { 1.0f, -1.0f,  1.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, client::renderer::PackRGBA(180, 180, 180) },
        { { 1.0f,  1.0f,  1.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, client::renderer::PackRGBA(180, 180, 180) },
        { {-1.0f,  1.0f,  1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, client::renderer::PackRGBA(180, 180, 180) },
        { {-1.0f, -1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}, client::renderer::PackRGBA(140, 140, 140) },
        { { 1.0f, -1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, client::renderer::PackRGBA(140, 140, 140) },
        { { 1.0f,  1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}, client::renderer::PackRGBA(140, 140, 140) },
        { {-1.0f,  1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}, client::renderer::PackRGBA(140, 140, 140) }
    };

    const uint32_t cubeIndices[36] = {
        0, 1, 2, 2, 3, 0, // front
        1, 5, 6, 6, 2, 1, // right
        5, 4, 7, 7, 6, 5, // back
        4, 0, 3, 3, 7, 4, // left
        3, 2, 6, 6, 7, 3, // top
        4, 5, 1, 1, 0, 4  // bottom
    };

    outVertices.assign(cubeVerts, cubeVerts + 8);
    outIndices.assign(cubeIndices, cubeIndices + 36);
    return true;
}

} // anonymous namespace

// -----------------------------------------------------------------------------
// ResourceManager Implementation
// -----------------------------------------------------------------------------
ResourceManager::~ResourceManager() noexcept {
    Shutdown();
}

void ResourceManager::Init(
    VkDevice device,
    VmaAllocator allocator,
    VkQueue transferQueue,
    VkCommandPool pool,
    const std::string& assetsRootPath
) noexcept {
    Shutdown();

    m_device        = device;
    m_allocator     = allocator;
    m_transferQueue = transferQueue;
    m_commandPool   = pool;

    m_assetsRootPath = assetsRootPath;
    if (!m_assetsRootPath.empty() && m_assetsRootPath.back() != '/' && m_assetsRootPath.back() != '\\') {
        m_assetsRootPath.push_back('/');
    }

    m_isShuttingDown.store(false, std::memory_order_release);
    LOG_INFO(::core::LogCategory::Resource, "Initialized with assets root: {}", m_assetsRootPath);
}

void ResourceManager::Shutdown() noexcept {
    m_isShuttingDown.store(true, std::memory_order_release);

    // 1. Wait for all active background loading workers to terminate
    while (m_activeWorkers.load(std::memory_order_acquire) > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // 2. Wait for device idle before reclaiming Vulkan resources
    if (m_device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_device);

        // 3. Flush and destroy pending destructions
        for (auto& entry : m_pendingDestructions) {
            if (entry.texture) {
                if (entry.texture->imageView != VK_NULL_HANDLE) {
                    vkDestroyImageView(m_device, entry.texture->imageView, nullptr);
                }
                if (entry.texture->image != VK_NULL_HANDLE) {
                    vmaDestroyImage(m_allocator, entry.texture->image, entry.texture->allocation);
                }
            }
            if (entry.mesh) {
                entry.mesh->buffer.Destroy();
            }
        }
        m_pendingDestructions.clear();

        // 4. Destroy remaining resources in the slot table
        for (auto& slot : m_slots) {
            if (slot.textureData) {
                if (slot.textureData->imageView != VK_NULL_HANDLE) {
                    vkDestroyImageView(m_device, slot.textureData->imageView, nullptr);
                }
                if (slot.textureData->image != VK_NULL_HANDLE) {
                    vmaDestroyImage(m_allocator, slot.textureData->image, slot.textureData->allocation);
                }
                slot.textureData.reset();
            }
            if (slot.meshData) {
                slot.meshData->buffer.Destroy();
                slot.meshData.reset();
            }
            slot.state    = ResourceState::Unused;
            slot.refCount = 0;
            slot.generation++;
        }
    }

    // 5. Reset internal state
    {
        std::lock_guard<std::mutex> lock(m_resourceMutex);
        m_slots.clear();
        m_freeSlotIndices.clear();
        m_pathToHandle.clear();
    }

    {
        std::lock_guard<std::mutex> lock(m_completedMutex);
        m_completedLoadsQueue.clear();
    }

    m_device        = VK_NULL_HANDLE;
    m_allocator     = VK_NULL_HANDLE;
    m_transferQueue = VK_NULL_HANDLE;
    m_commandPool   = VK_NULL_HANDLE;
    m_assetsRootPath.clear();
    m_isShuttingDown.store(false, std::memory_order_release);
}

std::string ResourceManager::NormalizePath(std::string_view path) const {
    std::string result;
    result.reserve(path.size());
    for (char c : path) {
        if (c == '\\') {
            result.push_back('/');
        } else {
            result.push_back(c);
        }
    }
    return result;
}

std::string ResourceManager::ResolvePath(std::string_view relativePath) const {
    const std::string norm = NormalizePath(relativePath);
    if (norm.empty()) return m_assetsRootPath;

    if (norm.rfind(m_assetsRootPath, 0) == 0) {
        return norm;
    }
    return m_assetsRootPath + norm;
}

bool ResourceManager::IsHandleValid(ResourceHandle handle) const noexcept {
    if (handle.id == 0 || handle.id > m_slots.size()) {
        return false;
    }
    const auto& slot = m_slots[handle.id - 1];
    return slot.generation == handle.generation && slot.state != ResourceState::Unused;
}

ResourceHandle ResourceManager::AllocateSlot(ResourceType type, const std::string& normalizedPath) {
    uint32_t slotIndex = 0;

    if (!m_freeSlotIndices.empty()) {
        slotIndex = m_freeSlotIndices.back();
        m_freeSlotIndices.pop_back();
    } else {
        slotIndex = static_cast<uint32_t>(m_slots.size());
        m_slots.emplace_back();
    }

    auto& slot = m_slots[slotIndex];
    slot.type           = type;
    slot.state          = ResourceState::Loading;
    slot.refCount       = 1;
    slot.normalizedPath = normalizedPath;

    return ResourceHandle{ slotIndex + 1u, slot.generation };
}

ResourceHandle ResourceManager::LoadTextureLocked(std::string_view path) {
    if (path.empty()) {
        LOG_WARN(::core::LogCategory::Resource, "LoadTexture called with empty path!");
        return ResourceHandle{};
    }

    const std::string normPath = NormalizePath(path);
    const std::string fullPath = ResolvePath(path);

    // 1. Deduplication check: return existing handle and increment refcount
    auto it = m_pathToHandle.find(normPath);
    if (it != m_pathToHandle.end()) {
        const ResourceHandle existingHandle = it->second;
        if (IsHandleValid(existingHandle)) {
            auto& slot = m_slots[existingHandle.id - 1];
            if (slot.type == ResourceType::Texture) {
                ++slot.refCount;
                return existingHandle;
            }
        }
    }

    // 2. Allocate new slot
    const ResourceHandle newHandle = AllocateSlot(ResourceType::Texture, normPath);
    m_pathToHandle[normPath] = newHandle;

    // 3. Dispatch asynchronous CPU decode (off main thread)
    ++m_activeWorkers;
    std::thread([this, newHandle, fullPath]() noexcept {
        if (m_isShuttingDown.load(std::memory_order_acquire)) {
            --m_activeWorkers;
            return;
        }

        auto payload = std::make_unique<CpuTextureData>();
        payload->handle = newHandle;
        payload->path   = fullPath;
        payload->success = LoadImageFromFile(fullPath, payload->width, payload->height, payload->format, payload->pixelData);

        if (!m_isShuttingDown.load(std::memory_order_acquire)) {
            CompletedLoadItem item{};
            item.type           = ResourceType::Texture;
            item.texturePayload = std::move(payload);

            std::lock_guard<std::mutex> qLock(m_completedMutex);
            m_completedLoadsQueue.push_back(std::move(item));
        }

        --m_activeWorkers;
    }).detach();

    return newHandle;
}

ResourceHandle ResourceManager::LoadTexture(std::string_view path) {
    std::lock_guard<std::mutex> lock(m_resourceMutex);
    return LoadTextureLocked(path);
}

ResourceHandle ResourceManager::LoadMesh(std::string_view path) {
    if (path.empty()) {
        LOG_WARN(::core::LogCategory::Resource, "LoadMesh called with empty path!");
        return ResourceHandle{};
    }

    const std::string normPath = NormalizePath(path);
    const std::string fullPath = ResolvePath(path);

    std::lock_guard<std::mutex> lock(m_resourceMutex);

    // 1. Deduplication check: return existing handle and increment refcount
    auto it = m_pathToHandle.find(normPath);
    if (it != m_pathToHandle.end()) {
        const ResourceHandle existingHandle = it->second;
        if (IsHandleValid(existingHandle)) {
            auto& slot = m_slots[existingHandle.id - 1];
            if (slot.type == ResourceType::Mesh) {
                ++slot.refCount;
                return existingHandle;
            }
        }
    }

    // 2. Allocate new slot
    const ResourceHandle newHandle = AllocateSlot(ResourceType::Mesh, normPath);
    m_pathToHandle[normPath] = newHandle;

    // 3. Dispatch asynchronous CPU decode (off main thread)
    ++m_activeWorkers;
    std::thread([this, newHandle, fullPath]() noexcept {
        if (m_isShuttingDown.load(std::memory_order_acquire)) {
            --m_activeWorkers;
            return;
        }

        auto payload = std::make_unique<CpuMeshData>();
        payload->handle = newHandle;
        payload->path   = fullPath;

        const bool isGlb = (fullPath.size() >= 4 &&
            (fullPath.compare(fullPath.size() - 4, 4, ".glb") == 0 ||
             fullPath.compare(fullPath.size() - 4, 4, ".GLB") == 0));

        if (isGlb) {
            ImportedMesh imported = ImportGltfMeshAll(fullPath);
            if (!imported.success) {
                LOG_ERROR(::core::LogCategory::Resource, "GltfImporter failed for '{}': {}", fullPath, imported.errorMessage);
                payload->success      = false;
                payload->errorMessage = std::move(imported.errorMessage);
            } else {
                payload->success            = true;
                payload->diffuseTexturePath = std::move(imported.diffuseTexturePath);
                payload->indices            = std::move(imported.indices);
                payload->vertices.resize(imported.vertices.size());
                std::memcpy(
                    payload->vertices.data(),
                    imported.vertices.data(),
                    imported.vertices.size() * sizeof(client::renderer::Vertex)
                );
            }
        } else {
            payload->success = LoadMeshFromFile(fullPath, payload->vertices, payload->indices);
        }

        if (!m_isShuttingDown.load(std::memory_order_acquire)) {
            CompletedLoadItem item{};
            item.type        = ResourceType::Mesh;
            item.meshPayload = std::move(payload);

            std::lock_guard<std::mutex> qLock(m_completedMutex);
            m_completedLoadsQueue.push_back(std::move(item));
        }

        --m_activeWorkers;
    }).detach();

    return newHandle;
}

bool ResourceManager::IsLoaded(ResourceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(m_resourceMutex);
    if (!IsHandleValid(handle)) return false;
    return m_slots[handle.id - 1].state == ResourceState::Loaded;
}

const Texture* ResourceManager::GetTexture(ResourceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(m_resourceMutex);
    if (!IsHandleValid(handle)) return nullptr;

    const auto& slot = m_slots[handle.id - 1];
    if (slot.type != ResourceType::Texture || slot.state != ResourceState::Loaded) {
        return nullptr;
    }
    return slot.textureData.get();
}

const Mesh* ResourceManager::GetMesh(ResourceHandle handle) const noexcept {
    std::lock_guard<std::mutex> lock(m_resourceMutex);
    if (!IsHandleValid(handle)) return nullptr;

    const auto& slot = m_slots[handle.id - 1];
    if (slot.type != ResourceType::Mesh || slot.state != ResourceState::Loaded) {
        return nullptr;
    }
    return slot.meshData.get();
}

ResourceHandle ResourceManager::GetMeshDiffuseTexture(ResourceHandle meshHandle) const noexcept {
    std::lock_guard<std::mutex> lock(m_resourceMutex);
    if (!IsHandleValid(meshHandle)) return ResourceHandle{};

    const auto& slot = m_slots[meshHandle.id - 1];
    if (slot.type != ResourceType::Mesh || !slot.meshData) {
        return ResourceHandle{};
    }
    return slot.meshData->diffuseTexture;
}

void ResourceManager::ReleaseLocked(ResourceHandle handle) noexcept {
    if (!IsHandleValid(handle)) return;

    auto& slot = m_slots[handle.id - 1];
    if (slot.refCount > 0) {
        --slot.refCount;
    }

    if (slot.refCount == 0) {
        // Remove from deduplication cache so future loads recreate the resource
        m_pathToHandle.erase(slot.normalizedPath);

        // If this mesh owns an associated diffuse texture, release it too
        if (slot.meshData && slot.meshData->diffuseTexture.IsValid()) {
            ReleaseLocked(slot.meshData->diffuseTexture);
        }

        // Move to deferred destruction list to ensure safety against in-flight GPU frames
        DeferredDestructionEntry entry{};
        entry.texture = std::move(slot.textureData);
        entry.mesh    = std::move(slot.meshData);
        entry.remainingFrames = 3; // Safe against MAX_FRAMES_IN_FLIGHT (2)
        m_pendingDestructions.push_back(std::move(entry));

        // Invalidate current handle by bumping generation
        slot.generation++;
        slot.state          = ResourceState::Unused;
        slot.type           = ResourceType::None;
        slot.normalizedPath.clear();

        m_freeSlotIndices.push_back(handle.id - 1);
    }
}

void ResourceManager::Release(ResourceHandle handle) noexcept {
    std::lock_guard<std::mutex> lock(m_resourceMutex);
    ReleaseLocked(handle);
}

bool ResourceManager::UploadTextureToGpu(const CpuTextureData& cpuData, Texture& outTexture) noexcept {
    if (m_device == VK_NULL_HANDLE || m_allocator == VK_NULL_HANDLE || cpuData.pixelData.empty()) {
        return false;
    }

    const VkDeviceSize imageSize = static_cast<VkDeviceSize>(cpuData.pixelData.size());

    // 1. Host-visible Staging Buffer
    VkBufferCreateInfo stagingBufInfo{};
    stagingBufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingBufInfo.size  = imageSize;
    stagingBufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
    stagingAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo stagingResult{};

    if (vmaCreateBuffer(m_allocator, &stagingBufInfo, &stagingAllocInfo, &stagingBuffer, &stagingAlloc, &stagingResult) != VK_SUCCESS || !stagingResult.pMappedData) {
        LOG_ERROR(::core::LogCategory::Resource, "Failed to allocate/map staging buffer for texture: {}", cpuData.path);
        return false;
    }

    std::memcpy(stagingResult.pMappedData, cpuData.pixelData.data(), static_cast<size_t>(imageSize));
    vmaFlushAllocation(m_allocator, stagingAlloc, 0, imageSize);

    // 2. Allocate Device-Local Texture Image
    VkImageCreateInfo imgInfo{};
    imgInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType     = VK_IMAGE_TYPE_2D;
    imgInfo.format        = cpuData.format;
    imgInfo.extent.width  = cpuData.width;
    imgInfo.extent.height = cpuData.height;
    imgInfo.extent.depth  = 1;
    imgInfo.mipLevels     = 1;
    imgInfo.arrayLayers   = 1;
    imgInfo.samples       = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo devAllocInfo{};
    devAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    if (vmaCreateImage(m_allocator, &imgInfo, &devAllocInfo, &outTexture.image, &outTexture.allocation, nullptr) != VK_SUCCESS) {
        LOG_ERROR(::core::LogCategory::Resource, "Failed to allocate device-local image: {}", cpuData.path);
        vmaDestroyBuffer(m_allocator, stagingBuffer, stagingAlloc);
        return false;
    }

    // 3. One-Time Transfer Command Execution
    VkCommandBufferAllocateInfo cmdAlloc{};
    cmdAlloc.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdAlloc.commandPool        = m_commandPool;
    cmdAlloc.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdAlloc.commandBufferCount = 1;

    VkCommandBuffer xferCmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(m_device, &cmdAlloc, &xferCmd) != VK_SUCCESS) {
        vmaDestroyImage(m_allocator, outTexture.image, outTexture.allocation);
        vmaDestroyBuffer(m_allocator, stagingBuffer, stagingAlloc);
        return false;
    }

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(xferCmd, &beginInfo);

    // Undefined -> Transfer Dst
    VkImageMemoryBarrier barrier{};
    barrier.sType                           = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout                       = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout                       = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcAccessMask                   = 0;
    barrier.dstAccessMask                   = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.image                           = outTexture.image;
    barrier.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel   = 0;
    barrier.subresourceRange.levelCount     = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount     = 1;

    vkCmdPipelineBarrier(xferCmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &barrier);

    VkBufferImageCopy copyRegion{};
    copyRegion.bufferOffset                    = 0;
    copyRegion.imageSubresource.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    copyRegion.imageSubresource.layerCount     = 1;
    copyRegion.imageExtent                     = { cpuData.width, cpuData.height, 1 };

    vkCmdCopyBufferToImage(xferCmd, stagingBuffer, outTexture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

    // Transfer Dst -> Shader Read Optimal
    barrier.oldLayout     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout     = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(xferCmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &barrier);

    vkEndCommandBuffer(xferCmd);

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;

    VkFence fence = VK_NULL_HANDLE;
    if (vkCreateFence(m_device, &fenceInfo, nullptr, &fence) != VK_SUCCESS) {
        vkFreeCommandBuffers(m_device, m_commandPool, 1, &xferCmd);
        vmaDestroyImage(m_allocator, outTexture.image, outTexture.allocation);
        vmaDestroyBuffer(m_allocator, stagingBuffer, stagingAlloc);
        return false;
    }

    VkSubmitInfo submitInfo{};
    submitInfo.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers    = &xferCmd;

    vkQueueSubmit(m_transferQueue, 1, &submitInfo, fence);
    vkWaitForFences(m_device, 1, &fence, VK_TRUE, UINT64_MAX);

    vkDestroyFence(m_device, fence, nullptr);
    vkFreeCommandBuffers(m_device, m_commandPool, 1, &xferCmd);
    vmaDestroyBuffer(m_allocator, stagingBuffer, stagingAlloc);

    // 4. Create Image View
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image                           = outTexture.image;
    viewInfo.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format                          = cpuData.format;
    viewInfo.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel   = 0;
    viewInfo.subresourceRange.levelCount     = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount     = 1;

    if (vkCreateImageView(m_device, &viewInfo, nullptr, &outTexture.imageView) != VK_SUCCESS) {
        LOG_ERROR(::core::LogCategory::Resource, "Failed to create ImageView: {}", cpuData.path);
        vmaDestroyImage(m_allocator, outTexture.image, outTexture.allocation);
        outTexture.image = VK_NULL_HANDLE;
        outTexture.allocation = VK_NULL_HANDLE;
        return false;
    }

    outTexture.width  = cpuData.width;
    outTexture.height = cpuData.height;
    outTexture.format = cpuData.format;

    return true;
}

bool ResourceManager::UploadMeshToGpu(const CpuMeshData& cpuData, Mesh& outMesh) noexcept {
    if (m_device == VK_NULL_HANDLE || m_allocator == VK_NULL_HANDLE || cpuData.vertices.empty()) {
        return false;
    }

    return outMesh.buffer.Upload(
        m_allocator,
        m_device,
        m_transferQueue,
        m_commandPool,
        cpuData.vertices.data(),
        cpuData.vertices.size(),
        cpuData.indices.data(),
        cpuData.indices.size()
    );
}

void ResourceManager::ProcessCompletedLoads() noexcept {
    std::vector<CompletedLoadItem> toProcess;
    {
        std::lock_guard<std::mutex> lock(m_completedMutex);
        if (m_completedLoadsQueue.empty()) {
            return;
        }
        toProcess.swap(m_completedLoadsQueue);
    }

    std::lock_guard<std::mutex> lock(m_resourceMutex);

    for (auto& item : toProcess) {
        if (item.type == ResourceType::Texture && item.texturePayload) {
            const ResourceHandle handle = item.texturePayload->handle;
            if (!IsHandleValid(handle)) continue;

            auto& slot = m_slots[handle.id - 1];
            if (slot.state != ResourceState::Loading) continue;

            if (item.texturePayload->success) {
                auto tex = std::make_unique<Texture>();
                if (UploadTextureToGpu(*item.texturePayload, *tex)) {
                    slot.textureData = std::move(tex);
                    slot.state       = ResourceState::Loaded;
                } else {
                    slot.state = ResourceState::Failed;
                }
            } else {
                slot.state = ResourceState::Failed;
            }
        } else if (item.type == ResourceType::Mesh && item.meshPayload) {
            const ResourceHandle handle = item.meshPayload->handle;
            if (!IsHandleValid(handle)) continue;

            auto& slot = m_slots[handle.id - 1];
            if (slot.state != ResourceState::Loading) continue;

            if (item.meshPayload->success) {
                auto mesh = std::make_unique<Mesh>();
                if (UploadMeshToGpu(*item.meshPayload, *mesh)) {
                    if (!item.meshPayload->diffuseTexturePath.empty()) {
                        mesh->diffuseTexture = LoadTextureLocked(item.meshPayload->diffuseTexturePath);
                    }

                    LOG_INFO(
                        ::core::LogCategory::Resource,
                        "Loaded mesh '{}' ({} vertices, {} indices, diffuse: '{}' [handle {}:{}])",
                        item.meshPayload->path,
                        item.meshPayload->vertices.size(),
                        item.meshPayload->indices.size(),
                        item.meshPayload->diffuseTexturePath.empty() ? "<none>" : item.meshPayload->diffuseTexturePath,
                        mesh->diffuseTexture.id,
                        mesh->diffuseTexture.generation
                    );

                    slot.meshData = std::move(mesh);
                    slot.state    = ResourceState::Loaded;
                } else {
                    LOG_ERROR(::core::LogCategory::Resource, "Failed GPU upload for mesh: {}", item.meshPayload->path);
                    slot.state = ResourceState::Failed;
                }
            } else {
                LOG_ERROR(
                    ::core::LogCategory::Resource,
                    "Failed loading mesh '{}': {}",
                    item.meshPayload->path,
                    item.meshPayload->errorMessage.empty() ? "decode failed" : item.meshPayload->errorMessage
                );
                slot.state = ResourceState::Failed;
            }
        }
    }
}

void ResourceManager::ProcessPendingDestructions(uint32_t currentFrameIndex) noexcept {
    (void)currentFrameIndex;
    if (m_device == VK_NULL_HANDLE) return;

    for (auto it = m_pendingDestructions.begin(); it != m_pendingDestructions.end(); ) {
        if (it->remainingFrames > 0) {
            --it->remainingFrames;
            ++it;
        } else {
            if (it->texture) {
                if (it->texture->imageView != VK_NULL_HANDLE) {
                    vkDestroyImageView(m_device, it->texture->imageView, nullptr);
                    it->texture->imageView = VK_NULL_HANDLE;
                }
                if (it->texture->image != VK_NULL_HANDLE) {
                    vmaDestroyImage(m_allocator, it->texture->image, it->texture->allocation);
                    it->texture->image = VK_NULL_HANDLE;
                    it->texture->allocation = VK_NULL_HANDLE;
                }
            }
            if (it->mesh) {
                it->mesh->buffer.Destroy();
            }
            it = m_pendingDestructions.erase(it);
        }
    }
}

} // namespace core
