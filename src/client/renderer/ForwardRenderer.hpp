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
#include <cstdint>
#include <vector>
#include <array>
#include <functional>

#include "VulkanContext.hpp"
#include "RenderPassForward.hpp"
#include "ClusteredLighting.hpp"
#include "MeshBuffer.hpp"
#include "simulation/SimulationTypes.hpp"

namespace client::renderer {

// -----------------------------------------------------------------------------
// Tactical Camera Definition & Matrix Utilities
// -----------------------------------------------------------------------------
struct Camera {
    simulation::Vec3 position{0.0f, 0.0f, 36.0f}; // Camera eye position (units)
    simulation::Vec2 viewAngles{0.0f, 0.0f};      // Pitch, Yaw in degrees
    float            fovDegrees{90.0f};           // Horizontal FOV
    float            zNear{0.1f};                 // Near clipping distance
    float            zFar{100.0f};                // Far clipping distance
    float            aspect{16.0f / 9.0f};        // Width / Height

    void ComputeMatrices(
        float outView[16],
        float outProj[16],
        float outViewProj[16]
    ) const noexcept;
};

// -----------------------------------------------------------------------------
// Directional Sun Light Definition
// -----------------------------------------------------------------------------
struct DirectionalLight {
    simulation::Vec3 direction{0.45f, -0.65f, 0.75f}; // Vector pointing TOWARDS sun (Z-Up world space)
    float            intensity{1.5f};                 // Sunlight radiance multiplier
    simulation::Vec3 color{1.0f, 0.97f, 0.90f};       // Warm natural sunlight RGB
    float            specularFactor{0.25f};           // Specular highlight strength
};

// -----------------------------------------------------------------------------
// Push Constant Layouts Matching GLSL Shaders (256 bytes)
// -----------------------------------------------------------------------------
struct alignas(16) ScenePushConstants {
    float    viewProjMatrix[16];  // 64 bytes (0 .. 63)
    float    modelMatrix[16];     // 64 bytes (64 .. 127)
    float    viewMatrix[16];      // 64 bytes (128 .. 191)
    float    ambientColor[4];     // 16 bytes (192 .. 207) - rgb: ambient, a: intensity
    float    sunDirection[4];     // 16 bytes (208 .. 223) - xyz: view-space dir to sun, w: intensity
    float    sunColor[4];         // 16 bytes (224 .. 239) - rgb: color, a: specularFactor
    float    zNear;               // 4 bytes  (240 .. 243)
    float    zFar;                // 4 bytes  (244 .. 247)
    uint32_t gridDimPackedX;      // 4 bytes  (248 .. 251) - dimX | (dimY << 16)
    uint32_t gridDimPackedZ;      // 4 bytes  (252 .. 255) - dimZ
}; // Total: Exactly 256 bytes

struct alignas(16) CullPushConstants {
    float    viewMatrix[16];    // 64 bytes
    uint32_t gridDimensions[3]; // 12 bytes
    uint32_t lightCount;        // 4 bytes
}; // Total: 80 bytes

// -----------------------------------------------------------------------------
// Forward+ Renderer with Clustered Culling and 4x MSAA
// -----------------------------------------------------------------------------
class ForwardRenderer {
public:
    static constexpr size_t MAX_FRAMES_IN_FLIGHT = 2; // Double-buffering

    ForwardRenderer() noexcept = default;
    ~ForwardRenderer() noexcept;

    // Non-copyable
    ForwardRenderer(const ForwardRenderer&) = delete;
    ForwardRenderer& operator=(const ForwardRenderer&) = delete;

    /// Initializes pipelines, descriptors, renderpass, clustered lighting, and sync primitives.
    bool Initialize(
        VulkanContext& context,
        uint32_t width,
        uint32_t height
    ) noexcept;

    /// Cleans up GPU pipeline and sync resources.
    void Shutdown() noexcept;

    /// Handles swapchain re-creation on window resize.
    bool OnResize(uint32_t newWidth, uint32_t newHeight) noexcept;

    /// Primary per-frame render execution:
    /// 1. Pipeline barrier on host light uploads.
    /// 2. Dispatches cluster_cull.comp to cull active lights into the 3D cluster grid.
    /// 3. Memory barrier: COMPUTE -> FRAGMENT light buffer visibility.
    /// 4. Begins 4x MSAA Forward RenderPass.
    /// 5. Binds graphics pipeline and light SSBO descriptor sets.
    /// 6. Draws the test arena geometry.
    /// 7. Ends RenderPass (executes automatic hardware resolve to swapchain image).
    void RenderFrame(
        VkCommandBuffer cmd,
        uint32_t imageIndex,
        const Camera& cam,
        const MeshBuffer& testArena,
        const PointLight* lights,
        uint32_t lightCount,
        const DirectionalLight* dirLight = nullptr,
        std::function<void(VkCommandBuffer, const float[16])> onRenderDebug = nullptr,
        std::function<void(VkCommandBuffer, VkPipelineLayout)> onRenderViewModel = nullptr,
        std::function<void()> onRenderUI = nullptr
    ) noexcept;

