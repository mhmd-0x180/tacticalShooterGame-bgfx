#include "InputManager.hpp"
#include <iostream>
#include <cmath>
#include <algorithm>

namespace client {

InputManager::~InputManager() noexcept {
    Shutdown();
}

bool InputManager::Initialize(const char* title, int width, int height) noexcept {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::cerr << "[InputManager] SDL_Init failed: " << SDL_GetError() << std::endl;
        return false;
    }

    // Force zero OS pointer acceleration / warping hints
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_WARP_MOTION, "0");

    // Create SDL3 Vulkan-capable window
    const SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    m_window = SDL_CreateWindow(title, width, height, flags);
    if (!m_window) {
        std::cerr << "[InputManager] SDL_CreateWindow failed: " << SDL_GetError() << std::endl;
        SDL_Quit();
        return false;
    }

    // Lock cursor and capture raw high-frequency hardware mouse deltas
    if (!SDL_SetWindowRelativeMouseMode(m_window, true)) {
        std::cerr << "[InputManager] Warning: SDL_SetWindowRelativeMouseMode failed: " << SDL_GetError() << std::endl;
    }

    m_quitRequested = false;
    m_accumulatedMouseX = 0.0f;
    m_accumulatedMouseY = 0.0f;
    m_pitch = 0.0f;
    m_yaw = 0.0f;
    m_sequenceNumber = 0;

    return true;
}

void InputManager::Shutdown() noexcept {
    if (m_window) {
        SDL_SetWindowRelativeMouseMode(m_window, false);
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
    }
    SDL_Quit();
}

void InputManager::ProcessEvents() noexcept {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
            case SDL_EVENT_QUIT:
                m_quitRequested = true;
                break;

            case SDL_EVENT_MOUSE_MOTION:
                // Accumulate unfiltered raw hardware counts (zero OS acceleration curve)
                m_accumulatedMouseX += event.motion.xrel;
                m_accumulatedMouseY += event.motion.yrel;
                break;

            case SDL_EVENT_KEY_DOWN:
                if (event.key.key == SDLK_ESCAPE) {
                    m_quitRequested = true;
                }
                break;

            default:
                break;
        }
    }
}

simulation::UserCommand InputManager::GenerateUserCommand(uint32_t currentTick) noexcept {
    // 1. Accumulate raw hardware mouse counts directly into view angles
    m_yaw   += m_accumulatedMouseX * m_sensitivity;
    m_pitch -= m_accumulatedMouseY * m_sensitivity; // Pitch up when moving mouse forward

    // Reset tick mouse accumulator
    m_accumulatedMouseX = 0.0f;
    m_accumulatedMouseY = 0.0f;

    // Strict angle boundaries
    m_pitch = std::clamp(m_pitch, -89.0f, 89.0f);

    while (m_yaw > 180.0f)  m_yaw -= 360.0f;
    while (m_yaw < -180.0f) m_yaw += 360.0f;

    // 2. Sample keyboard states
    const bool* keyboard = SDL_GetKeyboardState(nullptr);
    int moveFwd   = 0;
    int moveRight = 0;
    uint8_t buttons = 0;

    if (keyboard) {
        if (keyboard[SDL_SCANCODE_W]) moveFwd += 127;
        if (keyboard[SDL_SCANCODE_S]) moveFwd -= 127;
        if (keyboard[SDL_SCANCODE_D]) moveRight += 127;
        if (keyboard[SDL_SCANCODE_A]) moveRight -= 127;

        if (keyboard[SDL_SCANCODE_SPACE])                      buttons |= simulation::ButtonFlags::JUMP;
        if (keyboard[SDL_SCANCODE_LCTRL] || keyboard[SDL_SCANCODE_RCTRL]) buttons |= simulation::ButtonFlags::DUCK;
        if (keyboard[SDL_SCANCODE_LSHIFT] || keyboard[SDL_SCANCODE_RSHIFT]) buttons |= simulation::ButtonFlags::WALK;
        if (keyboard[SDL_SCANCODE_R])                          buttons |= simulation::ButtonFlags::RELOAD;
        if (keyboard[SDL_SCANCODE_E])                          buttons |= simulation::ButtonFlags::USE;
    }

    // 3. Sample mouse button states
    const SDL_MouseButtonFlags mouseButtons = SDL_GetMouseState(nullptr, nullptr);
    if (mouseButtons & SDL_BUTTON_LMASK) {
        buttons |= simulation::ButtonFlags::ATTACK;
    }
    if (mouseButtons & SDL_BUTTON_RMASK) {
        buttons |= simulation::ButtonFlags::SECONDARY;
    }

    // 4. Construct compact 16-byte UserCommand
    constexpr float DEG2INT16 = 32767.0f / 180.0f;

    simulation::UserCommand cmd;
    cmd.sequenceNumber = ++m_sequenceNumber;
    cmd.clientTick     = currentTick;
    cmd.pitch          = static_cast<int16_t>(std::round(m_pitch * DEG2INT16));
    cmd.yaw            = static_cast<int16_t>(std::round(m_yaw * DEG2INT16));
    cmd.buttons        = buttons;
    cmd.moveForward    = static_cast<int8_t>(std::clamp(moveFwd, -127, 127));
    cmd.moveRight      = static_cast<int8_t>(std::clamp(moveRight, -127, 127));
    cmd._padding       = 0;

    return cmd;
}

} // namespace client
