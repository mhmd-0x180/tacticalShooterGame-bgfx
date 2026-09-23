#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <thread>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#endif
#include <steam/steamnetworkingsockets.h>
#include <steam/isteamnetworkingsockets.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace client {

// =============================================================================
// CPU frame phases
// -----------------------------------------------------------------------------
// Every millisecond of a main-loop iteration is attributed to exactly one phase
// (exclusive time - nested scopes are subtracted from their parent), and
// whatever is not covered by a scope is reported as "Unaccounted". The sum of
// all phases + Unaccounted therefore always equals the wall-clock frame time.
//
//   Work : the CPU is executing our code           -> "what should I optimise?"
//   Wait : the CPU is blocked on GPU / swapchain    -> "who is the bottleneck?"
//   Idle : the CPU is deliberately sleeping/spinning (frame limiter = headroom)
// =============================================================================
enum class CpuPhase : uint8_t {
    Input = 0,
    Network,
    Simulation,
    HudLogic,
    UiLayout,
    RenderRecord,  // Everything CPU-side building the frame, exclusive of the callbacks below
    SceneDraw,     // bgfx::submit() calls for map/character/debug geometry
    ViewModel,     // bgfx::submit() calls for the view-model
    UiRender,      // RmlUi draw recording via bgfx
    GpuSync,       // bgfx::frame() itself - the main thread blocks here syncing with render thread/GPU
    Resize,        // bgfx::reset() on window resize
    Telemetry,
    Limiter,
    Count
};

inline constexpr size_t kCpuPhaseCount = static_cast<size_t>(CpuPhase::Count);

enum class PhaseKind : uint8_t { Work, Wait, Idle };

[[nodiscard]] constexpr size_t PhaseIndex(CpuPhase p) noexcept { return static_cast<size_t>(p); }

[[nodiscard]] constexpr PhaseKind GetPhaseKind(CpuPhase p) noexcept {
    switch (p) {
        case CpuPhase::GpuSync: return PhaseKind::Wait;
        case CpuPhase::Limiter: return PhaseKind::Idle;
        default:                return PhaseKind::Work;
    }
}

[[nodiscard]] constexpr const char* GetPhaseName(CpuPhase p) noexcept {
    switch (p) {
        case CpuPhase::Input:        return "Input";
        case CpuPhase::Network:      return "Network";
        case CpuPhase::Simulation:   return "Simulation";
        case CpuPhase::HudLogic:     return "HudLogic";
        case CpuPhase::UiLayout:     return "UiLayout";
        case CpuPhase::RenderRecord: return "RenderRecord";
        case CpuPhase::SceneDraw:    return "SceneDraw";
        case CpuPhase::ViewModel:    return "ViewModel";
        case CpuPhase::UiRender:     return "UiRender";
        case CpuPhase::GpuSync:      return "GpuSync(bgfx::frame)";
        case CpuPhase::Resize:       return "Resize";
        case CpuPhase::Telemetry:    return "Telemetry";
        case CpuPhase::Limiter:      return "Limiter(idle)";
        case CpuPhase::Count:        break;
    }
    return "Unaccounted";
}

[[nodiscard]] constexpr const char* GetPhaseKindName(PhaseKind k) noexcept {
    switch (k) {
        case PhaseKind::Work: return "work";
        case PhaseKind::Wait: return "wait";
        case PhaseKind::Idle: return "idle";
    }
    return "?";
}

/// Heuristic verdict on what limits frame rate. Derived from window averages.
enum class Bottleneck : uint8_t {
    Unknown = 0,
    FrameLimited,  // Limiter sleeps >10% of the frame: headroom exists, FPS cap is the limit
    GpuBound,      // bgfx waitSubmit (or GpuSync phase, if bgfx stats aren't wired up yet) dominates
    CpuBound       // Neither of the above: CPU work itself is the limit
};

[[nodiscard]] constexpr const char* GetBottleneckName(Bottleneck b) noexcept {
    switch (b) {
        case Bottleneck::FrameLimited: return "FPS-cap limited (headroom available)";
        case Bottleneck::GpuBound:     return "GPU/backend-bound";
        case Bottleneck::CpuBound:     return "CPU-bound";
        case Bottleneck::Unknown:      break;
    }
    return "Unknown";
}

