#pragma once

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <type_traits>
#include <algorithm>
#include <array>

namespace simulation {

// -----------------------------------------------------------------------------
// Simulation Tick Constants (128 Hz Monotonic Fixed Tick)
// -----------------------------------------------------------------------------
inline constexpr uint32_t TICK_RATE = 128;
inline constexpr float    TICK_DELTA = 1.0f / static_cast<float>(TICK_RATE); // 0.0078125s (7.8125ms)

// -----------------------------------------------------------------------------
// Lightweight POD Vector Math (Zero Allocations, Trivially Copyable)
// -----------------------------------------------------------------------------
struct Vec2 {
    float x{0.0f};
    float y{0.0f};

    constexpr Vec2() noexcept = default;
    constexpr Vec2(float inX, float inY) noexcept : x(inX), y(inY) {}

    [[nodiscard]] constexpr Vec2 operator+(const Vec2& rhs) const noexcept { return {x + rhs.x, y + rhs.y}; }
    [[nodiscard]] constexpr Vec2 operator-(const Vec2& rhs) const noexcept { return {x - rhs.x, y - rhs.y}; }
    [[nodiscard]] constexpr Vec2 operator*(float scalar) const noexcept { return {x * scalar, y * scalar}; }
    [[nodiscard]] constexpr Vec2 operator/(float scalar) const noexcept { return {x / scalar, y / scalar}; }

    constexpr Vec2& operator+=(const Vec2& rhs) noexcept { x += rhs.x; y += rhs.y; return *this; }
    constexpr Vec2& operator-=(const Vec2& rhs) noexcept { x -= rhs.x; y -= rhs.y; return *this; }
    constexpr Vec2& operator*=(float scalar) noexcept { x *= scalar; y *= scalar; return *this; }
    constexpr Vec2& operator/=(float scalar) noexcept { x /= scalar; y /= scalar; return *this; }

    [[nodiscard]] constexpr float Dot(const Vec2& rhs) const noexcept { return x * rhs.x + y * rhs.y; }
    [[nodiscard]] constexpr float LengthSq() const noexcept { return x * x + y * y; }
    [[nodiscard]] float Length() const noexcept { return std::sqrt(LengthSq()); }
};

struct Vec3 {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};

    constexpr Vec3() noexcept = default;
    constexpr Vec3(float inX, float inY, float inZ) noexcept : x(inX), y(inY), z(inZ) {}

    [[nodiscard]] constexpr Vec3 operator+(const Vec3& rhs) const noexcept { return {x + rhs.x, y + rhs.y, z + rhs.z}; }
    [[nodiscard]] constexpr Vec3 operator-(const Vec3& rhs) const noexcept { return {x - rhs.x, y - rhs.y, z - rhs.z}; }
    [[nodiscard]] constexpr Vec3 operator*(float scalar) const noexcept { return {x * scalar, y * scalar, z * scalar}; }
    [[nodiscard]] constexpr Vec3 operator/(float scalar) const noexcept { return {x / scalar, y / scalar, z / scalar}; }

    constexpr Vec3& operator+=(const Vec3& rhs) noexcept { x += rhs.x; y += rhs.y; z += rhs.z; return *this; }
    constexpr Vec3& operator-=(const Vec3& rhs) noexcept { x -= rhs.x; y -= rhs.y; z -= rhs.z; return *this; }
    constexpr Vec3& operator*=(float scalar) noexcept { x *= scalar; y *= scalar; z *= scalar; return *this; }
    constexpr Vec3& operator/=(float scalar) noexcept { x /= scalar; y /= scalar; z /= scalar; return *this; }

    [[nodiscard]] constexpr float Dot(const Vec3& rhs) const noexcept { return x * rhs.x + y * rhs.y + z * rhs.z; }
    [[nodiscard]] constexpr Vec3 Cross(const Vec3& rhs) const noexcept {
        return {
            y * rhs.z - z * rhs.y,
            z * rhs.x - x * rhs.z,
            x * rhs.y - y * rhs.x
        };
    }
    [[nodiscard]] constexpr float LengthSq() const noexcept { return x * x + y * y + z * z; }
    [[nodiscard]] constexpr float Length2DSq() const noexcept { return x * x + y * y; }
    [[nodiscard]] float Length() const noexcept { return std::sqrt(LengthSq()); }
    [[nodiscard]] float Length2D() const noexcept { return std::sqrt(Length2DSq()); }

    [[nodiscard]] Vec3 Normalized() const noexcept {
        const float len = Length();
        if (len > 0.00001f) {
            const float inv = 1.0f / len;
            return {x * inv, y * inv, z * inv};
        }
        return {0.0f, 0.0f, 0.0f};
    }
};

// -----------------------------------------------------------------------------
// Button Bitmask Flags
// -----------------------------------------------------------------------------
namespace ButtonFlags {
    inline constexpr uint8_t ATTACK     = 1 << 0;
    inline constexpr uint8_t PRIMARY    = ATTACK;
    inline constexpr uint8_t JUMP       = 1 << 1;
    inline constexpr uint8_t DUCK       = 1 << 2;
    inline constexpr uint8_t RELOAD     = 1 << 3;
    inline constexpr uint8_t USE        = 1 << 4;
    inline constexpr uint8_t WALK       = 1 << 5;
    inline constexpr uint8_t SECONDARY  = 1 << 6;
}

