#include "PerformanceMetrics.hpp"
#include "core/ConsoleVariables.hpp"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace client {

namespace {

constexpr double kNsToMs = 1.0e-6;
constexpr double kNsToSec = 1.0e-9;

// Hitch detection: a frame is a hitch when it is more than 2x the smoothed frame time
// AND at least 2 ms longer (so 60 Hz-vs-240 Hz jitter on tiny frames is not flagged).
constexpr float    kHitchRatio        = 2.0f;
constexpr float    kHitchMinExtraMs   = 2.0f;
constexpr uint64_t kHitchWarmupFrames = 120;   // Ignore shader/pipeline/asset warmup
constexpr float    kFrameEmaAlpha     = 0.05f;

// Bottleneck thresholds (share of average frame time)
constexpr float kLimiterShare = 0.10f;
constexpr float kFenceShare   = 0.20f;
constexpr float kSyncShare    = 0.20f;

[[nodiscard]] float LossPercentFromQuality(float quality, bool& valid) noexcept {
    // GNS reports [0..1] delivery quality, or a negative value while it has not measured yet.
    if (!(quality >= 0.0f)) return 0.0f;   // also catches NaN
    valid = true;
    return std::clamp((1.0f - quality) * 100.0f, 0.0f, 100.0f);
}

void AtomicMax(std::atomic<uint64_t>& a, uint64_t v) noexcept {
    uint64_t prev = a.load(std::memory_order_relaxed);
    while (v > prev && !a.compare_exchange_weak(prev, v, std::memory_order_relaxed)) {}
}

#if defined(__MINGW32__) || defined(__MINGW64__)
#define PM_PRINTF(fmtIdx, argIdx) __attribute__((format(gnu_printf, fmtIdx, argIdx)))
#elif defined(__GNUC__) || defined(__clang__)
#define PM_PRINTF(fmtIdx, argIdx) __attribute__((format(printf, fmtIdx, argIdx)))
#else
#define PM_PRINTF(fmtIdx, argIdx)
#endif

/// Bounds-checked snprintf-append. Never overflows `out`, always leaves it NUL-terminated.
PM_PRINTF(4, 5)
void Appendf(char* out, size_t capacity, size_t& len, const char* fmt, ...) noexcept {
    if (len + 1 >= capacity) return;
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(out + len, capacity - len, fmt, args);
    va_end(args);
    if (n > 0) len = std::min(len + static_cast<size_t>(n), capacity - 1);
}

} // namespace

TelemetryCollector::TelemetryCollector() noexcept {
    const auto now = Clock::now();
    m_lastPublish       = now;
    m_lastSimDrain      = now;
    m_lastRollbackReset = now;
    m_lastNetPoll       = now - kNetworkPollInterval;   // first UpdateNetwork() polls immediately
    m_frameTimeHistory.fill(0.0f);
    m_simMaxRingUs.fill(0.0f);
}

// -----------------------------------------------------------------------------
// Frame lifecycle
// -----------------------------------------------------------------------------
float TelemetryCollector::BeginFrame() noexcept {
    const auto now = Clock::now();

    if (m_ownerThread == std::thread::id{}) {
        m_ownerThread = std::this_thread::get_id();
        // Anything recorded before the first BeginFrame (init code) was ignored by ScopedPhase.
    }

    float deltaSec = 0.0f;
    if (m_frameStarted) {
        const int64_t frameNs = std::chrono::duration_cast<std::chrono::nanoseconds>(now - m_frameStart).count();
        if (frameNs > 0) {
            CommitFrame(frameNs);
            deltaSec = static_cast<float>(static_cast<double>(frameNs) * kNsToSec);
        }
    }

    m_frameStart   = now;
    m_frameStarted = true;
    m_openScope    = nullptr;   // Defensive: a leaked scope must not poison the next frame

    if (now - m_lastPublish >= kPublishInterval) {
        // The collector's own cost is charged to the frame it delays, not hidden in "Unaccounted".
        ScopedPhase self(*this, CpuPhase::Telemetry);
        PublishSnapshot(now);
        m_lastPublish = now;
    }

    return deltaSec;
}

