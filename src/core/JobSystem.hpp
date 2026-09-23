#pragma once

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <atomic>
#include <type_traits>
#include <array>
#include <optional>

namespace core {

// -----------------------------------------------------------------------------
// Job Function Signature & Data Structures
// -----------------------------------------------------------------------------
using JobFn = void(*)(void* userData);

/// Standard-layout, trivially copyable, cacheline-aligned (64 bytes) Job packet.
/// Supports zero-allocation inline payload (up to 40 bytes) or external raw pointer.
struct alignas(64) Job {
    static constexpr size_t INLINE_PAYLOAD_SIZE = 40;

    JobFn               func{nullptr};
    void*               rawPointer{nullptr};
    uint32_t            batchIndex{0xFFFFFFFFu};
    uint32_t            batchGeneration{0};
    alignas(8) uint8_t  payload[INLINE_PAYLOAD_SIZE]{0};

    constexpr Job() noexcept = default;

    constexpr Job(JobFn f, void* ptr) noexcept
        : func(f), rawPointer(ptr) {}

    Job(JobFn f, const void* inlineData, size_t dataSize) noexcept
        : func(f) {
        if (inlineData && dataSize > 0) {
            const size_t copySize = (dataSize > INLINE_PAYLOAD_SIZE) ? INLINE_PAYLOAD_SIZE : dataSize;
            std::memcpy(payload, inlineData, copySize);
        }
    }

    template <typename T>
    [[nodiscard]] T* GetUserData() noexcept {
        if (rawPointer) {
            return static_cast<T*>(rawPointer);
        }
        return reinterpret_cast<T*>(payload);
    }

    template <typename T>
    [[nodiscard]] const T* GetUserData() const noexcept {
        if (rawPointer) {
            return static_cast<const T*>(rawPointer);
        }
        return reinterpret_cast<const T*>(payload);
    }
};

static_assert(std::is_standard_layout_v<Job>, "Job must be standard layout!");
static_assert(std::is_trivially_copyable_v<Job>, "Job must be trivially copyable!");
static_assert(sizeof(Job) == 64, "Job must be exactly 64 bytes (cacheline size)!");

// -----------------------------------------------------------------------------
// Job Handle (Generation-tracked for ABA & recycling safety)
// -----------------------------------------------------------------------------
struct JobHandle {
    uint32_t index{0xFFFFFFFFu};
    uint32_t generation{0};

    [[nodiscard]] constexpr bool IsValid() const noexcept {
        return index != 0xFFFFFFFFu;
    }

    [[nodiscard]] constexpr bool operator==(const JobHandle& other) const noexcept {
        return index == other.index && generation == other.generation;
    }

    [[nodiscard]] constexpr bool operator!=(const JobHandle& other) const noexcept {
        return !(*this == other);
    }
};

// -----------------------------------------------------------------------------
// Worker Result Envelope (Worker -> Render Thread MPSC Handoff)
// -----------------------------------------------------------------------------
enum class WorkerResultType : uint32_t {
    None = 0,
    TextureDecoded,
    MeshParsed,
    AudioDecoded,
    Custom
};

struct alignas(16) WorkerResult {
    WorkerResultType    type{WorkerResultType::None};
    uint32_t            id{0};
    uint64_t            userData{0};
    void*               payloadPtr{nullptr};
    uint32_t            payloadSize{0};
    uint32_t            extraParam0{0};
    uint32_t            extraParam1{0};
};

static_assert(std::is_standard_layout_v<WorkerResult>, "WorkerResult must be standard layout");
static_assert(std::is_trivially_copyable_v<WorkerResult>, "WorkerResult must be trivially copyable");

// -----------------------------------------------------------------------------
// Lock-Free Multi-Producer Single-Consumer (MPSC) Bounded Result Queue
// -----------------------------------------------------------------------------
template <typename T, size_t Capacity = 1024>
class LockFreeMPSCQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be power of 2");
    static_assert(std::is_standard_layout_v<T>, "T must be standard layout");
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");

    struct Node {
        std::atomic<uint32_t> sequence{0};
        T data{};
    };

    alignas(64) Node                    m_buffer[Capacity];
    alignas(64) std::atomic<size_t>     m_head{0}; // Enqueue pos (multi-producer)
    alignas(64) size_t                  m_tail{0}; // Dequeue pos (single consumer - Render Thread)

public:
    constexpr LockFreeMPSCQueue() noexcept {
        for (size_t i = 0; i < Capacity; ++i) {
            m_buffer[i].sequence.store(static_cast<uint32_t>(i), std::memory_order_relaxed);
        }
    }

