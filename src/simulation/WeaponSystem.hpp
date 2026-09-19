#pragma once

#include "SimulationTypes.hpp"
#include <array>
#include <cstdint>
#include <cfloat>
#include <type_traits>
#include <string_view>

namespace simulation {

// -----------------------------------------------------------------------------
// Weapon Identifiers
// -----------------------------------------------------------------------------
namespace WeaponId {
    inline constexpr uint32_t None    = 0;
    inline constexpr uint32_t Rifle   = 1;
    inline constexpr uint32_t Phantom = 2;
}

// -----------------------------------------------------------------------------
// Hit Zones (For Damage Resolution)
// -----------------------------------------------------------------------------
enum class HitZone : uint8_t {
    Head = 0,
    Body = 1,
    Legs = 2
};

// -----------------------------------------------------------------------------
// Recoil Shot Entry (System A)
// -----------------------------------------------------------------------------
struct RecoilShot {
    float pitchOffset{0.0f}; // Degrees pitch delta added this shot (positive = kicks up)
    float yawOffset{0.0f};   // Degrees yaw delta added this shot (positive = kicks right, negative = kicks left)
};

static_assert(std::is_standard_layout_v<RecoilShot> && std::is_trivially_copyable_v<RecoilShot>,
              "RecoilShot must be standard layout POD!");

// -----------------------------------------------------------------------------
// Damage Falloff Bracket
// -----------------------------------------------------------------------------
struct DamageBracket {
    float maxRange{FLT_MAX}; // Maximum distance (meters) this bracket applies to
    float headDamage{0.0f};
    float bodyDamage{0.0f};
    float legDamage{0.0f};
};

static_assert(std::is_standard_layout_v<DamageBracket> && std::is_trivially_copyable_v<DamageBracket>,
              "DamageBracket must be standard layout POD!");

// -----------------------------------------------------------------------------
// 1. Weapon Definition (Static, Data-Driven, POD, Zero-Initialized Array Fields)
// -----------------------------------------------------------------------------
struct WeaponDef {
    uint32_t weaponId{0};
    std::array<char, 32> name{};
    int32_t magazineSize{0};
    int32_t defaultReserveAmmo{0};
    uint32_t fireIntervalTicks{0};       // Ticks between shots (fire rate)
    uint32_t reloadDurationTicks{0};
    bool isAutomatic{true};
    float eyeOffsetZ{0.70f};

    // Damage: up to 4 range brackets, checked in order, first match wins.
    std::array<DamageBracket, 4> damageBrackets{};
    uint32_t numDamageBrackets{1};

    // System A: deterministic recoil pattern, degrees per shot index.
    const RecoilShot* recoilTable{nullptr};
    uint32_t recoilTableLength{0};
    bool recoilTableLoops{false};        // true = wrap past end, false = clamp/hold last value
    uint32_t recoilLoopStartIndex{0};   // when looping, wrap to this index instead of 0 (ceiling-phase entry point)
    uint32_t patternResetTicks{0};       // ticks of NOT firing required before shot-index resets to 0
    float recoilRecoveryRate{12.0f};     // exponential decay rate for VISIBLE camera recoil offset easing back to zero

