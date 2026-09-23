#pragma once

#include <array>
#include <cstdint>
#include <type_traits>

#include "simulation/SimulationTypes.hpp"
#include "simulation/WeaponSystem.hpp"
#include "core/ConsoleVariables.hpp"
#include "core/Logger.hpp"

namespace simulation {
    class CollisionWorld;
}

namespace client::renderer {
    class BgfxRenderer;
    class ViewModelRenderer;
    class DebugLinePass;
}

namespace client {

class HudOverlay;

using simulation::WeaponDef;
using simulation::WeaponState;
using simulation::FireResult;
using simulation::UserCommand;
using simulation::PlayerStateHot;

// -----------------------------------------------------------------------------
// WeaponFeedback: Client-side Weapon Prediction & Visual/Audio Feedback Engine
// -----------------------------------------------------------------------------
class WeaponFeedback {
public:
    static constexpr size_t HISTORY_CAPACITY = 256; // Matches PredictionEngine UserCommand ring buffer capacity

    using MuzzleFlashHook = void(*)(uint32_t tick, void* userData);

    WeaponFeedback() noexcept = default;

    /// Sets renderer subsystem pointers for visual/audio feedback
    void SetBgfxRenderer(renderer::BgfxRenderer* bgfxRenderer) noexcept {
        m_bgfxRenderer = bgfxRenderer;
    }

    void SetViewModelRenderer(renderer::ViewModelRenderer* /*vmRenderer*/) noexcept {}
    void SetDebugLinePass(renderer::DebugLinePass* /*debugLinePass*/) noexcept {}

    void SetMuzzleFlashHook(MuzzleFlashHook hook, void* userData = nullptr) noexcept {
        m_muzzleFlashHook = hook;
        m_muzzleFlashUserData = userData;
    }

    void SetHudOverlay(HudOverlay* hudOverlay) noexcept {
        m_hudOverlay = hudOverlay;
    }

    void SetCollisionWorld(const simulation::CollisionWorld* world) noexcept {
        m_collisionWorld = world;
    }

    /// Triggers hit marker feedback via registered HudOverlay on confirmed hit
    void TriggerHitMarker(bool wasKill) noexcept;

    /// Initializes starting weapon state
    void Initialize(const WeaponState& initialState) noexcept;

    /// Runs local prediction for the current tick:
    /// - Advances localState via pure StepWeapon()
    /// - Records resulting localState into stateHistory[cmd.sequenceNumber % 256]
    /// - Dispatches visual/audio feedback ONLY on first-time interactive prediction (isReplayingRollback == false)
    simulation::FireResult PredictTick(
        const simulation::UserCommand& cmd,
        const simulation::PlayerStateHot& predictedPlayer,
        const WeaponDef& def,
        uint32_t currentTick,
        bool isReplayingRollback
    );

    /// Reconciles historical predicted state at ackSequence against authoritative server state:
    /// - Compares full WeaponState snapshot (ammo in mag, reserve ammo, shots in burst,
    ///   reload status, and wasAttackHeldLastTick)
    /// - If mismatch detected: snaps localState and historical record to serverState
    ///   so rollback replay simulation uses authoritative attack hold state
    void Reconcile(uint32_t ackSequence, const WeaponState& serverState, const WeaponDef& def);

    // --- State Accessors ---
    [[nodiscard]] const WeaponState& GetLocalState() const noexcept { return localState; }
    [[nodiscard]] WeaponState& GetLocalState() noexcept { return localState; }

    [[nodiscard]] const WeaponState& GetHistoricalState(uint32_t sequence) const noexcept {
        return stateHistory[sequence % HISTORY_CAPACITY];
    }

    [[nodiscard]] uint32_t GetLastMuzzleFlashTick() const noexcept { return lastMuzzleFlashTick; }
    [[nodiscard]] uint32_t GetCorrectionCount() const noexcept { return m_correctionCount; }

    // Public members directly matching requirement names
    WeaponState                               localState{};
    std::array<WeaponState, HISTORY_CAPACITY> stateHistory{};
    uint32_t                                  lastMuzzleFlashTick{0};

private:
    renderer::BgfxRenderer*     m_bgfxRenderer{nullptr};
    renderer::ViewModelRenderer* m_viewModelRenderer{nullptr};
    renderer::DebugLinePass*     m_debugLinePass{nullptr};

    MuzzleFlashHook              m_muzzleFlashHook{nullptr};
    void*                        m_muzzleFlashUserData{nullptr};
    HudOverlay*                  m_hudOverlay{nullptr};
    const simulation::CollisionWorld* m_collisionWorld{nullptr};

    uint32_t                     m_correctionCount{0};
    // Logging transition tracking
    int32_t                      m_prevLoggedAmmoInMag{-1};
    int32_t                      m_prevLoggedReserveAmmo{-1};
    bool                         m_prevLoggedIsReloading{false};
};

} // namespace client
