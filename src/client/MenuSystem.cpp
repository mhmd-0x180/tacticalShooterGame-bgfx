// src/client/MenuSystem.cpp
//
// Implementation of in-game tactical settings menu shell and companion tab partials.
// Uses RmlUi reactive data model binding for tab switching, quit handling, and debug CVars.
//

#include "MenuSystem.hpp"
#include "client/audio/AudioSystem.hpp"
#include "core/BuildVersion.hpp"
#include "core/LanDiscovery.hpp"

#include <cmath>
#include <format>
#include <iostream>

namespace client {

namespace {

// ── SDL3 to RmlUi Key & Modifier Translators ─────────────────────────────────

Rml::Input::KeyIdentifier SDLKeyToRml(SDL_Keycode key) noexcept {
    switch (key) {
        case SDLK_RETURN:    return Rml::Input::KI_RETURN;
        case SDLK_KP_ENTER:  return Rml::Input::KI_NUMPADENTER;
        case SDLK_ESCAPE:    return Rml::Input::KI_ESCAPE;
        case SDLK_BACKSPACE: return Rml::Input::KI_BACK;
        case SDLK_DELETE:    return Rml::Input::KI_DELETE;
        case SDLK_TAB:       return Rml::Input::KI_TAB;
        case SDLK_SPACE:     return Rml::Input::KI_SPACE;
        case SDLK_LEFT:      return Rml::Input::KI_LEFT;
        case SDLK_RIGHT:     return Rml::Input::KI_RIGHT;
        case SDLK_HOME:      return Rml::Input::KI_HOME;
        case SDLK_END:       return Rml::Input::KI_END;
        case SDLK_UP:        return Rml::Input::KI_UP;
        case SDLK_DOWN:      return Rml::Input::KI_DOWN;
        case SDLK_PAGEUP:    return Rml::Input::KI_PRIOR;
        case SDLK_PAGEDOWN:  return Rml::Input::KI_NEXT;
        case SDLK_INSERT:    return Rml::Input::KI_INSERT;

        // Numbers 0-9
        case SDLK_0: return Rml::Input::KI_0;
        case SDLK_1: return Rml::Input::KI_1;
        case SDLK_2: return Rml::Input::KI_2;
        case SDLK_3: return Rml::Input::KI_3;
        case SDLK_4: return Rml::Input::KI_4;
        case SDLK_5: return Rml::Input::KI_5;
        case SDLK_6: return Rml::Input::KI_6;
        case SDLK_7: return Rml::Input::KI_7;
        case SDLK_8: return Rml::Input::KI_8;
        case SDLK_9: return Rml::Input::KI_9;

        // Letters A-Z
        case SDLK_A: return Rml::Input::KI_A;
        case SDLK_B: return Rml::Input::KI_B;
        case SDLK_C: return Rml::Input::KI_C;
        case SDLK_D: return Rml::Input::KI_D;
        case SDLK_E: return Rml::Input::KI_E;
        case SDLK_F: return Rml::Input::KI_F;
        case SDLK_G: return Rml::Input::KI_G;
        case SDLK_H: return Rml::Input::KI_H;
        case SDLK_I: return Rml::Input::KI_I;
        case SDLK_J: return Rml::Input::KI_J;
        case SDLK_K: return Rml::Input::KI_K;
        case SDLK_L: return Rml::Input::KI_L;
        case SDLK_M: return Rml::Input::KI_M;
        case SDLK_N: return Rml::Input::KI_N;
        case SDLK_O: return Rml::Input::KI_O;
        case SDLK_P: return Rml::Input::KI_P;
        case SDLK_Q: return Rml::Input::KI_Q;
        case SDLK_R: return Rml::Input::KI_R;
        case SDLK_S: return Rml::Input::KI_S;
        case SDLK_T: return Rml::Input::KI_T;
        case SDLK_U: return Rml::Input::KI_U;
        case SDLK_V: return Rml::Input::KI_V;
        case SDLK_W: return Rml::Input::KI_W;
        case SDLK_X: return Rml::Input::KI_X;
        case SDLK_Y: return Rml::Input::KI_Y;
        case SDLK_Z: return Rml::Input::KI_Z;

        // Numpad
        case SDLK_KP_0: return Rml::Input::KI_NUMPAD0;
        case SDLK_KP_1: return Rml::Input::KI_NUMPAD1;
        case SDLK_KP_2: return Rml::Input::KI_NUMPAD2;
        case SDLK_KP_3: return Rml::Input::KI_NUMPAD3;
        case SDLK_KP_4: return Rml::Input::KI_NUMPAD4;
        case SDLK_KP_5: return Rml::Input::KI_NUMPAD5;
        case SDLK_KP_6: return Rml::Input::KI_NUMPAD6;
        case SDLK_KP_7: return Rml::Input::KI_NUMPAD7;
        case SDLK_KP_8: return Rml::Input::KI_NUMPAD8;
        case SDLK_KP_9: return Rml::Input::KI_NUMPAD9;
        case SDLK_KP_MULTIPLY: return Rml::Input::KI_MULTIPLY;
        case SDLK_KP_PLUS:     return Rml::Input::KI_ADD;
        case SDLK_KP_MINUS:    return Rml::Input::KI_SUBTRACT;
        case SDLK_KP_PERIOD:   return Rml::Input::KI_DECIMAL;
        case SDLK_KP_DIVIDE:   return Rml::Input::KI_DIVIDE;

        // Modifiers
        case SDLK_LSHIFT: return Rml::Input::KI_LSHIFT;
        case SDLK_RSHIFT: return Rml::Input::KI_RSHIFT;
        case SDLK_LCTRL:  return Rml::Input::KI_LCONTROL;
        case SDLK_RCTRL:  return Rml::Input::KI_RCONTROL;
        case SDLK_LALT:   return Rml::Input::KI_LMENU;
        case SDLK_RALT:   return Rml::Input::KI_RMENU;

        // Punctuation
        case SDLK_SEMICOLON:    return Rml::Input::KI_OEM_1;
        case SDLK_PLUS:         return Rml::Input::KI_OEM_PLUS;
        case SDLK_COMMA:        return Rml::Input::KI_OEM_COMMA;
        case SDLK_MINUS:        return Rml::Input::KI_OEM_MINUS;
        case SDLK_PERIOD:       return Rml::Input::KI_OEM_PERIOD;
        case SDLK_SLASH:        return Rml::Input::KI_OEM_2;
        case SDLK_GRAVE:        return Rml::Input::KI_OEM_3;
        case SDLK_LEFTBRACKET:  return Rml::Input::KI_OEM_4;
        case SDLK_BACKSLASH:    return Rml::Input::KI_OEM_5;
        case SDLK_RIGHTBRACKET: return Rml::Input::KI_OEM_6;
        case SDLK_APOSTROPHE:   return Rml::Input::KI_OEM_7;

        default: return Rml::Input::KI_UNKNOWN;
    }
}

int SDLModToRml(SDL_Keymod mod) noexcept {
    int rmlMod = 0;
    if (mod & SDL_KMOD_SHIFT) rmlMod |= Rml::Input::KM_SHIFT;
    if (mod & SDL_KMOD_CTRL)  rmlMod |= Rml::Input::KM_CTRL;
    if (mod & SDL_KMOD_ALT)   rmlMod |= Rml::Input::KM_ALT;
    return rmlMod;
}

} // anonymous namespace

// ─────────────────────────────────────────────────────────────────────────────
// Lifecycle
// ─────────────────────────────────────────────────────────────────────────────

MenuSystem::~MenuSystem() noexcept {
    Shutdown();
}

Rml::ElementDocument* MenuSystem::LoadDocumentWithFallbacks(const std::string& relPath) noexcept {
    if (!m_context) return nullptr;

    Rml::ElementDocument* doc = m_context->LoadDocument(relPath);
    if (doc) {
        LOG_INFO(core::LogCategory::Render, "[MenuSystem] Loaded RML document: {}", relPath);
        return doc;
    }

    LOG_ERROR(core::LogCategory::Render, "[MenuSystem] Failed to find or load document: {}", relPath);
    return nullptr;
}

bool MenuSystem::Init(Rml::Context* sharedContext, SDL_Window* window) noexcept {
    if (!sharedContext) {
        LOG_ERROR(core::LogCategory::Render, "[MenuSystem] Init failed: null sharedContext.");
        return false;
    }

    m_context = sharedContext;
    m_window  = window;

    // 1. Create and bind context-wide DataModel "menu"
    Rml::DataModelConstructor constructor = m_context->CreateDataModel("menu");
    if (!constructor) {
        LOG_ERROR(core::LogCategory::Render, "[MenuSystem] Failed to create RmlUi data model 'menu'!");
        return false;
    }

    // Register DebugTabModel struct members
    if (auto debugHandle = constructor.RegisterStruct<DebugTabModel>()) {
        debugHandle.RegisterMember("drawHitboxes", &DebugTabModel::drawHitboxes);
        debugHandle.RegisterMember("showTelemetry", &DebugTabModel::showTelemetry);
        debugHandle.RegisterMember("showNetGhost", &DebugTabModel::showNetGhost);
        debugHandle.RegisterMember("showNetTimeline", &DebugTabModel::showNetTimeline);
        debugHandle.RegisterMember("dumpTick", &DebugTabModel::dumpTick);
        debugHandle.RegisterMember("showCollision", &DebugTabModel::showCollision);
        debugHandle.RegisterMember("drawBulletTracer", &DebugTabModel::drawBulletTracer);
        debugHandle.RegisterMember("drawBulletImpact", &DebugTabModel::drawBulletImpact);
        debugHandle.RegisterMember("svCheats", &DebugTabModel::svCheats);
        debugHandle.RegisterMember("fakePing", &DebugTabModel::fakePing);
        debugHandle.RegisterMember("fakeLoss", &DebugTabModel::fakeLoss);
        debugHandle.RegisterMember("vmOffsetX", &DebugTabModel::vmOffsetX);
        debugHandle.RegisterMember("vmOffsetY", &DebugTabModel::vmOffsetY);
        debugHandle.RegisterMember("vmOffsetZ", &DebugTabModel::vmOffsetZ);
        debugHandle.RegisterMember("vmPitch", &DebugTabModel::vmPitch);
        debugHandle.RegisterMember("vmYaw", &DebugTabModel::vmYaw);
        debugHandle.RegisterMember("vmRoll", &DebugTabModel::vmRoll);
        debugHandle.RegisterMember("vmFov", &DebugTabModel::vmFov);
    }

    // Register BuyTabModel struct members
    if (auto buyHandle = constructor.RegisterStruct<BuyTabModel>()) {
        buyHandle.RegisterMember("selectedWeaponId", &BuyTabModel::selectedWeaponId);
    }

    // Register AudioTabModel struct members
    if (auto audioHandle = constructor.RegisterStruct<AudioTabModel>()) {
        audioHandle.RegisterMember("masterVolume", &AudioTabModel::masterVolume);
        audioHandle.RegisterMember("sfxVolume", &AudioTabModel::sfxVolume);
        audioHandle.RegisterMember("weaponVolume", &AudioTabModel::weaponVolume);
        audioHandle.RegisterMember("footstepVolume", &AudioTabModel::footstepVolume);
        audioHandle.RegisterMember("uiVolume", &AudioTabModel::uiVolume);
        audioHandle.RegisterMember("ambientVolume", &AudioTabModel::ambientVolume);
        audioHandle.RegisterMember("masterPercent", &AudioTabModel::masterPercent);
        audioHandle.RegisterMember("sfxPercent", &AudioTabModel::sfxPercent);
        audioHandle.RegisterMember("weaponPercent", &AudioTabModel::weaponPercent);
        audioHandle.RegisterMember("footstepPercent", &AudioTabModel::footstepPercent);
        audioHandle.RegisterMember("uiPercent", &AudioTabModel::uiPercent);
        audioHandle.RegisterMember("ambientPercent", &AudioTabModel::ambientPercent);
    }

    // Register ServerEntryModel struct members for LAN table
    if (auto srvHandle = constructor.RegisterStruct<ServerEntryModel>()) {
        srvHandle.RegisterMember("name", &ServerEntryModel::name);
        srvHandle.RegisterMember("map", &ServerEntryModel::map);
        srvHandle.RegisterMember("players", &ServerEntryModel::players);
        srvHandle.RegisterMember("maxPlayers", &ServerEntryModel::maxPlayers);
        srvHandle.RegisterMember("tickRate", &ServerEntryModel::tickRate);
        srvHandle.RegisterMember("ping", &ServerEntryModel::ping);
        srvHandle.RegisterMember("ip", &ServerEntryModel::ip);
        srvHandle.RegisterMember("port", &ServerEntryModel::port);
        srvHandle.RegisterMember("isConnected", &ServerEntryModel::isConnected);
    }
    constructor.RegisterArray<std::vector<ServerEntryModel>>();

    // Register ServerTabModel struct members
    if (auto serversHandle = constructor.RegisterStruct<ServerTabModel>()) {
        serversHandle.RegisterMember("directIp", &ServerTabModel::directIp);
        serversHandle.RegisterMember("selectedIndex", &ServerTabModel::selectedIndex);
        serversHandle.RegisterMember("count", &ServerTabModel::count);
        serversHandle.RegisterMember("connectedIp", &ServerTabModel::connectedIp);
        serversHandle.RegisterMember("connectedPort", &ServerTabModel::connectedPort);
        serversHandle.RegisterMember("hasActiveConnection", &ServerTabModel::hasActiveConnection);
        serversHandle.RegisterMember("statusMsg", &ServerTabModel::statusMsg);
        serversHandle.RegisterMember("statusType", &ServerTabModel::statusType);
        serversHandle.RegisterMember("list", &ServerTabModel::list);
    }

    // Register ControlsTabModel struct members
    if (auto controlsHandle = constructor.RegisterStruct<ControlsTabModel>()) {
        controlsHandle.RegisterMember("sensitivity", &ControlsTabModel::sensitivity);
        controlsHandle.RegisterMember("mYaw", &ControlsTabModel::mYaw);
        controlsHandle.RegisterMember("mPitch", &ControlsTabModel::mPitch);
    }

    // Register MapEntryModel struct members
    if (auto mapEntryHandle = constructor.RegisterStruct<MapEntryModel>()) {
        mapEntryHandle.RegisterMember("id", &MapEntryModel::id);
        mapEntryHandle.RegisterMember("displayName", &MapEntryModel::displayName);
        mapEntryHandle.RegisterMember("description", &MapEntryModel::description);
        mapEntryHandle.RegisterMember("thumbnail", &MapEntryModel::thumbnail);
        mapEntryHandle.RegisterMember("isSelected", &MapEntryModel::isSelected);
    }
    constructor.RegisterArray<std::vector<MapEntryModel>>();

    // Register MapsTabModel struct members
    if (auto mapsHandle = constructor.RegisterStruct<MapsTabModel>()) {
        mapsHandle.RegisterMember("activeMap", &MapsTabModel::activeMap);
        mapsHandle.RegisterMember("count", &MapsTabModel::count);
        mapsHandle.RegisterMember("list", &MapsTabModel::list);
    }

    // Populate default map catalog
    std::string currentMapCvar(core::r_map_name.GetStringView());
    if (currentMapCvar.empty()) {
        currentMapCvar = "new_dust2";
    } else {
        if (currentMapCvar.ends_with(".bin")) currentMapCvar = currentMapCvar.substr(0, currentMapCvar.size() - 4);
        if (currentMapCvar.starts_with("maps/")) currentMapCvar = currentMapCvar.substr(5);
    }

    m_mapsModel.activeMap = currentMapCvar;
    m_mapsModel.list = {
        { "new_dust2",          "Dust II (Remastered)", "High-fidelity desert tactical bomb defusal arena with full PBR shading.", "", currentMapCvar == "new_dust2" },
        { "Valorant_-_Lotus",   "Lotus",                "Ancient structure multi-site competitive arena with rotating doors and three bomb sites.", "", currentMapCvar == "Valorant_-_Lotus" },
        { "de_mirage_d",        "Mirage",               "Classic Moroccan multi-level competitive layout with mid connector & palace.", "", currentMapCvar == "de_mirage_d" },
        { "de_dust2",           "Dust II (Classic)",    "Original lightweight tactical tournament layout.", "", currentMapCvar == "de_dust2" }
    };
    m_mapsModel.count = static_cast<int>(m_mapsModel.list.size());

    // Pre-sync models from CVars BEFORE binding so initial DOM load reflects persisted settings
    SyncDebugModelFromCVars();
    SyncAudioModelFromCVars();
    SyncControlsModelFromCVars();

    // Bind models and current_tab variable
    constructor.Bind("buy", &m_buyModel);
    constructor.Bind("debug", &m_debugModel);
    constructor.Bind("audio", &m_audioModel);
    constructor.Bind("controls", &m_controlsModel);
    constructor.Bind("servers", &m_serverModel);
    constructor.Bind("maps", &m_mapsModel);
    constructor.Bind("current_tab", &m_currentTab);

    // Register helper transform functions
    constructor.RegisterTransformFunc("to_int", [](const Rml::VariantList& args) -> Rml::Variant {
        if (args.empty()) return Rml::Variant(0);
        const float val = args[0].Get<float>();
        return Rml::Variant(static_cast<int>(std::round(val)));
    });

    constructor.RegisterTransformFunc("to_float2", [](const Rml::VariantList& args) -> Rml::Variant {
        if (args.empty()) return Rml::Variant(Rml::String("0.00"));
        const float val = args[0].Get<float>();
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.2f", val);
        return Rml::Variant(Rml::String(buf));
    });

    constructor.RegisterTransformFunc("to_float3", [](const Rml::VariantList& args) -> Rml::Variant {
        if (args.empty()) return Rml::Variant(Rml::String("0.000"));
        const float val = args[0].Get<float>();
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.3f", val);
        return Rml::Variant(Rml::String(buf));
    });

    // AAA Game Build Version info binding
    m_buildVersionStr = std::string(core::version::GetShortString());
    m_buildFullStr = std::string(core::version::GetFullString());
    constructor.Bind("build_version", &m_buildVersionStr);
    constructor.Bind("build_full", &m_buildFullStr);

    // Bind event callbacks for navigation and quit
    constructor.BindEventCallback("switch_tab", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                       [[maybe_unused]] Rml::Event& ev,
                                                       const Rml::VariantList& args) {
        if (!args.empty()) {
            const Rml::String tabName = args[0].Get<Rml::String>();
            SetTab(tabName);
        }
    });

