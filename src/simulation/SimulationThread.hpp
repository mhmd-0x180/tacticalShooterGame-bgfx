#pragma once

#include <cstdint>
#include <atomic>
#include <thread>
#include <chrono>
#include "SimulationTypes.hpp"
#include "CollisionWorld.hpp"
#include "WeaponSystem.hpp"
#include "client/audio/AudioTypes.hpp"

namespace simulation {

// -----------------------------------------------------------------------------
// Published Render State Snapshot (Double-Buffered for Zero-Lock Core 0 Reads)
// -----------------------------------------------------------------------------
struct alignas(64) RenderStateSnapshot {
    PlayerStateHot playerState{};
    WeaponState    weaponState{};
    uint32_t       tick{0};
    uint8_t        _pad[64 - ((sizeof(PlayerStateHot) + sizeof(WeaponState) + sizeof(uint32_t)) % 64)]{};
};

static_assert(std::is_standard_layout_v<RenderStateSnapshot>, "RenderStateSnapshot must be standard layout");
static_assert(std::is_trivially_copyable_v<RenderStateSnapshot>, "RenderStateSnapshot must be trivially copyable");

// -----------------------------------------------------------------------------
// SimulationThread: Dedicated 128Hz Monotonic Worker Thread (Core 1)
// -----------------------------------------------------------------------------
class SimulationThread {
public:
    static constexpr size_t INPUT_QUEUE_CAPACITY = 256;

    SimulationThread() noexcept = default;
    ~SimulationThread() noexcept {
        Stop();
    }

    SimulationThread(const SimulationThread&) = delete;
    /// Optional per-tick timing callback, invoked on the sim thread after every tick.
    /// Must be lock-free and fast. Set before Start().
    using TickTimingSink = void (*)(void* context, float workUs, float latenessUs, bool overrun) noexcept;
    void SetTimingSink(TickTimingSink sink, void* context) noexcept { m_timingSink = sink; m_timingContext = context; }

    /// Starts the simulation worker loop pinned to the designated core (Core 1).
    bool Start(
        const CollisionWorld* world,
        client::audio::SpscCommandQueue<client::audio::AudioCommand, 512>* audioQueue = nullptr,
        uint32_t coreAffinity = 1
    ) noexcept;

    /// Gracefully stops the worker thread.
    void Stop() noexcept;

    /// Core 0 pushes new UserCommands from the input pump (Non-blocking, Lock-free).
    bool PushCommand(const UserCommand& cmd) noexcept {
        return m_inputQueue.Push(cmd);
    }

    /// Core 0 reads the latest published snapshot (Wait-free atomic read).
    [[nodiscard]] RenderStateSnapshot GetLatestRenderState() const noexcept {
        const uint32_t readIdx = m_activeSnapshotIndex.load(std::memory_order_acquire);
        return m_snapshots[readIdx & 1];
    }

    /// Direct state initialization (before thread Start).
    void SetInitialState(const PlayerStateHot& state, const WeaponState& weapon) noexcept {
        m_currentState = state;
        m_weaponState = weapon;
        m_snapshots[0].playerState = state;
        m_snapshots[0].weaponState = weapon;
        m_snapshots[1].playerState = state;
        m_snapshots[1].weaponState = weapon;
    }

    [[nodiscard]] bool IsRunning() const noexcept {
        return m_running.load(std::memory_order_acquire);
    }

    [[nodiscard]] uint32_t GetCurrentTick() const noexcept {
        return m_tick.load(std::memory_order_relaxed);
    }

private:
    void ThreadLoop(uint32_t coreAffinity) noexcept;

    std::atomic<bool>                      m_running{false};
    std::thread                            m_workerThread{};

    const CollisionWorld*                  m_world{nullptr};
    client::audio::SpscCommandQueue<client::audio::AudioCommand, 512>* m_audioQueue{nullptr};

    // Lock-free SPSC UserCommand Queue (Core 0 -> Core 1)
    client::audio::SpscCommandQueue<UserCommand, INPUT_QUEUE_CAPACITY> m_inputQueue{};

    // Internal simulation state (Core 1 exclusively owns this during run)
    PlayerStateHot                         m_currentState{};
    WeaponState                            m_weaponState{};
    WeaponDef                              m_weaponDef{G_WEAPON_DESERT_EAGLE};
    std::atomic<uint32_t>                  m_tick{0};

    // Double-buffered snapshot published to Core 0
    alignas(64) RenderStateSnapshot        m_snapshots[2]{};
    alignas(64) std::atomic<uint32_t>      m_activeSnapshotIndex{0};

    TickTimingSink                         m_timingSink{nullptr};
    void*                                  m_timingContext{nullptr};
};

} // namespace simulation
