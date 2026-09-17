#pragma once

#include <cstdint>
#include <array>
#include <chrono>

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

// -----------------------------------------------------------------------------
// Telemetry Data Models
// -----------------------------------------------------------------------------
struct ClientFrameMetrics {
    float fps{0.0f};              // Rolling average frames per second
    float frameTimeMs{0.0f};      // Latest instantaneous frame time in milliseconds
    float onePercentLowFps{0.0f}; // 99th percentile frame time inverted to FPS (1% lows)
    float cpuTotalMs{0.0f};       // Total CPU frame time (input + simulation + draw submission)
    float gpuTotalMs{0.0f};       // Total GPU frame time measured via timestamp queries
    float simTickUs{0.0f};        // Duration of latest 128 Hz simulation tick in microseconds
    float renderPassMs{0.0f};     // Duration of Forward+ geometry and clustered light pass
    float uiTimeMs{0.0f};         // Duration of RmlUi / HUD layout and render dispatch
    int   fpsLimit{240};          // Active frame rate limit (240 by default, 0 = unlimited)
};

struct NetworkHealthMetrics {
    int      pingMs{0};                 // Current round-trip latency in milliseconds
    float    packetLossInPct{0.0f};     // Inbound packet loss percentage (0.0 to 100.0)
    float    packetLossOutPct{0.0f};    // Outbound packet loss percentage (0.0 to 100.0)
    float    jitterMs{0.0f};            // Latency jitter / ping variance in milliseconds
    float    bandwidthInKbps{0.0f};     // Inbound throughput in kilobits per second
    float    bandwidthOutKbps{0.0f};    // Outbound throughput in kilobits per second
    int32_t  pendingUnreliableBytes{0}; // Bytes queued for transmission
    int32_t  tickDelta{0};              // Tick divergence between client prediction and server
    uint32_t rollbacksLastSec{0};       // Number of prediction reconciliation rollbacks in last sec
    float    lastDesyncDistance{0.0f};  // Positional error distance triggering the latest rollback
};

struct PerformanceMetrics {
    ClientFrameMetrics   frame{};
    NetworkHealthMetrics network{};
};

// -----------------------------------------------------------------------------
// RAII High-Resolution CPU Scope Timers (Zero Heap Allocations)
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

// -----------------------------------------------------------------------------
// Zero-Allocation Rolling Telemetry Collector
// -----------------------------------------------------------------------------
class TelemetryCollector {
public:
    static constexpr size_t kHistoryCapacity = 256;

    TelemetryCollector() noexcept;

    /// Pushes a new frame time sample in milliseconds, updating rolling FPS and 1% low FPS.
    void PushFrameTime(float frameTimeMs) noexcept;

    /// Calls SteamNetworkingSockets()->GetConnectionRealTimeStatus() to populate network metrics.
    void UpdateNetwork(HSteamNetConnection conn) noexcept;

    /// Records a client-side prediction rollback event with the observed positional error.
    void RecordRollback(float desyncDistance) noexcept;

    /// Sets the latest simulation tick delta (divergence).
    void SetTickDelta(int32_t delta) noexcept { m_metrics.network.tickDelta = delta; }

    /// Returns the active combined performance metrics.
    [[nodiscard]] const PerformanceMetrics& GetMetrics() const noexcept { return m_metrics; }
    [[nodiscard]] PerformanceMetrics& GetMetricsMutable() noexcept { return m_metrics; }

    /// Returns the raw circular frame time history buffer.
    [[nodiscard]] const std::array<float, kHistoryCapacity>& GetFrameTimeHistory() const noexcept {
        return m_frameTimeHistory;
    }

private:
    PerformanceMetrics                  m_metrics{};
    std::array<float, kHistoryCapacity> m_frameTimeHistory{};
    size_t                              m_historyHead{0};
    size_t                              m_historyCount{0};
    float                               m_frameTimeSum{0.0f};

    uint32_t                            m_rollbackAccumulator{0};
    std::chrono::steady_clock::time_point m_lastRollbackResetTime{};
    int                                 m_previousPing{0};
};

} // namespace client