/// One frame's worth of bgfx::Stats, pre-converted to milliseconds. Feed this once per
/// frame right after bgfx::frame() returns; RecordBgfxStats() windows and publishes it.
struct BgfxFrameStats {
    float    cpuTimeMs{0.0f};      // bgfx's own CPU frame time (cross-check against our phase accounting)
    float    gpuTimeMs{0.0f};      // backend-agnostic GPU busy time
    float    waitRenderMs{0.0f};   // render thread waited for main thread -> main thread is the bottleneck
    float    waitSubmitMs{0.0f};   // main thread waited for render thread/GPU -> GPU/backend is the bottleneck
    uint32_t maxGpuLatencyFrames{0};
    uint32_t numDrawCalls{0};
    uint32_t numComputeCalls{0};
    uint32_t numBlits{0};
};

// =============================================================================
// Rolling statistics (fixed capacity, zero heap allocation)
// =============================================================================
struct StatSummary {
    float  avg{0.0f};
    float  min{0.0f};
    float  max{0.0f};
    float  p50{0.0f};
    float  p95{0.0f};
    float  p99{0.0f};
    float  stdDev{0.0f};
    size_t count{0};
};

/// Ring buffer of the last N samples. Statistics are computed on demand from the
/// stored samples (never from a running sum), so there is no floating-point drift
/// no matter how long the process runs. Percentiles use nth_element on a stack copy.
template <size_t N>
class RollingWindow {
    static_assert(N >= 2, "RollingWindow needs at least two samples");
public:
    void Push(float v) noexcept {
        m_data[m_head] = v;
        m_head = (m_head + 1) % N;
        if (m_count < N) ++m_count;
    }

    void Clear() noexcept { m_head = 0; m_count = 0; }

    [[nodiscard]] size_t Count() const noexcept { return m_count; }

    [[nodiscard]] StatSummary Summarize() const noexcept {
        StatSummary s{};
        if (m_count == 0) return s;

        std::array<float, N> tmp{};
        const size_t n = m_count;
        std::copy_n(m_data.data(), n, tmp.data());

        double sum = 0.0;
        float  mn  = tmp[0];
        float  mx  = tmp[0];
        for (size_t i = 0; i < n; ++i) {
            sum += static_cast<double>(tmp[i]);
            mn = std::min(mn, tmp[i]);
            mx = std::max(mx, tmp[i]);
        }
        const double mean = sum / static_cast<double>(n);

        double var = 0.0;
        for (size_t i = 0; i < n; ++i) {
            const double d = static_cast<double>(tmp[i]) - mean;
            var += d * d;
        }

        s.count  = n;
        s.avg    = static_cast<float>(mean);
        s.min    = mn;
        s.max    = mx;
        s.stdDev = static_cast<float>(std::sqrt(var / static_cast<double>(n)));

        // Nearest-rank percentiles. nth_element leaves everything right of the pivot
        // >= pivot, so successive (increasing) ranks only need to search the right part.
        float* const b = tmp.data();
        float* const e = b + n;
        const size_t r50 = Rank(n, 0.50);
        const size_t r95 = std::max(r50, Rank(n, 0.95));
        const size_t r99 = std::max(r95, Rank(n, 0.99));

        std::nth_element(b, b + r50, e);
        s.p50 = b[r50];
        if (r95 > r50) std::nth_element(b + r50 + 1, b + r95, e);
        s.p95 = b[r95];
        if (r99 > r95) std::nth_element(b + r95 + 1, b + r99, e);
        s.p99 = b[r99];
        return s;
    }

private:
    [[nodiscard]] static size_t Rank(size_t n, double p) noexcept {
        const size_t r = static_cast<size_t>(std::ceil(p * static_cast<double>(n)));
        return r == 0 ? 0 : std::min(r - 1, n - 1);
    }

    std::array<float, N> m_data{};
    size_t               m_head{0};
    size_t               m_count{0};
};

// =============================================================================
// Published telemetry data models (read by TelemetryHUD)
// All pre-existing field names/types are preserved; new fields are additive.
// =============================================================================
struct PhaseMetrics {
    float avgMs{0.0f};
    float p99Ms{0.0f};
    float maxMs{0.0f};
    float sharePct{0.0f};  // avg / average frame time * 100
};

inline constexpr size_t kMaxGpuPasses = 8;
inline constexpr uint32_t kInvalidGpuPass = 0xFFFFFFFFu;

struct GpuPassMetrics {
    const char* name{nullptr};  // static-lifetime string supplied at registration
    float       avgMs{0.0f};
    float       p99Ms{0.0f};
    float       maxMs{0.0f};
};

