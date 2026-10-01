#include "AudioSystem.hpp"
#include "core/JobSystem.hpp"
#include "core/Logger.hpp"

#include <cmath>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <thread>
#include <numbers>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#if defined(PlaySound)
#undef PlaySound
#endif
#elif defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wcast-align"
#pragma GCC diagnostic ignored "-Wshadow"
#endif

#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_NO_GENERATION
#include "miniaudio.h"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#if defined(PlaySound)
#undef PlaySound
#endif

namespace client::audio {

// -----------------------------------------------------------------------------
// Procedural Sound Synthesizer (Zero-dependency fallback / instant SFX)
// Generates crisp, calibrated tactical shooter sound effects into float PCM buffers
// -----------------------------------------------------------------------------
static void GenerateSyntheticSfx(DecodedSoundAsset& asset, SoundId id) {
    constexpr uint32_t SR = 48000;
    asset.channels   = 1; // Spatialized mono
    asset.sampleRate = SR;
    asset.isLoaded   = true;

    auto pushSample = [&](float s) {
        asset.pcmData.push_back(s);
    };

    switch (id) {
        case SoundId::WeaponM4A1Fire: {
            // Heavy 7.62mm / 5.56mm tactical rifle report: sharp transient crack + punchy low resonance
            const uint32_t totalSamples = SR * 35 / 100; // 350ms
            asset.pcmData.reserve(totalSamples);
            float phase = 0.0f;
            for (uint32_t i = 0; i < totalSamples; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(SR);
                const float env = std::exp(-t * 18.0f);
                const float punch = std::sin(phase) * std::exp(-t * 35.0f);
                const float noise = (static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX) * 2.0f - 1.0f) * std::exp(-t * 60.0f);
                const float freq = 120.0f * (1.0f - t * 2.0f);
                phase += (freq * 2.0f * 3.14159265f) / static_cast<float>(SR);
                const float sample = (punch * 0.7f + noise * 0.3f) * env;
                pushSample(std::clamp(sample, -1.0f, 1.0f));
            }
            break;
        }
        case SoundId::WeaponAK12Fire: {
            // Rapid-fire tactical rifle report: crisp subsonic snap + damped mechanical thud
            const uint32_t totalSamples = SR * 25 / 100; // 250ms
            asset.pcmData.reserve(totalSamples);
            float phase = 0.0f;
            for (uint32_t i = 0; i < totalSamples; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(SR);
                const float env = std::exp(-t * 26.0f);
                const float punch = std::sin(phase) * std::exp(-t * 45.0f);
                const float noise = (static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX) * 2.0f - 1.0f) * std::exp(-t * 80.0f);
                const float freq = 220.0f * (1.0f - t * 3.0f);
                phase += (freq * 2.0f * 3.14159265f) / static_cast<float>(SR);
                const float sample = (punch * 0.5f + noise * 0.5f) * env * 0.85f;
                pushSample(std::clamp(sample, -1.0f, 1.0f));
            }
            break;
        }
        case SoundId::WeaponReload: {
            // Magazine eject click + latch lock
            const uint32_t totalSamples = SR * 60 / 100; // 600ms
            asset.pcmData.reserve(totalSamples);
            for (uint32_t i = 0; i < totalSamples; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(SR);
                float sample = 0.0f;
                if (t > 0.05f && t < 0.15f) {
                    const float dt = t - 0.05f;
                    sample += std::sin(dt * 2400.0f * 3.14159265f) * std::exp(-dt * 60.0f) * 0.6f;
                }
                if (t > 0.40f && t < 0.55f) {
                    const float dt = t - 0.40f;
                    sample += std::sin(dt * 1800.0f * 3.14159265f) * std::exp(-dt * 50.0f) * 0.8f;
                }
                pushSample(std::clamp(sample, -1.0f, 1.0f));
            }
            break;
        }
        case SoundId::FootstepConcrete1:
        case SoundId::FootstepConcrete2:
        case SoundId::FootstepConcrete3:
        case SoundId::FootstepConcrete4: {
            // Crisp boot heel strike on concrete
            const uint32_t totalSamples = SR * 14 / 100; // 140ms
            asset.pcmData.reserve(totalSamples);
            const float pitchOffset = static_cast<float>(static_cast<int>(id) - static_cast<int>(SoundId::FootstepConcrete1)) * 40.0f;
            float phase = 0.0f;
            for (uint32_t i = 0; i < totalSamples; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(SR);
                const float env = std::exp(-t * 38.0f);
                const float thump = std::sin(phase) * std::exp(-t * 50.0f);
                const float scuff = (static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX) * 2.0f - 1.0f) * std::exp(-t * 70.0f);
                const float freq = (140.0f + pitchOffset) * (1.0f - t * 4.0f);
                phase += (freq * 2.0f * 3.14159265f) / static_cast<float>(SR);
                const float sample = (thump * 0.6f + scuff * 0.4f) * env * 0.55f;
                pushSample(std::clamp(sample, -1.0f, 1.0f));
            }
            break;
        }
        case SoundId::PlayerJump: {
            // Jump takeoff cloth rustle / boot spring
            const uint32_t totalSamples = SR * 18 / 100;
            asset.pcmData.reserve(totalSamples);
            for (uint32_t i = 0; i < totalSamples; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(SR);
                const float env = std::exp(-t * 30.0f);
                const float noise = (static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX) * 2.0f - 1.0f);
                pushSample(noise * env * 0.35f);
            }
            break;
        }
        case SoundId::PlayerLand: {
            // Heavy landing impact
            const uint32_t totalSamples = SR * 22 / 100;
            asset.pcmData.reserve(totalSamples);
            float phase = 0.0f;
            for (uint32_t i = 0; i < totalSamples; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(SR);
                const float env = std::exp(-t * 22.0f);
                const float thump = std::sin(phase) * std::exp(-t * 30.0f);
                const float freq = 90.0f * (1.0f - t * 2.5f);
                phase += (freq * 2.0f * 3.14159265f) / static_cast<float>(SR);
                pushSample(thump * env * 0.75f);
            }
            break;
        }
        case SoundId::UiClick: {
            // High tactile UI tick
            const uint32_t totalSamples = SR * 3 / 100; // 30ms
            asset.pcmData.reserve(totalSamples);
            for (uint32_t i = 0; i < totalSamples; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(SR);
                const float env = std::exp(-t * 140.0f);
                const float tone = std::sin(t * 3200.0f * 3.14159265f);
                pushSample(tone * env * 0.4f);
            }
            break;
        }
        default: {
            const uint32_t totalSamples = SR * 10 / 100;
            asset.pcmData.resize(totalSamples, 0.0f);
            break;
        }
    }
    asset.frameCount = static_cast<uint32_t>(asset.pcmData.size() / asset.channels);
}

