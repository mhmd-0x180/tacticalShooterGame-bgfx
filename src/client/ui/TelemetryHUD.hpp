#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#include <RmlUi/Core.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/DataModelHandle.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include "client/PerformanceMetrics.hpp"

#include <string>

namespace client::ui {

using EngineMetrics = client::PerformanceMetrics;

// -----------------------------------------------------------------------------
// TelemetryHUD: RmlUi-Powered Real-Time Performance & Network Overlay
// -----------------------------------------------------------------------------
class TelemetryHUD {
public:
    TelemetryHUD() noexcept = default;
    ~TelemetryHUD() noexcept;

    // Non-copyable
    TelemetryHUD(const TelemetryHUD&) = delete;
    TelemetryHUD& operator=(const TelemetryHUD&) = delete;

    /// Initializes RmlUi DataModel "metrics", loads document and displays HUD.
    bool Initialize(Rml::Context* context, const std::string& rmlPath = "assets/ui/perf_metrics.rml") noexcept;

    /// Closes document and cleans up data model bindings.
    void Shutdown() noexcept;

    /// Updates bound data model variables and marks dirty state.
    void Update(const PerformanceMetrics& metrics, int msaa = 4, const char* windowMode = "WINDOWED", const char* aniso = "16x", bool mipmaps = true, const char* timeline = nullptr) noexcept;

    /// Updates navigation, player position, velocity, and fly mode status in the HUD.
    void UpdateNavigation(
        float posX, float posY, float posZ,
        float velX, float velY, float velZ,
        float pitch, float yaw,
        bool isFreeCam,
        float flySpeed
    ) noexcept;

    /// Toggles HUD visibility on/off.
    void SetVisible(bool visible) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept { return m_visible; }

private:
    Rml::Context*         m_context{nullptr};
    Rml::ElementDocument* m_document{nullptr};
    Rml::DataModelHandle  m_dataModelHandle{};

    // Bound DataModel Variables - Performance
    Rml::String m_fps{"0"};
    Rml::String m_fpsLimit{"240"};
    Rml::String m_frameTime{"0.00"};
    Rml::String m_onePercentLow{"0"};
    Rml::String m_cpuTime{"0.00"};
    Rml::String m_gpuTime{"0.00"};
    Rml::String m_uiTime{"0.00"};
    Rml::String m_rtt{"0"};
    Rml::String m_msaa{"4x"};
    Rml::String m_aniso{"16x"};
    Rml::String m_mipmaps{"ON"};
    Rml::String m_windowMode{"WINDOWED"};

    // Bound DataModel Variables - Diagnostics (added)
    Rml::String m_verdict{"Warming up..."};
    Rml::String m_dominantPhase{"-"};
    Rml::String m_frameStats{""};        // p99 / max / stddev / hitches
    Rml::String m_phaseTable{""};        // multi-line, top phases by cost
    Rml::String m_simFixed{""};          // 128 Hz accumulator (main thread)
    Rml::String m_simThreadInfo{""};     // dedicated SimulationThread
    Rml::String m_gpuPassTable{""};      // multi-line, per-pass GPU cost
    Rml::String m_bgfxStats{""};         // bgfx frame stats (cpu/gpu/waitRender/waitSubmit/draws)
    Rml::String m_netStatus{"Disconnected"};
    Rml::String m_netPingDetail{""};     // min/avg/max + jitter
    Rml::String m_netLoss{""};
    Rml::String m_netBandwidth{""};
    Rml::String m_netRollback{""};
    Rml::String m_netTimeline{""};

    // Bound DataModel Variables - Navigation
    Rml::String m_navMode{"FREE FLY"};
    Rml::String m_navPos{"0, 0, 0"};
    Rml::String m_navVel{"0.0 u/s"};
    Rml::String m_navAngles{"0 / 0"};
    Rml::String m_navControls{""};

    bool        m_visible{true};
};

} // namespace client::ui
