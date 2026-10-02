#pragma once

#include <cstdint>
#include <vector>
#include <array>
#include <chrono>

#include <SDL3/SDL.h>

#include "renderer/BgfxRenderer.hpp"
#include "core/GltfLoader.hpp"
#include "renderer/RmlUiSystemInterface.hpp"
#include "renderer/RmlUiRenderInterface.hpp"
#include "renderer/RmlUiFileInterface.hpp"
#include "ui/TelemetryHUD.hpp"
#include "ClientConsoleOverlay.hpp"
#include "MenuSystem.hpp"
#include "HudOverlay.hpp"
#include "PerformanceMetrics.hpp"
#include "simulation/SimulationTypes.hpp"
#include "simulation/CollisionWorld.hpp"
#include "simulation/PlayerController.hpp"
#include "simulation/SimulationThread.hpp"
#include "simulation/WeaponSystem.hpp"
#include "core/RingBuffer.hpp"
#include "core/JobSystem.hpp"
#include "client/audio/AudioSystem.hpp"
#include "NetworkClient.hpp"
#include "client/WeaponFeedback.hpp"

namespace client {

class ClientApp {
public:
    static constexpr size_t PREDICTION_HISTORY_SIZE = 256;

    ClientApp() noexcept = default;
    ~ClientApp() noexcept;

    // Non-copyable
    ClientApp(const ClientApp&) = delete;
    ClientApp& operator=(const ClientApp&) = delete;

    /// Initializes SDL3 window, bgfx renderer, Jolt collision world, RmlUi HUD, and arena/map assets.
    bool Initialize(const char* title = "128-Tick Tactical Shooter", int width = 1920, int height = 1080, const char* backend = nullptr) noexcept;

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

    /// Loads and switches to a new map at runtime
    bool ChangeMap(const std::string& mapName) noexcept;

private:
    void ProcessInput(float dt) noexcept;
    void UpdateSimulation(float frameTime) noexcept;
    void Render(float renderAlpha, float dt) noexcept;
    void HandleResize(int newWidth, int newHeight) noexcept;
    void ToggleFpsLock() noexcept;
    void ToggleMsaa() noexcept;
    void ToggleAnisotropy() noexcept;
    void ToggleMipmaps() noexcept;
    void ToggleFullscreen() noexcept;
    void ToggleBorderless() noexcept;
    void NextWeaponSound() noexcept;
    void PrevWeaponSound() noexcept;
    void SelectWeapon(uint32_t weaponId) noexcept;

    enum class WindowMode {
        Windowed = 0,
        Borderless,
        Fullscreen
    };

    [[nodiscard]] const char* GetWindowModeStr() const noexcept {
        switch (m_windowMode) {
            case WindowMode::Fullscreen: return "FULLSCREEN";
            case WindowMode::Borderless: return "BORDERLESS";
            case WindowMode::Windowed:   return "WINDOWED";
        }
        return "WINDOWED";
    }

    // Window & OS
    SDL_Window*                         m_window{nullptr};
    bool                                m_running{false};
    bool                                m_isShutdown{false};
    int                                 m_windowWidth{1920};
    int                                 m_windowHeight{1080};
    int                                 m_windowedPosX{SDL_WINDOWPOS_CENTERED};
    int                                 m_windowedPosY{SDL_WINDOWPOS_CENTERED};
    int                                 m_windowedWidth{1920};
    int                                 m_windowedHeight{1080};
    WindowMode                          m_windowMode{WindowMode::Windowed};

    // Camera & View Angles
    float                               m_cameraPitch{0.0f}; // [-89, +89] degrees
    float                               m_cameraYaw{0.0f};   // [0, 360) degrees
    float                               m_mouseSensitivity{0.022f};

    // Subsystem Components
    renderer::BgfxRenderer              m_bgfxRenderer{};
    bool                                m_useBinaryMapRenderer{false};
    uint32_t                            m_mapModelHandle{0};
    uint32_t                            m_characterModelHandle{0};
    uint32_t                            m_characterHeadModelHandle{0};
    bool                                m_hasSeparateHeadModel{false};
    float                               m_characterScale{1.0f};
    std::shared_ptr<core::CharacterMeshSet> m_characterMeshSet{nullptr};
    uint32_t                            m_weaponModelHandle{0};
    std::array<uint32_t, 5>             m_weaponModels{0, 0, 0, 0, 0}; // Indexed by WeaponId (1: M4A1, 2: AK12, 3: Deagle, 4: Korth)

    renderer::DirectionalLight          m_dirLight{
        renderer::Vec3{0.45f, -0.65f, 0.75f}, // Vector pointing towards Sun (Z-Up world space)
        2.0f,                                 // Sun radiance intensity
        renderer::Vec3{1.0f, 0.98f, 0.92f},   // Warm sunlight RGB
        0.30f                                 // Specular highlight strength
    };
    simulation::CollisionWorld          m_collisionWorld{};
    NetworkClient                       m_networkClient{};
    simulation::WeaponDef               m_currentWeapon{simulation::G_WEAPON_RIFLE};
    client::WeaponFeedback              m_weaponFeedback{};
    struct SoundProfile {
        audio::SoundId id;
        const char* name;
    };
    std::vector<SoundProfile>           m_availableSounds{};
    size_t                              m_selectedSoundIndex{0};

    // RmlUi 2D HUD Subsystem
    renderer::RmlUiSystemInterface      m_rmlSystemInterface{};
    renderer::RmlUiFileInterface        m_rmlFileInterface{};
    renderer::RmlUiRenderInterface      m_rmlRenderInterface{};
    Rml::Context*                       m_rmlContext{nullptr};
    ui::TelemetryHUD                    m_telemetryHUD{};
    ClientConsoleOverlay                m_consoleOverlay{};
    MenuSystem                          m_menuSystem{};
    HudOverlay                          m_hudOverlay{};
    TelemetryCollector                  m_telemetryCollector{};
    static constexpr float              HUD_UPDATE_INTERVAL{0.1f}; // 10 Hz
    float                               m_hudUpdateTimer{HUD_UPDATE_INTERVAL};

    // 128 Hz Decoupled Simulation Thread (Core 1)
    simulation::SimulationThread       m_simThread{};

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

    // Smooth Stance Transition (0.0 = stand, 1.0 = crouch)
    float                               m_duckAmount{0.0f};

    // State edge tracking for visualizers (shot trace, jump/land capsule sweep)
    bool                                m_prevAttacking{false};
    bool                                m_prevOnGround{true};
    simulation::Vec3                    m_jumpStartPos{0.0f, 0.0f, 0.0f};

    // First-Person Weapon ViewModel Procedural Sway, Bob, & Kick
    simulation::Vec2                    m_vmSway{0.0f, 0.0f};
    simulation::Vec2                    m_vmBob{0.0f, 0.0f};
    simulation::Vec3                    m_vmRecoilKick{0.0f, 0.0f, 0.0f};
    float                               m_vmBobTimer{0.0f};
    float                               m_vmWalkWeight{0.0f};
    float                               m_mouseDeltaX{0.0f};
    float                               m_mouseDeltaY{0.0f};
};

} // namespace client