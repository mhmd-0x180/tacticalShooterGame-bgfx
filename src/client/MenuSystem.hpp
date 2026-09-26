#pragma once
// src/client/MenuSystem.hpp
//
// In-game tactical settings and developer pause menu powered by RmlUi reactive data models.
// ESC toggles the menu shell. Uncaptures/restores SDL3 relative mouse mode.
// Non-blocking: simulation ticks uninterrupted on the client and server.
//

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

#include <SDL3/SDL.h>

#include "core/ConsoleVariables.hpp"
#include "core/Logger.hpp"

#include <string>
#include <unordered_map>

namespace client {

/// Fully functional data model bound to ConsoleVariables.hpp CVars for the Debug tab
struct DebugTabModel {
    bool drawHitboxes{false};
    bool showTelemetry{true};
    bool showNetGhost{false};
    bool showNetTimeline{false};
    bool dumpTick{true};
    bool showCollision{false};
    bool drawBulletTracer{true};
    bool drawBulletImpact{true};
    bool svCheats{false};
    float fakePing{0.0f};
    float fakeLoss{0.0f};
};

/// Fully functional data model for the Audio tab
struct AudioTabModel {
    float masterVolume{1.0f};
    float sfxVolume{1.0f};
    float weaponVolume{1.0f};
    float footstepVolume{1.0f};
    float uiVolume{1.0f};
    float ambientVolume{1.0f};
    int   masterPercent{100};
    int   sfxPercent{100};
    int   weaponPercent{100};
    int   footstepPercent{100};
    int   uiPercent{100};
    int   ambientPercent{100};
};

class MenuSystem {
public:
    MenuSystem() noexcept = default;
    ~MenuSystem() noexcept;

    // Non-copyable
    MenuSystem(const MenuSystem&) = delete;
    MenuSystem& operator=(const MenuSystem&) = delete;

    /// Lifecycle
    bool Init(Rml::Context* sharedContext, SDL_Window* window = nullptr) noexcept;
    void Shutdown() noexcept;

    /// Window association (if not passed during Init)
    void SetWindow(SDL_Window* window) noexcept { m_window = window; }

    /// State queries
    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }
    [[nodiscard]] bool ShouldQuit() const noexcept { return m_quitRequested; }

    /// Visibility controls
    void Show() noexcept;
    void Hide() noexcept;
    void Toggle() noexcept;

    /// Tab management
    void SetTab(const std::string& tabName) noexcept;
    [[nodiscard]] const std::string& GetCurrentTab() const noexcept { return m_currentTab; }

    /// Route SDL3 events; returns true if event was consumed (menu is open or ESC toggled)
    [[nodiscard]] bool ProcessEvent(const SDL_Event& event) noexcept;

    /// Per-frame update: conditional on menu being open, syncs models only when active
    void Update() noexcept;

    /// Bidirectional sync with ConsoleVariables.hpp registry
    void SyncDebugModelFromCVars() noexcept;
    void SyncDebugModelToCVars() noexcept;

    /// Audio sync with AudioSystem and ConsoleVariables.hpp
    void SyncAudioModelFromCVars() noexcept;
    void SyncAudioModelToCVars() noexcept;

    /// Clean application quit requested via UI shell
    void RequestQuit() noexcept;

private:
    [[nodiscard]] Rml::ElementDocument* LoadDocumentWithFallbacks(const std::string& relPath) noexcept;

    Rml::Context*                       m_context{nullptr};
    SDL_Window*                         m_window{nullptr};
    Rml::DataModelHandle                m_dataModelHandle;

    Rml::ElementDocument*               m_shellDoc{nullptr};
    std::unordered_map<std::string, Rml::ElementDocument*> m_tabDocs;

    std::string                         m_currentTab{"debug"};
    bool                                m_open{false};
    bool                                m_quitRequested{false};

    DebugTabModel                       m_debugModel{};
    AudioTabModel                       m_audioModel{};
};

} // namespace client
