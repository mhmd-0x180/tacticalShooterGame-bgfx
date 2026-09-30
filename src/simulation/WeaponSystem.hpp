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
    inline constexpr uint32_t None        = 0;
    inline constexpr uint32_t M4A1        = 1;
    inline constexpr uint32_t AK12        = 2;
    inline constexpr uint32_t DesertEagle = 3;
    inline constexpr uint32_t Korth       = 4;

    // Standard alias
    inline constexpr uint32_t Rifle       = M4A1;
}

// -----------------------------------------------------------------------------
// Hit Zones (For Damage Resolution)
// -----------------------------------------------------------------------------
enum class HitZone : uint8_t {
    Head = 0,
    Body = 1,
    Arms = 2,
    Legs = 3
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
    float armDamage{0.0f};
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

// Buffer tolerance window for semi-auto rapid clicks:
// Only clicks within this many ticks (~40ms at 128Hz) before cooldown finishes are buffered.
inline constexpr uint32_t kSemiAutoBufferWindowTicks = 5;

// -----------------------------------------------------------------------------
// 2. Weapon State (Runtime Sibling Struct from PlayerStateHot)
// -----------------------------------------------------------------------------
struct WeaponState {
    int32_t currentAmmoInMag{0};
    int32_t reserveAmmo{0};
    uint32_t lastFireTick{0};
    uint32_t reloadStartTick{0};
    uint32_t shotsFiredThisBurst{0};     // drives BOTH System A table index AND is reset by patternResetTicks
    uint32_t pendingSemiAutoPressTick{0};// Tick when the buffered semi-auto click occurred
    bool isReloading{false};
    bool wasAttackHeldLastTick{false};   // tracked HERE internally
    bool pendingSemiAutoFire{false};     // buffers rapid-fire clicks during fire-rate cooldown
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

// Weapon 1: M4A1 Tactical Carbine (640 RPM, flat 160/40/34 damage, tactical S-curve)
inline constexpr uint32_t M4A1_RECOIL_COUNT = 25;
extern const std::array<RecoilShot, M4A1_RECOIL_COUNT> G_M4A1_RECOIL_TABLE;

// Weapon 2: AK-12 Tactical Rifle (700 RPM, 140/35/29 damage, tight climb)
inline constexpr uint32_t AK12_RECOIL_COUNT = 30;
extern const std::array<RecoilShot, AK12_RECOIL_COUNT> G_AK12_RECOIL_TABLE;

// Weapon 3: Desert Eagle Heavy Handgun (250 RPM semi-auto, 145/50/42 damage)
inline constexpr uint32_t DEAGLE_RECOIL_COUNT = 7;
extern const std::array<RecoilShot, DEAGLE_RECOIL_COUNT> G_DEAGLE_RECOIL_TABLE;

// Weapon 4: Korth Precision Revolver (180 RPM semi-auto, 160/55/46 damage)
inline constexpr uint32_t KORTH_RECOIL_COUNT = 6;
extern const std::array<RecoilShot, KORTH_RECOIL_COUNT> G_KORTH_RECOIL_TABLE;

// Aliases
inline constexpr uint32_t RIFLE_RECOIL_COUNT = M4A1_RECOIL_COUNT;
inline constexpr uint32_t MARKSMAN_RECOIL_COUNT = AK12_RECOIL_COUNT;
#define G_RIFLE_RECOIL_TABLE G_M4A1_RECOIL_TABLE
#define G_MARKSMAN_RECOIL_TABLE G_AK12_RECOIL_TABLE

[[nodiscard]] constexpr WeaponDef CreateM4A1Def() noexcept {
    WeaponDef def{};
    def.weaponId = WeaponId::M4A1;
    def.name = {'M', '4', 'A', '1', ' ', 'R', 'i', 'f', 'l', 'e', '\0'};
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
        .armDamage  = 32.0f,  // 0.8x body damage
        .legDamage  = 34.0f
    };
    def.numDamageBrackets = 1;

