#include "PerformanceMetrics.hpp"

#include <algorithm>
#include <cmath>

namespace client {

TelemetryCollector::TelemetryCollector() noexcept
    : m_lastRollbackResetTime(std::chrono::steady_clock::now()) {
    m_frameTimeHistory.fill(0.0f);
}

void TelemetryCollector::PushFrameTime(float frameTimeMs) noexcept {
    if (frameTimeMs <= 0.0f) return;

    // 1. Update rolling frame time circular buffer
    if (m_historyCount == kHistoryCapacity) {
        m_frameTimeSum -= m_frameTimeHistory[m_historyHead];
    }

    m_frameTimeHistory[m_historyHead] = frameTimeMs;
    m_frameTimeSum += frameTimeMs;

    m_historyHead = (m_historyHead + 1) % kHistoryCapacity;
    m_historyCount = std::min(m_historyCount + 1, kHistoryCapacity);

    // 2. Compute instantaneous and rolling average FPS
    m_metrics.frame.frameTimeMs = frameTimeMs;
    const float avgFrameTimeMs = m_frameTimeSum / static_cast<float>(m_historyCount);
    m_metrics.frame.fps = (avgFrameTimeMs > 0.0001f) ? (1000.0f / avgFrameTimeMs) : 0.0f;

    // 3. Compute 99th percentile frame time for true 1% low FPS using zero-allocation stack sort
    if (m_historyCount >= 10) {
        std::array<float, kHistoryCapacity> sortedHistory;
        std::copy_n(m_frameTimeHistory.data(), m_historyCount, sortedHistory.data());

        const size_t p99Index = static_cast<size_t>(
            std::floor(static_cast<float>(m_historyCount - 1) * 0.99f)
        );

        std::nth_element(
            sortedHistory.begin(),
            sortedHistory.begin() + p99Index,
            sortedHistory.begin() + m_historyCount
        );

        const float p99FrameTimeMs = sortedHistory[p99Index];
        m_metrics.frame.onePercentLowFps = (p99FrameTimeMs > 0.0001f) ? (1000.0f / p99FrameTimeMs) : 0.0f;
    } else {
        m_metrics.frame.onePercentLowFps = m_metrics.frame.fps;
    }
}

void TelemetryCollector::UpdateNetwork(HSteamNetConnection conn) noexcept {
    if (conn == k_HSteamNetConnection_Invalid) return;

    ISteamNetworkingSockets* sockets = SteamNetworkingSockets();
    if (!sockets) return;

    SteamNetConnectionRealTimeStatus_t status{};
    if (sockets->GetConnectionRealTimeStatus(conn, &status, 0, nullptr)) {
        m_metrics.network.pingMs = status.m_nPing;

        // Latency Jitter (Exponential Moving Average of delta ping)
        const float deltaPing = static_cast<float>(std::abs(status.m_nPing - m_previousPing));
        m_metrics.network.jitterMs = (m_metrics.network.jitterMs * 0.9f) + (deltaPing * 0.1f);
        m_previousPing = status.m_nPing;

        // Packet Loss (%) derived from connection delivery quality factors [0.0..1.0]
        const float lossIn  = std::max(0.0f, (1.0f - status.m_flConnectionQualityLocal)  * 100.0f);
        const float lossOut = std::max(0.0f, (1.0f - status.m_flConnectionQualityRemote) * 100.0f);
        m_metrics.network.packetLossInPct  = lossIn;
        m_metrics.network.packetLossOutPct = lossOut;

        // Bandwidth Throughput (kbps)
        m_metrics.network.bandwidthInKbps  = (status.m_flInBytesPerSec  * 8.0f) / 1000.0f;
        m_metrics.network.bandwidthOutKbps = (status.m_flOutBytesPerSec * 8.0f) / 1000.0f;

        // Queued Transmit Backlog
        m_metrics.network.pendingUnreliableBytes = status.m_cbPendingUnreliable;
    }

    // Update 1-second rolling rollback counter
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastRollbackResetTime);
    if (elapsed >= std::chrono::seconds(1)) {
        m_metrics.network.rollbacksLastSec = m_rollbackAccumulator;
        m_rollbackAccumulator = 0;
        m_lastRollbackResetTime = now;
    }
}

void TelemetryCollector::RecordRollback(float desyncDistance) noexcept {
    ++m_rollbackAccumulator;
    m_metrics.network.lastDesyncDistance = desyncDistance;
}

} // namespace client