    /// Multi-producer push (called by any worker thread) - Lock-free
    bool Push(const T& item) noexcept {
        size_t head = m_head.load(std::memory_order_relaxed);
        while (true) {
            Node& node = m_buffer[head & (Capacity - 1)];
            const uint32_t seq = node.sequence.load(std::memory_order_acquire);
            const int64_t diff = static_cast<int64_t>(seq) - static_cast<int64_t>(head);

            if (diff == 0) {
                if (m_head.compare_exchange_weak(head, head + 1, std::memory_order_relaxed)) {
                    node.data = item;
                    node.sequence.store(static_cast<uint32_t>(head + 1), std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) {
                // Queue is completely full
                return false;
            } else {
                head = m_head.load(std::memory_order_relaxed);
            }
        }
    }

    /// Single-consumer pop (called strictly by Render Thread once per frame) - Wait-free
    bool Pop(T& outItem) noexcept {
        Node& node = m_buffer[m_tail & (Capacity - 1)];
        const uint32_t seq = node.sequence.load(std::memory_order_acquire);
        const int64_t diff = static_cast<int64_t>(seq) - static_cast<int64_t>(m_tail + 1);

        if (diff == 0) {
            outItem = node.data;
            node.sequence.store(static_cast<uint32_t>(m_tail + Capacity), std::memory_order_release);
            ++m_tail;
            return true;
        }
        return false;
    }

    [[nodiscard]] bool Empty() const noexcept {
        const Node& node = m_buffer[m_tail & (Capacity - 1)];
        const uint32_t seq = node.sequence.load(std::memory_order_acquire);
        const int64_t diff = static_cast<int64_t>(seq) - static_cast<int64_t>(m_tail + 1);
        return diff != 0;
    }
};

// -----------------------------------------------------------------------------
// Lock-Free Work-Stealing Deque (Chase-Lev)
// -----------------------------------------------------------------------------
class WorkStealingDeque {
public:
    static constexpr size_t CAPACITY = 1024;
    static constexpr size_t MASK     = CAPACITY - 1;

private:
    alignas(64) std::atomic<int64_t> m_top{0};
    alignas(64) std::atomic<int64_t> m_bottom{0};
    alignas(64) Job                  m_buffer[CAPACITY];

public:
    constexpr WorkStealingDeque() noexcept = default;

    /// Push job to the bottom (Owner thread only)
    bool Push(const Job& job) noexcept {
        const int64_t b = m_bottom.load(std::memory_order_relaxed);
        const int64_t t = m_top.load(std::memory_order_acquire);
        if (b - t >= static_cast<int64_t>(CAPACITY)) {
            // Deque full
            return false;
        }
        m_buffer[static_cast<size_t>(b) & MASK] = job;
        std::atomic_thread_fence(std::memory_order_release);
        m_bottom.store(b + 1, std::memory_order_relaxed);
        return true;
    }

    /// Pop job from the bottom (Owner thread only - LIFO for cache locality)
    std::optional<Job> Pop() noexcept {
        const int64_t b = m_bottom.load(std::memory_order_relaxed) - 1;
        m_bottom.store(b, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        const int64_t t = m_top.load(std::memory_order_relaxed);

        if (t <= b) {
            Job job = m_buffer[static_cast<size_t>(b) & MASK];
            if (t == b) {
                // Last element in deque: race against potential thieves
                int64_t expectedTop = t;
                if (!m_top.compare_exchange_strong(expectedTop, t + 1, std::memory_order_seq_cst, std::memory_order_relaxed)) {
                    // Thief won the race
                    m_bottom.store(b + 1, std::memory_order_relaxed);
                    return std::nullopt;
                }
                m_bottom.store(b + 1, std::memory_order_relaxed);
            }
            return job;
        } else {
            // Deque was empty
            m_bottom.store(b + 1, std::memory_order_relaxed);
            return std::nullopt;
        }
    }

    /// Steal job from the top (Thief threads - FIFO)
    std::optional<Job> Steal() noexcept {
        int64_t t = m_top.load(std::memory_order_acquire);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        const int64_t b = m_bottom.load(std::memory_order_acquire);

        if (t < b) {
            Job job = m_buffer[static_cast<size_t>(t) & MASK];
            int64_t expectedTop = t;
            if (!m_top.compare_exchange_strong(expectedTop, t + 1, std::memory_order_seq_cst, std::memory_order_relaxed)) {
                // Concurrent steal collision
                return std::nullopt;
            }
            return job;
        }
        return std::nullopt;
    }

    [[nodiscard]] size_t Size() const noexcept {
        const int64_t b = m_bottom.load(std::memory_order_relaxed);
        const int64_t t = m_top.load(std::memory_order_relaxed);
        return (b > t) ? static_cast<size_t>(b - t) : 0;
    }
};

// -----------------------------------------------------------------------------
// Job Batch & Completion State
// -----------------------------------------------------------------------------
struct alignas(64) JobBatchSlot {
    std::atomic<int32_t> unfinishedJobs{0};
    std::atomic<uint32_t> generation{1};
    Job                  continuationJob{};
    std::atomic<bool>    hasContinuation{false};
};

// -----------------------------------------------------------------------------
// Job System Configuration
// -----------------------------------------------------------------------------
struct JobSystemConfig {
    uint32_t workerCount{0}; // 0 = Auto-detect (std::thread::hardware_concurrency() - 3 reserved cores)
    uint32_t affinityBaseCore{3}; // Workers pinned to Core 3..N
};

// -----------------------------------------------------------------------------
// JobSystem Core Class (Singleton / Engine Subsystem)
// -----------------------------------------------------------------------------
class JobSystem {
public:
    static constexpr size_t MAX_WORKERS = 16;
    static constexpr size_t MAX_BATCHES = 4096;
    static constexpr size_t BATCH_MASK  = MAX_BATCHES - 1;

    static JobSystem& Get() noexcept;

    JobSystem() noexcept;
    ~JobSystem() noexcept;

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;
    JobSystem(JobSystem&&) = delete;
    JobSystem& operator=(JobSystem&&) = delete;

    /// Initializes worker pool and binds threads to designated CPU affinities (Core 3..N).
    void Initialize(const JobSystemConfig& config = {}) noexcept;

    /// Shuts down all workers cleanly and waits for termination.
    void Shutdown() noexcept;

    /// Submits a single job with an inline byte payload (up to 40 bytes).
    JobHandle Submit(JobFn fn, const void* data = nullptr, size_t dataSize = 0) noexcept;

    /// Submits a single job with an external raw pointer.
    JobHandle Submit(JobFn fn, void* rawPtr) noexcept;

    /// Submits a batch of identical jobs over an array of data elements.
    JobHandle SubmitBatch(JobFn fn, const void* dataArray, size_t elemSize, uint32_t count) noexcept;

    /// Attaches a continuation job that will automatically be pushed when all jobs in parentHandle complete.
    void SetContinuation(JobHandle parentHandle, Job continuation) noexcept;

    /// Non-blocking check for batch completion.
    [[nodiscard]] bool IsComplete(JobHandle handle) const noexcept;

    /// Cold-path blocking wait (For loading screen or standalone tests only; NEVER call from Sim or Render hot paths).
    void Wait(JobHandle handle) noexcept;

    /// Multi-producer push of finished CPU-side results to the Render thread handoff queue.
    bool PushResult(const WorkerResult& result) noexcept;

    /// Single-consumer non-blocking drain called by the Render thread once per frame.
    bool TryPollResults(WorkerResult& outResult) noexcept;

    [[nodiscard]] uint32_t GetWorkerCount() const noexcept { return m_workerCount; }
    [[nodiscard]] bool IsInitialized() const noexcept { return m_initialized.load(std::memory_order_acquire); }

    /// Internal: Called by worker loop when executing jobs.
    void FinishJob(uint32_t batchIndex, uint32_t generation) noexcept;

private:
    uint32_t AllocateBatch(uint32_t jobCount, uint32_t& outGeneration) noexcept;
    void PushJobToWorker(const Job& job, uint32_t targetWorker) noexcept;
    void WorkerLoop(uint32_t workerIndex) noexcept;

private:
    std::atomic<bool>                      m_initialized{false};
    std::atomic<bool>                      m_running{false};
    uint32_t                               m_workerCount{0};
    uint32_t                               m_affinityBaseCore{3};

    // Worker Work-Stealing Deques
    alignas(64) WorkStealingDeque          m_deques[MAX_WORKERS];

    // Batch Allocation Pool & State
    alignas(64) JobBatchSlot               m_batches[MAX_BATCHES];
    alignas(64) std::atomic<uint32_t>      m_batchAllocateCursor{0};

    // Worker-to-Render Thread MPSC Result Handoff Queue
    alignas(64) LockFreeMPSCQueue<WorkerResult, 1024> m_resultQueue;

    // Wakeup signal using C++20 atomic wait/notify (zero std::mutex in execution path)
    alignas(64) std::atomic<uint32_t>      m_wakeSignal{0};

    // OS Thread Handles
    struct WorkerThreadData;
    WorkerThreadData*                      m_threads{nullptr};
};

} // namespace core