void TelemetryCollector::CommitFrame(int64_t frameNs) noexcept {
    const float frameMs = static_cast<float>(static_cast<double>(frameNs) * kNsToMs);

    int64_t accountedNs = 0;
    float   cpuWorkMs   = 0.0f;
    size_t  worstIdx    = kCpuPhaseCount;   // == Unaccounted
    float   worstMs     = 0.0f;

    for (size_t i = 0; i < kCpuPhaseCount; ++i) {
        const float ms = static_cast<float>(static_cast<double>(m_phaseNs[i]) * kNsToMs);
        accountedNs += m_phaseNs[i];
        m_phaseWindows[i].Push(ms);

        const PhaseKind kind = GetPhaseKind(static_cast<CpuPhase>(i));
        if (kind == PhaseKind::Work) cpuWorkMs += ms;
        if (kind != PhaseKind::Idle && ms > worstMs) {
            worstMs  = ms;
            worstIdx = i;
        }
        m_phaseNs[i] = 0;
    }

    const float unaccountedMs = std::max(0.0f, frameMs - static_cast<float>(static_cast<double>(accountedNs) * kNsToMs));
    if (unaccountedMs > worstMs) {
        worstMs  = unaccountedMs;
        worstIdx = kCpuPhaseCount;
    }

    m_unaccountedWindow.Push(unaccountedMs);
    m_cpuWorkWindow.Push(cpuWorkMs);
    m_frameWindow.Push(frameMs);
    m_lastFrameMs = frameMs;

    // Legacy graph ring
    m_frameTimeHistory[m_historyHead] = frameMs;
    m_historyHead  = (m_historyHead + 1) % kHistoryCapacity;
    m_historyCount = std::min(m_historyCount + 1, kHistoryCapacity);

    // Hitch detection against the smoothed frame time *before* this sample updates it
    ++m_frameCount;
    if (m_frameCount > kHitchWarmupFrames &&
        frameMs > kHitchRatio * m_frameEmaMs &&
        (frameMs - m_frameEmaMs) > kHitchMinExtraMs) {
        ++m_hitchCount;
        m_lastHitchMs    = frameMs;
        m_lastHitchPhase = static_cast<CpuPhase>(worstIdx);
    }
    m_frameEmaMs = (m_frameEmaMs <= 0.0f) ? frameMs
                                          : (m_frameEmaMs + kFrameEmaAlpha * (frameMs - m_frameEmaMs));
}