struct ClientFrameMetrics {
    // ---- Legacy fields (same meaning, now windowed/accurate) ----------------
    float fps{0.0f};              // Rolling average FPS over the frame window (1000 / avg frame time)
    float frameTimeMs{0.0f};      // Latest instantaneous frame time in milliseconds
    float onePercentLowFps{0.0f}; // 1000 / p99 frame time
    float cpuTotalMs{0.0f};       // Avg CPU *work* per frame (excludes fence/acquire/present waits and limiter)
    float gpuTotalMs{0.0f};       // Avg GPU frame time from timestamp queries (valid samples only)
    float simTickUs{0.0f};        // Smoothed avg duration of one 128 Hz simulation tick, microseconds
    float renderPassMs{0.0f};     // Avg CPU time recording the 3D pass: RenderRecord + SceneDraw + ViewModel
    float uiTimeMs{0.0f};         // Avg RmlUi cost: layout (UiLayout) + draw recording (UiRender)
    int   fpsLimit{240};          // Active frame rate limit (0 = unlimited)

    // ---- Frame-time distribution --------------------------------------------
    float frameTimeAvgMs{0.0f};
    float frameTimeP99Ms{0.0f};
    float frameTimeMaxMs{0.0f};
    float frameTimeStdDevMs{0.0f};  // Frame-pacing consistency (lower is smoother)
    float cpuTotalP99Ms{0.0f};
    float gpuTotalP99Ms{0.0f};
    float gpuTotalMaxMs{0.0f};
    float unaccountedMs{0.0f};      // Avg time not covered by any scope (untimed code, OS preemption)

    // ---- Where the time goes -------------------------------------------------
    std::array<PhaseMetrics, kCpuPhaseCount> phases{};
    Bottleneck bottleneck{Bottleneck::Unknown};
    CpuPhase   dominantWorkPhase{CpuPhase::Count};  // Largest avg *Work* phase (Count = none yet)

    // ---- Spike diagnostics ----------------------------------------------------
    uint32_t hitchCount{0};                         // Cumulative frames > 2x smoothed frame time
    float    lastHitchMs{0.0f};
    CpuPhase lastHitchPhase{CpuPhase::Count};       // Phase that dominated the last hitch (Count = Unaccounted)

    // ---- Simulation thread / accumulator ---------------------------------------
    float    simTickMaxUs{0.0f};     // Worst tick over roughly the last second
    float    simTicksPerSec{0.0f};   // Should sit at 128 while simulating
    uint32_t simBacklogDrops{0};     // Cumulative times the accumulator backlog was discarded (sim can't keep up)

    // ---- Dedicated SimulationThread (128 Hz worker) ----
    float    simThreadTickUs{0.0f};          // Avg work per tick
    float    simThreadTickMaxUs{0.0f};       // Worst tick (~1 s)
    float    simThreadLateMaxUs{0.0f};       // Worst start lateness vs schedule (~1 s); >1000 = thread was starved
    float    simThreadTicksPerSec{0.0f};
    uint32_t simThreadOverruns{0};           // Ticks that missed their deadline (cumulative)
    uint32_t simThreadOverrunsLastSec{0};    // Overruns in the last 1-second window

    // ---- GPU per-pass timings (optional, filled when passes are registered) ----
    std::array<GpuPassMetrics, kMaxGpuPasses> gpuPasses{};
    uint32_t                                  gpuPassCount{0};

    // ---- bgfx-reported stats (authoritative for GPU time; cross-check for CPU time) ----
    float    bgfxCpuMs{0.0f};
    float    bgfxWaitRenderMs{0.0f};
    float    bgfxWaitSubmitMs{0.0f};
    uint32_t bgfxMaxGpuLatency{0};
    uint32_t bgfxNumDrawCalls{0};
    uint32_t bgfxNumComputeCalls{0};
    uint32_t bgfxNumBlits{0};
};

struct NetworkHealthMetrics {
    bool     connected{false};          // Connection currently in the Connected state
    bool     qualityValid{false};       // GNS has produced a loss estimate (false while still measuring)
    int      pingMs{0};                 // Current round-trip latency in milliseconds
    int      pingMinMs{0};              // Window min/avg/max (about the last 6 seconds)
    int      pingAvgMs{0};
    int      pingMaxMs{0};
    float    packetLossInPct{0.0f};     // Inbound packet loss percentage (0.0 to 100.0)
    float    packetLossOutPct{0.0f};    // Outbound packet loss percentage (0.0 to 100.0)
    float    jitterMs{0.0f};            // Standard deviation of ping over the window
    float    bandwidthInKbps{0.0f};     // Inbound throughput in kilobits per second
    float    bandwidthOutKbps{0.0f};    // Outbound throughput in kilobits per second
    int32_t  pendingUnreliableBytes{0}; // Bytes queued for transmission
    int32_t  tickDelta{0};              // Tick divergence between client prediction and server
    uint32_t rollbacksLastSec{0};       // Prediction reconciliation rollbacks in the last second
    float    lastDesyncDistance{0.0f};  // Positional error distance triggering the latest rollback
};

