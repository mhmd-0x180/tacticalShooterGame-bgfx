#pragma once

#include <cstdint>
#include <SDL3/SDL.h>

#include "simulation/SimulationTypes.hpp"

namespace client {

// In SDL3, relative mouse mode is set per-window via SDL_SetWindowRelativeMouseMode
#ifndef SDL_SetRelativeMouseMode
    #define SDL_SetRelativeMouseMode(win, enabled) SDL_SetWindowRelativeMouseMode((win), (enabled))
#endif

class InputManager {
public:
    InputManager() noexcept = default;
    ~InputManager() noexcept;

    // Non-copyable
    InputManager(const InputManager&) = delete;
    InputManager& operator=(const InputManager&) = delete;

    /// Initializes SDL3 video subsystem, creates window, and locks raw mouse input.
    bool Initialize(const char* title, int width, int height) noexcept;

    /// Shuts down SDL3 window and restores cursor mode.
    void Shutdown() noexcept;

    /// Processes pending SDL3 OS events and accumulates raw mouse deltas.
    void ProcessEvents() noexcept;

    /// Constructs the authoritative 16-byte UserCommand for the current simulation tick.
    /// Resets per-tick input accumulators with zero dynamic allocations.
    [[nodiscard]] simulation::UserCommand GenerateUserCommand(uint32_t currentTick) noexcept;

    [[nodiscard]] SDL_Window* GetWindow() const noexcept { return m_window; }
    [[nodiscard]] bool ShouldQuit() const noexcept { return m_quitRequested; }

    void SetSensitivity(float sens) noexcept { m_sensitivity = sens; }
    [[nodiscard]] float GetSensitivity() const noexcept { return m_sensitivity; }

    [[nodiscard]] float GetPitch() const noexcept { return m_pitch; }
    [[nodiscard]] float GetYaw() const noexcept { return m_yaw; }

private:
    SDL_Window* m_window{nullptr};
    bool        m_quitRequested{false};

    // Sub-pixel raw mouse accumulation (unfiltered counts, zero OS acceleration)
    float m_accumulatedMouseX{0.0f};
    float m_accumulatedMouseY{0.0f};

    // Continuous view angles (degrees)
    float m_pitch{0.0f};
    float m_yaw{0.0f};

    // Standard Quake/Source m_yaw / m_pitch base sensitivity factor (0.022 deg/count)
    float m_sensitivity{0.022f};

    uint32_t m_sequenceNumber{0};
};

} // namespace client