// -----------------------------------------------------------------------------
// Snapshot publication (10 Hz): all statistics are computed here, off the hot path
// -----------------------------------------------------------------------------
void TelemetryCollector::PublishSnapshot(Clock::time_point now) noexcept {
    ClientFrameMetrics& f = m_metrics.frame;

    // ---- Frame distribution ----
    const StatSummary frame = m_frameWindow.Summarize();
    f.frameTimeMs       = m_lastFrameMs;
    f.frameTimeAvgMs    = frame.avg;
    f.frameTimeP99Ms    = frame.p99;
    f.frameTimeMaxMs    = frame.max;
    f.frameTimeStdDevMs = frame.stdDev;
    f.fps               = (frame.avg > 0.0001f) ? (1000.0f / frame.avg) : 0.0f;
    // p99 of a very short window is meaningless: fall back to the average until we have 10 samples.
    f.onePercentLowFps  = (frame.count >= 10 && frame.p99 > 0.0001f) ? (1000.0f / frame.p99) : f.fps;

    // ---- CPU phases ----
    for (size_t i = 0; i < kCpuPhaseCount; ++i) {
        const StatSummary s = m_phaseWindows[i].Summarize();
        PhaseMetrics& pm = f.phases[i];
        pm.avgMs    = s.avg;
        pm.p99Ms    = s.p99;
        pm.maxMs    = s.max;
        pm.sharePct = (frame.avg > 0.0001f) ? (s.avg / frame.avg * 100.0f) : 0.0f;
    }
    f.unaccountedMs = m_unaccountedWindow.Summarize().avg;

    const StatSummary cpu = m_cpuWorkWindow.Summarize();
    f.cpuTotalMs    = cpu.avg;
    f.cpuTotalP99Ms = cpu.p99;

    const auto avgOf = [&f](CpuPhase p) noexcept { return f.phases[PhaseIndex(p)].avgMs; };
    f.uiTimeMs      = avgOf(CpuPhase::UiLayout) + avgOf(CpuPhase::UiRender);
    f.renderPassMs  = avgOf(CpuPhase::RenderRecord) + avgOf(CpuPhase::SceneDraw) + avgOf(CpuPhase::ViewModel);

    // Which *work* phase is the most expensive?
    CpuPhase dominant = CpuPhase::Count;
    float    dominantMs = 0.0f;
    for (size_t i = 0; i < kCpuPhaseCount; ++i) {
        const CpuPhase p = static_cast<CpuPhase>(i);
        if (GetPhaseKind(p) == PhaseKind::Work && f.phases[i].avgMs > dominantMs) {
            dominantMs = f.phases[i].avgMs;
            dominant   = p;
        }
    }
    f.dominantWorkPhase = dominant;

    // ---- Bottleneck verdict ----
    if (frame.count < 10 || frame.avg <= 0.0001f) {
        f.bottleneck = Bottleneck::Unknown;
    } else {
        const float limiter = avgOf(CpuPhase::Limiter) / frame.avg;
        // Prefer bgfx's own waitSubmit once it's being fed; it's a truer GPU/backend signal
        // than our GpuSync phase share, since bgfx knows about its internal render thread too.
        const float gpuWaitShare = (m_bgfxWaitSubmitWindow.Count() > 0)
            ? (m_bgfxWaitSubmitWindow.Summarize().avg / frame.avg)
            : (avgOf(CpuPhase::GpuSync) / frame.avg);
        if      (limiter      > kLimiterShare) f.bottleneck = Bottleneck::FrameLimited;
        else if (gpuWaitShare > kFenceShare)   f.bottleneck = Bottleneck::GpuBound;
        else                                   f.bottleneck = Bottleneck::CpuBound;
    }

    // ---- Hitches ----
    f.hitchCount     = m_hitchCount;
    f.lastHitchMs    = m_lastHitchMs;
    f.lastHitchPhase = m_lastHitchPhase;

    // ---- GPU ----
    if (m_gpuFrameWindow.Count() > 0) {
        const StatSummary g = m_gpuFrameWindow.Summarize();
        f.gpuTotalMs    = g.avg;
        f.gpuTotalP99Ms = g.p99;
        f.gpuTotalMaxMs = g.max;
    }
    f.gpuPassCount = m_gpuPassCount;
    for (uint32_t i = 0; i < m_gpuPassCount; ++i) {
        const StatSummary g = m_gpuPassWindows[i].Summarize();
        f.gpuPasses[i] = GpuPassMetrics{m_gpuPassNames[i], g.avg, g.p99, g.max};
    }

    // ---- bgfx ----
    if (m_bgfxCpuWindow.Count() > 0) {
        f.bgfxCpuMs           = m_bgfxCpuWindow.Summarize().avg;
        f.bgfxWaitRenderMs     = m_bgfxWaitRenderWindow.Summarize().avg;
        f.bgfxWaitSubmitMs     = m_bgfxWaitSubmitWindow.Summarize().avg;
        f.bgfxMaxGpuLatency    = m_bgfxMaxGpuLatency;
        f.bgfxNumDrawCalls     = m_bgfxNumDrawCalls;
        f.bgfxNumComputeCalls  = m_bgfxNumComputeCalls;
        f.bgfxNumBlits         = m_bgfxNumBlits;
    }

    // ---- Simulation (drain lock-free accumulators) ----
    {
        const uint64_t sumNs = m_simSumNs.exchange(0, std::memory_order_relaxed);
        const uint64_t cnt   = m_simCount.exchange(0, std::memory_order_relaxed);
        const uint64_t maxNs = m_simMaxNs.exchange(0, std::memory_order_relaxed);
        const double   dtSec = std::chrono::duration<double>(now - m_lastSimDrain).count();
        m_lastSimDrain = now;

        if (cnt > 0) {
            const float intervalAvgUs = static_cast<float>(static_cast<double>(sumNs) / static_cast<double>(cnt) * 1.0e-3);
            m_simAvgUs = (m_simAvgUs <= 0.0f) ? intervalAvgUs : (m_simAvgUs * 0.7f + intervalAvgUs * 0.3f);
        }
        m_simMaxRingUs[m_simMaxRingHead] = static_cast<float>(static_cast<double>(maxNs) * 1.0e-3);
        m_simMaxRingHead = (m_simMaxRingHead + 1) % m_simMaxRingUs.size();

        f.simTickUs       = m_simAvgUs;
        f.simTickMaxUs    = *std::max_element(m_simMaxRingUs.begin(), m_simMaxRingUs.end());
        f.simTicksPerSec  = (dtSec > 0.0) ? static_cast<float>(static_cast<double>(cnt) / dtSec) : 0.0f;
        f.simBacklogDrops = m_simBacklogDrops.load(std::memory_order_relaxed);

        // ---- Dedicated SimulationThread ----
        const uint64_t stSum  = m_stWorkSumNs.exchange(0, std::memory_order_relaxed);
        const uint64_t stCnt  = m_stCount.exchange(0, std::memory_order_relaxed);
        const uint64_t stMax  = m_stWorkMaxNs.exchange(0, std::memory_order_relaxed);
        const uint64_t stLate = m_stLateMaxNs.exchange(0, std::memory_order_relaxed);
        if (stCnt > 0) {
            const float avgUs = static_cast<float>(static_cast<double>(stSum) / static_cast<double>(stCnt) * 1.0e-3);
            m_stAvgUs = (m_stAvgUs <= 0.0f) ? avgUs : (m_stAvgUs * 0.7f + avgUs * 0.3f);
        }
        m_stWorkMaxRingUs[m_stRingHead] = static_cast<float>(static_cast<double>(stMax)  * 1.0e-3);
        m_stLateMaxRingUs[m_stRingHead] = static_cast<float>(static_cast<double>(stLate) * 1.0e-3);
        m_stRingHead = (m_stRingHead + 1) % m_stWorkMaxRingUs.size();

        f.simThreadTickUs          = m_stAvgUs;
        f.simThreadTickMaxUs       = *std::max_element(m_stWorkMaxRingUs.begin(), m_stWorkMaxRingUs.end());
        f.simThreadLateMaxUs       = *std::max_element(m_stLateMaxRingUs.begin(), m_stLateMaxRingUs.end());
        f.simThreadTicksPerSec     = (dtSec > 0.0) ? static_cast<float>(static_cast<double>(stCnt) / dtSec) : 0.0f;
        f.simThreadOverruns        = m_stOverruns.load(std::memory_order_relaxed);

        if (now - m_lastStOverrunReset >= std::chrono::seconds(1)) {
            f.simThreadOverrunsLastSec = m_stOverrunAccumulator.exchange(0, std::memory_order_relaxed);
            m_lastStOverrunReset       = now;
        } else {
            f.simThreadOverrunsLastSec = m_metrics.frame.simThreadOverrunsLastSec;
        }
    }

    // ---- Rollbacks: 1-second window, independent of connection state ----
    NetworkHealthMetrics& net = m_metrics.network;
    if (now - m_lastRollbackReset >= std::chrono::seconds(1)) {
        net.rollbacksLastSec = m_rollbackAccumulator.exchange(0, std::memory_order_relaxed);
        m_lastRollbackReset  = now;
    }
    net.lastDesyncDistance = m_lastDesyncDistance.load(std::memory_order_relaxed);

    ++m_snapshotSerial;
}

