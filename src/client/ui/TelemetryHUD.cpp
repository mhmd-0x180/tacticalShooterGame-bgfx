#include "TelemetryHUD.hpp"
#include "core/ConsoleVariables.hpp"

#include <iostream>
#include <cstdio>
#include <cmath>
#include <cstdarg>
#include <algorithm>

namespace client::ui {

namespace {

// Bounds-checked snprintf-append. Never overflows `buf`, always NUL-terminated.
void AppendLine(char* buf, size_t capacity, size_t& len, const char* fmt, ...) noexcept {
    if (len + 1 >= capacity) return;
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(buf + len, capacity - len, fmt, args);
    va_end(args);
    if (n > 0) len = std::min(len + static_cast<size_t>(n), capacity - 1);
}

} // namespace

TelemetryHUD::~TelemetryHUD() noexcept {
    Shutdown();
}

bool TelemetryHUD::Initialize(Rml::Context* context, const std::string& rmlPath) noexcept {
    if (!context) {
        std::cerr << "[TelemetryHUD] Null RmlUi context provided." << std::endl;
        return false;
    }

    m_context = context;

    // 1. Register and bind DataModel "metrics"
    Rml::DataModelConstructor constructor = m_context->CreateDataModel("metrics");
    if (!constructor) {
        std::cerr << "[TelemetryHUD] Failed to create RmlUi data model 'metrics'!" << std::endl;
        return false;
    }

    constructor.Bind("fps", &m_fps);
    constructor.Bind("fps_limit", &m_fpsLimit);
    constructor.Bind("frame_time", &m_frameTime);
    constructor.Bind("one_percent_low", &m_onePercentLow);
    constructor.Bind("cpu_time", &m_cpuTime);
    constructor.Bind("gpu_time", &m_gpuTime);
    constructor.Bind("ui_time", &m_uiTime);
    constructor.Bind("rtt", &m_rtt);
    constructor.Bind("msaa", &m_msaa);
    constructor.Bind("aniso", &m_aniso);
    constructor.Bind("mipmaps", &m_mipmaps);
    constructor.Bind("window_mode", &m_windowMode);

    constructor.Bind("verdict", &m_verdict);
    constructor.Bind("dominant_phase", &m_dominantPhase);
    constructor.Bind("frame_stats", &m_frameStats);
    constructor.Bind("phase_table", &m_phaseTable);
    constructor.Bind("sim_fixed", &m_simFixed);
    constructor.Bind("sim_thread", &m_simThreadInfo);
    constructor.Bind("gpu_pass_table", &m_gpuPassTable);
    constructor.Bind("bgfx_stats", &m_bgfxStats);
    constructor.Bind("net_status", &m_netStatus);
    constructor.Bind("net_ping_detail", &m_netPingDetail);
    constructor.Bind("net_loss", &m_netLoss);
    constructor.Bind("net_bandwidth", &m_netBandwidth);
    constructor.Bind("net_rollback", &m_netRollback);
    constructor.Bind("net_timeline", &m_netTimeline);

    // Navigation & Position Bindings
    constructor.Bind("nav_mode", &m_navMode);
    constructor.Bind("nav_pos", &m_navPos);
    constructor.Bind("nav_vel", &m_navVel);
    constructor.Bind("nav_angles", &m_navAngles);
    constructor.Bind("nav_controls", &m_navControls);

    m_dataModelHandle = constructor.GetModelHandle();

    // 2. Load RML Document with multi-path fallbacks
    const std::string candidatePaths[] = {
        rmlPath,
        "assets/ui/perf_metrics.rml",
        "bin/assets/ui/perf_metrics.rml",
        "../assets/ui/perf_metrics.rml",
        "../../assets/ui/perf_metrics.rml"
    };

    for (const auto& path : candidatePaths) {
        m_document = m_context->LoadDocument(path);
        if (m_document) {
            break;
        }
    }

    if (!m_document) {
        std::cerr << "[TelemetryHUD] Failed to load RML document from path: " << rmlPath << std::endl;
        return false;
    }

    const bool showTelemetry = core::cl_showtelemetry.GetBool();
    m_visible = showTelemetry;
    if (m_visible) {
        m_document->Show();
    } else {
        m_document->Hide();
    }

    std::cout << "[TelemetryHUD] Telemetry HUD initialized (visible: " << (m_visible ? "true" : "false") << ")." << std::endl;
    return true;
}

void TelemetryHUD::Shutdown() noexcept {
    if (m_document) {
        m_document->Close();
        m_document = nullptr;
    }
    m_context = nullptr;
}

void TelemetryHUD::Update(const PerformanceMetrics& metrics, int msaa, const char* windowMode, const char* aniso, bool mipmaps, const char* timeline) noexcept {
    char buf[32];

    // Format metrics with clean numeric representation
    std::snprintf(buf, sizeof(buf), "%.0f", static_cast<double>(metrics.frame.fps));
    m_fps = buf;

    if (metrics.frame.fpsLimit > 0) {
        std::snprintf(buf, sizeof(buf), "%d", metrics.frame.fpsLimit);
        m_fpsLimit = buf;
    } else {
        m_fpsLimit = "UNLIMITED";
    }

    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(metrics.frame.frameTimeMs));
    m_frameTime = buf;