    constructor.BindEventCallback("select_weapon", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                          [[maybe_unused]] Rml::Event& ev,
                                                          const Rml::VariantList& args) {
        if (!args.empty()) {
            const int weaponId = args[0].Get<int>();
            m_buyModel.selectedWeaponId = weaponId;
            if (m_dataModelHandle) {
                m_dataModelHandle.DirtyVariable("buy");
            }
            if (m_weaponSelectCb) {
                m_weaponSelectCb(static_cast<uint32_t>(weaponId));
            }
        }
    });

    constructor.BindEventCallback("close_buy_menu", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                           [[maybe_unused]] Rml::Event& ev,
                                                           [[maybe_unused]] const Rml::VariantList& args) {
        HideBuyMenu();
    });

    constructor.BindEventCallback("quit_game", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                      [[maybe_unused]] Rml::Event& ev,
                                                      [[maybe_unused]] const Rml::VariantList& args) {
        RequestQuit();
    });

    constructor.BindEventCallback("sync_debug", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                       [[maybe_unused]] Rml::Event& ev,
                                                       [[maybe_unused]] const Rml::VariantList& args) {
        SyncDebugModelToCVars();
    });

    constructor.BindEventCallback("sync_audio", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                       [[maybe_unused]] Rml::Event& ev,
                                                       [[maybe_unused]] const Rml::VariantList& args) {
        SyncAudioModelToCVars();
    });

    constructor.BindEventCallback("sync_controls", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                          [[maybe_unused]] Rml::Event& ev,
                                                          [[maybe_unused]] const Rml::VariantList& args) {
        SyncControlsModelToCVars();
    });

    constructor.BindEventCallback("refresh_lan", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                        [[maybe_unused]] Rml::Event& ev,
                                                        [[maybe_unused]] const Rml::VariantList& args) {
        RefreshLanServers();
    });

    constructor.BindEventCallback("direct_connect", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                           [[maybe_unused]] Rml::Event& ev,
                                                           [[maybe_unused]] const Rml::VariantList& args) {
        std::string ip = m_serverModel.directIp;
        uint16_t port = 27015;
        const size_t colonPos = ip.find(':');
        if (colonPos != std::string::npos) {
            try {
                port = static_cast<uint16_t>(std::stoi(ip.substr(colonPos + 1)));
                ip = ip.substr(0, colonPos);
            } catch (...) {
                port = 27015;
            }
        }
        SetServerStatus("Connecting to " + ip + ":" + std::to_string(port) + "...", "connecting");
        if (m_connectServerCb) {
            m_connectServerCb(ip, port);
        }
    });

    constructor.BindEventCallback("disconnect_server", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                              [[maybe_unused]] Rml::Event& ev,
                                                              [[maybe_unused]] const Rml::VariantList& args) {
        SetServerStatus("Disconnected from server.", "");
        if (m_disconnectCb) {
            m_disconnectCb();
        }
    });

    constructor.BindEventCallback("connect_server", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                           [[maybe_unused]] Rml::Event& ev,
                                                           const Rml::VariantList& args) {
        if (!args.empty()) {
            const int idx = args[0].Get<int>();
            if (idx >= 0 && static_cast<size_t>(idx) < m_serverModel.list.size()) {
                const auto& srv = m_serverModel.list[static_cast<size_t>(idx)];
                SetServerStatus("Connecting to " + srv.name + " (" + srv.ip + ":" + std::to_string(srv.port) + ")...", "connecting");
                if (m_connectServerCb) {
                    m_connectServerCb(srv.ip, static_cast<uint16_t>(srv.port));
                }
            }
        }
    });

    constructor.BindEventCallback("select_map", [this]([[maybe_unused]] Rml::DataModelHandle model,
                                                       [[maybe_unused]] Rml::Event& ev,
                                                       const Rml::VariantList& args) {
        if (!args.empty()) {
            const std::string mapId = args[0].Get<Rml::String>();
            SetActiveMap(mapId);
            if (m_mapSelectCb) {
                m_mapSelectCb(mapId);
            }
        }
    });

    m_dataModelHandle = constructor.GetModelHandle();

    // 2. Load the Settings shell document
    m_shellDoc = LoadDocumentWithFallbacks("ui/menu_shell.rml");
    if (!m_shellDoc) {
        LOG_ERROR(core::LogCategory::Render, "[MenuSystem] Critical: Failed to load menu_shell.rml.");
        return false;
    }

    // 3. Load standalone Buy Menu document
    m_buyDoc = LoadDocumentWithFallbacks("ui/buy_menu.rml");
    if (!m_buyDoc) {
        LOG_WARN(core::LogCategory::Render, "[MenuSystem] Failed to load buy_menu.rml.");
    } else {
        m_buyDoc->Hide();
    }

    // 4. Load all settings tab partial documents once at initialization
    const std::pair<std::string, std::string> tabDescriptors[] = {
        {"maps",      "ui/menu_maps.rml"},
        {"servers",   "ui/menu_servers.rml"},
        {"video",     "ui/menu_video.rml"},
        {"audio",     "ui/menu_audio.rml"},
        {"controls",  "ui/menu_controls.rml"},
        {"crosshair", "ui/menu_crosshair.rml"},
        {"debug",     "ui/menu_debug.rml"},
        {"general",   "ui/menu_general.rml"}
    };

    for (const auto& [name, path] : tabDescriptors) {
        Rml::ElementDocument* doc = LoadDocumentWithFallbacks(path);
        if (doc) {
            doc->Hide();
            m_tabDocs[name] = doc;
        } else {
            LOG_WARN(core::LogCategory::Render, "[MenuSystem] Failed to load partial tab: {}", path);
        }
    }

    // 5. Initial state: hidden
    m_shellDoc->Hide();
    m_settingsOpen = false;
    m_buyOpen = false;
    m_currentTab = "video";

    LOG_INFO(core::LogCategory::Render, "[MenuSystem] Initialized standalone buy menu and settings shell.");
    return true;
}

