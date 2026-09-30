#pragma once

#include <array>
#include <cstdint>
#include <type_traits>
#include <memory>

#include "simulation/SimulationTypes.hpp"
#include "simulation/WeaponSystem.hpp"
#include "core/GltfLoader.hpp"
#include "audio/AudioTypes.hpp"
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

    void SetRemoteEntityManager(const class RemoteEntityManager* rem) noexcept {
        m_remoteEntityManager = rem;
    }

    void SetCharacterMesh(const std::shared_ptr<const core::CharacterMeshSet>& meshSet) noexcept {
        m_characterMesh = meshSet;
    }

    /// Spawns a 3D bullet tracer line
    void AddTracer(const simulation::Vec3& start, const simulation::Vec3& end, float maxLifeTime = 0.08f) noexcept;

    /// Spawns a 3D bullet impact marker
    void AddImpact(const simulation::Vec3& pos, const simulation::Vec3& normal, float maxLifeTime = 4.0f) noexcept;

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

    // --- Visualizer Rendering ---
    /// Renders active bullet tracers and impact markers according to cvars r_drawbullettracer and r_drawbulletimpact
    void RenderVisuals(float dt) noexcept;

    // --- State Accessors ---
    [[nodiscard]] const WeaponState& GetLocalState() const noexcept { return localState; }
    [[nodiscard]] WeaponState& GetLocalState() noexcept { return localState; }

    [[nodiscard]] const WeaponState& GetHistoricalState(uint32_t sequence) const noexcept {
        return stateHistory[sequence % HISTORY_CAPACITY];
    }

    [[nodiscard]] uint32_t GetLastMuzzleFlashTick() const noexcept { return lastMuzzleFlashTick; }
    void SetCustomFireSound(audio::SoundId soundId) noexcept {
        m_customFireSound = soundId;
    }
    [[nodiscard]] audio::SoundId GetCustomFireSound() const noexcept {
        return m_customFireSound;
    }

    // Public members directly matching requirement names
    WeaponState                               localState{};
    std::array<WeaponState, HISTORY_CAPACITY> stateHistory{};
    uint32_t                                  lastMuzzleFlashTick{0};

private:
    struct ActiveTracer {
        simulation::Vec3 start;
        simulation::Vec3 end;
        float            lifeTime{0.0f};
        float            maxLifeTime{0.10f};
    };

    struct ActiveImpact {
        simulation::Vec3 pos;
        simulation::Vec3 normal;
        float            lifeTime{0.0f};
        float            maxLifeTime{3.0f};
    };

    static constexpr size_t MAX_ACTIVE_TRACERS = 32;
    static constexpr size_t MAX_ACTIVE_IMPACTS = 64;

    std::array<ActiveTracer, MAX_ACTIVE_TRACERS> m_activeTracers{};
    size_t                                      m_activeTracerCount{0};

    std::array<ActiveImpact, MAX_ACTIVE_IMPACTS> m_activeImpacts{};
    size_t                                      m_activeImpactCount{0};

    renderer::BgfxRenderer*     m_bgfxRenderer{nullptr};
    renderer::ViewModelRenderer* m_viewModelRenderer{nullptr};
    renderer::DebugLinePass*     m_debugLinePass{nullptr};

    MuzzleFlashHook              m_muzzleFlashHook{nullptr};
    void*                        m_muzzleFlashUserData{nullptr};
    HudOverlay*                  m_hudOverlay{nullptr};
    const simulation::CollisionWorld* m_collisionWorld{nullptr};
    const class RemoteEntityManager* m_remoteEntityManager{nullptr};
    std::shared_ptr<const core::CharacterMeshSet> m_characterMesh{nullptr};

    uint32_t                     m_correctionCount{0};
    audio::SoundId               m_customFireSound{audio::SoundId::None};
    // Logging transition tracking
    int32_t                      m_prevLoggedAmmoInMag{-1};
    int32_t                      m_prevLoggedReserveAmmo{-1};
    bool                         m_prevLoggedIsReloading{false};
};

} // namespace client