    std::snprintf(buf, sizeof(buf), "%.0f", static_cast<double>(metrics.frame.onePercentLowFps));
    m_onePercentLow = buf;

    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(metrics.frame.cpuTotalMs));
    m_cpuTime = buf;

    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(metrics.frame.gpuTotalMs));
    m_gpuTime = buf;

    std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(metrics.frame.uiTimeMs));
    m_uiTime = buf;

    std::snprintf(buf, sizeof(buf), "%d", metrics.network.pingMs);
    m_rtt = buf;

    if (msaa > 0) {
        std::snprintf(buf, sizeof(buf), "%dx", msaa);
        m_msaa = buf;
    } else {
        m_msaa = "OFF";
    }

    m_aniso = aniso ? aniso : "OFF";
    m_mipmaps = mipmaps ? "ON" : "OFF";
    m_windowMode = windowMode ? windowMode : "WINDOWED";
    m_netTimeline = (timeline && timeline[0] != '\0') ? timeline : "";

    // ---- Bottleneck verdict + dominant CPU phase ----
    const auto& f = metrics.frame;
    m_verdict = (f.bottleneck == Bottleneck::Unknown) ? "Warming up..." : GetBottleneckName(f.bottleneck);
    m_dominantPhase = GetPhaseName(f.dominantWorkPhase);

    // ---- Frame distribution + hitches ----
    {
        char b[160]; size_t n = 0;
        AppendLine(b, sizeof(b), n, "p99 %.2f ms | max %.2f ms | stddev %.2f ms",
                   static_cast<double>(f.frameTimeP99Ms), static_cast<double>(f.frameTimeMaxMs),
                   static_cast<double>(f.frameTimeStdDevMs));
        if (f.hitchCount > 0) {
            AppendLine(b, sizeof(b), n, "\nHitches: %u (last %.1f ms in %s)",
                       f.hitchCount, static_cast<double>(f.lastHitchMs), GetPhaseName(f.lastHitchPhase));
        }
        m_frameStats = b;
    }

    // ---- Top CPU phases by average cost ----
    {
        char b[512]; size_t n = 0;
        int shown = 0;
        for (const CpuPhase p : RankPhasesByAvg(f)) {
            const PhaseMetrics& pm = f.phases[PhaseIndex(p)];
            if (pm.avgMs <= 0.0f) continue;
            AppendLine(b, sizeof(b), n, "%-13s %6.2f ms  %5.1f%%\n",
                       GetPhaseName(p), static_cast<double>(pm.avgMs), static_cast<double>(pm.sharePct));
            if (++shown >= 6) break;
        }
        if (f.unaccountedMs > 0.01f) {
            const float pct = (f.frameTimeAvgMs > 0.0001f) ? (f.unaccountedMs / f.frameTimeAvgMs * 100.0f) : 0.0f;
            AppendLine(b, sizeof(b), n, "%-13s %6.2f ms  %5.1f%%\n",
                       "Unaccounted", static_cast<double>(f.unaccountedMs), static_cast<double>(pct));
        }
        m_phaseTable = b;
    }

    // ---- Simulation: main-thread fixed-step accumulator ----
    {
        char b[160]; size_t n = 0;
        AppendLine(b, sizeof(b), n, "tick %.0f us (worst %.0f) | %.0f ticks/s",
                   static_cast<double>(f.simTickUs), static_cast<double>(f.simTickMaxUs),
                   static_cast<double>(f.simTicksPerSec));
        if (f.simBacklogDrops > 0) {
            AppendLine(b, sizeof(b), n, " | backlog drops %u", f.simBacklogDrops);
        }
        m_simFixed = b;
    }

    // ---- Simulation: dedicated 128 Hz worker thread ----
    if (f.simThreadTicksPerSec > 0.0f) {
        char b[192]; size_t n = 0;
        AppendLine(b, sizeof(b), n, "tick %.0f us (worst %.0f) | lateness worst %.0f us | %.0f ticks/s",
                   static_cast<double>(f.simThreadTickUs), static_cast<double>(f.simThreadTickMaxUs),
                   static_cast<double>(f.simThreadLateMaxUs), static_cast<double>(f.simThreadTicksPerSec));
        if (f.simThreadOverruns > 0 || f.simThreadOverrunsLastSec > 0) {
            AppendLine(b, sizeof(b), n, " | overruns %u/s (total %u)", f.simThreadOverrunsLastSec, f.simThreadOverruns);
        }
        m_simThreadInfo = b;
    } else {
        m_simThreadInfo = "not running";
    }

    // ---- GPU per-pass breakdown ----
    if (f.gpuPassCount > 0) {
        char b[384]; size_t n = 0;
        for (uint32_t i = 0; i < f.gpuPassCount; ++i) {
            const GpuPassMetrics& gp = f.gpuPasses[i];
            if (gp.avgMs <= 0.0f && gp.maxMs <= 0.0f) continue;
            AppendLine(b, sizeof(b), n, "%-13s %6.2f ms  (max %5.2f)\n",
                       gp.name ? gp.name : "?", static_cast<double>(gp.avgMs), static_cast<double>(gp.maxMs));
        }
        m_gpuPassTable = b;
    } else {
        m_gpuPassTable = "";
    }

    // ---- bgfx stats ----
    if (f.bgfxCpuMs > 0.0f || f.bgfxWaitSubmitMs > 0.0f) {
        char b[160]; size_t n = 0;
        AppendLine(b, sizeof(b), n, "cpu %.2f | gpu %.2f | waitRender %.2f | waitSubmit %.2f | draws %u",
                   static_cast<double>(f.bgfxCpuMs), static_cast<double>(f.gpuTotalMs),
                   static_cast<double>(f.bgfxWaitRenderMs), static_cast<double>(f.bgfxWaitSubmitMs),
                   f.bgfxNumDrawCalls);
        m_bgfxStats = b;
    } else {
        m_bgfxStats = "";
    }

    // ---- Network detail ----
    const auto& net = metrics.network;
    if (net.connected) {
        m_netStatus = net.qualityValid ? "Connected" : "Connected (measuring...)";

        char b[128]; size_t n = 0;
        AppendLine(b, sizeof(b), n, "min %d / avg %d / max %d ms | jitter %.1f ms",
                   net.pingMinMs, net.pingAvgMs, net.pingMaxMs, static_cast<double>(net.jitterMs));
        m_netPingDetail = b;

        if (net.qualityValid) {
            std::snprintf(b, sizeof(b), "in %.1f%% / out %.1f%%", static_cast<double>(net.packetLossInPct),
                          static_cast<double>(net.packetLossOutPct));
            m_netLoss = b;
        } else {
            m_netLoss = "measuring...";
        }

        std::snprintf(b, sizeof(b), "in %.0f kbps / out %.0f kbps | queued %d B",
                      static_cast<double>(net.bandwidthInKbps), static_cast<double>(net.bandwidthOutKbps),
                      net.pendingUnreliableBytes);
        m_netBandwidth = b;

        n = 0;
        AppendLine(b, sizeof(b), n, "%u/s", net.rollbacksLastSec);
        if (net.rollbacksLastSec > 0) {
            AppendLine(b, sizeof(b), n, " (last desync %.3f)", static_cast<double>(net.lastDesyncDistance));
        }
        AppendLine(b, sizeof(b), n, " | lead %d", net.tickDelta);
        m_netRollback = b;
    } else {
        m_netStatus = "Disconnected";
        m_netPingDetail = "";
        m_netLoss = "";
        m_netBandwidth = "";
        m_netRollback = "";
    }

    m_netTimeline = timeline ? timeline : "";

    // Notify RmlUi data model of dirty state
    if (m_dataModelHandle) {
        m_dataModelHandle.DirtyAllVariables();
    }
}