struct PerformanceMetrics {
    ClientFrameMetrics   frame{};
    NetworkHealthMetrics network{};
};

/// Phases sorted by descending average time (ties keep enum order).
[[nodiscard]] inline std::array<CpuPhase, kCpuPhaseCount> RankPhasesByAvg(const ClientFrameMetrics& f) noexcept {
    std::array<CpuPhase, kCpuPhaseCount> order{};
    for (size_t i = 0; i < kCpuPhaseCount; ++i) order[i] = static_cast<CpuPhase>(i);
    std::stable_sort(order.begin(), order.end(), [&f](CpuPhase a, CpuPhase b) {
        return f.phases[PhaseIndex(a)].avgMs > f.phases[PhaseIndex(b)].avgMs;
    });
    return order;
}

// -----------------------------------------------------------------------------
// Legacy one-shot RAII timers (kept for other call sites). They OVERWRITE their
// output on destruction - prefer ScopedPhase for anything inside the frame loop.
// -----------------------------------------------------------------------------
struct CpuScopeTimer {
    using Clock = std::chrono::steady_clock;
    Clock::time_point startTime;
    float&            outDurationMs;

    explicit CpuScopeTimer(float& outDuration) noexcept
        : startTime(Clock::now()), outDurationMs(outDuration) {}

    ~CpuScopeTimer() noexcept {
        const auto endTime = Clock::now();
        outDurationMs = std::chrono::duration<float, std::milli>(endTime - startTime).count();
    }
};

struct CpuScopeTimerUs {
    using Clock = std::chrono::steady_clock;
    Clock::time_point startTime;
    float&            outDurationUs;

    explicit CpuScopeTimerUs(float& outDuration) noexcept
        : startTime(Clock::now()), outDurationUs(outDuration) {}

    ~CpuScopeTimerUs() noexcept {
        const auto endTime = Clock::now();
        outDurationUs = std::chrono::duration<float, std::micro>(endTime - startTime).count();
    }
};

class ScopedPhase;

// =============================================================================
// TelemetryCollector
// -----------------------------------------------------------------------------
// Threading contract:
//   * Main (render) thread only : BeginFrame, ScopedPhase, RecordGpu*, UpdateNetwork,
//                                 GetMetrics*, FormatReport, SetFpsLimit, SetTickDelta
//   * Any thread (lock-free)    : RecordSimTick, RecordSimBacklogDrop, RecordRollback
//   ScopedPhase silently becomes a no-op when constructed on a non-owner thread,
//   so timing code can never corrupt the collector if a callback runs on a worker.
// =============================================================================
class TelemetryCollector {
public:
    using Clock = std::chrono::steady_clock;

    static constexpr size_t kHistoryCapacity = 256;   // Legacy graph ring (GetFrameTimeHistory)
    static constexpr size_t kWindowFrames    = 512;   // Statistics window (~2 s @ 240 FPS, ~8.5 s @ 60 FPS)
    static constexpr size_t kPingWindow      = 64;    // ~6 s of ping samples at 10 Hz
    static constexpr std::chrono::milliseconds kPublishInterval{100};
    static constexpr std::chrono::milliseconds kNetworkPollInterval{100};

    TelemetryCollector() noexcept;

    TelemetryCollector(const TelemetryCollector&) = delete;
    TelemetryCollector& operator=(const TelemetryCollector&) = delete;

    // ---- Frame lifecycle (main thread) ----------------------------------------
    /// Call exactly once at the top of every main-loop iteration. Closes the previous
    /// frame (all phases incl. limiter), feeds the statistics windows, periodically
    /// publishes a fresh snapshot, and returns the previous frame's wall-clock
    /// duration in seconds (0 on the very first call).
    [[nodiscard]] float BeginFrame() noexcept;

    /// Timestamp taken at the very top of the current frame (use to anchor a frame limiter).
    [[nodiscard]] Clock::time_point GetFrameStartTime() const noexcept { return m_frameStart; }

