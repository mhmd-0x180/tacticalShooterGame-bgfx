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

#include <functional>

namespace client {

/// Fully functional data model for the Buy Menu tab
struct BuyTabModel {
    int selectedWeaponId{1};
};

/// Server entry for reactive RmlUi data table
struct ServerEntryModel {
    std::string name{"Tactical Dedicated Server"};
    std::string map{"new_dust2"};
    int         players{0};
    int         maxPlayers{16};
    int         tickRate{128};
    int         ping{0};
    std::string ip{"127.0.0.1"};
    int         port{27015};
    bool        isConnected{false};
};

/// Map entry for reactive RmlUi map selection table
struct MapEntryModel {
    std::string id{"new_dust2"};
    std::string displayName{"Dust II (Remastered)"};
    std::string description{"Competitive desert tactical bomb defusal arena"};
    std::string thumbnail{"maps/thumbnails/new_dust2.png"};
    bool        isSelected{false};
};

/// Fully functional data model for the Maps tab
struct MapsTabModel {
    std::string activeMap{"new_dust2"};
    int         count{3};
    std::vector<MapEntryModel> list{};
};

/// Fully functional data model for the Servers tab
struct ServerTabModel {
    std::string directIp{"127.0.0.1:27015"};
    int         selectedIndex{-1};
    int         count{0};
    std::string connectedIp{"127.0.0.1"};
    int         connectedPort{27015};
    bool        hasActiveConnection{false};
    std::string statusMsg{""};
    std::string statusType{""}; // "connecting", "error", "success", or ""
    std::vector<ServerEntryModel> list{};
};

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

    // First-person viewmodel positioning & orientation
    float vmOffsetX{0.0f};
    float vmOffsetY{0.0f};
    float vmOffsetZ{0.0f};
    float vmPitch{0.0f};
    float vmYaw{0.0f};
    float vmRoll{0.0f};
    float vmFov{60.0f};
};

/// Fully functional data model for the Controls tab
struct ControlsTabModel {
    float sensitivity{1.0f};
    float mYaw{0.022f};
    float mPitch{0.022f};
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
    using WeaponSelectCallback = std::function<void(uint32_t weaponId)>;
    using ConnectServerCallback = std::function<void(const std::string& ip, uint16_t port)>;
    using DisconnectCallback = std::function<void()>;
    using MapSelectCallback = std::function<void(const std::string& mapId)>;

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

    /// Register callback for when player purchases / equips weapon in buy menu
    void SetWeaponSelectCallback(WeaponSelectCallback cb) noexcept { m_weaponSelectCb = std::move(cb); }

    /// Register callback for when player connects to a server via Server Browser
    void SetConnectServerCallback(ConnectServerCallback cb) noexcept { m_connectServerCb = std::move(cb); }

    /// Register callback for when player disconnects from active server
    void SetDisconnectCallback(DisconnectCallback cb) noexcept { m_disconnectCb = std::move(cb); }

    /// Register callback for when player selects and loads a map in the Maps menu
    void SetMapSelectCallback(MapSelectCallback cb) noexcept { m_mapSelectCb = std::move(cb); }

    /// Sets the active map name in the Maps tab
    void SetActiveMap(const std::string& mapId) noexcept;

    /// Initiates LAN broadcast refresh
    void RefreshLanServers() noexcept;

    /// Updates active connected server IP & port
    void SetActiveConnection(const std::string& ip, uint16_t port, bool connected) noexcept;

    /// Updates connection status message and type (connecting, error, success, empty)
    void SetServerStatus(const std::string& msg, const std::string& type = "") noexcept;

    /// State queries
    [[nodiscard]] bool IsOpen() const noexcept { return m_settingsOpen || m_buyOpen; }
    [[nodiscard]] bool IsSettingsOpen() const noexcept { return m_settingsOpen; }
    [[nodiscard]] bool IsBuyMenuOpen() const noexcept { return m_buyOpen; }
    [[nodiscard]] bool ShouldQuit() const noexcept { return m_quitRequested; }

    /// Settings Menu Visibility (ESC key)
    void ShowSettings() noexcept;
    void HideSettings() noexcept;
    void ToggleSettings() noexcept;

    /// Buy Menu Visibility (B key)
    void ShowBuyMenu() noexcept;
    void HideBuyMenu() noexcept;
    void ToggleBuyMenu() noexcept;

    /// Legacy / convenience aliases
    void Show() noexcept { ShowSettings(); }
    void Hide() noexcept { HideAll(); }
    void Toggle() noexcept { ToggleSettings(); }
    void OpenBuyMenu() noexcept { ShowBuyMenu(); }
    void HideAll() noexcept;

    /// Tab management (Settings menu)
    void SetTab(const std::string& tabName) noexcept;
    [[nodiscard]] const std::string& GetCurrentTab() const noexcept { return m_currentTab; }

    /// Sync active weapon id in UI
    void SetSelectedWeaponId(uint32_t weaponId) noexcept;

    /// Route SDL3 events; returns true if event was consumed (menu is open or ESC/B toggled)
    [[nodiscard]] bool ProcessEvent(const SDL_Event& event) noexcept;

    /// Per-frame update: conditional on menu being open, syncs models only when active
    void Update() noexcept;

    /// Bidirectional sync with ConsoleVariables.hpp registry
    void SyncDebugModelFromCVars() noexcept;
    void SyncDebugModelToCVars() noexcept;

    /// Audio sync with AudioSystem and ConsoleVariables.hpp
    void SyncAudioModelFromCVars() noexcept;
    void SyncAudioModelToCVars() noexcept;

    /// Controls sync with ConsoleVariables.hpp
    void SyncControlsModelFromCVars() noexcept;
    void SyncControlsModelToCVars() noexcept;

    /// Commits pending settings changes (CVars, AudioSystem, config.cfg save) on mouse release
    void CommitPendingSettingsChanges() noexcept;

    /// Clean application quit requested via UI shell
    void RequestQuit() noexcept;

private:
    [[nodiscard]] Rml::ElementDocument* LoadDocumentWithFallbacks(const std::string& relPath) noexcept;

    Rml::Context*                       m_context{nullptr};
    SDL_Window*                         m_window{nullptr};
    Rml::DataModelHandle                m_dataModelHandle;

    Rml::ElementDocument*               m_shellDoc{nullptr};
    Rml::ElementDocument*               m_buyDoc{nullptr};
    std::unordered_map<std::string, Rml::ElementDocument*> m_tabDocs;

    std::string                         m_currentTab{"video"};
    bool                                m_settingsOpen{false};
    bool                                m_buyOpen{false};
    bool                                m_quitRequested{false};
    bool                                m_audioDirty{false};
    bool                                m_debugDirty{false};
    bool                                m_controlsDirty{false};

    BuyTabModel                         m_buyModel{};
    DebugTabModel                       m_debugModel{};
    AudioTabModel                       m_audioModel{};
    ControlsTabModel                    m_controlsModel{};
    ServerTabModel                      m_serverModel{};
    MapsTabModel                        m_mapsModel{};
    std::string                         m_buildVersionStr{};
    std::string                         m_buildFullStr{};

    WeaponSelectCallback                m_weaponSelectCb{};
    ConnectServerCallback               m_connectServerCb{};
    DisconnectCallback                  m_disconnectCb{};
    MapSelectCallback                   m_mapSelectCb{};
};

} // namespace client