    [[nodiscard]] VkPipelineLayout GetGraphicsPipelineLayout() const noexcept { return m_graphicsPipelineLayout; }
    [[nodiscard]] VkDescriptorSetLayout GetMaterialDescriptorSetLayout() const noexcept { return m_materialSetLayout; }
    [[nodiscard]] VkDescriptorSet GetDefaultWhiteDescriptorSet() const noexcept { return m_whiteDescriptorSet; }
    [[nodiscard]] VkImageView GetDefaultWhiteImageView() const noexcept { return m_whiteImageView; }
    [[nodiscard]] VkImageView GetDefaultFlatNormalImageView() const noexcept { return m_flatNormalImageView; }
    [[nodiscard]] VkDescriptorSet GetArenaMaterialDescriptorSet() const noexcept { return m_arenaMaterialDescriptorSet; }
    void SetArenaMaterialDescriptorSet(VkDescriptorSet descriptorSet) noexcept { m_arenaMaterialDescriptorSet = descriptorSet; }
    [[nodiscard]] VkSampler GetMaterialSampler() const noexcept { return m_materialSampler; }
    [[nodiscard]] VkDescriptorPool GetDescriptorPool() const noexcept { return m_descriptorPool; }
    [[nodiscard]] RenderPassForward& GetRenderPass() noexcept { return m_renderPass; }
    [[nodiscard]] ClusteredLighting& GetClusteredLighting() noexcept { return m_clusteredLighting; }
    [[nodiscard]] uint32_t GetCurrentFrame() const noexcept { return m_currentFrame; }

    /// Advances frame-in-flight counter (0 or 1).
    void AdvanceFrame() noexcept {
        m_currentFrame = (m_currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
    }

private:
    bool CreateDescriptorSetLayout() noexcept;
    bool CreateDescriptorPoolAndSets() noexcept;
    void UpdateDescriptorSets() noexcept;

    bool CreatePipelines() noexcept;
    bool CreateFramebuffers() noexcept;
    void DestroyFramebuffers() noexcept;

    VkShaderModule CreateShaderModule(const uint32_t* code, size_t sizeBytes) noexcept;

    VulkanContext*       m_context{nullptr};
    VkDevice             m_device{VK_NULL_HANDLE};
    VmaAllocator         m_allocator{VK_NULL_HANDLE};

    VkExtent2D           m_extent{0, 0};
    uint32_t             m_currentFrame{0};

    RenderPassForward    m_renderPass{};
    ClusteredLighting    m_clusteredLighting{};

    // Pipelines & Layouts
    VkDescriptorSetLayout m_cameraSetLayout{VK_NULL_HANDLE};    // Set 0: Camera UBO
    VkDescriptorSetLayout m_lightingSetLayout{VK_NULL_HANDLE};  // Set 1: Clustered Lighting SSBOs
    VkDescriptorSetLayout m_materialSetLayout{VK_NULL_HANDLE};  // Set 2: Material Albedo & Normal Maps

    VkDescriptorPool      m_descriptorPool{VK_NULL_HANDLE};
    std::array<VkDescriptorSet, MAX_FRAMES_IN_FLIGHT> m_cameraDescriptorSets{};
    std::array<VkDescriptorSet, MAX_FRAMES_IN_FLIGHT> m_lightingDescriptorSets{};

    // Camera UBO (Double-buffered)
    struct CameraUBO {
        float viewProj[16];
        float view[16];
        float cameraPos[4];
    };
    std::array<VkBuffer, MAX_FRAMES_IN_FLIGHT>      m_cameraBuffers{};
    std::array<VmaAllocation, MAX_FRAMES_IN_FLIGHT> m_cameraAllocations{};
    std::array<void*, MAX_FRAMES_IN_FLIGHT>         m_cameraMapped{};

    // Persistent 1x1 Fallback Textures (Set 2)
    VkImage               m_whiteImage{VK_NULL_HANDLE};
    VmaAllocation         m_whiteAllocation{VK_NULL_HANDLE};
    VkImageView           m_whiteImageView{VK_NULL_HANDLE};

    VkImage               m_flatNormalImage{VK_NULL_HANDLE};
    VmaAllocation         m_flatNormalAllocation{VK_NULL_HANDLE};
    VkImageView           m_flatNormalImageView{VK_NULL_HANDLE};

    VkSampler             m_materialSampler{VK_NULL_HANDLE};
    VkDescriptorSet       m_whiteDescriptorSet{VK_NULL_HANDLE};
    VkDescriptorSet       m_arenaMaterialDescriptorSet{VK_NULL_HANDLE};

    VkPipelineLayout      m_graphicsPipelineLayout{VK_NULL_HANDLE};
    VkPipeline            m_graphicsPipeline{VK_NULL_HANDLE};

    VkPipelineLayout      m_cullPipelineLayout{VK_NULL_HANDLE};
    VkPipeline            m_cullPipeline{VK_NULL_HANDLE};

    std::vector<VkFramebuffer> m_framebuffers{};
};

} // namespace client::renderer