void TelemetryHUD::UpdateNavigation(
    float posX, float posY, float posZ,
    float velX, float velY, float velZ,
    float pitch, float yaw,
    bool isFreeCam,
    float flySpeed
) noexcept {
    char buf[128];

    m_navMode = isFreeCam ? "FREE FLY (Noclip)" : "WALK (Physics)";

    std::snprintf(buf, sizeof(buf), "X:%.0f Y:%.0f Z:%.0f", posX, posY, posZ);
    m_navPos = buf;

    if (isFreeCam) {
        std::snprintf(buf, sizeof(buf), "%.0f u/s [Fly]", flySpeed);
    } else {
        const float speed2D = std::sqrt(velX * velX + velY * velY);
        if (std::abs(velZ) > 0.5f) {
            std::snprintf(buf, sizeof(buf), "%.1f u/s (Z: %+.0f)", speed2D, velZ);
        } else {
            std::snprintf(buf, sizeof(buf), "%.1f u/s", speed2D);
        }
    }
    m_navVel = buf;

    std::snprintf(buf, sizeof(buf), "P:%.0f deg Y:%.0f deg", pitch, yaw);
    m_navAngles = buf;

    if (isFreeCam) {
        std::snprintf(buf, sizeof(buf), "Speed:%.0f | WASD:Fly | Spc/Ctrl:Z | Shift:Turbo | Wheel", flySpeed);
        m_navControls = buf;
    } else {
        m_navControls = "WASD:Walk | Space:Jump | Ctrl:Duck | V:FreeCam | < >:SFX";
    }

    if (m_dataModelHandle) {
        m_dataModelHandle.DirtyVariable("nav_mode");
        m_dataModelHandle.DirtyVariable("nav_pos");
        m_dataModelHandle.DirtyVariable("nav_vel");
        m_dataModelHandle.DirtyVariable("nav_angles");
        m_dataModelHandle.DirtyVariable("nav_controls");
    }
}

void TelemetryHUD::SetVisible(bool visible) noexcept {
    m_visible = visible;
    if (m_document) {
        if (m_visible) {
            m_document->Show();
        } else {
            m_document->Hide();
        }
    }
}

} // namespace client::ui