void MenuSystem::Shutdown() noexcept {
    if (IsOpen() && m_window) {
        SDL_SetWindowRelativeMouseMode(m_window, true);
        SDL_HideCursor();
    }

    for (auto& [name, doc] : m_tabDocs) {
        if (doc) {
            doc->Close();
        }
    }
    m_tabDocs.clear();

    if (m_buyDoc) {
        m_buyDoc->Close();
        m_buyDoc = nullptr;
    }

    if (m_shellDoc) {
        m_shellDoc->Close();
        m_shellDoc = nullptr;
    }

    m_settingsOpen = false;
    m_buyOpen = false;
    m_context = nullptr;
    m_window = nullptr;
}

// ─────────────────────────────────────────────────────────────────────────────
// Visibility & Tab Switching
// ─────────────────────────────────────────────────────────────────────────────

void MenuSystem::ShowSettings() noexcept {
    if (!m_shellDoc || m_settingsOpen) return;

    // If buy menu is open, close it first
    if (m_buyOpen && m_buyDoc) {
        m_buyDoc->Hide();
        m_buyOpen = false;
    }

    m_settingsOpen = true;

    // Release mouse capture for interactive UI navigation
    if (m_window) {
        SDL_SetWindowRelativeMouseMode(m_window, false);
        SDL_ShowCursor();
        float mx = 0.0f, my = 0.0f;
        SDL_GetMouseState(&mx, &my);
        if (m_context) {
            m_context->ProcessMouseMove(static_cast<int>(mx), static_cast<int>(my), 0);
        }
    }

    m_shellDoc->Show(Rml::ModalFlag::None, Rml::FocusFlag::Document);
    SetTab(m_currentTab);

    if (m_currentTab == "debug") {
        SyncDebugModelFromCVars();
    } else if (m_currentTab == "audio") {
        SyncAudioModelFromCVars();
    }

    LOG_INFO(core::LogCategory::Render, "[MenuSystem] Opened tactical settings menu.");
}