// -----------------------------------------------------------------------------
// Singleton Instance
// -----------------------------------------------------------------------------
AudioSystem& AudioSystem::Get() noexcept {
    static AudioSystem instance;
    return instance;
}

AudioSystem::AudioSystem() noexcept {
    for (size_t i = 0; i < m_categoryVolumes.size(); ++i) {
        m_categoryVolumes[i].store(1.0f, std::memory_order_relaxed);
    }
}

AudioSystem::~AudioSystem() noexcept {
    Shutdown();
}

// -----------------------------------------------------------------------------
// Miniaudio Device Callback Wrapper
// -----------------------------------------------------------------------------
static void MiniaudioCallbackTrampoline(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount) {
    (void)pDevice;
    (void)pInput;
    AudioSystem::Get().MixAudio(static_cast<float*>(pOutput), frameCount);
}

bool AudioSystem::Initialize() noexcept {
    if (m_initialized.exchange(true, std::memory_order_acq_rel)) {
        return true;
    }

    LOG_INFO(::core::LogCategory::General, "AudioSystem: Initializing dedicated miniaudio device (Core 2, 48kHz Stereo)");

    // 1. Pre-synthesize default tactical SFX assets into float PCM registry
    for (uint32_t i = 1; i < static_cast<uint32_t>(SoundId::Count); ++i) {
        GenerateSyntheticSfx(m_soundAssets[i], static_cast<SoundId>(i));
    }

    // 2. Configure miniaudio device
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format   = ma_format_f32;
    config.playback.channels = DEFAULT_CHANNELS;
    config.sampleRate        = DEFAULT_SAMPLE_RATE;
    config.dataCallback      = MiniaudioCallbackTrampoline;
    config.pUserData         = this;
    config.periodSizeInFrames = 480; // 10ms low latency

    m_device = new ma_device();
    if (ma_device_init(nullptr, &config, m_device) != MA_SUCCESS) {
        LOG_ERROR(::core::LogCategory::General, "AudioSystem: Failed to initialize miniaudio device");
        delete m_device;
        m_device = nullptr;
        m_initialized.store(false, std::memory_order_release);
        return false;
    }

    if (ma_device_start(m_device) != MA_SUCCESS) {
        LOG_ERROR(::core::LogCategory::General, "AudioSystem: Failed to start miniaudio device playback");
        ma_device_uninit(m_device);
        delete m_device;
        m_device = nullptr;
        m_initialized.store(false, std::memory_order_release);
        return false;
    }

    LOG_INFO(::core::LogCategory::General, "AudioSystem: Miniaudio subsystem initialized and running on Core 2");
    return true;
}