    def.recoilTable = G_M4A1_RECOIL_TABLE.data();
    def.recoilTableLength = M4A1_RECOIL_COUNT;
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

[[nodiscard]] constexpr WeaponDef CreateAK12Def() noexcept {
    WeaponDef def{};
    def.weaponId = WeaponId::AK12;
    def.name = {'A', 'K', '-', '1', '2', ' ', 'T', 'a', 'c', 't', 'i', 'c', 'a', 'l', '\0'};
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
        .armDamage  = 31.2f,
        .legDamage  = 33.0f
    };
    def.damageBrackets[1] = DamageBracket{
        .maxRange   = 30.0f,
        .headDamage = 140.0f,
        .bodyDamage = 35.0f,
        .armDamage  = 28.0f,
        .legDamage  = 29.75f
    };
    def.damageBrackets[2] = DamageBracket{
        .maxRange   = FLT_MAX,
        .headDamage = 124.0f,
        .bodyDamage = 31.0f,
        .armDamage  = 24.8f,
        .legDamage  = 26.35f
    };
    def.numDamageBrackets = 3;

    def.recoilTable = G_AK12_RECOIL_TABLE.data();
    def.recoilTableLength = AK12_RECOIL_COUNT;
    def.recoilTableLoops = true;
    def.recoilLoopStartIndex = 12;
    def.patternResetTicks = 40;
    def.recoilRecoveryRate = 14.0f;

    def.standStillSpreadDeg         = 0.05f;
    def.continuousSpraySpreadDeg    = 1.20f;
    def.walkSpreadDeg               = 3.20f;
    def.runSpreadDeg                = 11.00f;
    def.airborneSpreadDeg           = 16.00f;
    def.speedThresholdStanding      = 0.60f;
    def.speedThresholdWalking       = 2.40f;

