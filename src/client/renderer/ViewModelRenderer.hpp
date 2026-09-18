#pragma once

#include "MeshBuffer.hpp"
#include "simulation/SimulationTypes.hpp"

#include <volk.h>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <array>

namespace client::renderer {

// -----------------------------------------------------------------------------
// Push Constant Structure matching Forward+ Shaders (256 bytes)
// -----------------------------------------------------------------------------
struct alignas(16) ViewModelPushConstants {
    float    viewProjMatrix[16];  // 64 bytes (0 .. 63) - Combined MVP Matrix
    float    modelMatrix[16];     // 64 bytes (64 .. 127) - World/Model Matrix
    float    viewMatrix[16];      // 64 bytes (128 .. 191) - View-space orientation
    float    ambientColor[4];     // 16 bytes (192 .. 207) - rgb: ambient, a: intensity
    float    sunDirection[4];     // 16 bytes (208 .. 223) - xyz: view-space dir to sun, w: intensity
    float    sunColor[4];         // 16 bytes (224 .. 239) - rgb: color, a: specularFactor
    float    zNear;               // 4 bytes  (240 .. 243)
    float    zFar;                // 4 bytes  (244 .. 247)
    uint32_t gridDimPackedX;      // 4 bytes  (248 .. 251) - dimX | (dimY << 16)
    uint32_t gridDimPackedZ;      // 4 bytes  (252 .. 255) - dimZ
};
static_assert(sizeof(ViewModelPushConstants) == 256, "ViewModelPushConstants must be exactly 256 bytes!");

// -----------------------------------------------------------------------------
// ViewModel Configuration Constants (POD)
// -----------------------------------------------------------------------------
struct ViewModelConfig {
    float            fovDegrees{60.0f};                      // Dedicated tactical ViewModel FOV
    float            zNear{0.02f};                           // Near clip plane close enough for weapon in hands
    float            zFar{10.0f};                            // Far clip plane
    simulation::Vec3 restOffset{0.135f, -0.110f, -0.200f};   // Rest weapon offset (right, down, forward) matching Valorant
    simulation::Vec3 baseRotation{3.5f, -4.5f, -3.0f};       // Pitch up +3.5 deg, Yaw inward -4.5 deg, Roll cant -3.0 deg
    float            swayScale{0.00012f};                    // Subtle, calibrated mouse inertia multiplier
    float            swayDecay{16.0f};                       // Crisp, smooth decay rate to rest position
    float            swayClamp{0.012f};                      // Maximum allowed sway displacement (12mm)
    float            bobFreq{2.8f};                          // Natural footstep walking cadence (~2.8 Hz)
    float            bobAmp{0.0018f};                        // Subtle walking bobbing amplitude (~1.8mm)
};

// -----------------------------------------------------------------------------
// ViewModelRenderer: First-Person Weapon Model Renderer with In-Pass Depth Clear
// -----------------------------------------------------------------------------
class ViewModelRenderer {
public:
    ViewModelRenderer() noexcept = default;
    ~ViewModelRenderer() noexcept;

    // Non-copyable
    ViewModelRenderer(const ViewModelRenderer&) = delete;
    ViewModelRenderer& operator=(const ViewModelRenderer&) = delete;

    // Moveable
    ViewModelRenderer(ViewModelRenderer&& other) noexcept;
    ViewModelRenderer& operator=(ViewModelRenderer&& other) noexcept;

    /// Initializes the dedicated 4x MSAA graphics pipeline compatible with RenderPassForward.
    bool Init(
        VkDevice device,
        VkRenderPass renderPass,
        VkPipelineLayout pipelineLayout
    ) noexcept;

    /// Destroys GPU pipeline resources.
    void Shutdown() noexcept;

    /// Sets the weapon mesh geometry directly via raw pointer (zero abstract handle wrappers).
    void SetMesh(const MeshBuffer* mesh) noexcept { m_mesh = mesh; }

    /// Sets the material descriptor set (Set 2) for texturing the weapon.
    void SetMaterialDescriptorSet(VkDescriptorSet materialSet) noexcept { m_materialDescriptorSet = materialSet; }

    /// Returns the currently bound weapon mesh.
    [[nodiscard]] const MeshBuffer* GetMesh() const noexcept { return m_mesh; }
    [[nodiscard]] VkDescriptorSet GetMaterialDescriptorSet() const noexcept { return m_materialDescriptorSet; }

    /// Clears only the depth attachment within the existing subpass to prevent world geometry clipping.
    void PrepareDepth(VkCommandBuffer cmd, uint32_t width, uint32_t height) noexcept;

    /// Updates procedural weapon inertia, sway, and walking bobbing cycles.
    void Update(float mouseDeltaX, float mouseDeltaY, float moveSpeed2D, float dt) noexcept;

    /// Primary render call using the internal weapon mesh pointer.
    void Render(
        VkCommandBuffer cmd,
        VkPipelineLayout layout,
        float pitchDeg,
        float yawDeg,
        float aspect
    ) noexcept;

    /// Overloaded render call accepting an explicit weapon mesh pointer.
    void Render(
        VkCommandBuffer cmd,
        VkPipelineLayout layout,
        const MeshBuffer* mesh,
        float pitchDeg,
        float yawDeg,
        float aspect
    ) noexcept;

    /// Configuration accessors
    [[nodiscard]] ViewModelConfig& GetConfig() noexcept { return m_config; }
    [[nodiscard]] const ViewModelConfig& GetConfig() const noexcept { return m_config; }

    /// Applies an instantaneous procedural recoil impulse (positional/angular) to the viewmodel.
    void ApplyRecoilKick(const simulation::Vec3& impulse) noexcept;

    [[nodiscard]] simulation::Vec2 GetCurrentSway() const noexcept { return m_sway; }
    [[nodiscard]] simulation::Vec2 GetCurrentBob() const noexcept { return m_bob; }
    [[nodiscard]] simulation::Vec3 GetCurrentRecoilKick() const noexcept { return m_recoilKick; }

private:
    VkShaderModule CreateShaderModule(const uint32_t* code, size_t sizeBytes) noexcept;

    VkDevice          m_device{VK_NULL_HANDLE};
    VkPipeline        m_pipeline{VK_NULL_HANDLE};
    const MeshBuffer* m_mesh{nullptr};
    VkDescriptorSet   m_materialDescriptorSet{VK_NULL_HANDLE};

    ViewModelConfig   m_config{};
    simulation::Vec2  m_sway{0.0f, 0.0f};
    simulation::Vec2  m_bob{0.0f, 0.0f};
    simulation::Vec3  m_recoilKick{0.0f, 0.0f, 0.0f};
    float             m_bobTimer{0.0f};
    float             m_walkWeight{0.0f};
};

} // namespace client::renderer
