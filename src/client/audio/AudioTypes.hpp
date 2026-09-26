#pragma once

#include <cstdint>
#include <cstddef>
#include <type_traits>
#include <atomic>

#if defined(PlaySound)
#undef PlaySound
#endif

namespace client::audio {

// -----------------------------------------------------------------------------
// Sound IDs & Categories
// -----------------------------------------------------------------------------
enum class SoundId : uint32_t {
    None = 0,
    WeaponVandalFire,
    WeaponPhantomFire,
    Gunshot22LR,
    Gunshot556,
    Gunshot762x39,
    Gunshot762x54r,
    WeaponReload,
    WeaponEquip,
    FootstepConcrete1,
    FootstepConcrete2,
    FootstepConcrete3,
    FootstepConcrete4,
    PlayerJump,
    PlayerLand,
    PlayerDamage,
    BulletImpactConcrete,
    BulletImpactMetal,
    BulletImpactBody,
    UiClick,
    Count
};

enum class AudioCategory : uint8_t {
    Master = 0,
    SFX,
    Weapon,
    Footstep,
    UI,
    Ambient,
    Count
};

enum AudioFlags : uint8_t {
    AudioFlag_None        = 0,
    AudioFlag_Spatialized = 1 << 0,
    AudioFlag_Looping     = 1 << 1,
    AudioFlag_UI          = 1 << 2, // UI / 2D bypasses 3D spatialization
};

enum class AudioCommandType : uint8_t {
    None = 0,
    PlaySound,
    StopSound,
    StopAll,
    SetListener,
    SetMasterVolume,
    SetCategoryVolume
};

// -----------------------------------------------------------------------------
// POD Audio Command (Crosses Gameplay/Sim -> Audio Thread via Lock-Free Ring Buffer)
// -----------------------------------------------------------------------------
struct alignas(16) AudioCommand {
    AudioCommandType type{AudioCommandType::None};
    AudioCategory    category{AudioCategory::SFX};
    uint8_t          flags{AudioFlag_None};
    uint8_t          pad0{0};

    uint32_t         voiceId{0};
    SoundId          soundId{SoundId::None};

    float            position[3]{0.0f, 0.0f, 0.0f};
    float            volume{1.0f};
    float            pitch{1.0f};
    float            minDistance{1.0f};
    float            maxDistance{35.0f};
    float            priority{1.0f};

    // For SetListener command (Forward and Up orientation vectors)
    float            listenerForward[3]{0.0f, 1.0f, 0.0f};
    float            listenerUp[3]{0.0f, 0.0f, 1.0f};
};

static_assert(std::is_standard_layout_v<AudioCommand>, "AudioCommand must be standard layout");
static_assert(std::is_trivially_copyable_v<AudioCommand>, "AudioCommand must be trivially copyable");
static_assert(sizeof(AudioCommand) % 16 == 0, "AudioCommand must be 16-byte aligned");

// -----------------------------------------------------------------------------
// Lock-Free SPSC Command Ring Buffer
// -----------------------------------------------------------------------------
template <typename T, size_t Capacity = 512>
class SpscCommandQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be power of 2");
    static_assert(std::is_standard_layout_v<T>, "T must be standard layout");
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");

    alignas(64) T                   m_buffer[Capacity];
    alignas(64) std::atomic<size_t> m_head{0}; // Enqueue pos (Single Producer - Gameplay/Sim/Render)
    alignas(64) std::atomic<size_t> m_tail{0}; // Dequeue pos (Single Consumer - Audio Thread Mix Callback)

public:
    constexpr SpscCommandQueue() noexcept = default;

    /// Producer Push (Non-blocking, Lock-Free, zero allocation)
    bool Push(const T& item) noexcept {
        const size_t head = m_head.load(std::memory_order_relaxed);
        const size_t tail = m_tail.load(std::memory_order_acquire);
        if ((head - tail) >= Capacity) {
            return false; // Queue is full, drop command, never block
        }
        m_buffer[head & (Capacity - 1)] = item;
        m_head.store(head + 1, std::memory_order_release);
        return true;
    }

    /// Consumer Pop (Called exclusively at the start of Audio Thread Mix Callback)
    bool Pop(T& outItem) noexcept {
        const size_t tail = m_tail.load(std::memory_order_relaxed);
        const size_t head = m_head.load(std::memory_order_acquire);
        if (tail == head) {
            return false; // Empty
        }
        outItem = m_buffer[tail & (Capacity - 1)];
        m_tail.store(tail + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool Empty() const noexcept {
        const size_t tail = m_tail.load(std::memory_order_relaxed);
        const size_t head = m_head.load(std::memory_order_acquire);
        return tail == head;
    }
};

} // namespace client::audio