    // System B: randomized spread cone, in degrees of half-angle.
    float standStillSpreadDeg{0.0f};     // near-zero: pinpoint when still
    float walkSpreadDeg{0.0f};
    float runSpreadDeg{0.0f};
    float airborneSpreadDeg{0.0f};
    float continuousSpraySpreadDeg{0.0f};// Dynamic firing inaccuracy bloom accumulated during sustained spray
    float speedThresholdStanding{0.15f}; // below this speed (m/s) = "standing" for accuracy purposes
    float speedThresholdWalking{3.50f};  // below this = walking-tier spread; above = running-tier
};

static_assert(std::is_standard_layout_v<WeaponDef> && std::is_trivially_copyable_v<WeaponDef>,
              "WeaponDef must be standard layout POD!");

// -----------------------------------------------------------------------------
// 2. Weapon State (Runtime Sibling Struct from PlayerStateHot)
// -----------------------------------------------------------------------------
struct WeaponState {
    int32_t currentAmmoInMag{0};
    int32_t reserveAmmo{0};
    uint32_t lastFireTick{0};
    uint32_t reloadStartTick{0};
    uint32_t shotsFiredThisBurst{0};     // drives BOTH System A table index AND is reset by patternResetTicks
    bool isReloading{false};
    bool wasAttackHeldLastTick{false};   // tracked HERE internally
};

static_assert(std::is_standard_layout_v<WeaponState> && std::is_trivially_copyable_v<WeaponState>,
              "WeaponState must be standard layout POD!");

// -----------------------------------------------------------------------------
// 3. Fire Result (Exposes System A and System B Outputs Separately)
// -----------------------------------------------------------------------------
struct FireResult {
    bool didFire{false};
    Vec3 fireOrigin{0.0f, 0.0f, 0.0f};
    Vec3 finalFireDirection{0.0f, 0.0f, 0.0f}; // System A + System B combined — used ONLY for hitscan raycast
    float recoilPitchDelta{0.0f};               // System A only, THIS shot's contribution
    float recoilYawDelta{0.0f};                 // System A only, THIS shot's contribution
    uint32_t fireTick{0};
};

static_assert(std::is_standard_layout_v<FireResult> && std::is_trivially_copyable_v<FireResult>,
              "FireResult must be standard layout POD!");

// -----------------------------------------------------------------------------
// 4. Caller Contract (Camera & Viewmodel Integration Guide)
// -----------------------------------------------------------------------------
// Every tick:
//   ApplyRecoilRecovery(player, state, def, currentTick, TICK_DELTA);
//   (Grace period: if (currentTick - state.lastFireTick) < kRecoveryStartDelayTicks,
//    recoil recovery returns early without decaying so continuous spray recoil
//    accumulates uninterrupted across the full pattern)
// In StepWeapon:
//   Shot N computes effective view angles from already accumulated recoil:
//     effectivePitch = player.viewAngles.x + player.recoilPitch
//     effectiveYaw   = player.viewAngles.y + player.recoilYaw
//   and uses effectivePitch/effectiveYaw + System B spread to build finalFireDirection.
// After StepWeapon returns, if result.didFire:
//   player.recoilPitch += result.recoilPitchDelta;
//   player.recoilYaw   += result.recoilYawDelta;
// Client camera construction (ClientApp.cpp) renders using
//   (raw input-derived viewAngles) + (player.recoilPitch, player.recoilYaw)
// — NOT baking recoil into viewAngles itself, since viewAngles is also
// the value fed back into next tick's input sampling and must remain
// purely mouse-driven.
// ViewModelRenderer's recoil kick consumes result.recoilPitchDelta /
// recoilYawDelta directly, synchronizing gun kick to camera punch.

// -----------------------------------------------------------------------------
// 5. Weapon Definitions Factory Functions
// -----------------------------------------------------------------------------

// Weapon 1: Tactical Assault Rifle (Fast-firing 660 RPM, moderate punch, controllable S-curve)
inline constexpr uint32_t RIFLE_RECOIL_COUNT = 25;
extern const std::array<RecoilShot, RIFLE_RECOIL_COUNT> G_RIFLE_RECOIL_TABLE;

// Weapon 2: Heavy Marksman Rifle (Slower 450 RPM, heavier punch and lateral drift)
inline constexpr uint32_t MARKSMAN_RECOIL_COUNT = 20;
extern const std::array<RecoilShot, MARKSMAN_RECOIL_COUNT> G_MARKSMAN_RECOIL_TABLE;

[[nodiscard]] constexpr WeaponDef CreateRifleDef() noexcept {
    WeaponDef def{};
    def.weaponId = WeaponId::Rifle;
    def.name = {'V', 'a', 'n', 'd', 'a', 'l', ' ', 'R', 'i', 'f', 'l', 'e', '\0'};
    def.magazineSize = 25;
    def.defaultReserveAmmo = 999999;
    def.fireIntervalTicks = 12;      // ~640 RPM at 128 Hz (0.09375s per shot)
    def.reloadDurationTicks = 224;   // 1.75s reload
    def.isAutomatic = true;
    def.eyeOffsetZ = 0.70f;

    // Flat lethal damage across all ranges (no falloff)
    def.damageBrackets[0] = DamageBracket{
        .maxRange   = FLT_MAX,
        .headDamage = 160.0f, // 1-shot headshot kill
        .bodyDamage = 40.0f,  // 4-shot body kill
        .legDamage  = 34.0f
    };
    def.numDamageBrackets = 1;

    def.recoilTable = G_RIFLE_RECOIL_TABLE.data();
    def.recoilTableLength = RIFLE_RECOIL_COUNT;
    def.recoilTableLoops = true;          // Loops ceiling-sway entries indefinitely during sustained fire
    def.recoilLoopStartIndex = 11;        // Loop starts at entry 11 (shot 12)
    def.patternResetTicks = 45;           // ~0.35s pause resets spray pattern to shot 1
    def.recoilRecoveryRate = 12.0f;       // Smooth, responsive recoil recovery back to center

    def.standStillSpreadDeg         = 0.06f;  // High precision on first shots while still
    def.continuousSpraySpreadDeg    = 1.40f;  // Authentic continuous spray bloom cone
    def.walkSpreadDeg               = 3.80f;  // Heavy spread penalty while walking
    def.runSpreadDeg                = 12.50f; // Massive spread penalty when running (inaccurate)
    def.airborneSpreadDeg           = 18.00f; // Very heavy spread while airborne/jumping
    def.speedThresholdStanding      = 0.60f;  // Tight stationary deadzone
    def.speedThresholdWalking       = 2.40f;

    return def;
}

[[nodiscard]] constexpr WeaponDef CreateHeavyRifleDef() noexcept {
    WeaponDef def{};
    def.weaponId = WeaponId::Phantom;
    def.name = {'P', 'h', 'a', 'n', 't', 'o', 'm', ' ', 'C', 'a', 'r', 'b', 'i', 'n', 'e', '\0'};
    def.magazineSize = 30;
    def.defaultReserveAmmo = 999999;
    def.fireIntervalTicks = 11;      // ~698 RPM at 128 Hz (0.0859s per shot)
    def.reloadDurationTicks = 200;   // 1.56s reload
    def.isAutomatic = true;
    def.eyeOffsetZ = 0.70f;

    // Multi-bracket damage falloff: 0-15m close range, 15-30m mid range, 30m+ long range
    def.damageBrackets[0] = DamageBracket{
        .maxRange   = 15.0f,
        .headDamage = 156.0f,
        .bodyDamage = 39.0f,
        .legDamage  = 33.0f
    };
    def.damageBrackets[1] = DamageBracket{
        .maxRange   = 30.0f,
        .headDamage = 140.0f,
        .bodyDamage = 35.0f,
        .legDamage  = 29.75f
    };
    def.damageBrackets[2] = DamageBracket{
        .maxRange   = FLT_MAX,
        .headDamage = 124.0f,
        .bodyDamage = 31.0f,
        .legDamage  = 26.35f
    };
    def.numDamageBrackets = 3;

    def.recoilTable = G_MARKSMAN_RECOIL_TABLE.data();
    def.recoilTableLength = MARKSMAN_RECOIL_COUNT;
    def.recoilTableLoops = true;          // Loops ceiling-sway entries indefinitely during sustained fire
    def.recoilLoopStartIndex = 10;        // Loop starts at entry 10 (shot 11)
    def.patternResetTicks = 40;           // ~0.31s pause resets spray pattern
    def.recoilRecoveryRate = 14.0f;       // Snappy recoil recovery

    def.standStillSpreadDeg         = 0.05f;  // Pinpoint first bullet
    def.continuousSpraySpreadDeg    = 1.20f;  // Authentic continuous spray bloom cone
    def.walkSpreadDeg               = 3.20f;  // Heavy spread penalty while walking
    def.runSpreadDeg                = 11.00f; // Massive spread penalty when running
    def.airborneSpreadDeg           = 16.00f; // Very heavy spread while airborne/jumping
    def.speedThresholdStanding      = 0.60f;
    def.speedThresholdWalking       = 2.40f;

    return def;
}

inline constexpr WeaponDef G_WEAPON_RIFLE   = CreateRifleDef();
inline constexpr WeaponDef G_WEAPON_PHANTOM = CreateHeavyRifleDef();

/// Backward compatibility alias
inline constexpr WeaponDef G_WEAPON_DESERT_EAGLE = G_WEAPON_PHANTOM;

[[nodiscard]] constexpr WeaponState CreateInitialWeaponState(const WeaponDef& def) noexcept {
    WeaponState state{};
    state.currentAmmoInMag = def.magazineSize;
    state.reserveAmmo = def.defaultReserveAmmo;
    state.lastFireTick = 0;
    state.reloadStartTick = 0;
    state.shotsFiredThisBurst = 0;
    state.isReloading = false;
    state.wasAttackHeldLastTick = false;
    return state;
}

[[nodiscard]] inline const WeaponDef* FindWeaponDefById(uint32_t id) noexcept {
    if (id == WeaponId::Rifle) return &G_WEAPON_RIFLE;
    if (id == WeaponId::Phantom) return &G_WEAPON_PHANTOM;
    return nullptr;
}

[[nodiscard]] inline const WeaponDef* FindWeaponDefByName(std::string_view name) noexcept {
    if (name == "rifle" || name == "Rifle" || name == "vandal" || name == "Vandal") {
        return &G_WEAPON_RIFLE;
    }
    if (name == "phantom" || name == "Phantom" || name == "carbine" || name == "Carbine" ||
        name == "desert-eagle" || name == "deagle" || name == "Desert Eagle") {
        return &G_WEAPON_PHANTOM;
    }
    return nullptr;
}

// Grace period delay before recoil decay begins after the last shot
inline constexpr uint32_t kRecoveryStartDelayTicks = 12;

// -----------------------------------------------------------------------------
// 6. Recoil Recovery
// -----------------------------------------------------------------------------
void ApplyRecoilRecovery(
    simulation::PlayerStateHot& player,
    const WeaponState& state,
    const WeaponDef& def,
    uint32_t currentTick,
    float dt
) noexcept;

// -----------------------------------------------------------------------------
// 7. Damage Resolution Helper (Used by HitscanResolver)
// -----------------------------------------------------------------------------
[[nodiscard]] float ResolveDamage(
    const WeaponDef& def,
    float distance,
    HitZone zone
) noexcept;

// -----------------------------------------------------------------------------
// 8. Pure Step Function
// -----------------------------------------------------------------------------
[[nodiscard]] FireResult StepWeapon(
    WeaponState& state,
    const WeaponDef& def,
    const simulation::UserCommand& cmd,
    const simulation::PlayerStateHot& player,
    uint32_t currentTick
) noexcept;

} // namespace simulation