void MenuSystem::HideSettings() noexcept {
    if (!m_settingsOpen) return;

    CommitPendingSettingsChanges();
    m_settingsOpen = false;

    if (m_shellDoc) {
        m_shellDoc->Hide();
    }

    for (auto& [name, doc] : m_tabDocs) {
        if (doc) {
            doc->Hide();
        }
    }

    // Re-lock mouse relative mode for gameplay if buy menu is also closed
    if (!m_buyOpen && m_window) {
        SDL_SetWindowRelativeMouseMode(m_window, true);
        SDL_HideCursor();
    }

    LOG_INFO(core::LogCategory::Render, "[MenuSystem] Closed settings menu.");
}

void MenuSystem::ToggleSettings() noexcept {
    if (m_settingsOpen) {
        HideSettings();
    } else {
        ShowSettings();
    }
}

void MenuSystem::ShowBuyMenu() noexcept {
    if (!m_buyDoc || m_buyOpen) return;

    // If settings is open, close it first
    if (m_settingsOpen) {
        HideSettings();
    }

    m_buyOpen = true;

    // Release mouse capture for interactive UI navigation
    if (m_window) {
        SDL_SetWindowRelativeMouseMode(m_window, false);
        SDL_ShowCursor();
        float mx = 0.0f, my = 0.0f;
        SDL_GetMouseState(&mx, &my);
        if (m_context) {
            m_context->ProcessMouseMove(static_cast<int>(mx), static_cast<int>(my), 0);
        }
    }

    m_buyDoc->Show(Rml::ModalFlag::None, Rml::FocusFlag::Document);
    LOG_INFO(core::LogCategory::Render, "[MenuSystem] Opened standalone buy menu.");
}

void MenuSystem::HideBuyMenu() noexcept {
    if (!m_buyOpen) return;

    m_buyOpen = false;

    if (m_buyDoc) {
        m_buyDoc->Hide();
    }

    // Re-lock mouse relative mode for gameplay if settings menu is also closed
    if (!m_settingsOpen && m_window) {
        SDL_SetWindowRelativeMouseMode(m_window, true);
        SDL_HideCursor();
    }

    LOG_INFO(core::LogCategory::Render, "[MenuSystem] Closed buy menu.");
}

void MenuSystem::ToggleBuyMenu() noexcept {
    if (m_buyOpen) {
        HideBuyMenu();
    } else {
        ShowBuyMenu();
    }
}

void MenuSystem::HideAll() noexcept {
    HideSettings();
    HideBuyMenu();
}

void MenuSystem::SetTab(const std::string& tabName) noexcept {
    CommitPendingSettingsChanges();
    m_currentTab = tabName;

    if (m_dataModelHandle) {
        m_dataModelHandle.DirtyVariable("current_tab");
    }

    if (!m_settingsOpen) return;

    for (auto& [name, doc] : m_tabDocs) {
        if (!doc) continue;
        if (name == tabName) {
            doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::Document);
        } else {
            doc->Hide();
        }
    }

    if (tabName == "debug") {
        SyncDebugModelFromCVars();
    } else if (tabName == "audio") {
        SyncAudioModelFromCVars();
    } else if (tabName == "controls") {
        SyncControlsModelFromCVars();
    } else if (tabName == "servers") {
        RefreshLanServers();
    }
}

