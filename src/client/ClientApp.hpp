#pragma once

#include <cstdint>
#include <vector>
#include <array>
#include <chrono>

#include <SDL3/SDL.h>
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

#include "renderer/VulkanContext.hpp"
#include "renderer/ForwardRenderer.hpp"
#include "renderer/ViewModelRenderer.hpp"
#include "renderer/DebugLinePass.hpp"
#include "renderer/MeshBuffer.hpp"
#include "renderer/GpuProfiler.hpp"
#include "renderer/RmlUiRenderInterface.hpp"
#include "ui/TelemetryHUD.hpp"
#include "ClientConsoleOverlay.hpp"
#include "MenuSystem.hpp"
#include "HudOverlay.hpp"
#include "PerformanceMetrics.hpp"
#include "simulation/SimulationTypes.hpp"
#include "simulation/CollisionWorld.hpp"
#include "simulation/PlayerController.hpp"
#include "core/RingBuffer.hpp"
#include "NetworkClient.hpp"
#include "client/WeaponFeedback.hpp"
#include "simulation/WeaponSystem.hpp"

namespace client {

class ClientApp {
public:
    static constexpr size_t MAX_FRAMES_IN_FLIGHT = 2;
    static constexpr size_t PREDICTION_HISTORY_SIZE = 256;

    ClientApp() noexcept = default;
    ~ClientApp() noexcept;

    // Non-copyable
    ClientApp(const ClientApp&) = delete;
    ClientApp& operator=(const ClientApp&) = delete;

    /// Initializes SDL3 window, Vulkan 1.3 Forward+ pipeline, Jolt collision world, RmlUi HUD, and arena mesh.
    bool Initialize(const char* title = "128-Tick Tactical Shooter", int width = 1920, int height = 1080) noexcept;

    /// Runs the main decoupled render & 128 Hz simulation loop.
    void Run() noexcept;

    /// Graceful cleanup of graphics, window, UI, and physics allocations.
    void Shutdown() noexcept;

    /// Sets active FPS limit (240 by default, 0 = unlimited).
    void SetFpsLimit(int limit) noexcept { m_fpsLimit = limit; }
    [[nodiscard]] int GetFpsLimit() const noexcept { return m_fpsLimit; }

    /// Freecam / Fly Mode controls (6-DOF flight camera)
    void ToggleFreeCam() noexcept;
    void SetFreeCam(bool enabled) noexcept;
    [[nodiscard]] bool IsFreeCam() const noexcept { return m_freeCamMode; }
    void TeleportToMapCenter() noexcept;

private:
    void ProcessInput(float dt) noexcept;
    void UpdateSimulation(float frameTime) noexcept;
    void Render(float renderAlpha) noexcept;
    void HandleResize(int newWidth, int newHeight) noexcept;
    void ToggleFpsLock() noexcept;

    // Window & OS
    SDL_Window*                         m_window{nullptr};
    bool                                m_running{false};
    bool                                m_isShutdown{false};
    int                                 m_windowWidth{1920};
    int                                 m_windowHeight{1080};

    // Camera & View Angles
    float                               m_cameraPitch{0.0f}; // [-89, +89] degrees
    float                               m_cameraYaw{0.0f};   // [0, 360) degrees
    float                               m_mouseSensitivity{0.022f};