    // ---- GPU timings (main thread) ----------------------------------------------
    /// Register a named GPU pass (name must have static lifetime). Returns kInvalidGpuPass when full.
    uint32_t RegisterGpuPass(const char* name) noexcept;
    /// Whole-frame GPU time. Only push *valid* query results (never 0 for "not ready").
    void RecordGpuFrame(float ms) noexcept;
    void RecordGpuPass(uint32_t passId, float ms) noexcept;
    /// Call exactly once per frame, right after bgfx::frame() returns.
    void RecordBgfxStats(const BgfxFrameStats& s) noexcept;

    // ---- Simulation (thread-safe) --------------------------------------------------
    /// Duration of one fixed-step simulation tick. Safe to call from the sim thread or main thread.
    void RecordSimTick(float microseconds) noexcept;
    /// The accumulator backlog was discarded because the sim could not keep up.
    void RecordSimBacklogDrop() noexcept { m_simBacklogDrops.fetch_add(1, std::memory_order_relaxed); }
    /// Called by SimulationThread once per tick (lock-free, any thread).
    void RecordSimThreadTick(float workUs, float latenessUs, bool overrun) noexcept;
    /// Feeds a cumulative rollback counter; converts it into the per-second rollback rate. Main thread.
    void SyncRollbackCount(uint32_t cumulativeCount) noexcept;

    // ---- Network -----------------------------------------------------------------------
    /// Polls GNS at most every kNetworkPollInterval, so it is safe to call every frame.
    void UpdateNetwork(HSteamNetConnection conn) noexcept;
    /// Clears live network metrics when there is no connection.
    void MarkNetworkDisconnected() noexcept;
    /// Records a client-side prediction rollback (thread-safe).
    void RecordRollback(float desyncDistance) noexcept;
    void SetTickDelta(int32_t delta) noexcept { m_metrics.network.tickDelta = delta; }

    void SetFpsLimit(int limit) noexcept { m_metrics.frame.fpsLimit = limit; }

    // ---- Readout --------------------------------------------------------------------------
    [[nodiscard]] const PerformanceMetrics& GetMetrics() const noexcept { return m_metrics; }
    [[nodiscard]] PerformanceMetrics& GetMetricsMutable() noexcept { return m_metrics; }
    /// Incremented every time a new snapshot is published (lets the HUD skip unchanged data).
    [[nodiscard]] uint32_t GetSnapshotSerial() const noexcept { return m_snapshotSerial; }

    /// Legacy raw circular frame-time buffer + accessors needed to un-rotate it.
    [[nodiscard]] const std::array<float, kHistoryCapacity>& GetFrameTimeHistory() const noexcept { return m_frameTimeHistory; }
    [[nodiscard]] size_t GetFrameTimeHistoryHead()  const noexcept { return m_historyHead; }   // next write index (= oldest sample when full)
    [[nodiscard]] size_t GetFrameTimeHistoryCount() const noexcept { return m_historyCount; }

    /// Writes a human-readable multi-line report (phase table ranked by cost, GPU, sim, net)
    /// into `out`. Always NUL-terminates. Returns the number of characters written.
    size_t FormatReport(char* out, size_t capacity) const noexcept;

private:
    friend class ScopedPhase;

    void AddPhaseNs(CpuPhase phase, int64_t ns) noexcept { m_phaseNs[PhaseIndex(phase)] += ns; }
    void CommitFrame(int64_t frameNs) noexcept;
    void PublishSnapshot(Clock::time_point now) noexcept;

    PerformanceMetrics m_metrics{};
    uint32_t           m_snapshotSerial{0};

    // Frame timeline
    Clock::time_point  m_frameStart{};
    bool               m_frameStarted{false};
    std::thread::id    m_ownerThread{};
    ScopedPhase*       m_openScope{nullptr};
    std::array<int64_t, kCpuPhaseCount> m_phaseNs{};
    float              m_lastFrameMs{0.0f};
    float              m_frameEmaMs{0.0f};
    uint64_t           m_frameCount{0};
    uint32_t           m_hitchCount{0};
    float              m_lastHitchMs{0.0f};
    CpuPhase           m_lastHitchPhase{CpuPhase::Count};

    // Statistics windows (all sampled once per frame, so they align)
    RollingWindow<kWindowFrames> m_frameWindow{};
    RollingWindow<kWindowFrames> m_cpuWorkWindow{};
    RollingWindow<kWindowFrames> m_unaccountedWindow{};
    std::array<RollingWindow<kWindowFrames>, kCpuPhaseCount> m_phaseWindows{};