void MenuSystem::SetSelectedWeaponId(uint32_t weaponId) noexcept {
    m_buyModel.selectedWeaponId = static_cast<int>(weaponId);
    if (m_dataModelHandle) {
        m_dataModelHandle.DirtyVariable("buy");
    }
}

void MenuSystem::SetActiveMap(const std::string& mapId) noexcept {
    m_mapsModel.activeMap = mapId;
    for (auto& item : m_mapsModel.list) {
        item.isSelected = (item.id == mapId);
    }
    if (m_dataModelHandle) {
        m_dataModelHandle.DirtyVariable("maps");
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// SDL3 Event Routing
// ─────────────────────────────────────────────────────────────────────────────

bool MenuSystem::ProcessEvent(const SDL_Event& event) noexcept {
    // 1. Key bindings: ESC closes open modal or opens Settings; B toggles Buy Menu
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
        if (event.key.key == SDLK_ESCAPE) {
            if (m_buyOpen) {
                HideBuyMenu();
                return true;
            }
            ToggleSettings();
            return true;
        }
        if (event.key.key == SDLK_B) {
            if (m_settingsOpen) {
                HideSettings();
            }
            ToggleBuyMenu();
            return true;
        }
    }

    // If both menus are closed, pass all events through to gameplay input
    if (!IsOpen() || !m_context) {
        return false;
    }

    // 2. While menu is open, route events to RmlUi and suppress gameplay input
    switch (event.type) {
        case SDL_EVENT_TEXT_INPUT:
            m_context->ProcessTextInput(Rml::String(event.text.text));
            return true;

        case SDL_EVENT_KEY_DOWN: {
            const Rml::Input::KeyIdentifier rmlKey = SDLKeyToRml(event.key.key);
            const int rmlMod = SDLModToRml(event.key.mod);
            m_context->ProcessKeyDown(rmlKey, rmlMod);
            return true;
        }

        case SDL_EVENT_KEY_UP: {
            const Rml::Input::KeyIdentifier rmlKey = SDLKeyToRml(event.key.key);
            const int rmlMod = SDLModToRml(event.key.mod);
            m_context->ProcessKeyUp(rmlKey, rmlMod);
            return true;
        }

        case SDL_EVENT_MOUSE_MOTION: {
            const int rmlMod = SDLModToRml(SDL_GetModState());
            m_context->ProcessMouseMove(static_cast<int>(event.motion.x),
                                         static_cast<int>(event.motion.y),
                                         rmlMod);
            return true;
        }

        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            const int rmlMod = SDLModToRml(SDL_GetModState());
            // Sync mouse position directly to context so clicking immediately targets the hit element
            m_context->ProcessMouseMove(static_cast<int>(event.button.x),
                                         static_cast<int>(event.button.y),
                                         rmlMod);
            int rmlBtn = 0;
            if (event.button.button == SDL_BUTTON_RIGHT) rmlBtn = 1;
            else if (event.button.button == SDL_BUTTON_MIDDLE) rmlBtn = 2;
            m_context->ProcessMouseButtonDown(rmlBtn, rmlMod);
            return true;
        }

        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const int rmlMod = SDLModToRml(SDL_GetModState());
            m_context->ProcessMouseMove(static_cast<int>(event.button.x),
                                         static_cast<int>(event.button.y),
                                         rmlMod);
            int rmlBtn = 0;
            if (event.button.button == SDL_BUTTON_RIGHT) rmlBtn = 1;
            else if (event.button.button == SDL_BUTTON_MIDDLE) rmlBtn = 2;
            m_context->ProcessMouseButtonUp(rmlBtn, rmlMod);

            // Commit pending changes to CVars and save config once on mouse release
            CommitPendingSettingsChanges();
            return true;
        }

        case SDL_EVENT_MOUSE_WHEEL: {
            const int rmlMod = SDLModToRml(SDL_GetModState());
            m_context->ProcessMouseWheel(-event.wheel.y, rmlMod);
            return true;
        }

        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            // Never consume quit events so the main loop can immediately shut down
            return false;

        default:
            // Consume all other events while menu is open so gameplay doesn't fire
            return true;
    }
}

// Static LAN Discovery Scanner
static core::LanScanner s_lanScanner{};

void MenuSystem::RefreshLanServers() noexcept {
    s_lanScanner.Clear();
    s_lanScanner.Refresh(core::LAN_DISCOVERY_PORT);
    LOG_INFO(core::LogCategory::Net, "[MenuSystem] Broadcasted LAN discovery query.");
}

void MenuSystem::SetActiveConnection(const std::string& ip, uint16_t port, bool connected) noexcept {
    m_serverModel.connectedIp = ip;
    m_serverModel.connectedPort = port;
    m_serverModel.hasActiveConnection = connected;
    for (auto& srv : m_serverModel.list) {
        const bool isSameHost = (srv.ip == ip) || 
                                ((ip == "127.0.0.1" || ip.empty() || ip.rfind("172.", 0) == 0 || ip.rfind("192.168.", 0) == 0 || ip.rfind("10.", 0) == 0) &&
                                 (srv.ip == "127.0.0.1" || srv.ip.rfind("172.", 0) == 0 || srv.ip.rfind("192.168.", 0) == 0 || srv.ip.rfind("10.", 0) == 0));
        srv.isConnected = connected && isSameHost && (srv.port == port);
    }
    if (m_dataModelHandle) {
        m_dataModelHandle.DirtyVariable("servers");
    }
}

void MenuSystem::SetServerStatus(const std::string& msg, const std::string& type) noexcept {
    m_serverModel.statusMsg = msg;
    m_serverModel.statusType = type;
    if (m_dataModelHandle) {
        m_dataModelHandle.DirtyVariable("servers");
    }
}