// -----------------------------------------------------------------------------
// GPU
// -----------------------------------------------------------------------------
uint32_t TelemetryCollector::RegisterGpuPass(const char* name) noexcept {
    if (m_gpuPassCount >= kMaxGpuPasses) return kInvalidGpuPass;
    m_gpuPassNames[m_gpuPassCount] = name;
    return m_gpuPassCount++;
}

void TelemetryCollector::RecordGpuFrame(float ms) noexcept {
    if (!(ms > 0.0f) || !std::isfinite(ms)) return;   // "not ready"/garbage must not become a 0 ms sample
    m_gpuFrameWindow.Push(ms);
}

void TelemetryCollector::RecordGpuPass(uint32_t passId, float ms) noexcept {
    if (passId >= m_gpuPassCount || !(ms >= 0.0f) || !std::isfinite(ms)) return;
    m_gpuPassWindows[passId].Push(ms);
}

void TelemetryCollector::RecordBgfxStats(const BgfxFrameStats& s) noexcept {
    m_bgfxCpuWindow.Push(s.cpuTimeMs);
    m_bgfxWaitRenderWindow.Push(s.waitRenderMs);
    m_bgfxWaitSubmitWindow.Push(s.waitSubmitMs);
    if (s.gpuTimeMs > 0.0f && std::isfinite(s.gpuTimeMs)) {
        RecordGpuFrame(s.gpuTimeMs);   // Reuses the existing gpuTotalMs/percentile plumbing
    }
    m_bgfxMaxGpuLatency   = s.maxGpuLatencyFrames;
    m_bgfxNumDrawCalls    = s.numDrawCalls;
    m_bgfxNumComputeCalls = s.numComputeCalls;
    m_bgfxNumBlits        = s.numBlits;
}

