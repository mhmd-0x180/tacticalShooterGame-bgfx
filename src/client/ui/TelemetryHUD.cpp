#include "TelemetryHUD.hpp"

#include <iostream>
#include <cstdio>
#include <cmath>

namespace client::ui {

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

    m_document->Show();
    m_visible = true;

    std::cout << "[TelemetryHUD] Telemetry HUD initialized and bound successfully." << std::endl;
    return true;
}

void TelemetryHUD::Shutdown() noexcept {
    if (m_document) {
        m_document->Close();
        m_document = nullptr;
    }
    m_context = nullptr;
}

void TelemetryHUD::Update(const PerformanceMetrics& metrics) noexcept {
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
        m_navControls = "WASD:Walk | Space:Jump | Ctrl:Duck | V:Free Fly";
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