void MenuSystem::Update() noexcept {
    if (!m_settingsOpen || m_currentTab != "servers") return;

    // Poll incoming UDP replies from dedicated servers
    s_lanScanner.PollResponses();

    const auto discovered = s_lanScanner.GetDiscoveredServers();
    bool changed = false;

    if (m_serverModel.list.size() != discovered.size()) {
        changed = true;
    } else {
        for (size_t i = 0; i < discovered.size(); ++i) {
            const auto& curIp = m_serverModel.connectedIp;
            const auto& srvIp = discovered[i].ipAddress;
            const bool isSameHost = (srvIp == curIp) ||
                                    ((curIp == "127.0.0.1" || curIp.empty() || curIp.rfind("172.", 0) == 0 || curIp.rfind("192.168.", 0) == 0 || curIp.rfind("10.", 0) == 0) &&
                                     (srvIp == "127.0.0.1" || srvIp.rfind("172.", 0) == 0 || srvIp.rfind("192.168.", 0) == 0 || srvIp.rfind("10.", 0) == 0));
            const bool expectConnected = m_serverModel.hasActiveConnection && isSameHost && (m_serverModel.connectedPort == discovered[i].gamePort);

            if (m_serverModel.list[i].ip != discovered[i].ipAddress ||
                m_serverModel.list[i].port != discovered[i].gamePort ||
                m_serverModel.list[i].players != discovered[i].activePlayers ||
                m_serverModel.list[i].ping != discovered[i].pingMs ||
                m_serverModel.list[i].isConnected != expectConnected) {
                changed = true;
                break;
            }
        }
    }

    if (changed) {
        m_serverModel.list.clear();
        for (const auto& srv : discovered) {
            ServerEntryModel entry{};
            entry.name = srv.serverName;
            entry.map = srv.mapName;
            entry.players = srv.activePlayers;
            entry.maxPlayers = srv.maxPlayers;
            entry.tickRate = srv.tickRate;
            entry.ping = srv.pingMs;
            entry.ip = srv.ipAddress;
            entry.port = srv.gamePort;

            const auto& curIp = m_serverModel.connectedIp;
            const auto& srvIp = srv.ipAddress;
            const bool isSameHost = (srvIp == curIp) ||
                                    ((curIp == "127.0.0.1" || curIp.empty() || curIp.rfind("172.", 0) == 0 || curIp.rfind("192.168.", 0) == 0 || curIp.rfind("10.", 0) == 0) &&
                                     (srvIp == "127.0.0.1" || srvIp.rfind("172.", 0) == 0 || srvIp.rfind("192.168.", 0) == 0 || srvIp.rfind("10.", 0) == 0));
            entry.isConnected = m_serverModel.hasActiveConnection && isSameHost && (m_serverModel.connectedPort == srv.gamePort);

            m_serverModel.list.push_back(entry);
        }
        m_serverModel.count = static_cast<int>(m_serverModel.list.size());
        if (m_dataModelHandle) {
            m_dataModelHandle.DirtyVariable("servers");
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Video Tab Implementation
// Not yet wired to a backing system — UI only, functional wiring is future work.
// ─────────────────────────────────────────────────────────────────────────────

// ─────────────────────────────────────────────────────────────────────────────
// Audio Tab Implementation (Fully Functional Audio & CVar Volume Sync)
// ─────────────────────────────────────────────────────────────────────────────

void MenuSystem::SyncAudioModelFromCVars() noexcept {
    auto* cvarMaster   = core::FindCVar("volume_master");
    auto* cvarSfx      = core::FindCVar("volume_sfx");
    auto* cvarWeapon   = core::FindCVar("volume_weapon");
    auto* cvarFootstep = core::FindCVar("volume_footstep");
    auto* cvarUi       = core::FindCVar("volume_ui");
    auto* cvarAmbient  = core::FindCVar("volume_ambient");

    const float vm = cvarMaster   ? cvarMaster->GetFloat()   : 1.0f;
    const float vs = cvarSfx      ? cvarSfx->GetFloat()      : 1.0f;
    const float vw = cvarWeapon   ? cvarWeapon->GetFloat()   : 1.0f;
    const float vf = cvarFootstep ? cvarFootstep->GetFloat() : 1.0f;
    const float vu = cvarUi       ? cvarUi->GetFloat()       : 1.0f;
    const float va = cvarAmbient  ? cvarAmbient->GetFloat()  : 1.0f;

    bool changed = false;
    if (std::abs(m_audioModel.masterVolume - vm) > 0.001f) {
        m_audioModel.masterVolume = vm;
        m_audioModel.masterPercent = static_cast<int>(std::round(vm * 100.0f));
        changed = true;
    }
    if (std::abs(m_audioModel.sfxVolume - vs) > 0.001f) {
        m_audioModel.sfxVolume = vs;
        m_audioModel.sfxPercent = static_cast<int>(std::round(vs * 100.0f));
        changed = true;
    }
    if (std::abs(m_audioModel.weaponVolume - vw) > 0.001f) {
        m_audioModel.weaponVolume = vw;
        m_audioModel.weaponPercent = static_cast<int>(std::round(vw * 100.0f));
        changed = true;
    }
    if (std::abs(m_audioModel.footstepVolume - vf) > 0.001f) {
        m_audioModel.footstepVolume = vf;
        m_audioModel.footstepPercent = static_cast<int>(std::round(vf * 100.0f));
        changed = true;
    }
    if (std::abs(m_audioModel.uiVolume - vu) > 0.001f) {
        m_audioModel.uiVolume = vu;
        m_audioModel.uiPercent = static_cast<int>(std::round(vu * 100.0f));
        changed = true;
    }
    if (std::abs(m_audioModel.ambientVolume - va) > 0.001f) {
        m_audioModel.ambientVolume = va;
        m_audioModel.ambientPercent = static_cast<int>(std::round(va * 100.0f));
        changed = true;
    }

    if (changed && m_dataModelHandle) {
        m_dataModelHandle.DirtyVariable("audio");
    }
}

void MenuSystem::SyncAudioModelToCVars() noexcept {
    // Clamp volumes to [0.0, 1.0]
    m_audioModel.masterVolume   = std::clamp(m_audioModel.masterVolume, 0.0f, 1.0f);
    m_audioModel.sfxVolume      = std::clamp(m_audioModel.sfxVolume, 0.0f, 1.0f);
    m_audioModel.weaponVolume   = std::clamp(m_audioModel.weaponVolume, 0.0f, 1.0f);
    m_audioModel.footstepVolume = std::clamp(m_audioModel.footstepVolume, 0.0f, 1.0f);
    m_audioModel.uiVolume       = std::clamp(m_audioModel.uiVolume, 0.0f, 1.0f);
    m_audioModel.ambientVolume  = std::clamp(m_audioModel.ambientVolume, 0.0f, 1.0f);

    m_audioModel.masterPercent   = static_cast<int>(std::round(m_audioModel.masterVolume * 100.0f));
    m_audioModel.sfxPercent      = static_cast<int>(std::round(m_audioModel.sfxVolume * 100.0f));
    m_audioModel.weaponPercent   = static_cast<int>(std::round(m_audioModel.weaponVolume * 100.0f));
    m_audioModel.footstepPercent = static_cast<int>(std::round(m_audioModel.footstepVolume * 100.0f));
    m_audioModel.uiPercent       = static_cast<int>(std::round(m_audioModel.uiVolume * 100.0f));
    m_audioModel.ambientPercent  = static_cast<int>(std::round(m_audioModel.ambientVolume * 100.0f));

    // Live audio gain update for immediate auditory feedback without spamming CVars or disk writes
    audio::AudioSystem::Get().SetMasterVolume(m_audioModel.masterVolume);
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::SFX, m_audioModel.sfxVolume);
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::Weapon, m_audioModel.weaponVolume);
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::Footstep, m_audioModel.footstepVolume);
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::UI, m_audioModel.uiVolume);
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::Ambient, m_audioModel.ambientVolume);

    m_audioDirty = true;
}