// -----------------------------------------------------------------------------
// Simulation (lock-free)
// -----------------------------------------------------------------------------
void TelemetryCollector::RecordSimTick(float microseconds) noexcept {
    if (!(microseconds >= 0.0f) || !std::isfinite(microseconds)) return;
    const uint64_t ns = static_cast<uint64_t>(static_cast<double>(microseconds) * 1000.0);
    m_simSumNs.fetch_add(ns, std::memory_order_relaxed);
    m_simCount.fetch_add(1, std::memory_order_relaxed);
    uint64_t prev = m_simMaxNs.load(std::memory_order_relaxed);
    while (ns > prev && !m_simMaxNs.compare_exchange_weak(prev, ns, std::memory_order_relaxed)) {
        // prev reloaded by compare_exchange_weak
    }
}

void TelemetryCollector::RecordSimThreadTick(float workUs, float latenessUs, bool overrun) noexcept {
    if (!(workUs >= 0.0f) || !std::isfinite(workUs)) return;
    const uint64_t workNs = static_cast<uint64_t>(static_cast<double>(workUs) * 1000.0);
    const uint64_t lateNs = (latenessUs > 0.0f && std::isfinite(latenessUs))
                          ? static_cast<uint64_t>(static_cast<double>(latenessUs) * 1000.0) : 0;
    m_stWorkSumNs.fetch_add(workNs, std::memory_order_relaxed);
    m_stCount.fetch_add(1, std::memory_order_relaxed);
    AtomicMax(m_stWorkMaxNs, workNs);
    AtomicMax(m_stLateMaxNs, lateNs);
    if (overrun) {
        m_stOverruns.fetch_add(1, std::memory_order_relaxed);
        m_stOverrunAccumulator.fetch_add(1, std::memory_order_relaxed);
    }
}

void TelemetryCollector::SyncRollbackCount(uint32_t cumulativeCount) noexcept {
    if (!m_mispredictionSynced || cumulativeCount < m_lastMispredictionCount) {   // first call or counter reset (reconnect)
        m_lastMispredictionCount = cumulativeCount;
        m_mispredictionSynced = true;
        return;
    }
    const uint32_t delta = cumulativeCount - m_lastMispredictionCount;
    m_lastMispredictionCount = cumulativeCount;
    if (delta > 0) m_rollbackAccumulator.fetch_add(delta, std::memory_order_relaxed);
}

