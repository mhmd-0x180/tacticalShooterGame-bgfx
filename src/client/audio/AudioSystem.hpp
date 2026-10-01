#pragma once

#include "AudioTypes.hpp"
#include <string>
#include <vector>
#include <array>
#include <atomic>

// Forward declaration for miniaudio types to avoid leaking C audio driver headers into engine headers
struct ma_device;
struct ma_context;

namespace client::audio {

// -----------------------------------------------------------------------------
// Pre-Decoded PCM Sound Asset Data
// -----------------------------------------------------------------------------
struct DecodedSoundAsset {
    std::vector<float> pcmData{};    // 32-bit floating point interleaved PCM
    uint32_t           frameCount{0};
    uint32_t           channels{1};
    uint32_t           sampleRate{48000};
    bool               isLoaded{false};
};

// -----------------------------------------------------------------------------
// Active Mixing Voice (Fixed Pool, 128 Max)
// -----------------------------------------------------------------------------
struct alignas(16) ActiveVoice {
    const float*  pcmData{nullptr}; // Pointer to pre-decoded PCM payload (never allocated during mix)
    uint32_t      totalFrames{0};
    uint32_t      channels{1};
    uint32_t      sampleRate{48000};

    float         cursor{0.0f};     // Fractional frame position for resampling / pitch
    float         pitch{1.0f};
    float         baseVolume{1.0f};
    float         gainLeft{1.0f};
    float         gainRight{1.0f};

    float         position[3]{0.0f, 0.0f, 0.0f};
    float         minDistance{1.0f};
    float         maxDistance{35.0f};
    float         distanceSq{0.0f};
    float         priority{1.0f};

    uint32_t      voiceId{0};
    SoundId       soundId{SoundId::None};
    AudioCategory category{AudioCategory::SFX};

    bool          active{false};
    bool          looping{false};
    bool          spatialized{false};
    bool          isUI{false};
};

// -----------------------------------------------------------------------------
// Double-Buffered Listener State
// -----------------------------------------------------------------------------
struct alignas(16) ListenerState {
    float pos[3]{0.0f, 0.0f, 0.0f};
    float forward[3]{0.0f, 1.0f, 0.0f};
    float up[3]{0.0f, 0.0f, 1.0f};
    float right[3]{1.0f, 0.0f, 0.0f};
};

// -----------------------------------------------------------------------------
// Audio System Core Class
// -----------------------------------------------------------------------------
class AudioSystem {
public:
    static constexpr size_t   MAX_VOICES       = 128;
    static constexpr uint32_t DEFAULT_CHANNELS = 2;
    static constexpr uint32_t DEFAULT_SAMPLE_RATE = 48000;

    static AudioSystem& Get() noexcept;

    AudioSystem() noexcept;
    ~AudioSystem() noexcept;

    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    /// Initializes miniaudio device with dedicated real-time audio thread pinned to Core 2.
    bool Initialize() noexcept;

    /// Shuts down audio device and joins worker threads.
    void Shutdown() noexcept;

    /// Pre-registers raw pre-decoded PCM data for immediate playback.
    void RegisterPreDecodedSound(
        SoundId id,
        const float* pcmData,
        uint32_t frameCount,
        uint32_t channels = 1,
        uint32_t sampleRate = 48000
    ) noexcept;

    /// Loads & decodes an audio file (MP3, WAV, FLAC) synchronously.
    bool LoadSoundFromFile(SoundId id, const std::string& filepath) noexcept;

    /// Loads & decodes audio data from memory buffer synchronously.
    bool LoadSoundFromMemory(SoundId id, const void* data, size_t size, const std::string& debugName = "") noexcept;

    /// Asynchronously loads & decodes a sound file using the Job System (Core 3..N).
    void LoadSoundAsync(SoundId id, const std::string& filepath) noexcept;

    /// Asynchronously loads & decodes sound data from memory buffer.
    void LoadSoundFromMemoryAsync(SoundId id, std::vector<uint8_t> data, const std::string& debugName = "") noexcept;

    // -------------------------------------------------------------------------
    // Gameplay / Sim Thread Enqueue APIs (Lock-Free SPSC Ring Buffer, Zero Alloc)
    // -------------------------------------------------------------------------

    /// Enqueues 2D non-spatialized sound (UI, HUD feedback).
    uint32_t PlaySound2D(
        SoundId id,
        float volume = 1.0f,
        float pitch = 1.0f,
        AudioCategory category = AudioCategory::SFX,
        uint8_t extraFlags = 0
    ) noexcept;

    /// Enqueues 3D spatialized sound (Weapons, footsteps, impacts, world effects).
    uint32_t PlaySound3D(
        SoundId id,
        const float position[3],
        float volume = 1.0f,
        float pitch = 1.0f,
        float minDistance = 1.0f,
        float maxDistance = 35.0f,
        AudioCategory category = AudioCategory::SFX,
        uint8_t extraFlags = 0
    ) noexcept;

    /// Stops specific active voice.
    void StopSound(uint32_t voiceId) noexcept;

    /// Stops all currently active sounds.
    void StopAll() noexcept;

    /// Updates listener camera position and orientation vectors.
    void SetListener(const float pos[3], const float forward[3], const float up[3]) noexcept;

    /// Sets category volume multiplier [0.0 .. 1.0].
    void SetCategoryVolume(AudioCategory category, float volume) noexcept;

    /// Sets global master volume multiplier [0.0 .. 1.0].
    void SetMasterVolume(float volume) noexcept;

    [[nodiscard]] SpscCommandQueue<AudioCommand, 512>& GetCommandQueue() noexcept {
        return m_commandQueue;
    }

    [[nodiscard]] bool IsInitialized() const noexcept {
        return m_initialized.load(std::memory_order_acquire);
    }

    // -------------------------------------------------------------------------
    // Real-Time Audio Callback (Runs strictly on Core 2 miniaudio thread)
    // -------------------------------------------------------------------------
    void MixAudio(float* pOutput, uint32_t frameCount) noexcept;

private:
    void ProcessCommands() noexcept;
    void ExecutePlaySoundCommand(const AudioCommand& cmd) noexcept;
    uint32_t AllocateVoiceSlot(float priority, float distanceSq, bool isUI) noexcept;
    void UpdateSpatialization(ActiveVoice& voice, const ListenerState& listener) noexcept;

private:
    std::atomic<bool>                      m_initialized{false};
    ma_device*                             m_device{nullptr};

    // SPSC Command Ring Buffer (Gameplay -> Audio Thread)
    alignas(64) SpscCommandQueue<AudioCommand, 512> m_commandQueue;

    // Pre-allocated Voice Pool (Max 128)
    alignas(64) std::array<ActiveVoice, MAX_VOICES> m_voices{};
    std::atomic<uint32_t>                  m_nextVoiceId{1};

    // Pre-decoded Sound Asset Registry
    std::array<DecodedSoundAsset, static_cast<size_t>(SoundId::Count)> m_soundAssets{};

    // Category Volume Modifiers
    alignas(16) std::array<std::atomic<float>, static_cast<size_t>(AudioCategory::Count)> m_categoryVolumes{};

    // Listener State (Double-buffered or updated via SPSC commands)
    alignas(16) ListenerState              m_listenerState{};
};

} // namespace client::audio
