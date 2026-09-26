#pragma once

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#include <RmlUi/Core.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include "simulation/SimulationTypes.hpp"
#include "simulation/WeaponSystem.hpp"

#include <chrono>
#include <cstdint>
#include <string>

namespace client {

// -----------------------------------------------------------------------------
// HudOverlay: Always-On Tactical 2D Game HUD (Health, Ammo, Crosshair, Hit Marker)
// -----------------------------------------------------------------------------
class HudOverlay {
public:
    HudOverlay() noexcept = default;
    ~HudOverlay() noexcept;

    // Non-copyable
    HudOverlay(const HudOverlay&) = delete;
    HudOverlay& operator=(const HudOverlay&) = delete;

    /// Loads hud.rml into the shared Rml::Context.
    bool Init(Rml::Context* sharedContext,
              const std::string& rmlPath = "assets/ui/hud.rml") noexcept;

    /// Closes and unloads the document during shutdown.
    void Shutdown() noexcept;

    /// Updates local player HUD readouts (called once per rendered frame from ClientApp):
    /// - Evaluates hit marker auto-hide timer.
    /// - Only touches RmlUi DOM elements when health, ammo, reload state, or equipped weapon actually changes.
    void UpdateHud(const simulation::PlayerStateHot& localPlayer,
                   const simulation::WeaponState& localWeaponState,
                   const simulation::WeaponDef& localWeaponDef) noexcept;

    /// Triggers hit marker visual feedback:
    /// - Briefly shows centered #hit-marker (200ms) then auto-hides.
    /// - Uses distinct visual states (white hit marker vs red kill marker).
    void ShowHitMarker(bool wasKill) noexcept;

    /// Hides HUD overlay when developer console is open to prevent visual overlap.
    void SetConsoleOpen(bool open) noexcept;
    [[nodiscard]] bool IsConsoleOpen() const noexcept { return m_consoleOpen; }

    [[nodiscard]] bool IsInitialized() const noexcept { return m_document != nullptr; }

private:
    void HideHitMarker() noexcept;

    Rml::Context*         m_context{nullptr};
    Rml::ElementDocument* m_document{nullptr};

    // Cached DOM element pointers
    Rml::Element*         m_healthValEl{nullptr};
    Rml::Element*         m_ammoDisplayEl{nullptr};
    Rml::Element*         m_weaponNameEl{nullptr};
    Rml::Element*         m_crosshairEl{nullptr};
    Rml::Element*         m_hitMarkerEl{nullptr};

    // Cached state to avoid redundant DOM recomputations
    int16_t               m_lastHealth{-999};
    bool                  m_lastDead{false};
    bool                  m_lastLowHealth{false};
    int32_t               m_lastAmmoInMag{-999};
    int32_t               m_lastReserveAmmo{-999};
    bool                  m_lastReloading{false};
    uint32_t              m_lastWeaponId{0};

    // Hit marker state
    bool                  m_hitMarkerActive{false};
    std::chrono::steady_clock::time_point m_hitMarkerEndTime{};

    bool                  m_consoleOpen{false};
};

} // namespace client