// -----------------------------------------------------------------------------
// Network
// -----------------------------------------------------------------------------
void TelemetryCollector::UpdateNetwork(HSteamNetConnection conn) noexcept {
    if (conn == k_HSteamNetConnection_Invalid) {
        MarkNetworkDisconnected();
        return;
    }

    // GNS statistics only change a few times per second: polling at frame rate just burns
    // CPU (it takes an internal lock) and turns the jitter estimate into noise.
    const auto now = Clock::now();
    if (now - m_lastNetPoll < kNetworkPollInterval) return;
    m_lastNetPoll = now;

    ISteamNetworkingSockets* sockets = SteamNetworkingSockets();
    if (!sockets) return;

    SteamNetConnectionRealTimeStatus_t status{};
    if (!sockets->GetConnectionRealTimeStatus(conn, &status, 0, nullptr)) {
        MarkNetworkDisconnected();
        return;
    }

    NetworkHealthMetrics& net = m_metrics.network;
    net.connected = (status.m_eState == k_ESteamNetworkingConnectionState_Connected);

    // Ping: -1 means "unknown yet" - keep the last good value instead of polluting the window.
    // GNS measures the exact socket ping (including simulated FakePacketLag).
    if (status.m_nPing >= 0) {
        m_lastGoodPing = status.m_nPing;
        m_pingWindow.Push(static_cast<float>(m_lastGoodPing));
    }
    net.pingMs = m_lastGoodPing;
    if (m_pingWindow.Count() > 0) {
        const StatSummary p = m_pingWindow.Summarize();
        net.pingMinMs = static_cast<int>(std::lround(p.min));
        net.pingAvgMs = static_cast<int>(std::lround(p.avg));
        net.pingMaxMs = static_cast<int>(std::lround(p.max));
        net.jitterMs  = p.stdDev;   // Ping variance over the window
    }

    // Packet loss: negative quality = not measured yet (previously this became 200% loss).
    bool validIn = false, validOut = false;
    net.packetLossInPct  = LossPercentFromQuality(status.m_flConnectionQualityLocal,  validIn);
    net.packetLossOutPct = LossPercentFromQuality(status.m_flConnectionQualityRemote, validOut);
    net.qualityValid     = validIn && validOut;

    net.bandwidthInKbps  = (status.m_flInBytesPerSec  * 8.0f) / 1000.0f;
    net.bandwidthOutKbps = (status.m_flOutBytesPerSec * 8.0f) / 1000.0f;
    net.pendingUnreliableBytes = status.m_cbPendingUnreliable;
}

void TelemetryCollector::MarkNetworkDisconnected() noexcept {
    NetworkHealthMetrics& net = m_metrics.network;
    if (!net.connected && m_pingWindow.Count() == 0) return;   // Already clear: keep this per-frame call free

    net.connected = false;
    net.qualityValid = false;
    net.pingMs = net.pingMinMs = net.pingAvgMs = net.pingMaxMs = 0;
    net.jitterMs = 0.0f;
    net.packetLossInPct = net.packetLossOutPct = 0.0f;
    net.bandwidthInKbps = net.bandwidthOutKbps = 0.0f;
    net.pendingUnreliableBytes = 0;
    m_pingWindow.Clear();
    m_lastGoodPing = 0;
}

void TelemetryCollector::RecordRollback(float desyncDistance) noexcept {
    m_rollbackAccumulator.fetch_add(1, std::memory_order_relaxed);
    m_lastDesyncDistance.store(desyncDistance, std::memory_order_relaxed);
}

