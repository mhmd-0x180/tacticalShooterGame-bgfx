#include "JobSystem.hpp"
#include "Logger.hpp"

#include <thread>
#include <vector>
#include <algorithm>
#include <cassert>
#include <chrono>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

#ifndef CPU_PAUSE
#if defined(_MSC_VER) || defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#define CPU_PAUSE() _mm_pause()
#else
#define CPU_PAUSE() std::this_thread::yield()
#endif
#endif

namespace core {

struct JobSystem::WorkerThreadData {
    std::vector<std::thread> threads{};
};

// -----------------------------------------------------------------------------
// Singleton Access
// -----------------------------------------------------------------------------
JobSystem& JobSystem::Get() noexcept {
    static JobSystem instance;
    return instance;
}

JobSystem::JobSystem() noexcept {
    m_threads = new WorkerThreadData();
}

JobSystem::~JobSystem() noexcept {
    Shutdown();
    delete m_threads;
    m_threads = nullptr;
}

// -----------------------------------------------------------------------------
// Initialization & Worker Thread Affinity Binding (Core 3..N)
// -----------------------------------------------------------------------------
void JobSystem::Initialize(const JobSystemConfig& config) noexcept {
    if (m_initialized.exchange(true, std::memory_order_acq_rel)) {
        return; // Already initialized
    }

    const uint32_t hardwareCores = std::max(1u, std::thread::hardware_concurrency());
    
    // Core Layout:
    // Core 0: Main & Render Thread
    // Core 1: 128Hz Sim Thread
    // Core 2: Audio Thread (miniaudio)
    // Core 3..N: Job System Worker Threads
    constexpr uint32_t RESERVED_CORES = 3;

    if (config.workerCount > 0) {
        m_workerCount = std::clamp(config.workerCount, 1u, static_cast<uint32_t>(MAX_WORKERS));
    } else {
        const uint32_t availableWorkers = (hardwareCores > RESERVED_CORES) ? (hardwareCores - RESERVED_CORES) : 1u;
        m_workerCount = std::clamp(availableWorkers, 1u, static_cast<uint32_t>(MAX_WORKERS));
    }

    m_affinityBaseCore = config.affinityBaseCore;
    m_running.store(true, std::memory_order_release);

    LOG_INFO(
        LogCategory::General,
        "JobSystem: Initializing pool with {} worker threads (Core {}..{}, Hardware Cores: {})",
        m_workerCount,
        m_affinityBaseCore,
        m_affinityBaseCore + m_workerCount - 1,
        hardwareCores
    );

    m_threads->threads.reserve(m_workerCount);

    for (uint32_t i = 0; i < m_workerCount; ++i) {
        m_threads->threads.emplace_back([this, i]() {
            this->WorkerLoop(i);
        });

        // Explicit thread affinity binding
        const uint32_t targetCore = (m_affinityBaseCore + i) % hardwareCores;
#if defined(_WIN32)
        HANDLE hThread = reinterpret_cast<HANDLE>(m_threads->threads.back().native_handle());
        const DWORD_PTR affinityMask = (static_cast<DWORD_PTR>(1) << targetCore);
        SetThreadAffinityMask(hThread, affinityMask);

        // Optional Thread Name
        const std::wstring threadName = L"JobWorker_" + std::to_wstring(i);
        SetThreadDescription(hThread, threadName.c_str());
#elif defined(__linux__)
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        CPU_SET(static_cast<int>(targetCore), &cpuset);
        pthread_setaffinity_np(m_threads->threads.back().native_handle(), sizeof(cpu_set_t), &cpuset);
#endif
    }
}

void JobSystem::Shutdown() noexcept {
    if (!m_initialized.load(std::memory_order_acquire)) {
        return;
    }

    m_running.store(false, std::memory_order_release);

    // Wake all sleeping workers
    m_wakeSignal.fetch_add(1, std::memory_order_release);
    m_wakeSignal.notify_all();

    if (m_threads) {
        for (auto& th : m_threads->threads) {
            if (th.joinable()) {
                th.join();
            }
        }
        m_threads->threads.clear();
    }

    m_initialized.store(false, std::memory_order_release);
    LOG_INFO(LogCategory::General, "JobSystem: Worker thread pool shut down successfully");
}

// -----------------------------------------------------------------------------
// Batch Slot Allocation
// -----------------------------------------------------------------------------
uint32_t JobSystem::AllocateBatch(uint32_t jobCount, uint32_t& outGeneration) noexcept {
    for (size_t attempt = 0; attempt < MAX_BATCHES; ++attempt) {
        const uint32_t slot = m_batchAllocateCursor.fetch_add(1, std::memory_order_relaxed) & static_cast<uint32_t>(BATCH_MASK);
        JobBatchSlot& batch = m_batches[slot];

        int32_t expectedUnfinished = 0;
        if (batch.unfinishedJobs.compare_exchange_strong(expectedUnfinished, static_cast<int32_t>(jobCount), std::memory_order_acq_rel)) {
            batch.hasContinuation.store(false, std::memory_order_release);
            outGeneration = batch.generation.load(std::memory_order_acquire);
            return slot;
        }
    }

    // Overflow fallback (Hard cap exceeded)
    assert(false && "JobSystem: Batch capacity overflow (4096 in-flight batches exceeded)!");
    LOG_ERROR(LogCategory::General, "JobSystem: Batch slot pool exhausted (overflow)!");
    outGeneration = 0;
    return 0xFFFFFFFFu;
}

// -----------------------------------------------------------------------------
// Job Dispatching & Continuations
// -----------------------------------------------------------------------------
void JobSystem::PushJobToWorker(const Job& job, uint32_t targetWorker) noexcept {
    if (m_workerCount == 0) return;

    const uint32_t initialWorker = targetWorker % m_workerCount;
    while (m_running.load(std::memory_order_relaxed)) {
        for (uint32_t offset = 0; offset < m_workerCount; ++offset) {
            const uint32_t w = (initialWorker + offset) % m_workerCount;
            if (m_deques[w].Push(job)) {
                m_wakeSignal.fetch_add(1, std::memory_order_release);
                m_wakeSignal.notify_one();
                return;
            }
        }

        // Deques are full: Help process one job before retrying to prevent deadlock
        if (!ExecuteOneJob()) {
            CPU_PAUSE();
        }
    }
}

JobHandle JobSystem::Submit(JobFn fn, const void* data, size_t dataSize) noexcept {
    if (!fn || !m_running.load(std::memory_order_acquire)) {
        return {};
    }

    uint32_t gen = 0;
    const uint32_t batchIdx = AllocateBatch(1, gen);
    if (batchIdx == 0xFFFFFFFFu) {
        return {};
    }

    Job job(fn, data, dataSize);
    job.batchIndex      = batchIdx;
    job.batchGeneration = gen;

    PushJobToWorker(job, batchIdx % m_workerCount);
    return JobHandle{ batchIdx, gen };
}

JobHandle JobSystem::Submit(JobFn fn, void* rawPtr) noexcept {
    if (!fn || !m_running.load(std::memory_order_acquire)) {
        return {};
    }

    uint32_t gen = 0;
    const uint32_t batchIdx = AllocateBatch(1, gen);
    if (batchIdx == 0xFFFFFFFFu) {
        return {};
    }

    Job job(fn, rawPtr);
    job.batchIndex      = batchIdx;
    job.batchGeneration = gen;

    PushJobToWorker(job, batchIdx % m_workerCount);
    return JobHandle{ batchIdx, gen };
}

JobHandle JobSystem::SubmitBatch(JobFn fn, const void* dataArray, size_t elemSize, uint32_t count) noexcept {
    if (!fn || count == 0 || !m_running.load(std::memory_order_acquire)) {
        return {};
    }

    uint32_t gen = 0;
    const uint32_t batchIdx = AllocateBatch(count, gen);
    if (batchIdx == 0xFFFFFFFFu) {
        return {};
    }

    const uint8_t* rawData = static_cast<const uint8_t*>(dataArray);
    for (uint32_t i = 0; i < count; ++i) {
        const void* elemPtr = (rawData && elemSize > 0) ? (rawData + (i * elemSize)) : nullptr;
        Job job(fn, elemPtr, elemSize);
        job.batchIndex      = batchIdx;
        job.batchGeneration = gen;

        // Spread jobs across all worker deques round-robin
        PushJobToWorker(job, (batchIdx + i) % m_workerCount);
    }

    return JobHandle{ batchIdx, gen };
}

void JobSystem::SetContinuation(JobHandle parentHandle, Job continuation) noexcept {
    if (!parentHandle.IsValid() || parentHandle.index >= MAX_BATCHES) {
        return;
    }

    JobBatchSlot& batch = m_batches[parentHandle.index];
    if (batch.generation.load(std::memory_order_acquire) != parentHandle.generation) {
        // Batch already finished, execute continuation immediately
        if (continuation.func) {
            PushJobToWorker(continuation, 0);
        }
        return;
    }

    batch.continuationJob = continuation;
    batch.hasContinuation.store(true, std::memory_order_release);

    // Double check if batch completed while attaching continuation
    if (batch.unfinishedJobs.load(std::memory_order_acquire) <= 0) {
        bool expected = true;
        if (batch.hasContinuation.compare_exchange_strong(expected, false, std::memory_order_acq_rel)) {
            PushJobToWorker(continuation, 0);
        }
    }
}

void JobSystem::FinishJob(uint32_t batchIndex, uint32_t generation) noexcept {
    if (batchIndex >= MAX_BATCHES) {
        return;
    }

    JobBatchSlot& batch = m_batches[batchIndex];
    if (batch.generation.load(std::memory_order_acquire) != generation) {
        return;
    }

    const int32_t remaining = batch.unfinishedJobs.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (remaining == 0) {
        // Batch finished: Trigger continuation if registered
        bool hasCont = true;
        if (batch.hasContinuation.compare_exchange_strong(hasCont, false, std::memory_order_acq_rel)) {
            if (batch.continuationJob.func) {
                PushJobToWorker(batch.continuationJob, batchIndex % m_workerCount);
            }
        }

        // Increment generation to safely invalidate old handles
        batch.generation.fetch_add(1, std::memory_order_release);
    }
}

bool JobSystem::IsComplete(JobHandle handle) const noexcept {
    if (!handle.IsValid() || handle.index >= MAX_BATCHES) {
        return true;
    }

    const JobBatchSlot& batch = m_batches[handle.index];
    if (batch.generation.load(std::memory_order_acquire) != handle.generation) {
        return true; // Generation advanced, batch has completed and been recycled
    }

    return batch.unfinishedJobs.load(std::memory_order_acquire) <= 0;
}

bool JobSystem::ExecuteOneJob() noexcept {
    if (m_workerCount == 0) return false;

    // Try to steal a job from any worker deque
    for (uint32_t w = 0; w < m_workerCount; ++w) {
        std::optional<Job> job = m_deques[w].Steal();
        if (job.has_value()) {
            if (job->func) {
                void* userData = job->rawPointer ? job->rawPointer : job->payload;
                job->func(userData);
            }
            FinishJob(job->batchIndex, job->batchGeneration);
            return true;
        }
    }
    return false;
}

void JobSystem::Wait(JobHandle handle) noexcept {
    if (!handle.IsValid()) return;

    while (!IsComplete(handle)) {
        if (!ExecuteOneJob()) {
            CPU_PAUSE();
        }
    }
}

// -----------------------------------------------------------------------------
// Worker -> Render Thread MPSC Result Handoff
// -----------------------------------------------------------------------------
bool JobSystem::PushResult(const WorkerResult& result) noexcept {
    return m_resultQueue.Push(result);
}

bool JobSystem::TryPollResults(WorkerResult& outResult) noexcept {
    return m_resultQueue.Pop(outResult);
}

// -----------------------------------------------------------------------------
// Worker Thread Main Loop (Chase-Lev Work-Stealing + Futex/WaitOnAddress Wakeup)
// -----------------------------------------------------------------------------
void JobSystem::WorkerLoop(uint32_t workerIndex) noexcept {
    WorkStealingDeque& myDeque = m_deques[workerIndex];

    while (m_running.load(std::memory_order_relaxed)) {
        // 1. Try to pop job from own deque (LIFO - cache friendly)
        std::optional<Job> job = myDeque.Pop();

        // 2. If own deque empty, attempt to steal from other workers (FIFO)
        if (!job.has_value() && m_workerCount > 1) {
            for (uint32_t attempt = 0; attempt < m_workerCount; ++attempt) {
                const uint32_t victim = (workerIndex + 1 + attempt) % m_workerCount;
                if (victim == workerIndex) continue;

                job = m_deques[victim].Steal();
                if (job.has_value()) {
                    break;
                }
            }
        }

        // 3. If work was found, execute it immediately
        if (job.has_value()) {
            if (job->func) {
                void* userData = job->rawPointer ? job->rawPointer : job->payload;
                job->func(userData);
            }
            FinishJob(job->batchIndex, job->batchGeneration);
            continue;
        }

        // 4. No work found across any deque: Spin briefly then sleep on atomic wake signal
        bool foundWorkAfterSpin = false;
        for (int spin = 0; spin < 32; ++spin) {
            CPU_PAUSE();
            job = myDeque.Pop();
            if (job.has_value()) {
                foundWorkAfterSpin = true;
                break;
            }
        }

        if (foundWorkAfterSpin && job.has_value()) {
            if (job->func) {
                void* userData = job->rawPointer ? job->rawPointer : job->payload;
                job->func(userData);
            }
            FinishJob(job->batchIndex, job->batchGeneration);
            continue;
        }

        // Wait on lightweight atomic notification (Zero std::mutex overhead)
        if (m_running.load(std::memory_order_relaxed)) {
            const uint32_t currentSignal = m_wakeSignal.load(std::memory_order_relaxed);
            m_wakeSignal.wait(currentSignal);
        }
    }
}

} // namespace core
