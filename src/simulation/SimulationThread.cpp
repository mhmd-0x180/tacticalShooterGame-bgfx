#include "SimulationThread.hpp"
#include "PlayerController.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#if defined(PlaySound)
#undef PlaySound
#endif
#elif defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

namespace simulation {

bool SimulationThread::Start(
    const CollisionWorld* world,
    client::audio::SpscCommandQueue<client::audio::AudioCommand, 512>* audioQueue,
    uint32_t coreAffinity
) noexcept {
    if (m_running.load(std::memory_order_relaxed)) {
        return false;
    }

    m_world = world;
    m_audioQueue = audioQueue;
    m_running.store(true, std::memory_order_release);

    m_workerThread = std::thread(&SimulationThread::ThreadLoop, this, coreAffinity);
    return true;
}

void SimulationThread::Stop() noexcept {
    if (!m_running.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    if (m_workerThread.joinable()) {
        m_workerThread.join();
    }
}

void SimulationThread::ThreadLoop(uint32_t coreAffinity) noexcept {
    // -------------------------------------------------------------------------
    // Set Thread Affinity (Core 1)
    // -------------------------------------------------------------------------
#if defined(_WIN32)
    const DWORD_PTR mask = static_cast<DWORD_PTR>(1ULL << coreAffinity);
    SetThreadAffinityMask(GetCurrentThread(), mask);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
#elif defined(__linux__)
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(static_cast<int>(coreAffinity), &cpuset);
    pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset);
#endif

    // -------------------------------------------------------------------------
    // High-Resolution Waitable Timer (Windows 10 1803+)
    // -------------------------------------------------------------------------
#if defined(_WIN32)
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
    HANDLE waitableTimer = CreateWaitableTimerExW(
        nullptr,
        nullptr,
        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
        TIMER_ALL_ACCESS
    );
    if (!waitableTimer) {
        waitableTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }
#endif

    using Clock = std::chrono::steady_clock;
    constexpr auto TICK_INTERVAL = std::chrono::nanoseconds(7812500); // 7.8125 ms (128 Hz)

    auto nextTickTime = Clock::now();
    UserCommand lastCmd{};

    while (m_running.load(std::memory_order_relaxed)) {
        // At loop top nextTickTime is this tick's scheduled start, so this measures scheduler starvation.
        const auto  tickStart  = Clock::now();
        const float latenessUs = std::chrono::duration<float, std::micro>(tickStart - nextTickTime).count();

        // 1. Drain pending UserCommands from Core 0
        UserCommand cmd{};
        bool hasNewCmd = false;
        while (m_inputQueue.Pop(cmd)) {
            lastCmd = cmd;
            hasNewCmd = true;
        }

        // Increment tick counter
        const uint32_t currentTick = m_tick.fetch_add(1, std::memory_order_relaxed);
        lastCmd.clientTick = currentTick;

        // 2. Step deterministic player physics & kinematics (zero heap allocation)
        if (m_world) {
            m_currentState = StepPlayer(m_currentState, lastCmd, *m_world, TICK_DELTA);
        }

        // 3. Step weapon simulation & fire logic
        if (hasNewCmd) {
            const FireResult fireRes = StepWeapon(
                m_weaponState,
                m_weaponDef,
                lastCmd,
                m_currentState,
                currentTick
            );

            if (fireRes.didFire) {
                m_currentState.recoilPitch += fireRes.recoilPitchDelta;
                m_currentState.recoilYaw   += fireRes.recoilYawDelta;

                // If audio queue is attached, post audio event
                if (m_audioQueue) {
                    client::audio::AudioCommand audioCmd{};
                    audioCmd.type = client::audio::AudioCommandType::PlaySound;
                    audioCmd.soundId = client::audio::SoundId::WeaponVandalFire;
                    audioCmd.flags = client::audio::AudioFlag_UI; // Direct 2D for local player
                    audioCmd.volume = 1.0f;
                    audioCmd.pitch = 1.0f;
                    m_audioQueue->Push(audioCmd);
                }
            }

            ApplyRecoilRecovery(
                m_currentState,
                m_weaponState,
                m_weaponDef,
                currentTick,
                TICK_DELTA
            );
        }

        // 4. Publish snapshot to Core 0 (Double-buffering)
        const uint32_t activeIdx = m_activeSnapshotIndex.load(std::memory_order_relaxed);
        const uint32_t nextWriteIdx = (activeIdx + 1) & 1;

        m_snapshots[nextWriteIdx].playerState = m_currentState;
        m_snapshots[nextWriteIdx].weaponState = m_weaponState;
        m_snapshots[nextWriteIdx].tick = currentTick;

        m_activeSnapshotIndex.store(nextWriteIdx, std::memory_order_release);

        // 5. High-precision 128Hz sleep / spin alignment
        nextTickTime += TICK_INTERVAL;
        const auto now = Clock::now();
        if (m_timingSink) {
            m_timingSink(m_timingContext,
                         std::chrono::duration<float, std::micro>(now - tickStart).count(),  // work only, before sleeping
                         latenessUs,
                         now >= nextTickTime);                                               // missed deadline
        }
        if (now < nextTickTime) {
            const auto sleepDuration = nextTickTime - now;
            // Coarse sleep leaves 1ms head room for final high-frequency spin
            if (sleepDuration > std::chrono::milliseconds(1)) {
#if defined(_WIN32)
                if (waitableTimer) {
                    const auto coarseSleepNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                        sleepDuration - std::chrono::milliseconds(1)
                    ).count();
                    // Negative value represents relative time in 100-nanosecond units
                    LARGE_INTEGER dueTime;
                    dueTime.QuadPart = -static_cast<LONGLONG>(coarseSleepNs / 100);
                    if (SetWaitableTimer(waitableTimer, &dueTime, 0, nullptr, nullptr, FALSE)) {
                        WaitForSingleObject(waitableTimer, INFINITE);
                    } else {
                        std::this_thread::sleep_for(sleepDuration - std::chrono::milliseconds(1));
                    }
                } else {
                    std::this_thread::sleep_for(sleepDuration - std::chrono::milliseconds(1));
                }
#else
                std::this_thread::sleep_for(sleepDuration - std::chrono::milliseconds(1));
#endif
            }
            // Busy-spin for sub-millisecond precision
            while (Clock::now() < nextTickTime) {
#if defined(_MSC_VER) || defined(__x86_64__) || defined(_M_X64)
                _mm_pause();
#endif
            }
        } else {
            // Bounded backlog: allow catching up on minor delays (up to 4 ticks / ~31ms)
            // If the delay is catastrophic (> 4 ticks), resync nextTickTime to now
            constexpr auto MAX_BACKLOG = TICK_INTERVAL * 4;
            if (now - nextTickTime > MAX_BACKLOG) {
                nextTickTime = now;
            }
        }
    }

#if defined(_WIN32)
    if (waitableTimer) {
        CloseHandle(waitableTimer);
    }
#endif
}

} // namespace simulation