    // Subsystem Components
    renderer::VulkanContext             m_vulkanContext{};
    renderer::ForwardRenderer           m_forwardRenderer{};
    renderer::ViewModelRenderer         m_viewModelRenderer{};
    renderer::DebugLinePass             m_debugLinePass{};
    struct MapSubmeshRender {
        renderer::MeshBuffer mesh{};
        VkImage              textureImage{VK_NULL_HANDLE};
        VmaAllocation        textureAllocation{VK_NULL_HANDLE};
        VkImageView          textureView{VK_NULL_HANDLE};
        VkImage              normalImage{VK_NULL_HANDLE};
        VmaAllocation        normalAllocation{VK_NULL_HANDLE};
        VkImageView          normalView{VK_NULL_HANDLE};
        VkDescriptorSet      descriptorSet{VK_NULL_HANDLE};
    };
    std::vector<MapSubmeshRender>       m_mapSubmeshes{};
    renderer::MeshBuffer                m_arenaMesh{};
    renderer::MeshBuffer                m_groundGridMesh{};
    renderer::MeshBuffer                m_weaponMesh{};
    renderer::MeshBuffer                m_characterMesh{};
    VkImage                             m_characterTextureImage{VK_NULL_HANDLE};
    VmaAllocation                       m_characterTextureAllocation{VK_NULL_HANDLE};
    VkImageView                         m_characterTextureView{VK_NULL_HANDLE};
    VkDescriptorSet                     m_characterDescriptorSet{VK_NULL_HANDLE};
    VkImage                             m_weaponTextureImage{VK_NULL_HANDLE};
    VmaAllocation                       m_weaponTextureAllocation{VK_NULL_HANDLE};
    VkImageView                         m_weaponTextureView{VK_NULL_HANDLE};
    VkDescriptorSet                     m_weaponDescriptorSet{VK_NULL_HANDLE};
    renderer::DirectionalLight          m_dirLight{
        simulation::Vec3{0.45f, -0.65f, 0.75f}, // Vector pointing towards Sun (Z-Up world space)
        2.0f,                                   // Sun radiance intensity
        simulation::Vec3{1.0f, 0.98f, 0.92f},   // Warm sunlight RGB
        0.30f                                   // Specular highlight strength
    };
    renderer::GpuProfiler               m_gpuProfiler{};
    simulation::CollisionWorld          m_collisionWorld{};
    NetworkClient                       m_networkClient{};
    simulation::WeaponDef               m_currentWeapon{simulation::G_WEAPON_DESERT_EAGLE};
    client::WeaponFeedback              m_weaponFeedback{};

    // RmlUi 2D HUD Subsystem
    renderer::RmlUiSystemInterface      m_rmlSystemInterface{};
    renderer::RmlUiRenderInterface      m_rmlRenderInterface{};
    Rml::Context*                       m_rmlContext{nullptr};
    ui::TelemetryHUD                    m_telemetryHUD{};
    ClientConsoleOverlay                m_consoleOverlay{};
    MenuSystem                          m_menuSystem{};
    HudOverlay                          m_hudOverlay{};
    TelemetryCollector                  m_telemetryCollector{};
    static constexpr float              HUD_UPDATE_INTERVAL{0.1f}; // 10 Hz (10 times a second)
    float                               m_hudUpdateTimer{HUD_UPDATE_INTERVAL};

    // Vulkan Synchronization (Double-Buffering)
    VkCommandPool                       m_commandPool{VK_NULL_HANDLE};
    std::array<VkCommandBuffer, MAX_FRAMES_IN_FLIGHT> m_commandBuffers{};
    std::array<VkSemaphore, MAX_FRAMES_IN_FLIGHT>     m_imageAvailableSemaphores{};
    std::array<VkSemaphore, MAX_FRAMES_IN_FLIGHT>     m_renderFinishedSemaphores{};
    std::array<VkFence, MAX_FRAMES_IN_FLIGHT>         m_inFlightFences{};
    uint32_t                            m_currentFrame{0};

    // 128 Hz Decoupled Simulation Accumulator
    simulation::PlayerStateHot          m_previousState{};
    simulation::PlayerStateHot          m_currentState{};
    simulation::UserCommand             m_currentCmd{};
    uint8_t                             m_latchedButtons{0};
    float                               m_accumulator{0.0f};
    uint32_t                            m_clientTick{0};
    uint32_t                            m_cmdSequence{0};

    // Dynamic Tactical Point Lights
    std::vector<renderer::PointLight>   m_sceneLights{};

    // Low-Latency FPS Limiter (Zero VSync Latency)
    int                                 m_fpsLimit{240};

    // Freecam / Fly Mode
    bool                                m_freeCamMode{false};
    float                               m_freeCamSpeed{30.0f}; // Default fly speed (m/s)
    simulation::Vec3                    m_mapCenter{0.0f, 0.0f, 5.0f};
    bool                                m_hasMapCenter{false};
    float                               m_mapHalfSpanY{15.0f};
    simulation::Vec3                    m_testMapCenter{0.0f, 0.0f, 0.0f};
    simulation::Vec3                    m_industrialCenter{0.0f, 0.0f, 0.0f};
    bool                                m_hasTestMap{false};
    bool                                m_hasIndustrialMap{false};

    // Smooth Stance Transition (0.0 = stand, 1.0 = crouch)
    float                               m_duckAmount{0.0f};

    // State edge tracking for visualizers (shot trace, jump/land capsule sweep)
    bool                                m_prevAttacking{false};
    bool                                m_prevOnGround{true};
    simulation::Vec3                    m_jumpStartPos{0.0f, 0.0f, 0.0f};
};

} // namespace client
