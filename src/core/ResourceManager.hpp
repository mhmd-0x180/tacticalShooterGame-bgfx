#pragma once

#include <volk.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include <vk_mem_alloc.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include "core/ResourceHandle.hpp"
#include "client/renderer/MeshBuffer.hpp"

#include <cstdint>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <memory>
#include <functional>

namespace core {

// -----------------------------------------------------------------------------
// 2. Resource Wrappers
// -----------------------------------------------------------------------------
struct Texture {
    VkImage         image{VK_NULL_HANDLE};
    VkImageView     imageView{VK_NULL_HANDLE};
    VmaAllocation   allocation{VK_NULL_HANDLE};
    VkDescriptorSet descriptorSet{VK_NULL_HANDLE};
    uint32_t        width{0};
    uint32_t        height{0};
    VkFormat        format{VK_FORMAT_R8G8B8A8_UNORM};
};

struct Mesh {
    client::renderer::MeshBuffer buffer{};
    ResourceHandle               diffuseTexture{}; // Associated diffuse texture (if any)
    VkDescriptorSet              descriptorSet{VK_NULL_HANDLE}; // Set 2 Material Descriptor Set
};

enum class ResourceType : uint8_t {
    None,
    Texture,
    Mesh
};

enum class ResourceState : uint8_t {
    Unused,
    Loading,
    Loaded,
    Failed
};

// -----------------------------------------------------------------------------
// 3. Shared Resource Manager
// -----------------------------------------------------------------------------
class ResourceManager {
public:
    ResourceManager() noexcept = default;
    ~ResourceManager() noexcept;

    // Non-copyable, non-movable
    ResourceManager(const ResourceManager&) = delete;
    ResourceManager& operator=(const ResourceManager&) = delete;
    ResourceManager(ResourceManager&&) = delete;
    ResourceManager& operator=(ResourceManager&&) = delete;

    /// Initializes Vulkan device context, VMA allocator, command pool, and assets root directory.
    void Init(
        VkDevice device,
        VmaAllocator allocator,
        VkQueue transferQueue,
        VkCommandPool pool,
        const std::string& assetsRootPath,
        VkDescriptorPool descriptorPool = VK_NULL_HANDLE,
        VkDescriptorSetLayout materialSetLayout = VK_NULL_HANDLE,
        VkSampler materialSampler = VK_NULL_HANDLE,
        VkDescriptorSet defaultWhiteSet = VK_NULL_HANDLE
    ) noexcept;

    /// Waits for active async loading threads to finish and releases all resources.
    void Shutdown() noexcept;

    /// Requests async loading of a 2D texture. Returns immediate handle.
    [[nodiscard]] ResourceHandle LoadTexture(std::string_view path);

    /// Requests async loading of a 3D mesh. Returns immediate handle.
    [[nodiscard]] ResourceHandle LoadMesh(std::string_view path);

    /// Checks if a resource has finished CPU decode and GPU upload.
    [[nodiscard]] bool IsLoaded(ResourceHandle handle) const noexcept;

    /// Retrieves loaded texture. Returns nullptr if not yet ready or handle is invalid.
    [[nodiscard]] const Texture* GetTexture(ResourceHandle handle) const noexcept;

    /// Retrieves loaded mesh. Returns nullptr if not yet ready or handle is invalid.
    [[nodiscard]] const Mesh* GetMesh(ResourceHandle handle) const noexcept;

    /// Retrieves the diffuse texture handle associated with a loaded mesh (if any).
    [[nodiscard]] ResourceHandle GetMeshDiffuseTexture(ResourceHandle meshHandle) const noexcept;

    /// Retrieves the Set 2 material descriptor set associated with a loaded mesh.
    [[nodiscard]] VkDescriptorSet GetMeshMaterialDescriptorSet(ResourceHandle meshHandle) const noexcept;

    /// Decrements reference count and defers destruction when count hits zero.
    void Release(ResourceHandle handle) noexcept;

    /// Main-thread per-frame tick: drains CPU load completion queue and uploads to GPU.
    void ProcessCompletedLoads() noexcept;

    /// Main-thread per-frame tick: safely cleans up GPU resources once frames in flight clear.
    void ProcessPendingDestructions(uint32_t currentFrameIndex) noexcept;