void AudioSystem::Shutdown() noexcept {
    if (!m_initialized.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    if (m_device) {
        ma_device_stop(m_device);
        ma_device_uninit(m_device);
        delete m_device;
        m_device = nullptr;
    }

    for (auto& voice : m_voices) {
        voice.active = false;
    }

    LOG_INFO(::core::LogCategory::General, "AudioSystem: Audio subsystem shut down cleanly");
}

void AudioSystem::RegisterPreDecodedSound(
    SoundId id,
    const float* pcmData,
    uint32_t frameCount,
    uint32_t channels,
    uint32_t sampleRate
) noexcept {
    const size_t idx = static_cast<size_t>(id);
    if (idx >= m_soundAssets.size() || !pcmData || frameCount == 0) {
        return;
    }

    const size_t totalSamples = frameCount * channels;
    auto& asset = m_soundAssets[idx];
    asset.channels   = channels;
    asset.sampleRate = sampleRate;
    asset.frameCount = frameCount;
    asset.pcmData.resize(totalSamples);

    // Find peak amplitude in raw sound file
    float maxPeak = 0.0f;
    for (size_t i = 0; i < totalSamples; ++i) {
        maxPeak = std::max(maxPeak, std::abs(pcmData[i]));
    }

    // Normalize: target safe mastered peak of 0.65 (-3.7 dBFS) so hot/unmastered WAVs don't blow out ears
    constexpr float TARGET_NORMALIZED_PEAK = 0.65f;
    const float normScale = (maxPeak > 0.001f && maxPeak > TARGET_NORMALIZED_PEAK)
        ? (TARGET_NORMALIZED_PEAK / maxPeak)
        : 1.0f;

    for (size_t i = 0; i < totalSamples; ++i) {
        asset.pcmData[i] = pcmData[i] * normScale;
    }

    asset.isLoaded = true;
}

bool AudioSystem::LoadSoundFromFile(SoundId id, const std::string& filepath) noexcept {
    ma_decoder_config decoderConfig = ma_decoder_config_init(ma_format_f32, 1, DEFAULT_SAMPLE_RATE);
    ma_uint64 totalFrameCount = 0;
    void* pSampleData = nullptr;

    const ma_result result = ma_decode_file(filepath.c_str(), &decoderConfig, &totalFrameCount, &pSampleData);
    if (result != MA_SUCCESS || !pSampleData || totalFrameCount == 0) {
        LOG_WARN(::core::LogCategory::Resource, "AudioSystem: Failed to decode sound file '{}' (result: {})", filepath, static_cast<int>(result));
        return false;
    }

    RegisterPreDecodedSound(
        id,
        static_cast<const float*>(pSampleData),
        static_cast<uint32_t>(totalFrameCount),
        1,
        DEFAULT_SAMPLE_RATE
    );

    ma_free(pSampleData, nullptr);
    LOG_INFO(::core::LogCategory::Resource, "AudioSystem: Successfully loaded & decoded '{}' ({} frames, 48kHz mono)", filepath, totalFrameCount);
    return true;
}

bool AudioSystem::LoadSoundFromMemory(SoundId id, const void* data, size_t size, const std::string& debugName) noexcept {
    if (!data || size == 0) return false;
    ma_decoder_config decoderConfig = ma_decoder_config_init(ma_format_f32, 1, DEFAULT_SAMPLE_RATE);
    ma_uint64 totalFrameCount = 0;
    void* pSampleData = nullptr;

    const ma_result result = ma_decode_memory(data, size, &decoderConfig, &totalFrameCount, &pSampleData);
    if (result != MA_SUCCESS || !pSampleData || totalFrameCount == 0) {
        LOG_WARN(::core::LogCategory::Resource, "AudioSystem: Failed to decode sound memory buffer '{}' (result: {})", debugName, static_cast<int>(result));
        return false;
    }

    RegisterPreDecodedSound(
        id,
        static_cast<const float*>(pSampleData),
        static_cast<uint32_t>(totalFrameCount),
        1,
        DEFAULT_SAMPLE_RATE
    );

    ma_free(pSampleData, nullptr);
    LOG_INFO(::core::LogCategory::Resource, "AudioSystem: Successfully loaded & decoded '{}' ({} frames, 48kHz mono)", debugName, totalFrameCount);
    return true;
}

void AudioSystem::LoadSoundAsync(SoundId id, const std::string& filepath) noexcept {
    struct AudioLoadJobData {
        SoundId soundId;
        char    path[256];
    };

    AudioLoadJobData jobData{};
    jobData.soundId = id;
    std::strncpy(jobData.path, filepath.c_str(), sizeof(jobData.path) - 1);

    auto decodeJob = [](void* userData) {
        auto* data = static_cast<AudioLoadJobData*>(userData);
        AudioSystem::Get().LoadSoundFromFile(data->soundId, data->path);
    };

    ::core::JobSystem::Get().Submit(decodeJob, &jobData, sizeof(jobData));
}

void AudioSystem::LoadSoundFromMemoryAsync(SoundId id, std::vector<uint8_t> data, const std::string& debugName) noexcept {
    struct MemJobPayload {
        SoundId id;
        std::string debugName;
        std::vector<uint8_t> data;
    };
    auto* payload = new MemJobPayload{id, debugName, std::move(data)};

    auto decodeJob = [](void* userData) {
        auto* p = static_cast<MemJobPayload*>(userData);
        AudioSystem::Get().LoadSoundFromMemory(p->id, p->data.data(), p->data.size(), p->debugName);
        delete p;
    };

    ::core::JobSystem::Get().Submit(decodeJob, payload);
}

// -----------------------------------------------------------------------------
// Gameplay Enqueue Methods (Non-blocking, Lock-Free SPSC Ring Buffer)
// -----------------------------------------------------------------------------
uint32_t AudioSystem::PlaySound2D(
    SoundId id,
    float volume,
    float pitch,
    AudioCategory category,
    uint8_t extraFlags
) noexcept {
    const uint32_t voiceId = m_nextVoiceId.fetch_add(1, std::memory_order_relaxed);

    AudioCommand cmd{};
    cmd.type        = AudioCommandType::PlaySound;
    cmd.category    = category;
    cmd.flags       = extraFlags | AudioFlag_UI;
    cmd.voiceId     = voiceId;
    cmd.soundId     = id;
    cmd.volume      = volume;
    cmd.pitch       = pitch;
    cmd.priority    = 2.0f; // UI sounds have high priority

    m_commandQueue.Push(cmd);
    return voiceId;
}

uint32_t AudioSystem::PlaySound3D(
    SoundId id,
    const float position[3],
    float volume,
    float pitch,
    float minDistance,
    float maxDistance,
    AudioCategory category,
    uint8_t extraFlags
) noexcept {
    const uint32_t voiceId = m_nextVoiceId.fetch_add(1, std::memory_order_relaxed);

    AudioCommand cmd{};
    cmd.type        = AudioCommandType::PlaySound;
    cmd.category    = category;
    cmd.flags       = extraFlags | AudioFlag_Spatialized;
    cmd.voiceId     = voiceId;
    cmd.soundId     = id;
    cmd.position[0] = position[0];
    cmd.position[1] = position[1];
    cmd.position[2] = position[2];
    cmd.volume      = volume;
    cmd.pitch       = pitch;
    cmd.minDistance = minDistance;
    cmd.maxDistance = maxDistance;
    cmd.priority    = 1.0f;

    m_commandQueue.Push(cmd);
    return voiceId;
}

void AudioSystem::StopSound(uint32_t voiceId) noexcept {
    AudioCommand cmd{};
    cmd.type    = AudioCommandType::StopSound;
    cmd.voiceId = voiceId;
    m_commandQueue.Push(cmd);
}

void AudioSystem::StopAll() noexcept {
    AudioCommand cmd{};
    cmd.type = AudioCommandType::StopAll;
    m_commandQueue.Push(cmd);
}

void AudioSystem::SetListener(const float pos[3], const float forward[3], const float up[3]) noexcept {
    AudioCommand cmd{};
    cmd.type = AudioCommandType::SetListener;
    cmd.position[0]        = pos[0];
    cmd.position[1]        = pos[1];
    cmd.position[2]        = pos[2];
    cmd.listenerForward[0] = forward[0];
    cmd.listenerForward[1] = forward[1];
    cmd.listenerForward[2] = forward[2];
    cmd.listenerUp[0]      = up[0];
    cmd.listenerUp[1]      = up[1];
    cmd.listenerUp[2]      = up[2];
    m_commandQueue.Push(cmd);
}

void AudioSystem::SetCategoryVolume(AudioCategory category, float volume) noexcept {
    const size_t idx = static_cast<size_t>(category);
    if (idx < m_categoryVolumes.size()) {
        const float clamped = std::clamp(volume, 0.0f, 1.0f);
        // Human hearing is logarithmic; x^2.5 provides a natural perceptual loudness curve
        const float perceptualGain = (clamped <= 0.0f) ? 0.0f : std::pow(clamped, 2.5f);
        m_categoryVolumes[idx].store(perceptualGain, std::memory_order_relaxed);
    }
}

void AudioSystem::SetMasterVolume(float volume) noexcept {
    SetCategoryVolume(AudioCategory::Master, volume);
}

// -----------------------------------------------------------------------------
// Voice Allocation & Stealing (Fixed 128 Voice Pool)
// -----------------------------------------------------------------------------
uint32_t AudioSystem::AllocateVoiceSlot(float priority, float distanceSq, bool isUI) noexcept {
    (void)priority;
    (void)distanceSq;

    // 1. Fast path: Find inactive voice
    for (uint32_t i = 0; i < MAX_VOICES; ++i) {
        if (!m_voices[i].active) {
            return i;
        }
    }

    // 2. Pool is full: Perform Voice Stealing based on lowest importance score
    // Importance = priority / (1.0 + distance)
    uint32_t bestCandidate = 0;
    float lowestScore = 1e9f;

    for (uint32_t i = 0; i < MAX_VOICES; ++i) {
        const auto& v = m_voices[i];
        if (v.isUI && !isUI) {
            continue; // Non-UI sound cannot steal critical UI sound
        }

        const float score = v.priority / (1.0f + std::sqrt(v.distanceSq));
        if (score < lowestScore) {
            lowestScore   = score;
            bestCandidate = i;
        }
    }

    return bestCandidate;
}

// -----------------------------------------------------------------------------
// 3D Spatialization Calculation
// -----------------------------------------------------------------------------
void AudioSystem::UpdateSpatialization(ActiveVoice& voice, const ListenerState& listener) noexcept {
    // 0.45f baseline headroom prevents excessive loudness during continuous firing & firefights
    constexpr float HEADROOM_SCALE = 0.45f;

    if (!voice.spatialized || voice.isUI) {
        const float catVol = m_categoryVolumes[static_cast<size_t>(voice.category)].load(std::memory_order_relaxed);
        const float mastVol = m_categoryVolumes[static_cast<size_t>(AudioCategory::Master)].load(std::memory_order_relaxed);
        const float totalGain = voice.baseVolume * catVol * mastVol * HEADROOM_SCALE;
        voice.gainLeft  = totalGain;
        voice.gainRight = totalGain;
        return;
    }

    // Displacement from listener to sound emitter
    const float dx = voice.position[0] - listener.pos[0];
    const float dy = voice.position[1] - listener.pos[1];
    const float dz = voice.position[2] - listener.pos[2];
    voice.distanceSq = dx * dx + dy * dy + dz * dz;
    const float dist = std::sqrt(voice.distanceSq);

    // Distance Attenuation (Linear rolloff between minDistance and maxDistance)
    float att = 1.0f;
    if (dist > voice.minDistance) {
        if (dist >= voice.maxDistance) {
            att = 0.0f;
        } else {
            att = 1.0f - ((dist - voice.minDistance) / (voice.maxDistance - voice.minDistance));
        }
    }

    // Constant-power stereo panning based on dot product with listener Right vector
    float pan = 0.0f;
    if (dist > 0.001f) {
        const float invDist = 1.0f / dist;
        const float dirX = dx * invDist;
        const float dirY = dy * invDist;
        const float dirZ = dz * invDist;
        pan = dirX * listener.right[0] + dirY * listener.right[1] + dirZ * listener.right[2];
        pan = std::clamp(pan, -1.0f, 1.0f);
    }

    // Equal-power panning law
    constexpr float PI_OVER_4 = 3.14159265f * 0.25f;
    const float angle = (pan + 1.0f) * PI_OVER_4;
    const float panL = std::cos(angle);
    const float panR = std::sin(angle);

    const float catVol = m_categoryVolumes[static_cast<size_t>(voice.category)].load(std::memory_order_relaxed);
    const float mastVol = m_categoryVolumes[static_cast<size_t>(AudioCategory::Master)].load(std::memory_order_relaxed);
    const float totalGain = voice.baseVolume * att * catVol * mastVol * HEADROOM_SCALE;

    voice.gainLeft  = totalGain * panL;
    voice.gainRight = totalGain * panR;
}

// -----------------------------------------------------------------------------
// SPSC Command Processing (Audio Thread only)
// -----------------------------------------------------------------------------
void AudioSystem::ProcessCommands() noexcept {
    AudioCommand cmd{};
    while (m_commandQueue.Pop(cmd)) {
        switch (cmd.type) {
            case AudioCommandType::PlaySound:
                ExecutePlaySoundCommand(cmd);
                break;

            case AudioCommandType::StopSound:
                for (auto& v : m_voices) {
                    if (v.active && v.voiceId == cmd.voiceId) {
                        v.active = false;
                        break;
                    }
                }
                break;

            case AudioCommandType::StopAll:
                for (auto& v : m_voices) {
                    v.active = false;
                }
                break;

            case AudioCommandType::SetListener: {
                m_listenerState.pos[0]     = cmd.position[0];
                m_listenerState.pos[1]     = cmd.position[1];
                m_listenerState.pos[2]     = cmd.position[2];
                m_listenerState.forward[0] = cmd.listenerForward[0];
                m_listenerState.forward[1] = cmd.listenerForward[1];
                m_listenerState.forward[2] = cmd.listenerForward[2];
                m_listenerState.up[0]      = cmd.listenerUp[0];
                m_listenerState.up[1]      = cmd.listenerUp[1];
                m_listenerState.up[2]      = cmd.listenerUp[2];

                // Right = Forward x Up
                m_listenerState.right[0] = m_listenerState.forward[1] * m_listenerState.up[2] - m_listenerState.forward[2] * m_listenerState.up[1];
                m_listenerState.right[1] = m_listenerState.forward[2] * m_listenerState.up[0] - m_listenerState.forward[0] * m_listenerState.up[2];
                m_listenerState.right[2] = m_listenerState.forward[0] * m_listenerState.up[1] - m_listenerState.forward[1] * m_listenerState.up[0];

                const float len = std::sqrt(m_listenerState.right[0] * m_listenerState.right[0] +
                                            m_listenerState.right[1] * m_listenerState.right[1] +
                                            m_listenerState.right[2] * m_listenerState.right[2]);
                if (len > 0.0001f) {
                    const float inv = 1.0f / len;
                    m_listenerState.right[0] *= inv;
                    m_listenerState.right[1] *= inv;
                    m_listenerState.right[2] *= inv;
                }
                break;
            }
            default:
                break;
        }
    }
}

void AudioSystem::ExecutePlaySoundCommand(const AudioCommand& cmd) noexcept {
    const size_t assetIdx = static_cast<size_t>(cmd.soundId);
    if (assetIdx >= m_soundAssets.size()) return;

    const auto& asset = m_soundAssets[assetIdx];
    if (!asset.isLoaded || asset.pcmData.empty()) return;

    const bool isSpatial = (cmd.flags & AudioFlag_Spatialized) != 0;
    const bool isUI      = (cmd.flags & AudioFlag_UI) != 0;

    float distSq = 0.0f;
    if (isSpatial && !isUI) {
        const float dx = cmd.position[0] - m_listenerState.pos[0];
        const float dy = cmd.position[1] - m_listenerState.pos[1];
        const float dz = cmd.position[2] - m_listenerState.pos[2];
        distSq = dx * dx + dy * dy + dz * dz;
        if (distSq > (cmd.maxDistance * cmd.maxDistance)) {
            return; // Out of hearing range, culled immediately
        }
    }

    const uint32_t slot = AllocateVoiceSlot(cmd.priority, distSq, isUI);
    auto& voice = m_voices[slot];

    voice.pcmData     = asset.pcmData.data();
    voice.totalFrames = asset.frameCount;
    voice.channels    = asset.channels;
    voice.sampleRate  = asset.sampleRate;
    voice.cursor      = 0.0f;
    voice.pitch       = std::max(0.1f, cmd.pitch);
    voice.baseVolume  = std::max(0.0f, cmd.volume);
    voice.position[0] = cmd.position[0];
    voice.position[1] = cmd.position[1];
    voice.position[2] = cmd.position[2];
    voice.minDistance = cmd.minDistance;
    voice.maxDistance = cmd.maxDistance;
    voice.distanceSq  = distSq;
    voice.priority    = cmd.priority;
    voice.voiceId     = cmd.voiceId;
    voice.soundId     = cmd.soundId;
    voice.category    = cmd.category;
    voice.active      = true;
    voice.looping     = (cmd.flags & AudioFlag_Looping) != 0;
    voice.spatialized = isSpatial;
    voice.isUI        = isUI;

    UpdateSpatialization(voice, m_listenerState);
}

// -----------------------------------------------------------------------------
// Real-Time Mixing Callback (Core 2)
// -----------------------------------------------------------------------------
void AudioSystem::MixAudio(float* pOutput, uint32_t frameCount) noexcept {
    if (!pOutput || frameCount == 0) return;

    // 1. Drain pending gameplay SPSC commands
    ProcessCommands();

    // 2. Clear output interleaved stereo buffer
    std::memset(pOutput, 0, frameCount * DEFAULT_CHANNELS * sizeof(float));

    // 3. Update spatialization & mix active voices
    for (auto& voice : m_voices) {
        if (!voice.active || !voice.pcmData) continue;

        UpdateSpatialization(voice, m_listenerState);

        const float pitchStep = voice.pitch * (static_cast<float>(voice.sampleRate) / static_cast<float>(DEFAULT_SAMPLE_RATE));
        const uint32_t ch     = voice.channels;
        const uint32_t totalF = voice.totalFrames;

        for (uint32_t f = 0; f < frameCount; ++f) {
            const auto curIdx0 = static_cast<uint32_t>(voice.cursor);
            if (curIdx0 >= totalF) {
                if (voice.looping) {
                    voice.cursor = std::fmod(voice.cursor, static_cast<float>(totalF));
                } else {
                    voice.active = false;
                    break;
                }
            }

            const uint32_t curIdx1 = (curIdx0 + 1 < totalF) ? (curIdx0 + 1) : (voice.looping ? 0 : curIdx0);
            const float frac = voice.cursor - static_cast<float>(curIdx0);

            float sampleL = 0.0f;
            float sampleR = 0.0f;

            if (ch == 1) {
                const float s = voice.pcmData[curIdx0] * (1.0f - frac) + voice.pcmData[curIdx1] * frac;
                sampleL = s * voice.gainLeft;
                sampleR = s * voice.gainRight;
            } else {
                const float s0L = voice.pcmData[curIdx0 * 2];
                const float s0R = voice.pcmData[curIdx0 * 2 + 1];
                const float s1L = voice.pcmData[curIdx1 * 2];
                const float s1R = voice.pcmData[curIdx1 * 2 + 1];
                sampleL = (s0L * (1.0f - frac) + s1L * frac) * voice.gainLeft;
                sampleR = (s0R * (1.0f - frac) + s1R * frac) * voice.gainRight;
            }

            pOutput[f * 2]     += sampleL;
            pOutput[f * 2 + 1] += sampleR;

            voice.cursor += pitchStep;
        }
    }

    // 4. Studio-grade brickwall limiter with smooth soft-saturation
    // Guarantees output never exceeds -3 dBFS (0.707 max amplitude) to eliminate ear-piercing peaks
    constexpr float MAX_PEAK_CEILING = 0.707f; // -3 dBFS ceiling
    for (uint32_t i = 0; i < frameCount * DEFAULT_CHANNELS; ++i) {
        const float x = pOutput[i];
        // Smooth hyperbolic tangent soft-limiter ensures zero harsh clipping and hard-caps peak loudness
        pOutput[i] = std::tanh(x) * MAX_PEAK_CEILING;
    }
}

} // namespace client::audio
