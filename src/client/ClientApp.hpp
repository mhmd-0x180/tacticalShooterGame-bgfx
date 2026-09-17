#pragma once

#include <cstdint>
#include <vector>
#include <array>
#include <chrono>

#include <SDL3/SDL.h>
#include <volk.h>
#include <vk_mem_alloc.h>

#include "renderer/VulkanContext.hpp"
#include "renderer/ForwardRenderer.hpp"
#include "renderer/MeshBuffer.hpp"
#include "simulation/SimulationTypes.hpp"
#include "simulation/CollisionWorld.hpp"
#include "simulation/KinematicMover.hpp"
#include "core/RingBuffer.hpp"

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

    /// Initializes SDL3 window, Vulkan 1.3 Forward+ pipeline, Jolt collision world, and arena mesh.
    bool Initialize(const char* title = "128-Tick Tactical Shooter", int width = 1920, int height = 1080) noexcept;

    /// Runs the main decoupled render & 128 Hz simulation loop.
    void Run() noexcept;

    /// Graceful cleanup of graphics, window, and physics allocations.
    void Shutdown() noexcept;

private:
    void ProcessInput(float dt) noexcept;
    void UpdateSimulation(float frameTime) noexcept;
    void Render(float renderAlpha) noexcept;
    void HandleResize(int newWidth, int newHeight) noexcept;

    // Window & OS
    SDL_Window*                         m_window{nullptr};
    bool                                m_running{false};
    int                                 m_windowWidth{1920};
    int                                 m_windowHeight{1080};

    // Camera & View Angles
    float                               m_cameraPitch{0.0f}; // [-89, +89] degrees
    float                               m_cameraYaw{0.0f};   // [0, 360) degrees
    float                               m_mouseSensitivity{0.022f};

    // Subsystem Components
    renderer::VulkanContext             m_vulkanContext{};
    renderer::ForwardRenderer          m_forwardRenderer{};
    renderer::MeshBuffer                m_arenaMesh{};
    simulation::CollisionWorld          m_collisionWorld{};
    NetworkClient                       m_networkClient{};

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
    float                               m_accumulator{0.0f};
    uint32_t                            m_clientTick{0};
    uint32_t                            m_cmdSequence{0};

    // Dynamic Tactical Point Lights
    std::vector<renderer::PointLight>   m_sceneLights{};
};

} // namespace client