// -----------------------------------------------------------------------------
// Player State Flags
// -----------------------------------------------------------------------------
namespace PlayerFlags {
    inline constexpr uint32_t ON_GROUND  = 1 << 0;
    inline constexpr uint32_t DUCKING    = 1 << 1;
    inline constexpr uint32_t DEAD       = 1 << 2;
    inline constexpr uint32_t DEFUSING   = 1 << 3;
    inline constexpr uint32_t PLANTING   = 1 << 4;
    inline constexpr uint32_t FIRING     = 1 << 5;
}

// -----------------------------------------------------------------------------
// UserCommand: Ultra-compact (20-byte) per-tick input command
// -----------------------------------------------------------------------------
#pragma pack(push, 1)
struct UserCommand {
    uint32_t sequenceNumber{0};
    uint32_t clientTick{0};
    float    pitch{0.0f};          // Raw view angle pitch in degrees (bit-exact IEEE 754 float)
    float    yaw{0.0f};            // Raw view angle yaw in degrees (bit-exact IEEE 754 float)
    uint8_t  buttons{0};           // Button bitmask (ButtonFlags)
    int8_t   moveForward{0};       // Forward/backward (-127 to +127)
    int8_t   moveRight{0};         // Strafe left/right (-127 to +127)
    uint8_t  selectedWeaponId{1};  // Active equipped weapon ID (WeaponId::M4A1 = 1, etc.)
};
#pragma pack(pop)

// -----------------------------------------------------------------------------
// PlayerStateHot: Cache-line sized (64-byte) hot simulation state
// Fits entirely within a single L1 data cache line to avoid false sharing.
// -----------------------------------------------------------------------------
struct PlayerStateHot {
    Vec3     position{0.0f, 0.0f, 0.0f};  // 12 bytes
    Vec3     velocity{0.0f, 0.0f, 0.0f};  // 12 bytes
    Vec2     viewAngles{0.0f, 0.0f};      // 8 bytes (x = pitch, y = yaw in degrees)
    float    inaccuracy{0.0f};            // 4 bytes
    float    recoilPitch{0.0f};           // 4 bytes
    float    recoilYaw{0.0f};             // 4 bytes
    uint32_t flags{0};                    // 4 bytes (PlayerFlags)
    int16_t  health{100};                 // 2 bytes
    int16_t  armor{0};                    // 2 bytes
    bool     onGround{false};             // 1 byte
    uint8_t  _padding[11]{};              // 11 bytes padding to reach 64 bytes exactly
};

// -----------------------------------------------------------------------------
// Oriented Bounding Box (OBB) Definition (Standard Layout POD)
// -----------------------------------------------------------------------------
struct OBB {
    Vec3 center{0.0f, 0.0f, 0.0f};
    Vec3 extents{0.0f, 0.0f, 0.0f}; // Half-dimensions along local axes
    Vec3 axes[3]{                   // 3 orthonormal basis axes
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}
    };
};

enum class HitboxBone : uint8_t {
    Head  = 0, // 'head' mesh in Blender
    Body  = 1, // 'body' mesh in Blender
    Hands = 2, // 'hands' mesh in Blender
    Arms  = 3, // 'arms' mesh in Blender
    Legs  = 4, // 'legs' mesh in Blender
    Count = 5
};

// Aliases for compatibility
inline constexpr HitboxBone HitboxBone_Chest  = HitboxBone::Body;
inline constexpr HitboxBone HitboxBone_Pelvis = HitboxBone::Body;
inline constexpr HitboxBone HitboxBone_LeftArm  = HitboxBone::Arms;
inline constexpr HitboxBone HitboxBone_RightArm = HitboxBone::Arms;
inline constexpr HitboxBone HitboxBone_LeftLeg  = HitboxBone::Legs;
inline constexpr HitboxBone HitboxBone_RightLeg = HitboxBone::Legs;

struct HitboxSet {
    std::array<OBB, static_cast<size_t>(HitboxBone::Count)> bones{};
};

static_assert(std::is_standard_layout_v<OBB> && std::is_trivially_copyable_v<OBB>,
              "OBB must be standard layout POD!");
static_assert(std::is_standard_layout_v<HitboxSet> && std::is_trivially_copyable_v<HitboxSet>,
              "HitboxSet must be standard layout POD!");

// -----------------------------------------------------------------------------
// Static Asserts Enforcing Cache-Line Sizing, Standard Layout, and Trivially Copyable
// -----------------------------------------------------------------------------
static_assert(sizeof(UserCommand) == 20, "UserCommand must be exactly 20 bytes for bit-packing!");
static_assert(std::is_standard_layout_v<UserCommand>, "UserCommand must be standard layout!");
static_assert(std::is_trivially_copyable_v<UserCommand>, "UserCommand must be trivially copyable!");

static_assert(sizeof(PlayerStateHot) == 64, "PlayerStateHot must be exactly 64 bytes (single L1 cache line)!");
static_assert(std::is_standard_layout_v<PlayerStateHot>, "PlayerStateHot must be standard layout!");
static_assert(std::is_trivially_copyable_v<PlayerStateHot>, "PlayerStateHot must be trivially copyable!");

static_assert(std::is_standard_layout_v<Vec2> && std::is_trivially_copyable_v<Vec2>, "Vec2 must be standard layout POD!");
static_assert(std::is_standard_layout_v<Vec3> && std::is_trivially_copyable_v<Vec3>, "Vec3 must be standard layout POD!");

} // namespace simulation