    /// Resolves an asset path relative to the assets root directory.
    [[nodiscard]] std::string ResolvePath(std::string_view relativePath) const;

private:
    struct ResourceSlot {
        uint32_t                 generation{1};
        ResourceType             type{ResourceType::None};
        ResourceState            state{ResourceState::Unused};
        uint32_t                 refCount{0};
        std::string              normalizedPath{};

        std::unique_ptr<Texture> textureData{nullptr};
        std::unique_ptr<Mesh>    meshData{nullptr};
    };

    struct CpuTextureData {
        ResourceHandle       handle{};
        std::string          path{};
        uint32_t             width{0};
        uint32_t             height{0};
        VkFormat             format{VK_FORMAT_R8G8B8A8_UNORM};
        std::vector<uint8_t> pixelData{};
        bool                 success{false};
    };

    struct CpuMeshData {
        ResourceHandle                        handle{};
        std::string                           path{};
        std::string                           diffuseTexturePath{};
        uint32_t                              textureWidth{0};
        uint32_t                              textureHeight{0};
        std::vector<uint8_t>                  texturePixels{};
        std::vector<client::renderer::Vertex> vertices{};
        std::vector<uint32_t>                 indices{};
        bool                                  success{false};
        std::string                           errorMessage{};
    };

    struct CompletedLoadItem {
        ResourceType                    type{ResourceType::None};
        std::unique_ptr<CpuTextureData> texturePayload{nullptr};
        std::unique_ptr<CpuMeshData>    meshPayload{nullptr};
    };

    struct DeferredDestructionEntry {
        std::unique_ptr<Texture> texture{nullptr};
        std::unique_ptr<Mesh>    mesh{nullptr};
        uint32_t                 remainingFrames{3};
    };

    // Internal helpers
    [[nodiscard]] bool IsHandleValid(ResourceHandle handle) const noexcept;
    [[nodiscard]] ResourceHandle AllocateSlot(ResourceType type, const std::string& normalizedPath);
    [[nodiscard]] std::string NormalizePath(std::string_view path) const;

    ResourceHandle LoadTextureLocked(std::string_view path);
    void ReleaseLocked(ResourceHandle handle) noexcept;

    bool UploadTextureToGpu(const CpuTextureData& cpuData, Texture& outTexture) noexcept;
    bool UploadMeshToGpu(const CpuMeshData& cpuData, Mesh& outMesh) noexcept;

    // Vulkan & Context references
    VkDevice                              m_device{VK_NULL_HANDLE};
    VmaAllocator                          m_allocator{VK_NULL_HANDLE};
    VkQueue                               m_transferQueue{VK_NULL_HANDLE};
    VkCommandPool                         m_commandPool{VK_NULL_HANDLE};
    std::string                           m_assetsRootPath{};
    VkDescriptorPool                      m_descriptorPool{VK_NULL_HANDLE};
    VkDescriptorSetLayout                 m_materialSetLayout{VK_NULL_HANDLE};
    VkSampler                             m_materialSampler{VK_NULL_HANDLE};
    VkDescriptorSet                       m_defaultWhiteSet{VK_NULL_HANDLE};

    // Slot table & Path deduplication (Main Thread)
    mutable std::mutex                    m_resourceMutex{};
    std::vector<ResourceSlot>             m_slots{};
    std::vector<uint32_t>                 m_freeSlotIndices{};
    std::unordered_map<std::string, ResourceHandle> m_pathToHandle{};

    // Async worker coordination
    std::atomic<uint32_t>                 m_activeWorkers{0};
    std::atomic<bool>                     m_isShuttingDown{false};
    std::mutex                            m_completedMutex{};
    std::vector<CompletedLoadItem>        m_completedLoadsQueue{};

    // Deferred GPU destruction queue
    std::vector<DeferredDestructionEntry> m_pendingDestructions{};
};

} // namespace core

// -----------------------------------------------------------------------------
// std::hash Specialization for core::ResourceHandle
// -----------------------------------------------------------------------------
template <>
struct std::hash<core::ResourceHandle> {
    size_t operator()(const core::ResourceHandle& handle) const noexcept {
        return (static_cast<size_t>(handle.id) << 32) ^ static_cast<size_t>(handle.generation);
    }
};