    // GPU
    RollingWindow<kWindowFrames> m_gpuFrameWindow{};
    std::array<RollingWindow<kWindowFrames>, kMaxGpuPasses> m_gpuPassWindows{};
    std::array<const char*, kMaxGpuPasses> m_gpuPassNames{};
    uint32_t m_gpuPassCount{0};

    // bgfx stats
    RollingWindow<kWindowFrames> m_bgfxCpuWindow{};
    RollingWindow<kWindowFrames> m_bgfxWaitRenderWindow{};
    RollingWindow<kWindowFrames> m_bgfxWaitSubmitWindow{};
    uint32_t m_bgfxMaxGpuLatency{0};
    uint32_t m_bgfxNumDrawCalls{0};
    uint32_t m_bgfxNumComputeCalls{0};
    uint32_t m_bgfxNumBlits{0};

    // Legacy graph ring
    std::array<float, kHistoryCapacity> m_frameTimeHistory{};
    size_t m_historyHead{0};
    size_t m_historyCount{0};

    // Simulation (written from any thread, drained on publish)
    std::atomic<uint64_t> m_simSumNs{0};
    std::atomic<uint64_t> m_simCount{0};
    std::atomic<uint64_t> m_simMaxNs{0};
    std::atomic<uint32_t> m_simBacklogDrops{0};
    std::array<float, 10> m_simMaxRingUs{};
    size_t                m_simMaxRingHead{0};
    float                 m_simAvgUs{0.0f};
    Clock::time_point     m_lastSimDrain{};

    std::atomic<uint64_t> m_stWorkSumNs{0};
    std::atomic<uint64_t> m_stCount{0};
    std::atomic<uint64_t> m_stWorkMaxNs{0};
    std::atomic<uint64_t> m_stLateMaxNs{0};
    std::atomic<uint32_t> m_stOverruns{0};
    std::atomic<uint32_t> m_stOverrunAccumulator{0};
    std::array<float, 10> m_stWorkMaxRingUs{};
    std::array<float, 10> m_stLateMaxRingUs{};
    size_t                m_stRingHead{0};
    float                 m_stAvgUs{0.0f};
    Clock::time_point     m_lastStOverrunReset{};
    uint32_t              m_lastMispredictionCount{0};
    bool                  m_mispredictionSynced{false};

    // Network
    RollingWindow<kPingWindow> m_pingWindow{};
    int                        m_lastGoodPing{0};
    Clock::time_point          m_lastNetPoll{};
    std::atomic<uint32_t>      m_rollbackAccumulator{0};
    std::atomic<float>         m_lastDesyncDistance{0.0f};
    Clock::time_point          m_lastRollbackReset{};

    Clock::time_point          m_lastPublish{};
};

// =============================================================================
// ScopedPhase - RAII exclusive-time scope. Nest freely; strictly LIFO.
//
//   { ScopedPhase p(collector, CpuPhase::Simulation);
//     { ScopedPhase n(collector, CpuPhase::Network); Poll(); }   // charged to Network only
//     Step(); }                                                   // Simulation excludes Poll()
//
// End() closes the scope early (e.g. when a function body can't be re-indented).
// =============================================================================
class ScopedPhase {
public:
    using Clock = TelemetryCollector::Clock;

    ScopedPhase(TelemetryCollector& collector, CpuPhase phase) noexcept
        : m_collector(collector), m_phase(phase) {
        // Only the thread that drives BeginFrame() may record phases.
        m_active = (collector.m_ownerThread != std::thread::id{}) &&
                   (std::this_thread::get_id() == collector.m_ownerThread);
        if (m_active) {
            m_parent = collector.m_openScope;
            collector.m_openScope = this;
            m_start = Clock::now();
        }
    }

    ~ScopedPhase() noexcept { End(); }

    ScopedPhase(const ScopedPhase&) = delete;
    ScopedPhase& operator=(const ScopedPhase&) = delete;

    void End() noexcept {
        if (!m_active) return;
        m_active = false;
        const int64_t total = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - m_start).count();
        const int64_t exclusive = std::max<int64_t>(0, total - m_childNs);
        m_collector.AddPhaseNs(m_phase, exclusive);
        if (m_parent) m_parent->m_childNs += total;
        m_collector.m_openScope = m_parent;
    }

private:
    TelemetryCollector& m_collector;
    CpuPhase            m_phase;
    ScopedPhase*        m_parent{nullptr};
    Clock::time_point   m_start{};
    int64_t             m_childNs{0};
    bool                m_active{false};
};

} // namespace client