// -----------------------------------------------------------------------------
// Human-readable report (console command, log-on-hitch, bug reports)
// -----------------------------------------------------------------------------
size_t TelemetryCollector::FormatReport(char* out, size_t capacity) const noexcept {
    if (!out || capacity == 0) return 0;
    out[0] = '\0';
    size_t len = 0;

    const ClientFrameMetrics&   f   = m_metrics.frame;
    const NetworkHealthMetrics& net = m_metrics.network;

    Appendf(out, capacity, len, "=== Performance report (window: %llu frames) ===\n", static_cast<unsigned long long>(m_frameWindow.Count()));
    Appendf(out, capacity, len, "Frame  avg %.2f ms (%.0f FPS) | p99 %.2f ms (1%% low %.0f FPS) | max %.2f | stddev %.2f | limit %s\n",
           static_cast<double>(f.frameTimeAvgMs), static_cast<double>(f.fps),
           static_cast<double>(f.frameTimeP99Ms), static_cast<double>(f.onePercentLowFps),
           static_cast<double>(f.frameTimeMaxMs), static_cast<double>(f.frameTimeStdDevMs),
           f.fpsLimit > 0 ? "on" : "off");
    Appendf(out, capacity, len, "CPU    work avg %.2f ms (p99 %.2f) | GPU avg %.2f ms (p99 %.2f, max %.2f)\n",
           static_cast<double>(f.cpuTotalMs), static_cast<double>(f.cpuTotalP99Ms),
           static_cast<double>(f.gpuTotalMs), static_cast<double>(f.gpuTotalP99Ms), static_cast<double>(f.gpuTotalMaxMs));
    Appendf(out, capacity, len, "Verdict: %s | most expensive CPU work: %s\n",
           GetBottleneckName(f.bottleneck), GetPhaseName(f.dominantWorkPhase));
    if (f.bgfxCpuMs > 0.0f || f.bgfxWaitSubmitMs > 0.0f) {
        Appendf(out, capacity, len,
            "bgfx   cpu %.2f ms | waitRender %.2f ms | waitSubmit %.2f ms | latency %u frames | draws %u compute %u blits %u\n",
            static_cast<double>(f.bgfxCpuMs), static_cast<double>(f.bgfxWaitRenderMs),
            static_cast<double>(f.bgfxWaitSubmitMs), f.bgfxMaxGpuLatency,
            f.bgfxNumDrawCalls, f.bgfxNumComputeCalls, f.bgfxNumBlits);
    }
    Appendf(out, capacity, len, "Sim    tick avg %.0f us, worst %.0f us @ %.1f ticks/s | backlog drops %u\n",
           static_cast<double>(f.simTickUs), static_cast<double>(f.simTickMaxUs),
           static_cast<double>(f.simTicksPerSec), f.simBacklogDrops);
    if (f.simThreadTicksPerSec > 0.0f) {
        Appendf(out, capacity, len, "SimThr tick avg %.0f us, worst %.0f us | start lateness worst %.0f us | %.1f ticks/s | overruns %u\n",
                static_cast<double>(f.simThreadTickUs), static_cast<double>(f.simThreadTickMaxUs),
                static_cast<double>(f.simThreadLateMaxUs), static_cast<double>(f.simThreadTicksPerSec),
                f.simThreadOverruns);
    }
    Appendf(out, capacity, len, "Hitch  %u total | last %.1f ms in %s\n", f.hitchCount, static_cast<double>(f.lastHitchMs), GetPhaseName(f.lastHitchPhase));

    Appendf(out, capacity, len, "\n%-16s %-5s %8s %8s %8s %7s\n", "Phase", "Kind", "avg ms", "p99 ms", "max ms", "% frame");
    for (const CpuPhase p : RankPhasesByAvg(f)) {
        const PhaseMetrics& pm = f.phases[PhaseIndex(p)];
        if (pm.avgMs <= 0.0f && pm.maxMs <= 0.0f) continue;
        Appendf(out, capacity, len, "%-16s %-5s %8.3f %8.3f %8.3f %6.1f%%\n", GetPhaseName(p), GetPhaseKindName(GetPhaseKind(p)),
               static_cast<double>(pm.avgMs), static_cast<double>(pm.p99Ms), static_cast<double>(pm.maxMs),
               static_cast<double>(pm.sharePct));
    }
    Appendf(out, capacity, len, "%-16s %-5s %8.3f\n", "Unaccounted", "-", static_cast<double>(f.unaccountedMs));

    if (f.gpuPassCount > 0) {
        Appendf(out, capacity, len, "\n%-16s %8s %8s %8s\n", "GPU pass", "avg ms", "p99 ms", "max ms");
        for (uint32_t i = 0; i < f.gpuPassCount; ++i) {
            Appendf(out, capacity, len, "%-16s %8.3f %8.3f %8.3f\n", f.gpuPasses[i].name ? f.gpuPasses[i].name : "?",
                   static_cast<double>(f.gpuPasses[i].avgMs), static_cast<double>(f.gpuPasses[i].p99Ms),
                   static_cast<double>(f.gpuPasses[i].maxMs));
        }
    }

    if (net.connected) {
        Appendf(out, capacity, len, "\nNet    ping %d ms (min %d / avg %d / max %d) jitter %.1f ms | loss in %.1f%% out %.1f%%%s\n",
               net.pingMs, net.pingMinMs, net.pingAvgMs, net.pingMaxMs, static_cast<double>(net.jitterMs),
               static_cast<double>(net.packetLossInPct), static_cast<double>(net.packetLossOutPct),
               net.qualityValid ? "" : " (measuring)");
        Appendf(out, capacity, len, "       in %.0f kbps out %.0f kbps | queued %d B | rollbacks/s %u (last desync %.3f) | tick delta %d\n",
               static_cast<double>(net.bandwidthInKbps), static_cast<double>(net.bandwidthOutKbps),
               net.pendingUnreliableBytes, net.rollbacksLastSec, static_cast<double>(net.lastDesyncDistance),
               net.tickDelta);
    } else {
        Appendf(out, capacity, len, "\nNet    not connected\n");
    }
    return len;
}

} // namespace client