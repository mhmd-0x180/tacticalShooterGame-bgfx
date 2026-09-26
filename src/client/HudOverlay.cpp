#include "HudOverlay.hpp"
#include "core/Logger.hpp"

#include <cstdio>

namespace client {

HudOverlay::~HudOverlay() noexcept {
    Shutdown();
}

bool HudOverlay::Init(Rml::Context* sharedContext, const std::string& rmlPath) noexcept {
    if (!sharedContext) return false;
    m_context = sharedContext;

    // Search search paths for hud.rml
    const std::string searchPaths[] = {
        rmlPath,
        "bin/" + rmlPath,
        "../" + rmlPath,
        "../../" + rmlPath,
    };

    for (const auto& path : searchPaths) {
        m_document = sharedContext->LoadDocument(path);
        if (m_document) {
            LOG_INFO(core::LogCategory::Render, "[HudOverlay] Loaded HUD document: {}", path);
            break;
        }
    }

    if (!m_document) {
        LOG_ERROR(core::LogCategory::Render, "[HudOverlay] Failed to load hud.rml from search paths.");
        return false;
    }

    // Cache element pointers
    m_healthValEl   = m_document->GetElementById("health-value");
    m_ammoDisplayEl = m_document->GetElementById("ammo-display");
    m_weaponNameEl  = m_document->GetElementById("weapon-name");
    m_crosshairEl   = m_document->GetElementById("crosshair");
    m_hitMarkerEl   = m_document->GetElementById("hit-marker");

    if (!m_healthValEl) {
        LOG_WARN(core::LogCategory::Render, "[HudOverlay] #health-value element missing in hud.rml");
    }
    if (!m_ammoDisplayEl) {
        LOG_WARN(core::LogCategory::Render, "[HudOverlay] #ammo-display element missing in hud.rml");
    }
    if (!m_weaponNameEl) {
        LOG_WARN(core::LogCategory::Render, "[HudOverlay] #weapon-name element missing in hud.rml");
    }
    if (!m_crosshairEl) {
        LOG_WARN(core::LogCategory::Render, "[HudOverlay] #crosshair element missing in hud.rml");
    }
    if (!m_hitMarkerEl) {
        LOG_WARN(core::LogCategory::Render, "[HudOverlay] #hit-marker element missing in hud.rml");
    }

    // Ensure hit marker starts hidden
    HideHitMarker();

    // Reset cached state
    m_lastHealth        = -999;
    m_lastDead          = false;
    m_lastLowHealth     = false;
    m_lastAmmoInMag     = -999;
    m_lastReserveAmmo   = -999;
    m_lastReloading     = false;
    m_lastWeaponId      = 0;

    // Always visible during gameplay
    m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
    m_consoleOpen = false;

    LOG_INFO(core::LogCategory::Render, "[HudOverlay] Initialized successfully.");
    return true;
}

void HudOverlay::Shutdown() noexcept {
    if (m_document) {
        m_document->Close();
        m_document = nullptr;
    }
    m_healthValEl   = nullptr;
    m_ammoDisplayEl = nullptr;
    m_weaponNameEl  = nullptr;
    m_crosshairEl   = nullptr;
    m_hitMarkerEl   = nullptr;
    m_context       = nullptr;
    m_consoleOpen   = false;
    m_hitMarkerActive = false;
}

void HudOverlay::UpdateHud(
    const simulation::PlayerStateHot& localPlayer,
    const simulation::WeaponState& localWeaponState,
    const simulation::WeaponDef& localWeaponDef
) noexcept {
    // 1. Process hit marker auto-hide timer (200ms duration)
    if (m_hitMarkerActive) {
        if (std::chrono::steady_clock::now() >= m_hitMarkerEndTime) {
            HideHitMarker();
        }
    }

    // Skip DOM updates if document is not loaded or console overlay is open
    if (!m_document || m_consoleOpen) {
        return;
    }

    // 2. Health Status Update: only touch DOM when state changes
    const bool isDead = (localPlayer.flags & simulation::PlayerFlags::DEAD) != 0;
    const int16_t currentHealth = localPlayer.health;
    const bool isLowHealth = (currentHealth <= 25 && !isDead);

    if (isDead != m_lastDead || currentHealth != m_lastHealth || isLowHealth != m_lastLowHealth) {
        m_lastDead      = isDead;
        m_lastHealth    = currentHealth;
        m_lastLowHealth = isLowHealth;

        if (m_healthValEl) {
            m_healthValEl->SetClass("dead", isDead);
            m_healthValEl->SetClass("low", isLowHealth);

            if (isDead) {
                m_healthValEl->SetInnerRML("DEAD");
            } else {
                char buf[16];
                std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(currentHealth));
                m_healthValEl->SetInnerRML(buf);
            }
        }
    }

    // 3. Weapon Name Update
    if (localWeaponDef.weaponId != m_lastWeaponId) {
        m_lastWeaponId = localWeaponDef.weaponId;
        if (m_weaponNameEl) {
            m_weaponNameEl->SetInnerRML(localWeaponDef.name.data());
        }
    }

    // 4. Ammo Status Update: only touch DOM when ammo or reloading state changes
    const bool isReloading    = localWeaponState.isReloading;
    const int32_t currentAmmo = localWeaponState.currentAmmoInMag;
    const int32_t reserveAmmo = localWeaponState.reserveAmmo;

    if (isReloading != m_lastReloading || currentAmmo != m_lastAmmoInMag || reserveAmmo != m_lastReserveAmmo) {
        m_lastReloading   = isReloading;
        m_lastAmmoInMag   = currentAmmo;
        m_lastReserveAmmo = reserveAmmo;

        if (m_ammoDisplayEl) {
            m_ammoDisplayEl->SetClass("reloading", isReloading);

            if (isReloading) {
                m_ammoDisplayEl->SetInnerRML("RELOAD");
            } else {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%d / %d", currentAmmo, reserveAmmo);
                m_ammoDisplayEl->SetInnerRML(buf);
            }
        }
    }
}

void HudOverlay::ShowHitMarker(bool wasKill) noexcept {
    if (!m_hitMarkerEl) return;

    m_hitMarkerActive  = true;
    m_hitMarkerEndTime = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);

    m_hitMarkerEl->SetClass("hidden", false);
    m_hitMarkerEl->SetClass("kill", wasKill);
}

void HudOverlay::HideHitMarker() noexcept {
    m_hitMarkerActive = false;
    if (m_hitMarkerEl) {
        m_hitMarkerEl->SetClass("hidden", true);
        m_hitMarkerEl->SetClass("kill", false);
    }
}

void HudOverlay::SetConsoleOpen(bool open) noexcept {
    if (m_consoleOpen == open) return;
    m_consoleOpen = open;

    if (m_document) {
        if (m_consoleOpen) {
            m_document->Hide();
        } else {
            m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        }
    }
}

} // namespace client
