#pragma once

#include <volk.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#include <vk_mem_alloc.h>
#include <RmlUi/Core.h>
#include <RmlUi/Core/RenderInterface.h>
#include <RmlUi/Core/SystemInterface.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <cstdint>
#include <vector>
#include <unordered_map>
#include <array>

namespace client::renderer {

// -----------------------------------------------------------------------------
// RmlUi System Interface (SDL3 Timer, Clipboard, and Logging Bridge)
// -----------------------------------------------------------------------------
class RmlUiSystemInterface final : public Rml::SystemInterface {
public:
    double GetElapsedTime() override;
    void SetClipboardText(const Rml::String& text) override;
    void GetClipboardText(Rml::String& text) override;
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override;
};

// -----------------------------------------------------------------------------
// RmlUi Vulkan 1.3 Forward+ Render Interface
// -----------------------------------------------------------------------------
class RmlUiRenderInterface final : public Rml::RenderInterface {
public:
    struct PushConstants {
        std::array<float, 16> orthoProj;   // 4x4 Orthographic Projection Matrix
        std::array<float, 2>  translation; // 2D element offset in pixels
        std::array<float, 2>  _padding;
    };

    RmlUiRenderInterface() noexcept = default;
    ~RmlUiRenderInterface() noexcept override;

    // Non-copyable
    RmlUiRenderInterface(const RmlUiRenderInterface&) = delete;
    RmlUiRenderInterface& operator=(const RmlUiRenderInterface&) = delete;

    /// Initializes Vulkan pipeline, descriptor pools, default white texture, and linear sampler.
    bool Initialize(
        VkDevice device,
        VkPhysicalDevice physicalDevice,
        VmaAllocator allocator,
        VkRenderPass renderPass,
        VkCommandPool commandPool,
        VkQueue graphicsQueue,
        VkSampleCountFlagBits sampleCount = VK_SAMPLE_COUNT_4_BIT
    ) noexcept;

    /// Cleans up pipeline, shaders, descriptors, and GPU allocations.
    void Shutdown() noexcept;

    /// Updates active viewport resolution and recomputes orthographic projection.
    void SetViewport(uint32_t width, uint32_t height) noexcept;

    /// Prepares renderer state for the current frame's UI drawing commands.
    void BeginFrame(VkCommandBuffer cmd) noexcept;

    /// Finalizes frame rendering.
    void EndFrame() noexcept;

    // -------------------------------------------------------------------------
    // Rml::RenderInterface Required Virtual Overrides
    // -------------------------------------------------------------------------
    Rml::CompiledGeometryHandle CompileGeometry(
        Rml::Span<const Rml::Vertex> vertices,
        Rml::Span<const int> indices
    ) override;

    void RenderGeometry(
        Rml::CompiledGeometryHandle geometry,
        Rml::Vector2f translation,
        Rml::TextureHandle texture
    ) override;

    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;

    Rml::TextureHandle LoadTexture(
        Rml::Vector2i& texture_dimensions,
        const Rml::String& source
    ) override;

    Rml::TextureHandle GenerateTexture(
        Rml::Span<const Rml::byte> source,
        Rml::Vector2i source_dimensions
    ) override;

    void ReleaseTexture(Rml::TextureHandle texture) override;

    void EnableScissorRegion(bool enable) override;
    void SetScissorRegion(Rml::Rectanglei region) override;

private:
    struct GeometryBuffer {
        VkBuffer      vertexBuffer{VK_NULL_HANDLE};
        VmaAllocation vertexAlloc{VK_NULL_HANDLE};
        VkBuffer      indexBuffer{VK_NULL_HANDLE};
        VmaAllocation indexAlloc{VK_NULL_HANDLE};
        uint32_t      indexCount{0};
    };

    struct TextureResource {
        VkImage         image{VK_NULL_HANDLE};
        VmaAllocation   allocation{VK_NULL_HANDLE};
        VkImageView     imageView{VK_NULL_HANDLE};
        VkDescriptorSet descriptorSet{VK_NULL_HANDLE};
        uint32_t        width{0};
        uint32_t        height{0};
    };

    bool CreatePipeline(VkRenderPass renderPass, VkSampleCountFlagBits sampleCount) noexcept;
    bool CreateDefaultWhiteTexture() noexcept;

    VkDevice                m_device{VK_NULL_HANDLE};
    VkPhysicalDevice        m_physicalDevice{VK_NULL_HANDLE};
    VmaAllocator            m_allocator{VK_NULL_HANDLE};
    VkCommandPool           m_commandPool{VK_NULL_HANDLE};
    VkQueue                 m_graphicsQueue{VK_NULL_HANDLE};

    VkPipelineLayout        m_pipelineLayout{VK_NULL_HANDLE};
    VkPipeline              m_pipeline{VK_NULL_HANDLE};
    VkDescriptorSetLayout   m_descriptorSetLayout{VK_NULL_HANDLE};
    VkDescriptorPool        m_descriptorPool{VK_NULL_HANDLE};
    VkSampler               m_sampler{VK_NULL_HANDLE};

    TextureResource         m_whiteTexture{};
    VkCommandBuffer         m_activeCmd{VK_NULL_HANDLE};
    uint32_t                m_viewportWidth{1920};
    uint32_t                m_viewportHeight{1080};
    std::array<float, 16>   m_orthoMatrix{};
    bool                    m_scissorEnabled{false};

    uintptr_t               m_nextGeometryId{1};
    uintptr_t               m_nextTextureId{1};
    std::unordered_map<uintptr_t, GeometryBuffer>  m_geometries{};
    std::unordered_map<uintptr_t, TextureResource> m_textures{};
};

} // namespace client::renderer