    return def;
}

[[nodiscard]] constexpr WeaponDef CreateDesertEagleDef() noexcept {
    WeaponDef def{};
    def.weaponId = WeaponId::DesertEagle;
    def.name = {'D', 'e', 's', 'e', 'r', 't', ' ', 'E', 'a', 'g', 'l', 'e', '\0'};
    def.magazineSize = 7;
    def.defaultReserveAmmo = 999999;
    def.fireIntervalTicks = 31;      // ~248 RPM at 128 Hz (0.242s per shot)
    def.reloadDurationTicks = 160;   // 1.25s reload
    def.isAutomatic = false;         // Semi-automatic
    def.eyeOffsetZ = 0.70f;

    // Heavy pistol punch: 145 headshot (0-30m), 120 (30m+)
    def.damageBrackets[0] = DamageBracket{
        .maxRange   = 30.0f,
        .headDamage = 145.0f,
        .bodyDamage = 50.0f,
        .armDamage  = 40.0f,
        .legDamage  = 42.0f
    };
    def.damageBrackets[1] = DamageBracket{
        .maxRange   = FLT_MAX,
        .headDamage = 120.0f,
        .bodyDamage = 40.0f,
        .armDamage  = 32.0f,
        .legDamage  = 34.0f
    };
    def.numDamageBrackets = 2;

    def.recoilTable = G_DEAGLE_RECOIL_TABLE.data();
    def.recoilTableLength = DEAGLE_RECOIL_COUNT;
    def.recoilTableLoops = false;
    def.recoilLoopStartIndex = 0;
    def.patternResetTicks = 35;
    def.recoilRecoveryRate = 18.0f; // Fast snappy recovery

    def.standStillSpreadDeg         = 0.08f;
    def.continuousSpraySpreadDeg    = 2.20f;
    def.walkSpreadDeg               = 2.50f; // Handgun high mobile accuracy
    def.runSpreadDeg                = 7.00f;
    def.airborneSpreadDeg           = 12.00f;
    def.speedThresholdStanding      = 0.80f;
    def.speedThresholdWalking       = 2.80f;

    return def;
}

[[nodiscard]] constexpr WeaponDef CreateKorthDef() noexcept {
    WeaponDef def{};
    def.weaponId = WeaponId::Korth;
    def.name = {'K', 'o', 'r', 't', 'h', ' ', 'R', 'e', 'v', 'o', 'l', 'v', 'e', 'r', '\0'};
    def.magazineSize = 6;
    def.defaultReserveAmmo = 999999;
    def.fireIntervalTicks = 42;      // ~182 RPM at 128 Hz (0.328s per shot)
    def.reloadDurationTicks = 192;   // 1.5s reload
    def.isAutomatic = false;         // Precision revolver semi-auto
    def.eyeOffsetZ = 0.70f;

    // Lethal 1-tap headshot revolver at all ranges
    def.damageBrackets[0] = DamageBracket{
        .maxRange   = FLT_MAX,
        .headDamage = 160.0f, // 1-shot headshot kill
        .bodyDamage = 55.0f,  // 2-shot body kill
        .armDamage  = 44.0f,  // 0.8x body damage
        .legDamage  = 46.0f
    };
    def.numDamageBrackets = 1;

    def.recoilTable = G_KORTH_RECOIL_TABLE.data();
    def.recoilTableLength = KORTH_RECOIL_COUNT;
    def.recoilTableLoops = false;
    def.recoilLoopStartIndex = 0;
    def.patternResetTicks = 45;
    def.recoilRecoveryRate = 16.0f;

    def.standStillSpreadDeg         = 0.03f; // Pinpoint precision revolver
    def.continuousSpraySpreadDeg    = 3.00f;
    def.walkSpreadDeg               = 2.20f;
    def.runSpreadDeg                = 6.50f;
    def.airborneSpreadDeg           = 10.00f;
    def.speedThresholdStanding      = 0.80f;
    def.speedThresholdWalking       = 2.80f;

    return def;
}

// Factory aliases
[[nodiscard]] constexpr WeaponDef CreateRifleDef() noexcept { return CreateM4A1Def(); }
[[nodiscard]] constexpr WeaponDef CreateHeavyRifleDef() noexcept { return CreateAK12Def(); }

inline constexpr WeaponDef G_WEAPON_M4A1         = CreateM4A1Def();
inline constexpr WeaponDef G_WEAPON_AK12         = CreateAK12Def();
inline constexpr WeaponDef G_WEAPON_DESERT_EAGLE = CreateDesertEagleDef();
inline constexpr WeaponDef G_WEAPON_KORTH        = CreateKorthDef();

// Alias
inline constexpr WeaponDef G_WEAPON_RIFLE        = G_WEAPON_M4A1;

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
    if (id == WeaponId::M4A1)        return &G_WEAPON_M4A1;
    if (id == WeaponId::AK12)        return &G_WEAPON_AK12;
    if (id == WeaponId::DesertEagle) return &G_WEAPON_DESERT_EAGLE;
    if (id == WeaponId::Korth)       return &G_WEAPON_KORTH;
    return &G_WEAPON_M4A1;
}

[[nodiscard]] inline const WeaponDef* FindWeaponDefByName(std::string_view name) noexcept {
    if (name == "m4a1" || name == "M4A1" || name == "m4" || name == "M4" || name == "rifle" || name == "Rifle") {
        return &G_WEAPON_M4A1;
    }
    if (name == "ak12" || name == "ak-12" || name == "AK12" || name == "AK-12") {
        return &G_WEAPON_AK12;
    }
    if (name == "desert-eagle" || name == "deagle" || name == "Desert Eagle" || name == "DesertEagle") {
        return &G_WEAPON_DESERT_EAGLE;
    }
    if (name == "korth" || name == "Korth" || name == "revolver" || name == "Revolver") {
        return &G_WEAPON_KORTH;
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