void MenuSystem::CommitPendingSettingsChanges() noexcept {
    bool saved = false;

    if (m_audioDirty) {
        audio::AudioSystem::Get().SetMasterVolume(m_audioModel.masterVolume);
        audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::SFX, m_audioModel.sfxVolume);
        audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::Weapon, m_audioModel.weaponVolume);
        audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::Footstep, m_audioModel.footstepVolume);
        audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::UI, m_audioModel.uiVolume);
        audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::Ambient, m_audioModel.ambientVolume);

        if (auto* cvar = core::FindCVar("volume_master"))   cvar->SetFloat(m_audioModel.masterVolume);
        if (auto* cvar = core::FindCVar("volume_sfx"))      cvar->SetFloat(m_audioModel.sfxVolume);
        if (auto* cvar = core::FindCVar("volume_weapon"))   cvar->SetFloat(m_audioModel.weaponVolume);
        if (auto* cvar = core::FindCVar("volume_footstep")) cvar->SetFloat(m_audioModel.footstepVolume);
        if (auto* cvar = core::FindCVar("volume_ui"))       cvar->SetFloat(m_audioModel.uiVolume);
        if (auto* cvar = core::FindCVar("volume_ambient"))  cvar->SetFloat(m_audioModel.ambientVolume);
        m_audioDirty = false;
        saved = true;
    }

    if (m_debugDirty) {
        // 1. Sync sv_cheats first so cheat-protected CVars can be updated smoothly
        if (auto* cvar = core::FindCVar("sv_cheats")) {
            if (cvar->GetBool() != m_debugModel.svCheats) {
                if (!cvar->SetBool(m_debugModel.svCheats)) {
                    cvar->SetBool(m_debugModel.svCheats, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("cl_drawhitboxes")) {
            if (cvar->GetBool() != m_debugModel.drawHitboxes) {
                if (!cvar->SetBool(m_debugModel.drawHitboxes)) {
                    cvar->SetBool(m_debugModel.drawHitboxes, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("cl_showtelemetry")) {
            if (cvar->GetBool() != m_debugModel.showTelemetry) {
                if (!cvar->SetBool(m_debugModel.showTelemetry)) {
                    cvar->SetBool(m_debugModel.showTelemetry, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("cl_shownetghost")) {
            if (cvar->GetBool() != m_debugModel.showNetGhost) {
                if (!cvar->SetBool(m_debugModel.showNetGhost)) {
                    cvar->SetBool(m_debugModel.showNetGhost, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("cl_shownettimeline")) {
            if (cvar->GetBool() != m_debugModel.showNetTimeline) {
                if (!cvar->SetBool(m_debugModel.showNetTimeline)) {
                    cvar->SetBool(m_debugModel.showNetTimeline, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("net_dumptick")) {
            if (cvar->GetBool() != m_debugModel.dumpTick) {
                if (!cvar->SetBool(m_debugModel.dumpTick)) {
                    cvar->SetBool(m_debugModel.dumpTick, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("r_showCollision")) {
            if (cvar->GetBool() != m_debugModel.showCollision) {
                if (!cvar->SetBool(m_debugModel.showCollision)) {
                    cvar->SetBool(m_debugModel.showCollision, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("r_drawbullettracer")) {
            if (cvar->GetBool() != m_debugModel.drawBulletTracer) {
                if (!cvar->SetBool(m_debugModel.drawBulletTracer)) {
                    cvar->SetBool(m_debugModel.drawBulletTracer, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("r_drawbulletimpact")) {
            if (cvar->GetBool() != m_debugModel.drawBulletImpact) {
                if (!cvar->SetBool(m_debugModel.drawBulletImpact)) {
                    cvar->SetBool(m_debugModel.drawBulletImpact, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("net_fakeping")) {
            if (std::abs(cvar->GetFloat() - m_debugModel.fakePing) > 0.001f) {
                if (!cvar->SetFloat(m_debugModel.fakePing)) {
                    cvar->SetFloat(m_debugModel.fakePing, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("net_fakeloss")) {
            if (std::abs(cvar->GetFloat() - m_debugModel.fakeLoss) > 0.001f) {
                if (!cvar->SetFloat(m_debugModel.fakeLoss)) {
                    cvar->SetFloat(m_debugModel.fakeLoss, true);
                }
            }
        }
        if (auto* cvar = core::FindCVar("viewmodel_offset_x")) {
            if (std::abs(cvar->GetFloat() - m_debugModel.vmOffsetX) > 0.0001f) {
                cvar->SetFloat(m_debugModel.vmOffsetX, true);
            }
        }
        if (auto* cvar = core::FindCVar("viewmodel_offset_y")) {
            if (std::abs(cvar->GetFloat() - m_debugModel.vmOffsetY) > 0.0001f) {
                cvar->SetFloat(m_debugModel.vmOffsetY, true);
            }
        }
        if (auto* cvar = core::FindCVar("viewmodel_offset_z")) {
            if (std::abs(cvar->GetFloat() - m_debugModel.vmOffsetZ) > 0.0001f) {
                cvar->SetFloat(m_debugModel.vmOffsetZ, true);
            }
        }
        if (auto* cvar = core::FindCVar("viewmodel_pitch")) {
            if (std::abs(cvar->GetFloat() - m_debugModel.vmPitch) > 0.01f) {
                cvar->SetFloat(m_debugModel.vmPitch, true);
            }
        }
        if (auto* cvar = core::FindCVar("viewmodel_yaw")) {
            if (std::abs(cvar->GetFloat() - m_debugModel.vmYaw) > 0.01f) {
                cvar->SetFloat(m_debugModel.vmYaw, true);
            }
        }
        if (auto* cvar = core::FindCVar("viewmodel_roll")) {
            if (std::abs(cvar->GetFloat() - m_debugModel.vmRoll) > 0.01f) {
                cvar->SetFloat(m_debugModel.vmRoll, true);
            }
        }
        if (auto* cvar = core::FindCVar("viewmodel_fov")) {
            if (std::abs(cvar->GetFloat() - m_debugModel.vmFov) > 0.01f) {
                cvar->SetFloat(m_debugModel.vmFov, true);
            }
        }
        m_debugDirty = false;
        saved = true;
    }

    if (m_controlsDirty) {
        if (auto* cvar = core::FindCVar("sensitivity")) {
            if (std::abs(cvar->GetFloat() - m_controlsModel.sensitivity) > 0.001f) {
                cvar->SetFloat(m_controlsModel.sensitivity);
            }
        }
        if (auto* cvar = core::FindCVar("m_yaw")) {
            if (std::abs(cvar->GetFloat() - m_controlsModel.mYaw) > 0.0001f) {
                cvar->SetFloat(m_controlsModel.mYaw);
            }
        }
        if (auto* cvar = core::FindCVar("m_pitch")) {
            if (std::abs(cvar->GetFloat() - m_controlsModel.mPitch) > 0.0001f) {
                cvar->SetFloat(m_controlsModel.mPitch);
            }
        }
        m_controlsDirty = false;
        saved = true;
    }

    if (saved) {
        core::SaveConfigFile("config.cfg");
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Controls Tab Implementation (Fully Functional Mouse Sensitivity & CVar Sync)
// ─────────────────────────────────────────────────────────────────────────────

void MenuSystem::SyncControlsModelFromCVars() noexcept {
    auto* cvarSens  = core::FindCVar("sensitivity");
    auto* cvarYaw   = core::FindCVar("m_yaw");
    auto* cvarPitch = core::FindCVar("m_pitch");

    const float sens  = cvarSens  ? cvarSens->GetFloat()  : 1.0f;
    const float yaw   = cvarYaw   ? cvarYaw->GetFloat()   : 0.022f;
    const float pitch = cvarPitch ? cvarPitch->GetFloat() : 0.022f;

    bool changed = false;
    if (std::abs(m_controlsModel.sensitivity - sens) > 0.001f) {
        m_controlsModel.sensitivity = sens;
        changed = true;
    }
    if (std::abs(m_controlsModel.mYaw - yaw) > 0.0001f) {
        m_controlsModel.mYaw = yaw;
        changed = true;
    }
    if (std::abs(m_controlsModel.mPitch - pitch) > 0.0001f) {
        m_controlsModel.mPitch = pitch;
        changed = true;
    }

    if (changed && m_dataModelHandle) {
        m_dataModelHandle.DirtyVariable("controls");
    }
}

void MenuSystem::SyncControlsModelToCVars() noexcept {
    m_controlsModel.sensitivity = std::clamp(m_controlsModel.sensitivity, 0.05f, 10.0f);
    m_controlsModel.mYaw        = std::clamp(m_controlsModel.mYaw, 0.001f, 0.1f);
    m_controlsModel.mPitch      = std::clamp(m_controlsModel.mPitch, 0.001f, 0.1f);

    if (auto* cvar = core::FindCVar("sensitivity")) cvar->SetFloat(m_controlsModel.sensitivity);
    if (auto* cvar = core::FindCVar("m_yaw"))       cvar->SetFloat(m_controlsModel.mYaw);
    if (auto* cvar = core::FindCVar("m_pitch"))     cvar->SetFloat(m_controlsModel.mPitch);

    m_controlsDirty = true;
}

// ─────────────────────────────────────────────────────────────────────────────
// Crosshair Tab Implementation
// Not yet wired to a backing system — UI only, functional wiring is future work.
// ─────────────────────────────────────────────────────────────────────────────

// ─────────────────────────────────────────────────────────────────────────────
// General Tab Implementation
// Not yet wired to a backing system — UI only, functional wiring is future work.
// ─────────────────────────────────────────────────────────────────────────────

// ─────────────────────────────────────────────────────────────────────────────
// Debug Tab Implementation (Fully Functional Bidirectional CVar Sync)
// ─────────────────────────────────────────────────────────────────────────────

void MenuSystem::SyncDebugModelFromCVars() noexcept {
    auto* cvarHitboxes = core::FindCVar("cl_drawhitboxes");
    auto* cvarTelem    = core::FindCVar("cl_showtelemetry");
    auto* cvarNetGhost = core::FindCVar("cl_shownetghost");
    auto* cvarTimeline = core::FindCVar("cl_shownettimeline");
    auto* cvarDumpTick = core::FindCVar("net_dumptick");
    auto* cvarCol      = core::FindCVar("r_showCollision");
    auto* cvarTracer   = core::FindCVar("r_drawbullettracer");
    auto* cvarImpact   = core::FindCVar("r_drawbulletimpact");
    auto* cvarCheats   = core::FindCVar("sv_cheats");
    auto* cvarFakePing = core::FindCVar("net_fakeping");
    auto* cvarFakeLoss = core::FindCVar("net_fakeloss");
    auto* cvarVmX      = core::FindCVar("viewmodel_offset_x");
    auto* cvarVmY      = core::FindCVar("viewmodel_offset_y");
    auto* cvarVmZ      = core::FindCVar("viewmodel_offset_z");
    auto* cvarVmPitch  = core::FindCVar("viewmodel_pitch");
    auto* cvarVmYaw    = core::FindCVar("viewmodel_yaw");
    auto* cvarVmRoll   = core::FindCVar("viewmodel_roll");
    auto* cvarVmFov    = core::FindCVar("viewmodel_fov");

    const bool hb = cvarHitboxes ? cvarHitboxes->GetBool() : false;
    const bool tm = cvarTelem    ? cvarTelem->GetBool()    : true;
    const bool ng = cvarNetGhost ? cvarNetGhost->GetBool() : false;
    const bool tl = cvarTimeline ? cvarTimeline->GetBool() : false;
    const bool dt = cvarDumpTick ? cvarDumpTick->GetBool() : false;
    const bool sc = cvarCol      ? cvarCol->GetBool()      : false;
    const bool bt = cvarTracer   ? cvarTracer->GetBool()   : true;
    const bool bi = cvarImpact   ? cvarImpact->GetBool()   : true;
    const bool ch = cvarCheats   ? cvarCheats->GetBool()   : false;
    const float fp = cvarFakePing ? cvarFakePing->GetFloat() : 0.0f;
    const float fl = cvarFakeLoss ? cvarFakeLoss->GetFloat() : 0.0f;
    const float vx = cvarVmX ? cvarVmX->GetFloat() : 0.0f;
    const float vy = cvarVmY ? cvarVmY->GetFloat() : 0.0f;
    const float vz = cvarVmZ ? cvarVmZ->GetFloat() : 0.0f;
    const float vp = cvarVmPitch ? cvarVmPitch->GetFloat() : 0.0f;
    const float vyaw = cvarVmYaw ? cvarVmYaw->GetFloat() : 0.0f;
    const float vr = cvarVmRoll ? cvarVmRoll->GetFloat() : 0.0f;
    const float vf = cvarVmFov ? cvarVmFov->GetFloat() : 60.0f;

    bool changed = false;
    if (m_debugModel.drawHitboxes != hb) {
        m_debugModel.drawHitboxes = hb;
        changed = true;
    }
    if (m_debugModel.showTelemetry != tm) {
        m_debugModel.showTelemetry = tm;
        changed = true;
    }
    if (m_debugModel.showNetGhost != ng) {
        m_debugModel.showNetGhost = ng;
        changed = true;
    }
    if (m_debugModel.showNetTimeline != tl) {
        m_debugModel.showNetTimeline = tl;
        changed = true;
    }
    if (m_debugModel.dumpTick != dt) {
        m_debugModel.dumpTick = dt;
        changed = true;
    }
    if (m_debugModel.showCollision != sc) {
        m_debugModel.showCollision = sc;
        changed = true;
    }
    if (m_debugModel.drawBulletTracer != bt) {
        m_debugModel.drawBulletTracer = bt;
        changed = true;
    }
    if (m_debugModel.drawBulletImpact != bi) {
        m_debugModel.drawBulletImpact = bi;
        changed = true;
    }
    if (m_debugModel.svCheats != ch) {
        m_debugModel.svCheats = ch;
        changed = true;
    }
    if (std::abs(m_debugModel.fakePing - fp) > 0.001f) {
        m_debugModel.fakePing = fp;
        changed = true;
    }
    if (std::abs(m_debugModel.fakeLoss - fl) > 0.001f) {
        m_debugModel.fakeLoss = fl;
        changed = true;
    }
    if (std::abs(m_debugModel.vmOffsetX - vx) > 0.0001f) {
        m_debugModel.vmOffsetX = vx;
        changed = true;
    }
    if (std::abs(m_debugModel.vmOffsetY - vy) > 0.0001f) {
        m_debugModel.vmOffsetY = vy;
        changed = true;
    }
    if (std::abs(m_debugModel.vmOffsetZ - vz) > 0.0001f) {
        m_debugModel.vmOffsetZ = vz;
        changed = true;
    }
    if (std::abs(m_debugModel.vmPitch - vp) > 0.01f) {
        m_debugModel.vmPitch = vp;
        changed = true;
    }
    if (std::abs(m_debugModel.vmYaw - vyaw) > 0.01f) {
        m_debugModel.vmYaw = vyaw;
        changed = true;
    }
    if (std::abs(m_debugModel.vmRoll - vr) > 0.01f) {
        m_debugModel.vmRoll = vr;
        changed = true;
    }
    if (std::abs(m_debugModel.vmFov - vf) > 0.01f) {
        m_debugModel.vmFov = vf;
        changed = true;
    }

    if (changed && m_dataModelHandle) {
        m_dataModelHandle.DirtyVariable("debug");
    }
}

void MenuSystem::SyncDebugModelToCVars() noexcept {
    m_debugDirty = true;
}

// ─────────────────────────────────────────────────────────────────────────────
// Quit Button Implementation (Clean Application Shutdown)
// ─────────────────────────────────────────────────────────────────────────────

void MenuSystem::RequestQuit() noexcept {
    LOG_INFO(core::LogCategory::General, "[MenuSystem] Clean quit requested via menu shell.");
    m_quitRequested = true;

    // Push standard SDL_EVENT_QUIT to trigger application shutdown
    SDL_Event quitEvent{};
    quitEvent.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&quitEvent);
}

} // namespace client
