#include "ClientApp.hpp"

#include "core/GltfLoader.hpp"
#include "core/Logger.hpp"
#include "core/ConsoleVariables.hpp"
#include "audio/AudioSystem.hpp"
#include "server/LagCompensator.hpp"
#include "server/ServerMapLoader.hpp"
#include "core/vfs/VirtualFileSystem.hpp"

#include <iostream>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <filesystem>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#endif

namespace client {

namespace {

void SimThreadTimingSink(void* ctx, float workUs, float latenessUs, bool overrun) noexcept {
    static_cast<TelemetryCollector*>(ctx)->RecordSimThreadTick(workUs, latenessUs, overrun);
}

void MatrixMultiply4x4(float out[16], const float a[16], const float b[16]) noexcept {
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
}

void SetIdentity4x4(float m[16]) noexcept {
    std::fill_n(m, 16, 0.0f);
    m[0] = 1.0f; m[5] = 1.0f; m[10] = 1.0f; m[15] = 1.0f;
}

void ComputeTranslation4x4(float tx, float ty, float tz, float outTrans[16]) noexcept {
    SetIdentity4x4(outTrans);
    outTrans[12] = tx;
    outTrans[13] = ty;
    outTrans[14] = tz;
}

void ComputeRotationYPR4x4(float pitchDeg, float yawDeg, float rollDeg, float outRot[16]) noexcept {
    constexpr float DEG2RAD_CONST = 3.14159265358979323846f / 180.0f;
    const float p = pitchDeg * DEG2RAD_CONST;
    const float y = yawDeg   * DEG2RAD_CONST;
    const float r = rollDeg  * DEG2RAD_CONST;

    const float cp = std::cos(p), sp = std::sin(p);
    const float cy = std::cos(y), sy = std::sin(y);
    const float cr = std::cos(r), sr = std::sin(r);

    // View-space rotation: R = Ry * Rx * Rz (Yaw, Pitch, Roll)
    outRot[0]  = cy * cr + sy * sp * sr;
    outRot[1]  = cp * sr;
    outRot[2]  = -sy * cr + cy * sp * sr;
    outRot[3]  = 0.0f;

    outRot[4]  = -cy * sr + sy * sp * cr;
    outRot[5]  = cp * cr;
    outRot[6]  = sy * sr + cy * sp * cr;
    outRot[7]  = 0.0f;

    outRot[8]  = sy * cp;
    outRot[9]  = -sp;
    outRot[10] = cy * cp;
    outRot[11] = 0.0f;

    outRot[12] = 0.0f;
    outRot[13] = 0.0f;
    outRot[14] = 0.0f;
    outRot[15] = 1.0f;
}

} // anonymous namespace

ClientApp::~ClientApp() noexcept {
    Shutdown();
}

bool ClientApp::Initialize(const char* title, int width, int height, const char* backend) noexcept {
    const auto tInitStart = std::chrono::high_resolution_clock::now();
    auto tPhase = tInitStart;

    auto LogPhase = [&](const char* phaseName) {
        const auto now = std::chrono::high_resolution_clock::now();
        const double phaseMs = std::chrono::duration<double, std::milli>(now - tPhase).count();
        const double totalMs = std::chrono::duration<double, std::milli>(now - tInitStart).count();
        tPhase = now;
        LOG_INFO(core::LogCategory::General, "[PERF-INIT] {:<32} : {:>8.2f} ms  (Total: {:>8.2f} ms)", phaseName, phaseMs, totalMs);
    };

    m_isShutdown   = false;
    m_windowWidth  = width;
    m_windowHeight = height;

    // 1. Load Persisted User Configuration (config.cfg) & Autoexec (supports config/ folder)
    core::LoadConfigFile("config/config.cfg");
    core::LoadConfigFile("config/autoexec.cfg");
    core::LoadConfigFile("config.cfg");
    core::LoadConfigFile("autoexec.cfg");
    LogPhase("Load Config Files");

    // Mount all asset archives from paks/ container directory (or standalone .pak fallback)
    const std::string pakDirs[] = {
        "paks",
        "bin/paks",
        "build/bin/paks",
        "../paks",
        "../bin/paks",
        "../../paks",
        "../../bin/paks"
    };
    for (const auto& dir : pakDirs) {
        if (std::filesystem::exists(dir) && std::filesystem::is_directory(dir)) {
            core::vfs::VirtualFileSystem::Get().MountDirectory(dir);
            break;
        }
    }

    // Fallback: Check individual data.pak / base.pak if paks/ directory is not used
    if (!core::vfs::VirtualFileSystem::Get().IsMounted()) {
        const std::string pakCandidates[] = {
            "data.pak",
            "base.pak",
            "bin/data.pak",
            "bin/base.pak",
            "build/bin/data.pak",
            "build/bin/base.pak",
            "../data.pak",
            "../bin/data.pak",
            "../../data.pak",
            "../../bin/data.pak"
        };
        for (const auto& pak : pakCandidates) {
            if (std::filesystem::exists(pak)) {
                core::vfs::VirtualFileSystem::Get().Mount(pak);
                break;
            }
        }
    }
    // 1. Initialize multi-threaded Job System early to accelerate background decoding & asset loading
    core::JobSystem::Get().Initialize();
    LogPhase("Job System Init");

    // Pre-dispatch all weapon models and character models to worker threads IMMEDIATELY
    struct WeaponLoadTask {
        uint32_t weaponId{0};
        std::string vfsPath{};
        std::string name{};
        core::LoadedModel loadedModel{};
        bool success{false};
    };

    std::vector<WeaponLoadTask> weaponTasks = {
        { simulation::WeaponId::M4A1,        "models/guns/vandal.tmdl",       "M4A1 Tactical", {}, false },
        { simulation::WeaponId::AK12,        "models/guns/ak12.tmdl",         "AK-12 Tactical", {}, false },
        { simulation::WeaponId::DesertEagle, "models/guns/desert-eagle.tmdl", "Desert Eagle",   {}, false },
        { simulation::WeaponId::Korth,       "models/guns/korth.tmdl",        "Korth Revolver", {}, false }
    };

    std::vector<core::JobHandle> asyncJobHandles;
    for (auto& task : weaponTasks) {
        auto parseJob = [](void* userData) {
            auto* t = static_cast<WeaponLoadTask*>(userData);
            if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
                auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(t->vfsPath);
                if (!mem.empty()) {
                    t->success = core::LoadModelFromBinaryMemory(mem, t->loadedModel);
                }
            }
        };
        asyncJobHandles.push_back(core::JobSystem::Get().Submit(parseJob, &task));
    }

    struct CharTaskData {
        core::CharacterRenderModel renderModel;
        core::CharacterMeshSet meshSet;
        bool bodySuccess{false};
        bool headSuccess{false};
        bool meshSetSuccess{false};
    } charTaskData;

    auto parseRenderModelJob = [](void* userData) {
        auto* d = static_cast<CharTaskData*>(userData);
        if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
            auto bodyMem = core::vfs::VirtualFileSystem::Get().ReadFile("models/characters/character_body.tmdl");
            if (!bodyMem.empty()) {
                d->bodySuccess = core::LoadModelFromBinaryMemory(bodyMem, d->renderModel.bodyModel);
            }

            auto headMem = core::vfs::VirtualFileSystem::Get().ReadFile("models/characters/character_head.tmdl");
            if (!headMem.empty()) {
                d->headSuccess = core::LoadModelFromBinaryMemory(headMem, d->renderModel.headModel);
                d->renderModel.hasSeparateHead = d->headSuccess;
            }
        }
    };

    auto parseHitboxMeshJob = [](void* userData) {
        auto* d = static_cast<CharTaskData*>(userData);
        if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
            auto hitMem = core::vfs::VirtualFileSystem::Get().ReadFile("models/characters/character.thit");
            if (!hitMem.empty()) {
                d->meshSetSuccess = core::LoadCharacterMeshesFromBinaryMemory(hitMem, d->meshSet);
            }
        }
    };

    asyncJobHandles.push_back(core::JobSystem::Get().Submit(parseRenderModelJob, &charTaskData));
    asyncJobHandles.push_back(core::JobSystem::Get().Submit(parseHitboxMeshJob, &charTaskData));

    // 2. Initialize SDL3 Window (Runs while workers are already decoding models in background)
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::cerr << "[ClientApp] SDL_Init failed: " << SDL_GetError() << std::endl;
        return false;
    }

    // Force zero OS pointer acceleration / warping hints
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_WARP_MOTION, "0");

    const SDL_WindowFlags winFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    m_window = SDL_CreateWindow(title, width, height, winFlags);
    if (!m_window) {
        std::cerr << "[ClientApp] SDL_CreateWindow failed: " << SDL_GetError() << std::endl;
        return false;
    }

    // Enable high-rate raw mouse input
    SDL_SetWindowRelativeMouseMode(m_window, true);
    LogPhase("SDL3 Window Creation");

    // Determine graphics API (dx11, dx12, vulkan)
    std::string apiStr = backend ? std::string(backend) : std::string(core::r_api.GetStringView());
    std::transform(apiStr.begin(), apiStr.end(), apiStr.begin(), [](unsigned char c){ return (char)std::tolower(c); });

    bgfx::RendererType::Enum bgfxBackend = bgfx::RendererType::Direct3D11;
    if (apiStr == "dx12" || apiStr == "d3d12" || apiStr == "direct3d12") {
        bgfxBackend = bgfx::RendererType::Direct3D12;
    } else if (apiStr == "vulkan" || apiStr == "vk") {
        bgfxBackend = bgfx::RendererType::Vulkan;
    } else {
        bgfxBackend = bgfx::RendererType::Direct3D11;
    }

    // 3. Initialize bgfx Renderer Subsystem
    if (!m_bgfxRenderer.Init(m_window, width, height, bgfxBackend)) {
        std::cerr << "[ClientApp] Failed to initialize bgfx renderer with backend " << apiStr << "! Falling back to Direct3D 11..." << std::endl;
        if (bgfxBackend != bgfx::RendererType::Direct3D11) {
            if (!m_bgfxRenderer.Init(m_window, width, height, bgfx::RendererType::Direct3D11)) {
                std::cerr << "[ClientApp] Direct3D 11 fallback also failed!" << std::endl;
                return false;
            }
        } else {
            return false;
        }
    }
    LogPhase("BgfxRenderer::Init");

    // 4. Initialize Deterministic Jolt Physics World
    if (!m_collisionWorld.Initialize()) {
        std::cerr << "[ClientApp] Failed to initialize Jolt collision world!" << std::endl;
        return false;
    }
    LogPhase("Jolt Physics Init");

    // 5. Initialize Local Weapon Feedback Subsystem
    m_weaponFeedback.SetBgfxRenderer(&m_bgfxRenderer);
    m_weaponFeedback.SetHudOverlay(&m_hudOverlay);
    m_weaponFeedback.SetCollisionWorld(&m_collisionWorld);
    m_weaponFeedback.SetRemoteEntityManager(&m_networkClient.GetRemoteEntityManager());
    m_weaponFeedback.Initialize(simulation::CreateInitialWeaponState(m_currentWeapon));
    LogPhase("Weapon Feedback Init");

    // 6. Initialize Real-Time Audio Subsystem (Core 2) & Apply Persisted Volume Mixers
    audio::AudioSystem::Get().Initialize();
    audio::AudioSystem::Get().SetMasterVolume(core::volume_master.GetFloat());
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::SFX, core::volume_sfx.GetFloat());
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::Weapon, core::volume_weapon.GetFloat());
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::Footstep, core::volume_footstep.GetFloat());
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::UI, core::volume_ui.GetFloat());
    audio::AudioSystem::Get().SetCategoryVolume(audio::AudioCategory::Ambient, core::volume_ambient.GetFloat());

    m_availableSounds.clear();

    // Ingest all audio assets from VFS data.pak
    struct SfxEntry {
        audio::SoundId id;
        const char* name;
        const char* vfsPath;
    };
    const SfxEntry sfxList[] = {
        { audio::SoundId::Gunshot22LR,    "22LR Single",   "audio/sfx/22LR Single MP3.mp3" },
        { audio::SoundId::Gunshot556,     "5.56mm Single", "audio/sfx/556 Single MP3.mp3" },
        { audio::SoundId::Gunshot762x39,  "7.62x39 Single","audio/sfx/762x39 Single MP3.mp3" },
        { audio::SoundId::Gunshot762x54r, "7.62x54r Single","audio/sfx/762x54r Single MP3.mp3" },
        { audio::SoundId::WeaponAK12Fire, "AK-47 Burst 1", "audio/sfx/ak_47_variation_1.mp3" },
        { audio::SoundId::WeaponM4A1Fire, "AK-47 Burst 2", "audio/sfx/ak_47_variation_2.mp3" },
        { audio::SoundId::BulletImpactBody, "AK-47 Burst 3", "audio/sfx/ak_47_variation_3.mp3" },
        { audio::SoundId::UiClick,        "Silenced",      "audio/sfx/silenced.mp3" }
    };

    for (const auto& sfx : sfxList) {
        m_availableSounds.push_back({ sfx.id, sfx.name });
        if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
            auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(sfx.vfsPath);
            if (!mem.empty()) {
                std::vector<uint8_t> memCopy(mem.begin(), mem.end());
                audio::AudioSystem::Get().LoadSoundFromMemoryAsync(sfx.id, std::move(memCopy), sfx.vfsPath);
            }
        }
    }

    if (!m_availableSounds.empty()) {
        m_selectedSoundIndex = 0;
        m_weaponFeedback.SetCustomFireSound(m_availableSounds[m_selectedSoundIndex].id);
    }
    LogPhase("Audio Subsystem Init");

    // 7. Map Ingestion (Strictly from memory-mapped data.pak)
    bool mapLoaded = false;
    std::span<const uint8_t> mapMemory{};
    std::string mapPathToLoad = "maps/new_dust2.bin";
    std::string mapNameToLoad = "new_dust2.bin";

    std::string cvarMap(core::r_map_name.GetStringView());
    if (!cvarMap.empty()) {
        if (!cvarMap.ends_with(".bin")) {
            cvarMap += ".bin";
        }
        if (!cvarMap.starts_with("maps/")) {
            mapPathToLoad = "maps/" + cvarMap;
        } else {
            mapPathToLoad = cvarMap;
        }
        mapNameToLoad = cvarMap.substr(cvarMap.find_last_of("/\\") != std::string::npos ? cvarMap.find_last_of("/\\") + 1 : 0);
    }

    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        mapMemory = core::vfs::VirtualFileSystem::Get().ReadFile(mapPathToLoad);
        if (mapMemory.empty()) {
            mapMemory = core::vfs::VirtualFileSystem::Get().ReadFile(mapNameToLoad);
        }
        // If specified cvar map was not found, fallback to available maps
        if (mapMemory.empty()) {
            const std::vector<std::string> fallbacks = {"maps/Valorant_-_Lotus.bin", "maps/new_dust2.bin", "maps/de_mirage_d.bin", "maps/de_dust2.bin"};
            for (const auto& fb : fallbacks) {
                mapMemory = core::vfs::VirtualFileSystem::Get().ReadFile(fb);
                if (!mapMemory.empty()) {
                    mapPathToLoad = fb;
                    mapNameToLoad = fb.substr(fb.find_last_of("/\\") + 1);
                    break;
                }
            }
        }
    }

    if (!mapMemory.empty()) {
        struct MapCollisionTask {
            std::span<const uint8_t> mem{};
            simulation::CollisionWorld* world{nullptr};
            server::ServerMapData mapData{};
            bool completed{false};
        } colTask{ mapMemory, &m_collisionWorld, {}, false };

        // Kick off Jolt BVH deserialization & static body registration in parallel on the worker pool
        auto joltMapJob = [](void* userData) {
            auto* t = static_cast<MapCollisionTask*>(userData);
            t->completed = server::ServerMapLoader::LoadMapFromMemory(t->mem, *t->world, t->mapData);
        };
        core::JobHandle hJoltMap = core::JobSystem::Get().Submit(joltMapJob, &colTask);

        // Concurrently on main thread: parse map header, vertex buffers, and parallel decode map textures
        if (m_bgfxRenderer.LoadBinaryMapFromMemory(mapMemory, mapNameToLoad)) {
            m_useBinaryMapRenderer = true;
            mapLoaded = true;
        }

        // Wait for Jolt BVH deserialization to finish
        core::JobSystem::Get().Wait(hJoltMap);
    }

    if (mapLoaded) {
        const auto& binMap = m_bgfxRenderer.GetBinaryMap();
        const auto& hdr = binMap.header;
        const float spanX = hdr.maxBounds[0] - hdr.minBounds[0];
        const float spanY = hdr.maxBounds[1] - hdr.minBounds[1];
        const float spanZ = hdr.maxBounds[2] - hdr.minBounds[2];
        m_mapCenter = simulation::Vec3{
            (hdr.minBounds[0] + hdr.maxBounds[0]) * 0.5f,
            (hdr.minBounds[1] + hdr.maxBounds[1]) * 0.5f,
            hdr.minBounds[2] + spanZ * 0.4f
        };
        m_mapHalfSpanY = spanY * 0.5f;
        m_hasMapCenter = true;

        const auto& spawns = binMap.spawnPoints;
        if (!spawns.empty()) {
            m_currentState.position = simulation::Vec3{
                spawns[0].position[0],
                spawns[0].position[1],
                spawns[0].position[2] + simulation::KinematicConfig::STAND_HALF_H + 0.5f
            };
        } else {
            m_currentState.position = simulation::Vec3{
                m_mapCenter.x,
                m_mapCenter.y,
                hdr.minBounds[2] + spanZ * 0.2f + simulation::KinematicConfig::STAND_HALF_H + 0.5f
            };
        }

        // Raycast downward to snap accurately to floor if geometry exists below spawn point
        simulation::RaycastHit spawnHit{};
        if (m_collisionWorld.Raycast(
            simulation::Vec3{m_currentState.position.x, m_currentState.position.y, m_currentState.position.z + 10.0f},
            simulation::Vec3{0.0f, 0.0f, -1.0f},
            50.0f,
            spawnHit
        )) {
            m_currentState.position.z = spawnHit.hitPoint.z + simulation::KinematicConfig::STAND_HALF_H + 0.05f;
        }

        m_previousState = m_currentState;

        LOG_INFO(
            core::LogCategory::Resource,
            "ClientApp: Ingested binary TACM map '{}' (bounds: {:.1f}x{:.1f}x{:.1f}m, batches: {}, collision BVH: {:.1f} KB)",
            binMap.header.mapName, spanX, spanY, spanZ, binMap.batches.size(),
            static_cast<double>(hdr.physicsDataSize) / 1024.0
        );
    } else {
        LOG_ERROR(core::LogCategory::Resource, "ClientApp: Map 'maps/new_dust2.bin' missing from data.pak");
    }
    LogPhase("Map Loading (TACM + Collision)");

    // 8. Wait for pre-dispatched async weapon and character model decodes to finish (they ran during window & audio init)
    for (const auto& handle : asyncJobHandles) {
        core::JobSystem::Get().Wait(handle);
    }

    // Upload parsed weapon models to GPU
    for (const auto& task : weaponTasks) {
        if (task.success) {
            const uint32_t handle = m_bgfxRenderer.UploadModel(task.loadedModel);
            if (task.weaponId < m_weaponModels.size()) {
                m_weaponModels[task.weaponId] = handle;
            }
            LOG_INFO(core::LogCategory::Resource, "ClientApp: Loaded weapon model '{}' for {} (Handle: {})",
                     task.vfsPath, task.name, handle);
        } else {
            LOG_WARN(core::LogCategory::Resource, "ClientApp: Failed to load weapon model '{}' from data.pak", task.vfsPath);
        }
    }

    // Default equipped active weapon model (M4A1)
    m_weaponModelHandle = m_weaponModels[simulation::WeaponId::M4A1];
    if (m_weaponModelHandle == 0) {
        for (size_t i = 1; i < m_weaponModels.size(); ++i) {
            if (m_weaponModels[i] != 0) {
                m_weaponModelHandle = m_weaponModels[i];
                break;
            }
        }
    }
    LogPhase("Weapon Models Loading");

    // Upload Character Models & Hitbox Mesh
    if (charTaskData.bodySuccess) {
        m_characterModelHandle = m_bgfxRenderer.UploadModel(charTaskData.renderModel.bodyModel);
        if (charTaskData.headSuccess) {
            m_characterHeadModelHandle = m_bgfxRenderer.UploadModel(charTaskData.renderModel.headModel);
            m_hasSeparateHeadModel = true;
        } else {
            m_hasSeparateHeadModel = false;
        }
        m_characterScale = 1.0f;
        LOG_INFO(core::LogCategory::Resource, "ClientApp: Loaded character render models from data.pak (hasHead: {})",
                 m_hasSeparateHeadModel);
    }

    if (charTaskData.meshSetSuccess) {
        m_characterMeshSet = std::make_shared<core::CharacterMeshSet>(std::move(charTaskData.meshSet));
        m_weaponFeedback.SetCharacterMesh(m_characterMeshSet);
        LOG_INFO(core::LogCategory::Resource, "ClientApp: Loaded character hitbox mesh from data.pak ({} parts)",
                 m_characterMeshSet->parts.size());
    }
    LogPhase("Character Model & Hitbox Mesh Loading");

    // 7. Initial Player State Setup
    if (!m_hasMapCenter) {
        m_currentState.position = simulation::Vec3{0.0f, -5.0f, simulation::KinematicConfig::STAND_HALF_H + 0.1f};
    }
    m_cameraPitch = 0.0f;
    m_cameraYaw   = 90.0f;  // Face North (+Y)
    m_freeCamMode = false;
    m_currentState.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
    m_currentState.health   = 100;
    m_currentState.armor    = 100;
    m_currentState.onGround = true;
    m_previousState         = m_currentState;
    m_duckAmount            = 0.0f;

    // 8. Directional and Point Lights Setup
    m_bgfxRenderer.SetDirLight(m_dirLight);

    m_sceneLights.clear();
    if (m_hasMapCenter) {
        m_sceneLights.push_back(renderer::PointLight{
            renderer::Vec3{m_mapCenter.x, m_mapCenter.y, m_mapCenter.z + 80.0f},
            500.0f,
            renderer::Vec3{1.0f, 0.98f, 0.92f},
            14.0f
        });
        m_sceneLights.push_back(renderer::PointLight{
            renderer::Vec3{0.0f, 0.0f, 35.0f},
            80.0f,
            renderer::Vec3{0.95f, 0.95f, 1.0f},
            8.0f
        });
    }
    m_bgfxRenderer.SetPointLights(m_sceneLights);
    LogPhase("Lighting & Player State Setup");

    // 9. RmlUi HUD Subsystem
    if (!m_rmlRenderInterface.Init()) {
        LOG_ERROR(core::LogCategory::Resource, "ClientApp: Failed to initialize RmlUi render interface");
    }
    m_rmlRenderInterface.SetViewport(m_windowWidth, m_windowHeight);

    Rml::SetSystemInterface(&m_rmlSystemInterface);
    Rml::SetFileInterface(&m_rmlFileInterface);
    Rml::SetRenderInterface(&m_rmlRenderInterface);
    if (Rml::Initialise()) {
        if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
            auto regFont = core::vfs::VirtualFileSystem::Get().ReadFile("fonts/RobotoMono-Regular.ttf");
            if (!regFont.empty()) {
                Rml::Span<const Rml::byte> fontSpan(reinterpret_cast<const Rml::byte*>(regFont.data()), regFont.size());
                Rml::LoadFontFace(fontSpan, "Roboto Mono", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, true);
            }
            auto boldFont = core::vfs::VirtualFileSystem::Get().ReadFile("fonts/RobotoMono-Bold.ttf");
            if (!boldFont.empty()) {
                Rml::Span<const Rml::byte> fontSpan(reinterpret_cast<const Rml::byte*>(boldFont.data()), boldFont.size());
                Rml::LoadFontFace(fontSpan, "Roboto Mono", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Bold, false);
            }
        }

        m_rmlContext = Rml::CreateContext("main", Rml::Vector2i(m_windowWidth, m_windowHeight));
        if (m_rmlContext) {
            m_telemetryHUD.Initialize(m_rmlContext, "ui/perf_metrics.rml");
            m_consoleOverlay.Init(m_rmlContext, m_window, "ui/console.rml");
            m_menuSystem.Init(m_rmlContext, m_window);
            m_menuSystem.SetWeaponSelectCallback([this](uint32_t weaponId) {
                SelectWeapon(weaponId);
            });
            m_menuSystem.SetConnectServerCallback([this](const std::string& ip, uint16_t port) {
                LOG_INFO(core::LogCategory::Net, "[ClientApp] Switching server to {}:{}...", ip, port);
                m_networkClient.Disconnect();
                m_networkClient.Connect(ip.c_str(), port);
                m_networkClient.SetCollisionWorld(&m_collisionWorld);
                m_networkClient.SetLocalPredictedState(m_currentState);
            });
            m_menuSystem.SetDisconnectCallback([this]() {
                LOG_INFO(core::LogCategory::Net, "[ClientApp] User disconnected from server via menu.");
                m_networkClient.Disconnect();
            });
            m_networkClient.SetStatusCallback([this](NetworkClient::ConnectionState state, const std::string& msg) {
                if (state == NetworkClient::ConnectionState::Connected) {
                    m_menuSystem.SetServerStatus("Connected to " + m_networkClient.GetConnectedIp() + ":" + std::to_string(m_networkClient.GetConnectedPort()), "success");
                } else if (state == NetworkClient::ConnectionState::Connecting) {
                    m_menuSystem.SetServerStatus(msg, "connecting");
                } else if (state == NetworkClient::ConnectionState::Failed) {
                    m_menuSystem.SetServerStatus(msg, "error");
                }
            });
            m_menuSystem.SetMapSelectCallback([this](const std::string& mapId) {
                LOG_INFO(core::LogCategory::Resource, "[ClientApp] User selected map '{}' from UI menu.", mapId);
                ChangeMap(mapId);
            });
            m_hudOverlay.Init(m_rmlContext, "ui/hud.rml");
        }
    }
    LogPhase("RmlUi Init (Fonts, HUD, Menu, Console)");

    // 10. Start Simulation Thread (Core 1 - 128Hz Deterministic Loop)
    const simulation::WeaponState initialWeapon = simulation::CreateInitialWeaponState(m_currentWeapon);
    m_simThread.SetInitialState(m_currentState, initialWeapon);
    m_simThread.SetTimingSink(&SimThreadTimingSink, &m_telemetryCollector);
    m_simThread.Start(&m_collisionWorld, &audio::AudioSystem::Get().GetCommandQueue(), 1);

    m_running = true;

    // Ready for LAN discovery / Server Browser connection
    m_networkClient.SetCollisionWorld(&m_collisionWorld);
    m_networkClient.SetLocalPredictedState(m_currentState);
    LogPhase("Simulation Thread & Ready");

    const double totalInitMs = std::chrono::duration<double, std::milli>(std::chrono::high_resolution_clock::now() - tInitStart).count();
    LOG_INFO(core::LogCategory::General, "==========================================================");
    LOG_INFO(core::LogCategory::General, "[PERF-INIT] TOTAL CLIENT INITIALIZATION TIME: {:.2f} ms ({:.2f} s)", totalInitMs, totalInitMs / 1000.0);
    LOG_INFO(core::LogCategory::General, "==========================================================");

    std::cout << "[ClientApp] Client initialized successfully with bgfx renderer." << std::endl;
    return true;
}

void ClientApp::Shutdown() noexcept {
    if (m_isShutdown) return;
    m_isShutdown = true;
    m_running = false;

    // Persist all archived user configuration settings
    core::SaveConfigFile("config.cfg");

    m_hudOverlay.Shutdown();
    m_consoleOverlay.Shutdown();
    m_menuSystem.Shutdown();
    m_telemetryHUD.Shutdown();

    if (m_rmlContext) {
        Rml::RemoveContext(m_rmlContext->GetName());
        m_rmlContext = nullptr;
    }
    Rml::Shutdown();
    m_rmlRenderInterface.Shutdown();

    m_bgfxRenderer.Shutdown();

    m_simThread.Stop();
    core::JobSystem::Get().Shutdown();
    m_collisionWorld.Shutdown();
    m_networkClient.Disconnect();
    audio::AudioSystem::Get().Shutdown();

    if (m_window) {
        SDL_SetWindowRelativeMouseMode(m_window, false);
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
    }
    SDL_Quit();
}

void ClientApp::ProcessInput(float dt) noexcept {
    (void)dt;

    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_QUIT) {
            m_running = false;
            return;
        }

        if (ev.type == SDL_EVENT_WINDOW_RESIZED || ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
            HandleResize(ev.window.data1, ev.window.data2);
            continue;
        }

        if (m_consoleOverlay.ProcessEvent(ev)) continue;
        if (m_menuSystem.ProcessEvent(ev)) continue;

        if (ev.type == SDL_EVENT_KEY_DOWN) {
            if (ev.key.key == SDLK_F1 || ev.key.key == SDLK_F3) {
                ToggleFpsLock();
            } else if (ev.key.key == SDLK_F4 || ev.key.key == SDLK_V) {
                ToggleFreeCam();
            } else if (ev.key.key == SDLK_F5 || ev.key.key == SDLK_H) {
                TeleportToMapCenter();
            } else if (ev.key.key == SDLK_F6) {
                ToggleMsaa();
            } else if (ev.key.key == SDLK_F7) {
                ToggleAnisotropy();
            } else if (ev.key.key == SDLK_F8) {
                ToggleMipmaps();
            } else if (ev.key.key == SDLK_F11 || ((ev.key.mod & SDL_KMOD_ALT) && (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER))) {
                ToggleFullscreen();
            } else if (ev.key.key == SDLK_F10) {
                ToggleBorderless();
            } else if (ev.key.key == SDLK_RIGHT || ev.key.key == SDLK_UP) {
                NextWeaponSound();
            } else if (ev.key.key == SDLK_1) {
                SelectWeapon(simulation::WeaponId::M4A1);
            } else if (ev.key.key == SDLK_2) {
                SelectWeapon(simulation::WeaponId::AK12);
            } else if (ev.key.key == SDLK_3) {
                SelectWeapon(simulation::WeaponId::DesertEagle);
            } else if (ev.key.key == SDLK_4) {
                SelectWeapon(simulation::WeaponId::Korth);
            }
        }

        if (ev.type == SDL_EVENT_MOUSE_MOTION) {
            const float sensMult = core::sensitivity.GetFloat();
            const float yawSens  = core::m_yaw.GetFloat() * sensMult;
            const float pitchSens = core::m_pitch.GetFloat() * sensMult;

            m_mouseDeltaX += ev.motion.xrel;
            m_mouseDeltaY += ev.motion.yrel;
            m_cameraYaw   -= ev.motion.xrel * yawSens;
            m_cameraPitch -= ev.motion.yrel * pitchSens;
            m_cameraPitch  = std::clamp(m_cameraPitch, -89.0f, 89.0f);
            while (m_cameraYaw >= 360.0f) m_cameraYaw -= 360.0f;
            while (m_cameraYaw < 0.0f)    m_cameraYaw += 360.0f;
        }
    }
}

void ClientApp::UpdateSimulation(float frameTime) noexcept {
    const float clampedFrameTime = std::min(frameTime, 0.1f);
    m_accumulator += clampedFrameTime;

    int substeps = 0;
    while (m_accumulator >= simulation::TICK_DELTA && substeps < 8) {
        const auto tickStart = std::chrono::steady_clock::now();

        // Sample input state
        const bool* keyState = SDL_GetKeyboardState(nullptr);
        float moveFwd = 0.0f;
        float moveRight = 0.0f;
        if (keyState[SDL_SCANCODE_W]) moveFwd += 127.0f;
        if (keyState[SDL_SCANCODE_S]) moveFwd -= 127.0f;
        if (keyState[SDL_SCANCODE_D]) moveRight += 127.0f;
        if (keyState[SDL_SCANCODE_A]) moveRight -= 127.0f;

        uint8_t buttons = m_latchedButtons;
        if (!m_consoleOverlay.IsOpen() && !m_menuSystem.IsOpen()) {
            const SDL_MouseButtonFlags mouseButtons = SDL_GetMouseState(nullptr, nullptr);
            if (mouseButtons & SDL_BUTTON_LMASK) buttons |= simulation::ButtonFlags::PRIMARY;
            if (mouseButtons & SDL_BUTTON_RMASK) buttons |= simulation::ButtonFlags::SECONDARY;
            if (keyState[SDL_SCANCODE_SPACE])    buttons |= simulation::ButtonFlags::JUMP;
            if (keyState[SDL_SCANCODE_LCTRL] || keyState[SDL_SCANCODE_C]) buttons |= simulation::ButtonFlags::DUCK;
        }
        m_latchedButtons = 0;

        m_currentCmd.sequenceNumber = ++m_cmdSequence;
        if (m_networkClient.IsConnected() && m_networkClient.GetLastServerTick() > 0) {
            m_currentCmd.clientTick = (m_networkClient.GetLastServerTick() >= 2) ? (m_networkClient.GetLastServerTick() - 2) : m_networkClient.GetLastServerTick();
        } else {
            m_currentCmd.clientTick = m_clientTick;
        }
        m_currentCmd.pitch            = m_cameraPitch;
        m_currentCmd.yaw              = m_cameraYaw;
        m_currentCmd.buttons          = buttons;
        m_currentCmd.moveForward      = static_cast<int8_t>(std::clamp(moveFwd, -127.0f, 127.0f));
        m_currentCmd.moveRight        = static_cast<int8_t>(std::clamp(moveRight, -127.0f, 127.0f));
        m_currentCmd.selectedWeaponId = static_cast<uint8_t>(m_currentWeapon.weaponId);
        if (m_freeCamMode) {
            // Free Fly Mode: 6-DOF fly camera along look direction, no gravity or collision
            constexpr float DEG2RAD_SIM = 3.14159265358979323846f / 180.0f;
            const float pitchRad = m_cameraPitch * DEG2RAD_SIM;
            const float yawRad   = m_cameraYaw   * DEG2RAD_SIM;

            const simulation::Vec3 fwd{
                std::cos(pitchRad) * std::cos(yawRad),
                std::cos(pitchRad) * std::sin(yawRad),
                std::sin(pitchRad)
            };
            const simulation::Vec3 upVec{0.0f, 0.0f, 1.0f};
            const simulation::Vec3 rgt = fwd.Cross(upVec).Normalized();

            simulation::Vec3 flyMove{0.0f, 0.0f, 0.0f};
            if (keyState[SDL_SCANCODE_W]) flyMove += fwd;
            if (keyState[SDL_SCANCODE_S]) flyMove -= fwd;
            if (keyState[SDL_SCANCODE_D]) flyMove += rgt;
            if (keyState[SDL_SCANCODE_A]) flyMove -= rgt;
            if (keyState[SDL_SCANCODE_SPACE]) flyMove.z += 1.0f;
            if (keyState[SDL_SCANCODE_LCTRL] || keyState[SDL_SCANCODE_C]) flyMove.z -= 1.0f;

            float flySpeed = m_freeCamSpeed;
            if (keyState[SDL_SCANCODE_LSHIFT]) flySpeed *= 2.5f;

            if (flyMove.LengthSq() > 0.0001f) {
                flyMove = flyMove.Normalized();
            }

            m_currentState.position += flyMove * (flySpeed * simulation::TICK_DELTA);
            m_currentState.velocity  = flyMove * flySpeed;
            m_currentState.onGround  = false;
        } else if (m_networkClient.IsConnected()) {
            m_networkClient.SendTickInput(m_currentCmd);
            m_currentState = m_networkClient.PredictLocalTick(m_currentCmd);
        } else {
            m_currentState = simulation::StepPlayer(
                m_currentState,
                m_currentCmd,
                m_collisionWorld,
                simulation::TICK_DELTA
            );
        }

        m_currentState.viewAngles = simulation::Vec2{m_cameraPitch, m_cameraYaw};

        // 2. Weapon Prediction Step (Matches Server Execution: StepPlayer -> StepWeapon -> ApplyRecoilRecovery)
        const simulation::FireResult fireRes = m_weaponFeedback.PredictTick(
            m_currentCmd,
            m_currentState,
            m_currentWeapon,
            m_currentCmd.clientTick,
            false
        );

        if (fireRes.didFire) {
            m_currentState.flags |= simulation::PlayerFlags::FIRING;
            m_currentState.recoilPitch += fireRes.recoilPitchDelta;
            m_currentState.recoilYaw   += fireRes.recoilYawDelta;
            m_vmRecoilKick.z += 0.018f; // Kick backward along view
            m_vmRecoilKick.y += 0.008f; // Kick slightly upward
        } else {
            m_currentState.flags &= ~simulation::PlayerFlags::FIRING;
        }

        simulation::ApplyRecoilRecovery(
            m_currentState,
            m_weaponFeedback.GetLocalState(),
            m_currentWeapon,
            m_currentCmd.clientTick,
            simulation::TICK_DELTA
        );

        // 3. Store full predicted state with recoil and firing flags into prediction history buffer
        if (m_networkClient.IsConnected()) {
            m_networkClient.UpdatePredictedState(m_currentCmd.sequenceNumber, m_currentState);
        }

        m_previousState = m_currentState;

        m_telemetryCollector.RecordSimTick(
            std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - tickStart).count());

        ++m_clientTick;
        m_accumulator -= simulation::TICK_DELTA;
        ++substeps;
    }

    if (m_accumulator >= simulation::TICK_DELTA) {
        m_accumulator = 0.0f;
        m_telemetryCollector.RecordSimBacklogDrop();
    }

    const float targetDuck = (m_currentState.flags & simulation::PlayerFlags::DUCKING) != 0 ? 1.0f : 0.0f;
    constexpr float DUCK_TRANSITION_SPEED = 8.0f;
    if (m_duckAmount < targetDuck) {
        m_duckAmount = std::min(targetDuck, m_duckAmount + DUCK_TRANSITION_SPEED * clampedFrameTime);
    } else if (m_duckAmount > targetDuck) {
        m_duckAmount = std::max(targetDuck, m_duckAmount - DUCK_TRANSITION_SPEED * clampedFrameTime);
    }

    // --- Procedural ViewModel Motion (Sway, Bob, Recoil Decay) ---
    constexpr float SWAY_SCALE = 0.00012f;
    constexpr float SWAY_CLAMP = 0.012f;
    constexpr float SWAY_DECAY = 16.0f;
    const float targetSwayX = std::clamp(-m_mouseDeltaX * SWAY_SCALE, -SWAY_CLAMP, SWAY_CLAMP);
    const float targetSwayY = std::clamp( m_mouseDeltaY * SWAY_SCALE, -SWAY_CLAMP, SWAY_CLAMP);
    m_mouseDeltaX = 0.0f;
    m_mouseDeltaY = 0.0f;

    const float decayAlpha = 1.0f - std::exp(-SWAY_DECAY * clampedFrameTime);
    m_vmSway.x = std::lerp(m_vmSway.x, targetSwayX, decayAlpha);
    m_vmSway.y = std::lerp(m_vmSway.y, targetSwayY, decayAlpha);

    // Walking Bobbing
    constexpr float TWO_PI = 6.28318530717958647692f;
    const float speed2D = std::sqrt(m_currentState.velocity.x * m_currentState.velocity.x +
                                    m_currentState.velocity.y * m_currentState.velocity.y);
    const float targetWeight = (speed2D > 0.5f) ? std::min(speed2D / 7.0f, 1.0f) : 0.0f;
    const float weightDecay = 1.0f - std::exp(-8.0f * clampedFrameTime);
    m_vmWalkWeight = std::lerp(m_vmWalkWeight, targetWeight, weightDecay);

    if (m_vmWalkWeight > 0.001f) {
        m_vmBobTimer += clampedFrameTime * 2.8f * TWO_PI;
        if (m_vmBobTimer > TWO_PI) m_vmBobTimer -= TWO_PI;
    }
    constexpr float BOB_AMP = 0.0025f;
    m_vmBob.x = std::cos(m_vmBobTimer * 0.5f) * (BOB_AMP * 0.65f * m_vmWalkWeight);
    m_vmBob.y = std::sin(m_vmBobTimer)        * (BOB_AMP * m_vmWalkWeight);

    // Recoil Kick Decay
    const float kickDecay = 1.0f - std::exp(-24.0f * clampedFrameTime);
    m_vmRecoilKick.x = std::lerp(m_vmRecoilKick.x, 0.0f, kickDecay);
    m_vmRecoilKick.y = std::lerp(m_vmRecoilKick.y, 0.0f, kickDecay);
    m_vmRecoilKick.z = std::lerp(m_vmRecoilKick.z, 0.0f, kickDecay);
}

void ClientApp::Render(float renderAlpha, float dt) noexcept {
    ScopedPhase recordPhase(m_telemetryCollector, CpuPhase::RenderRecord);

    // 1. Interpolate View Position & Recoil
    const simulation::Vec3 renderPos = m_previousState.position +
        (m_currentState.position - m_previousState.position) * renderAlpha;

    const bool onGround = (m_currentState.flags & simulation::PlayerFlags::ON_GROUND) != 0;
    const float eyeHeight = onGround
        ? (0.70f - m_duckAmount * 0.25f)
        : (0.70f - m_duckAmount * 0.225f);

    const float renderRecoilPitch = std::lerp(m_previousState.recoilPitch, m_currentState.recoilPitch, renderAlpha);
    const float renderRecoilYaw   = std::lerp(m_previousState.recoilYaw,   m_currentState.recoilYaw,   renderAlpha);

    constexpr float CAMERA_PUNCH_SCALE = 0.30f;
    const float effectivePitch = std::clamp(m_cameraPitch + renderRecoilPitch * CAMERA_PUNCH_SCALE, -89.0f, 89.0f);
    const float effectiveYaw   = m_cameraYaw + renderRecoilYaw * CAMERA_PUNCH_SCALE;

    constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
    const float pitchRad = effectivePitch * DEG2RAD;
    const float yawRad   = effectiveYaw   * DEG2RAD;

    // View Direction Vectors (Z-Up coordinate system)
    const simulation::Vec3 forward{
        std::cos(pitchRad) * std::cos(yawRad),
        std::cos(pitchRad) * std::sin(yawRad),
        std::sin(pitchRad)
    };
    const simulation::Vec3 worldUp{0.0f, 0.0f, 1.0f};
    const simulation::Vec3 right = forward.Cross(worldUp).Normalized();
    const simulation::Vec3 up    = right.Cross(forward).Normalized();
    const simulation::Vec3 eye{renderPos.x, renderPos.y, renderPos.z + eyeHeight};

    // Update real-time 3D audio listener orientation (Core 2)
    {
        const float listenerPos[3] = { eye.x, eye.y, eye.z };
        const float listenerFwd[3] = { forward.x, forward.y, forward.z };
        const float listenerUp[3]  = { up.x, up.y, up.z };
        audio::AudioSystem::Get().SetListener(listenerPos, listenerFwd, listenerUp);
    }

    // 2. Build Column-Major View Matrix for bgfx (RH LookAt)
    float view[16];
    view[0]  = right.x;
    view[1]  = up.x;
    view[2]  = -forward.x;
    view[3]  = 0.0f;

    view[4]  = right.y;
    view[5]  = up.y;
    view[6]  = -forward.y;
    view[7]  = 0.0f;

    view[8]  = right.z;
    view[9]  = up.z;
    view[10] = -forward.z;
    view[11] = 0.0f;

    view[12] = -right.Dot(eye);
    view[13] = -up.Dot(eye);
    view[14] = forward.Dot(eye);
    view[15] = 1.0f;

    // 3. Build Perspective Projection Matrix (RH, Depth [0, 1])
    const float aspect = static_cast<float>(m_windowWidth) / static_cast<float>(m_windowHeight);
    const float fovYDeg = 90.0f;
    const float fovYRad = fovYDeg * DEG2RAD;
    const float f = 1.0f / std::tan(fovYRad * 0.5f);
    const float zNear = 0.05f;
    const float zFar = 1000.0f;

    float proj[16];
    std::fill_n(proj, 16, 0.0f);
    proj[0]  = f / aspect;
    proj[5]  = f;
    proj[10] = zFar / (zNear - zFar);
    proj[11] = -1.0f;
    proj[14] = (zNear * zFar) / (zNear - zFar);

    // 3b. Update 3D Audio Listener Position and Orientation vectors
    const float listenerPos[3] = {eye.x, eye.y, eye.z};
    const float listenerFwd[3] = {forward.x, forward.y, forward.z};
    const float listenerUp[3]  = {up.x, up.y, up.z};
    audio::AudioSystem::Get().SetListener(listenerPos, listenerFwd, listenerUp);

    // 4. Begin bgfx Frame
    m_bgfxRenderer.BeginFrame(view, proj);

    // 5. Draw Static World Map & Remote Players
    const float identityWorld[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    {
        ScopedPhase sceneDrawPhase(m_telemetryCollector, CpuPhase::SceneDraw);
        if (m_useBinaryMapRenderer) {
            m_bgfxRenderer.DrawBinaryMap(identityWorld);
        } else {
            m_bgfxRenderer.DrawModel(m_mapModelHandle, identityWorld);
        }

        // 5b. Process all authoritative remote entity shot events (Tracers, Surface Impacts, 3D Positional Gunfire)
        m_networkClient.GetRemoteEntityManager().ConsumePendingShots([&](const client::RemoteShotEvent& shot) {
            constexpr float DEG2RAD_SHOT = 3.14159265358979323846f / 180.0f;
            const float pitchRadR = shot.fireAngles.x * DEG2RAD_SHOT;
            const float yawRadR   = shot.fireAngles.y * DEG2RAD_SHOT;
            const simulation::Vec3 fwdR{
                std::cos(pitchRadR) * std::cos(yawRadR),
                std::cos(pitchRadR) * std::sin(yawRadR),
                std::sin(pitchRadR)
            };
            const simulation::Vec3 worldUpVec{0.0f, 0.0f, 1.0f};
            simulation::Vec3 rgtR = fwdR.Cross(worldUpVec);
            if (rgtR.LengthSq() < 0.0001f) rgtR = simulation::Vec3{1.0f, 0.0f, 0.0f};
            else rgtR = rgtR.Normalized();
            const simulation::Vec3 upR = rgtR.Cross(fwdR).Normalized();

            const float eyeZOffset = (shot.flags & simulation::PlayerFlags::DUCKING)
                ? (0.70f * 0.70f)
                : 0.70f;
            const simulation::Vec3 fireOriginR = shot.position + simulation::Vec3{0.0f, 0.0f, eyeZOffset};
            const simulation::Vec3 muzzleOriginR = fireOriginR + (rgtR * 0.18f) - (upR * 0.10f) + (fwdR * 0.35f);

            simulation::Vec3 hitPointR = fireOriginR + fwdR * 250.0f;
            simulation::Vec3 hitNormalR{0.0f, 0.0f, 1.0f};
            float closestDistR = 250.0f;
            bool hasHitR = false;

            simulation::RaycastHit worldHitR{};
            if (m_collisionWorld.Raycast(fireOriginR, fwdR, 250.0f, worldHitR)) {
                closestDistR = worldHitR.fraction * 250.0f;
                hitPointR = worldHitR.hitPoint;
                hitNormalR = worldHitR.hitNormal;
                hasHitR = true;
            }

            // Test if remote bullet hit local player hitboxes
            simulation::PlayerStateHot localHot = m_currentState;
            localHot.position = renderPos;
            localHot.viewAngles = simulation::Vec2{m_cameraPitch, m_cameraYaw};
            const simulation::HitboxSet localHitboxes = simulation::BuildHitboxes(localHot);
            for (size_t b = 0; b < static_cast<size_t>(simulation::HitboxBone::Count); ++b) {
                float dist = 0.0f;
                if (server::LagCompensator::IntersectRayOBB(fireOriginR, fwdR, localHitboxes.bones[b], dist)) {
                    if (dist < closestDistR) {
                        closestDistR = dist;
                        hitPointR = fireOriginR + fwdR * dist;
                        hitNormalR = (fwdR * -1.0f).Normalized();
                        hasHitR = true;
                        // Local player damage sound
                        audio::AudioSystem::Get().PlaySound2D(audio::SoundId::PlayerDamage, 1.0f, 1.0f, audio::AudioCategory::SFX);
                    }
                }
            }

            // Spawn visual tracer and impact
            m_weaponFeedback.AddTracer(muzzleOriginR, hitPointR, 0.10f);
            if (hasHitR) {
                m_weaponFeedback.AddImpact(hitPointR, hitNormalR, 4.0f);
            }

            // Play 3D gunshot sound at remote entity's position
            const float sndPos[3] = {shot.position.x, shot.position.y, shot.position.z};
            audio::AudioSystem::Get().PlaySound3D(
                audio::SoundId::WeaponM4A1Fire,
                sndPos,
                1.0f,
                1.0f,
                1.0f,
                50.0f,
                audio::AudioCategory::Weapon
            );
        });

        // 6. Draw Remote Player / Bot Characters
        const auto& remoteEntities = m_networkClient.GetRemoteEntityManager();
        remoteEntities.ForEachActiveEntity([&](uint32_t /*entityId*/, const client::RemoteEntityInterpolatedState& state) {
            // When yaw = 90 (facing +Y), model (which natively faces +Y) needs 0 deg rotation:
            const float rotRad = (state.viewAngles.y - 90.0f) * DEG2RAD;
            const float cosR = std::cos(rotRad);
            const float sinR = std::sin(rotRad);
            const float halfHeight = (state.flags & simulation::PlayerFlags::DUCKING)
                ? simulation::KinematicConfig::CROUCH_HALF_H
                : simulation::KinematicConfig::STAND_HALF_H;
            const float feetZ = state.position.z - halfHeight;
            const float s = m_characterScale;

            const float charWorld[16] = {
                cosR * s, sinR * s, 0.0f, 0.0f,
                -sinR * s, cosR * s, 0.0f, 0.0f,
                0.0f,      0.0f,     s,    0.0f,
                state.position.x, state.position.y, feetZ, 1.0f
            };
            m_bgfxRenderer.DrawModel(m_characterModelHandle, charWorld);

            if (m_hasSeparateHeadModel && m_characterHeadModelHandle != 0) {
                const float remotePitchRad = state.viewAngles.x * DEG2RAD;
                const float cosP = std::cos(remotePitchRad);
                const float sinP = std::sin(remotePitchRad);

                // Head transform:
                // Rotation = Rz(rotRad) * Rx(remotePitchRad)
                // Translation = Pos + Rz(rotRad) * [0, 0, 1.50] - Rz(rotRad) * Rx(pitch) * [0, 0, 1.50]
                // Which simplifies around neck pivot (0, 0, 1.50m):
                const float h00 = cosR * s;
                const float h01 = sinR * s;
                const float h02 = 0.0f;

                const float h10 = -sinR * cosP * s;
                const float h11 = cosR * cosP * s;
                const float h12 = sinP * s;

                const float h20 = sinR * sinP * s;
                const float h21 = -cosR * sinP * s;
                const float h22 = cosP * s;

                // Pivot neck offset: local (0, 0, 1.50m)
                // Head Origin world pos: state.position + Rz * [0, 0, 1.50 + feetZ] - R_head * [0, 0, 1.50]
                const float h30 = state.position.x - h20 * 1.50f;
                const float h31 = state.position.y - h21 * 1.50f;
                const float h32 = (feetZ + 1.50f) - h22 * 1.50f;

                const float headWorld[16] = {
                    h00,  h01,  h02,  0.0f,
                    h10,  h11,  h12,  0.0f,
                    h20,  h21,  h22,  0.0f,
                    h30,  h31,  h32,  1.0f
                };
                m_bgfxRenderer.DrawModel(m_characterHeadModelHandle, headWorld);
            }

            // Render True Character Mesh Triangles for Remote Player / Bot when cl_drawhitboxes is enabled
            if (core::cl_drawhitboxes.GetBool()) {
                if (m_characterMeshSet && m_characterMeshSet->loaded && !m_characterMeshSet->parts.empty()) {
                    auto getBoneColor = [](uint8_t boneId) -> uint32_t {
                        switch (static_cast<simulation::HitboxBone>(boneId)) {
                            case simulation::HitboxBone::Head:  return 0xff00ffff; // Yellow
                            case simulation::HitboxBone::Body:  return 0xffffff00; // Cyan
                            case simulation::HitboxBone::Hands: return 0xff00ff00; // Green
                            case simulation::HitboxBone::Arms:  return 0xffff00ff; // Magenta
                            case simulation::HitboxBone::Legs:  return 0xff0080ff; // Orange
                            default:                            return 0xffffffff;
                        }
                    };

                    auto transformModelPoint = [&](float mx, float my, float mz, uint8_t bone) -> renderer::Vec3 {
                        if (bone == static_cast<uint8_t>(simulation::HitboxBone::Head)) {
                            const float remotePitchRad = state.viewAngles.x * DEG2RAD;
                            const float cosP = std::cos(remotePitchRad);
                            const float sinP = std::sin(remotePitchRad);

                            float lx = mx;
                            float ly = my;
                            float lz = mz - 1.50f;

                            float p_ly = ly * cosP - lz * sinP;
                            float p_lz = ly * sinP + lz * cosP;

                            float wx = cosR * lx - sinR * p_ly + state.position.x;
                            float wy = sinR * lx + cosR * p_ly + state.position.y;
                            float wz = p_lz + 1.50f + feetZ;
                            return {wx, wy, wz};
                        }
                        float wx = cosR * mx - sinR * my + state.position.x;
                        float wy = sinR * mx + cosR * my + state.position.y;
                        float wz = mz + feetZ;
                        return {wx, wy, wz};
                    };

                    for (const auto& part : m_characterMeshSet->parts) {
                        // Skip non-collidable parts (e.g. gun)
                        if (part.boneId == 255) {
                            continue;
                        }

                        const uint32_t color = getBoneColor(part.boneId);
                        const size_t numVerts = part.vertices.size() / 3;

                        // Transform all vertices for this submesh once
                        std::vector<renderer::Vec3> transformedVerts(numVerts);
                        for (size_t v = 0; v < numVerts; ++v) {
                            transformedVerts[v] = transformModelPoint(
                                part.vertices[v * 3 + 0],
                                part.vertices[v * 3 + 1],
                                part.vertices[v * 3 + 2],
                                part.boneId
                            );
                        }

                        // Push unique non-duplicate wireframe lines
                        if (!part.wireframeEdges.empty()) {
                            const size_t numEdges = part.wireframeEdges.size() / 2;
                            for (size_t e = 0; e < numEdges; ++e) {
                                const uint32_t i0 = part.wireframeEdges[e * 2 + 0];
                                const uint32_t i1 = part.wireframeEdges[e * 2 + 1];
                                m_bgfxRenderer.PushLine(transformedVerts[i0], transformedVerts[i1], color);
                            }
                        } else {
                            const size_t numTris = part.indices.size() / 3;
                            for (size_t t = 0; t < numTris; ++t) {
                                const uint32_t i0 = part.indices[t * 3 + 0];
                                const uint32_t i1 = part.indices[t * 3 + 1];
                                const uint32_t i2 = part.indices[t * 3 + 2];
                                m_bgfxRenderer.PushLine(transformedVerts[i0], transformedVerts[i1], color);
                                m_bgfxRenderer.PushLine(transformedVerts[i1], transformedVerts[i2], color);
                                m_bgfxRenderer.PushLine(transformedVerts[i2], transformedVerts[i0], color);
                            }
                        }
                    }
                }
            }
        });

        // 6b. Feature 1: Authoritative Server Ghost Visualization (cl_shownetghost 1)
        if (core::cl_shownetghost.GetBool() && m_networkClient.IsConnected()) {
            const auto& lastServerState = m_networkClient.GetAuthoritativeState();
            const simulation::Vec3 ghostPos = m_networkClient.GetInterpolatedAuthoritativePos(renderAlpha);
            const float radius = simulation::KinematicConfig::STAND_RADIUS;
            const float halfHeight = (lastServerState.flags & simulation::PlayerFlags::DUCKING)
                ? simulation::KinematicConfig::CROUCH_HALF_H
                : simulation::KinematicConfig::STAND_HALF_H;

            // Draw cyan cylinder/capsule wireframe of server authoritative position
            constexpr int SEGMENTS = 16;
            constexpr float PI_2 = 6.28318530718f;
            for (int s = 0; s < SEGMENTS; ++s) {
                const float a0 = (static_cast<float>(s) / static_cast<float>(SEGMENTS)) * PI_2;
                const float a1 = (static_cast<float>(s + 1) / static_cast<float>(SEGMENTS)) * PI_2;
                const float x0 = std::cos(a0) * radius;
                const float y0 = std::sin(a0) * radius;
                const float x1 = std::cos(a1) * radius;
                const float y1 = std::sin(a1) * radius;

                const float botZ = ghostPos.z - halfHeight;
                const float topZ = ghostPos.z + halfHeight;
                const uint32_t ghostColor = 0xffffff00; // Bright Cyan (R=0x00, G=0xFF, B=0xFF, A=0xFF in Uint8 format)

                m_bgfxRenderer.PushLine(renderer::Vec3{ghostPos.x + x0, ghostPos.y + y0, botZ},
                                        renderer::Vec3{ghostPos.x + x1, ghostPos.y + y1, botZ}, ghostColor);
                m_bgfxRenderer.PushLine(renderer::Vec3{ghostPos.x + x0, ghostPos.y + y0, topZ},
                                        renderer::Vec3{ghostPos.x + x1, ghostPos.y + y1, topZ}, ghostColor);
                if (s % 4 == 0) {
                    m_bgfxRenderer.PushLine(renderer::Vec3{ghostPos.x + x0, ghostPos.y + y0, botZ},
                                            renderer::Vec3{ghostPos.x + x0, ghostPos.y + y0, topZ}, ghostColor);
                }
            }

            // Draw connecting error line from Local Render Position to Interpolated Server Ghost Center
            m_bgfxRenderer.PushLine(
                renderer::Vec3{renderPos.x, renderPos.y, renderPos.z},
                renderer::Vec3{ghostPos.x, ghostPos.y, ghostPos.z},
                0xffff00ff // Bright Magenta delta line (R=0xFF, G=0x00, B=0xFF, A=0xFF)
            );
        }

        // 6c. Render Bullet Tracers & Surface Impacts (r_drawbullettracer & r_drawbulletimpact)
        m_weaponFeedback.RenderVisuals(dt);
    }

    // 7. Draw First-Person Weapon (ViewModel)
    // Only render weapon in first-person walking/playing mode (hidden in 6-DOF FreeCam)
    if (m_weaponModelHandle != 0 && !m_freeCamMode) {
        ScopedPhase viewModelPhase(m_telemetryCollector, CpuPhase::ViewModel);
        constexpr float VM_DEG2RAD = 3.14159265358979323846f / 180.0f;
        constexpr float vmFovRad = 60.0f * VM_DEG2RAD;

        // Per-weapon viewmodel framing in camera view-space: right = +X, up = +Y, forward = -Z
        // Standard first-person positioning (clean, centered, natural line-of-sight forward down crosshair):
        float restX = 0.170f;
        float restY = -0.160f;
        float restZ = -0.280f;
        float basePitch = -1.5f;
        float baseYaw   = -1.0f;
        float baseRoll  = -2.0f;

        if (m_currentWeapon.weaponId == simulation::WeaponId::M4A1) {
            restX = 0.165f; restY = -0.155f; restZ = -0.280f;
            basePitch = -1.5f; baseYaw = -1.0f; baseRoll = -2.0f;
        } else if (m_currentWeapon.weaponId == simulation::WeaponId::AK12) {
            restX = 0.165f; restY = -0.155f; restZ = -0.280f;
            basePitch = -1.5f; baseYaw = -1.0f; baseRoll = -2.0f;
        } else if (m_currentWeapon.weaponId == simulation::WeaponId::DesertEagle) {
            restX = 0.160f; restY = -0.150f; restZ = -0.300f;
            basePitch = -1.0f; baseYaw = -1.0f; baseRoll = -1.5f;
        } else if (m_currentWeapon.weaponId == simulation::WeaponId::Korth) {
            restX = 0.160f; restY = -0.150f; restZ = -0.290f;
            basePitch = -1.0f; baseYaw = -1.0f; baseRoll = -1.5f;
        }

        // Apply fine console adjustments from archived CVars
        restX += core::viewmodel_offset_x.GetFloat();
        restY += core::viewmodel_offset_y.GetFloat();
        restZ += core::viewmodel_offset_z.GetFloat();
        basePitch += core::viewmodel_pitch.GetFloat();
        baseYaw   += core::viewmodel_yaw.GetFloat();
        baseRoll  += core::viewmodel_roll.GetFloat();

        const float vmFovCustom = core::viewmodel_fov.GetFloat() * VM_DEG2RAD;

        const float totalTransX = restX + m_vmSway.x + m_vmBob.x + m_vmRecoilKick.x;
        const float totalTransY = restY + m_vmSway.y + m_vmBob.y + m_vmRecoilKick.y;
        const float totalTransZ = restZ - m_vmRecoilKick.z; // Kick back toward player (-Z in view space)

        float transMtx[16];
        ComputeTranslation4x4(totalTransX, totalTransY, totalTransZ, transMtx);

        const float totalPitchDeg = basePitch + (m_vmSway.y * 3.0f) + (m_vmRecoilKick.y * 40.0f);
        const float totalYawDeg   = baseYaw   + (m_vmSway.x * 3.0f) + (m_vmRecoilKick.x * 40.0f);
        const float totalRollDeg  = baseRoll  - (m_vmSway.x * 4.0f);

        float rotMtx[16];
        ComputeRotationYPR4x4(totalPitchDeg, totalYawDeg, totalRollDeg, rotMtx);

        // Weapon local model orientation:
        // GltfLoader converted the glb model (+Y up, -Z fwd) to engine space (+Z up, +Y fwd).
        // For view-space (+X right, +Y up, -Z fwd), orient the weapon so barrel faces forward (-Z):
        // Rx(-90 deg): maps +Z up -> +Y up, and +Y fwd -> -Z fwd.
        float localOrientMtx[16];
        ComputeRotationYPR4x4(-90.0f, 0.0f, 0.0f, localOrientMtx);

        float rotOrient[16];
        MatrixMultiply4x4(rotOrient, rotMtx, localOrientMtx);

        float viewModelMtx[16];
        MatrixMultiply4x4(viewModelMtx, transMtx, rotOrient);

        m_bgfxRenderer.DrawViewModel(m_weaponModelHandle, viewModelMtx, vmFovCustom > 0.1f ? vmFovCustom : vmFovRad);
    }

    // 8. Render 2D RmlUi HUD & UI (Overlays, Crosshair, Telemetry, Menus, Console)
    if (m_rmlContext) {
        ScopedPhase uiRenderPhase(m_telemetryCollector, CpuPhase::UiRender);
        m_rmlContext->Render();
    }

    // 9. End Frame & Submit (bgfx::frame synchronizes with GPU / render thread)
    {
        ScopedPhase gpuSyncPhase(m_telemetryCollector, CpuPhase::GpuSync);
        m_bgfxRenderer.EndFrame();
    }

    // bgfx::getStats() reflects the frame just submitted, so read it right after EndFrame().
    {
        const auto bs = m_bgfxRenderer.GetFrameStats();
        BgfxFrameStats stats{};
        stats.cpuTimeMs           = bs.cpuTimeMs;
        stats.gpuTimeMs           = bs.gpuTimeMs;
        stats.waitRenderMs        = bs.waitRenderMs;
        stats.waitSubmitMs        = bs.waitSubmitMs;
        stats.maxGpuLatencyFrames = bs.maxGpuLatencyFrames;
        stats.numDrawCalls        = bs.numDrawCalls;
        stats.numComputeCalls     = bs.numComputeCalls;
        stats.numBlits            = bs.numBlits;
        m_telemetryCollector.RecordBgfxStats(stats);
    }
}

void ClientApp::HandleResize(int newWidth, int newHeight) noexcept {
    if (newWidth <= 0 || newHeight <= 0) return;
    m_windowWidth  = newWidth;
    m_windowHeight = newHeight;

    m_bgfxRenderer.Resize(newWidth, newHeight);
    m_rmlRenderInterface.SetViewport(newWidth, newHeight);
    if (m_rmlContext) {
        m_rmlContext->SetDimensions(Rml::Vector2i(newWidth, newHeight));
    }
}

void ClientApp::ToggleFpsLock() noexcept {
    if (m_fpsLimit > 0) {
        m_fpsLimit = 0; // Unlimited
    } else {
        m_fpsLimit = 240;
    }
    m_bgfxRenderer.SetVsync(m_fpsLimit > 0);
    m_telemetryCollector.SetFpsLimit(m_fpsLimit);
    m_telemetryHUD.Update(m_telemetryCollector.GetMetrics(), m_bgfxRenderer.GetMsaa(), GetWindowModeStr(), m_bgfxRenderer.GetAnisotropyStr(), m_bgfxRenderer.IsMipmapsEnabled());

    std::cout << "[ClientApp] FPS Limit: "
              << (m_fpsLimit > 0 ? (std::to_string(m_fpsLimit) + " FPS (VSync ON)") : "UNLIMITED (VSync OFF)")
              << std::endl;
}

void ClientApp::ToggleFreeCam() noexcept {
    SetFreeCam(!m_freeCamMode);
}

void ClientApp::SetFreeCam(bool enabled) noexcept {
    m_freeCamMode = enabled;
    m_currentState.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
    m_previousState = m_currentState;
    m_accumulator = 0.0f;
    std::cout << "[ClientApp] Free Fly Mode (F4 / V): " << (m_freeCamMode ? "ENABLED (WASD + Space/Ctrl, Shift to boost)" : "DISABLED") << std::endl;
}

void ClientApp::ToggleMsaa() noexcept {
    m_bgfxRenderer.ToggleMsaa();
    const int msaa = m_bgfxRenderer.GetMsaa();
    m_telemetryHUD.Update(m_telemetryCollector.GetMetrics(), m_bgfxRenderer.GetMsaa(), GetWindowModeStr(), m_bgfxRenderer.GetAnisotropyStr(), m_bgfxRenderer.IsMipmapsEnabled());
    std::cout << "[ClientApp] MSAA (F6): " << (msaa > 0 ? (std::to_string(msaa) + "x") : "OFF") << std::endl;
}

void ClientApp::ToggleAnisotropy() noexcept {
    m_bgfxRenderer.ToggleAnisotropy();
    m_telemetryHUD.Update(m_telemetryCollector.GetMetrics(), m_bgfxRenderer.GetMsaa(), GetWindowModeStr(), m_bgfxRenderer.GetAnisotropyStr(), m_bgfxRenderer.IsMipmapsEnabled());
    std::cout << "[ClientApp] Anisotropic Filtering (F7): " << m_bgfxRenderer.GetAnisotropyStr() << std::endl;
}

void ClientApp::ToggleMipmaps() noexcept {
    m_bgfxRenderer.ToggleMipmaps();
    m_telemetryHUD.Update(m_telemetryCollector.GetMetrics(), m_bgfxRenderer.GetMsaa(), GetWindowModeStr(), m_bgfxRenderer.GetAnisotropyStr(), m_bgfxRenderer.IsMipmapsEnabled());
    std::cout << "[ClientApp] Mipmaps (F8): " << (m_bgfxRenderer.IsMipmapsEnabled() ? "ON" : "OFF") << std::endl;
}

void ClientApp::ToggleFullscreen() noexcept {
    if (!m_window) return;

    if (m_windowMode != WindowMode::Fullscreen) {
        if (m_windowMode == WindowMode::Windowed) {
            SDL_GetWindowPosition(m_window, &m_windowedPosX, &m_windowedPosY);
            SDL_GetWindowSize(m_window, &m_windowedWidth, &m_windowedHeight);
        }
        SDL_SetWindowFullscreen(m_window, true);
        m_windowMode = WindowMode::Fullscreen;
        std::cout << "[ClientApp] Window Mode (F11): FULLSCREEN" << std::endl;
    } else {
        SDL_SetWindowFullscreen(m_window, false);
        SDL_SetWindowBordered(m_window, true);
        SDL_SetWindowSize(m_window, m_windowedWidth, m_windowedHeight);
        SDL_SetWindowPosition(m_window, m_windowedPosX, m_windowedPosY);
        m_windowMode = WindowMode::Windowed;
        std::cout << "[ClientApp] Window Mode (F11): WINDOWED" << std::endl;
    }

    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(m_window, &w, &h);
    if (w > 0 && h > 0) {
        HandleResize(w, h);
    }
}

void ClientApp::ToggleBorderless() noexcept {
    if (!m_window) return;

    if (m_windowMode != WindowMode::Borderless) {
        if (m_windowMode == WindowMode::Fullscreen) {
            SDL_SetWindowFullscreen(m_window, false);
        } else if (m_windowMode == WindowMode::Windowed) {
            SDL_GetWindowPosition(m_window, &m_windowedPosX, &m_windowedPosY);
            SDL_GetWindowSize(m_window, &m_windowedWidth, &m_windowedHeight);
        }

        const SDL_DisplayID displayID = SDL_GetDisplayForWindow(m_window);
        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(displayID);
        if (mode) {
            SDL_Rect bounds;
            if (SDL_GetDisplayBounds(displayID, &bounds)) {
                SDL_SetWindowBordered(m_window, false);
                SDL_SetWindowPosition(m_window, bounds.x, bounds.y);
                SDL_SetWindowSize(m_window, bounds.w, bounds.h);
            }
        }
        m_windowMode = WindowMode::Borderless;
        std::cout << "[ClientApp] Window Mode (F10): BORDERLESS FULLSCREEN" << std::endl;
    } else {
        SDL_SetWindowBordered(m_window, true);
        SDL_SetWindowSize(m_window, m_windowedWidth, m_windowedHeight);
        SDL_SetWindowPosition(m_window, m_windowedPosX, m_windowedPosY);
        m_windowMode = WindowMode::Windowed;
        std::cout << "[ClientApp] Window Mode (F10): WINDOWED" << std::endl;
    }

    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(m_window, &w, &h);
    if (w > 0 && h > 0) {
        HandleResize(w, h);
    }
}

void ClientApp::TeleportToMapCenter() noexcept {
    const float teleportZ = m_hasMapCenter
        ? (m_mapCenter.z + simulation::KinematicConfig::STAND_HALF_H + 0.5f)
        : (simulation::KinematicConfig::STAND_HALF_H + 0.5f);
    m_currentState.position = simulation::Vec3{0.0f, 0.0f, teleportZ};
    m_currentState.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
    m_previousState = m_currentState;
    m_accumulator = 0.0f;
}

void ClientApp::NextWeaponSound() noexcept {
    if (m_availableSounds.empty()) return;

    m_selectedSoundIndex = (m_selectedSoundIndex + 1) % m_availableSounds.size();
    const auto& sound = m_availableSounds[m_selectedSoundIndex];
    m_weaponFeedback.SetCustomFireSound(sound.id);

    // Play immediate preview of the selected gunshot sound
    audio::AudioSystem::Get().PlaySound2D(sound.id, 0.85f, 1.0f, audio::AudioCategory::Weapon);
    std::cout << "[Audio] Switched Weapon Gunshot Sound: [" << (m_selectedSoundIndex + 1) << "/"
              << m_availableSounds.size() << "] " << sound.name << std::endl;
}

void ClientApp::PrevWeaponSound() noexcept {
    if (m_availableSounds.empty()) return;

    if (m_selectedSoundIndex == 0) {
        m_selectedSoundIndex = m_availableSounds.size() - 1;
    } else {
        --m_selectedSoundIndex;
    }
    const auto& sound = m_availableSounds[m_selectedSoundIndex];
    m_weaponFeedback.SetCustomFireSound(sound.id);

    // Play immediate preview of the selected gunshot sound
    audio::AudioSystem::Get().PlaySound2D(sound.id, 0.85f, 1.0f, audio::AudioCategory::Weapon);
    std::cout << "[Audio] Switched Weapon Gunshot Sound: [" << (m_selectedSoundIndex + 1) << "/"
              << m_availableSounds.size() << "] " << sound.name << std::endl;
}

void ClientApp::SelectWeapon(uint32_t weaponId) noexcept {
    const simulation::WeaponDef* def = simulation::FindWeaponDefById(weaponId);
    if (!def) return;

    m_currentWeapon = *def;

    // Switch active viewmodel mesh handle
    if (weaponId < m_weaponModels.size() && m_weaponModels[weaponId] != 0) {
        m_weaponModelHandle = m_weaponModels[weaponId];
    }

    // Reset and re-initialize weapon feedback with full mag and fresh state
    const simulation::WeaponState newState = simulation::CreateInitialWeaponState(m_currentWeapon);
    m_weaponFeedback.Initialize(newState);

    // Update Buy Menu UI active selection state
    m_menuSystem.SetSelectedWeaponId(weaponId);

    std::cout << "[ClientApp] Equipped Weapon: " << m_currentWeapon.name.data()
              << " (Mag: " << m_currentWeapon.magazineSize << ", Auto: "
              << (m_currentWeapon.isAutomatic ? "YES" : "NO") << ")" << std::endl;
}

void ClientApp::Run() noexcept {
    using Clock = std::chrono::steady_clock;
    m_telemetryCollector.SetFpsLimit(m_fpsLimit);

    while (m_running) {
        const float frameTime = m_telemetryCollector.BeginFrame();
        const auto  frameStart = m_telemetryCollector.GetFrameStartTime();

        // 1. Input
        {
            ScopedPhase inputPhase(m_telemetryCollector, CpuPhase::Input);
            ProcessInput(frameTime);
        }

        // 2. 128 Hz Simulation
        {
            ScopedPhase simPhase(m_telemetryCollector, CpuPhase::Simulation);
            UpdateSimulation(frameTime);
        }

        // 3. Network
        {
            ScopedPhase networkPhase(m_telemetryCollector, CpuPhase::Network);
            m_networkClient.PollIncomingPackets();
            if (m_networkClient.IsConnected()) {
                m_telemetryCollector.UpdateNetwork(m_networkClient.GetConnection());
                m_telemetryCollector.SyncRollbackCount(m_networkClient.GetMispredictionCount());
                m_telemetryCollector.SetTickDelta(m_networkClient.GetInputLead());
                m_menuSystem.SetActiveConnection(m_networkClient.GetConnectedIp(), m_networkClient.GetConnectedPort(), true);
            } else {
                m_telemetryCollector.MarkNetworkDisconnected();
                m_menuSystem.SetActiveConnection("", 0, false);
            }
            m_networkClient.GetRemoteEntityManager().AdvanceTime(frameTime);
        }

        // 4. HUD / UI Update
        {
            ScopedPhase hudPhase(m_telemetryCollector, CpuPhase::HudLogic);
            m_hudUpdateTimer += frameTime;
            const bool showTelemetry = core::cl_showtelemetry.GetBool();
            if (m_telemetryHUD.IsVisible() != showTelemetry) {
                m_telemetryHUD.SetVisible(showTelemetry);
            }
            if (showTelemetry && m_hudUpdateTimer >= HUD_UPDATE_INTERVAL) {
                m_hudUpdateTimer = 0.0f;

                // Build timeline horizontal visualization if cl_shownettimeline is active
                char timelineBuf[128] = "";
                if (core::cl_shownettimeline.GetBool()) {
                    const auto& events = m_networkClient.GetTimelineEvents();
                    char* ptr = timelineBuf;
                    size_t rem = sizeof(timelineBuf);
                    int written = std::snprintf(ptr, rem, "Timeline: [");
                    if (written > 0) { ptr += written; rem -= static_cast<size_t>(written); }

                    // Display last 20 events: . (Ack), ! (Mispredict), > (Sent)
                    const size_t count = events.Size();
                    const size_t start = (count > 20) ? (count - 20) : 0;
                    for (size_t idx = start; idx < count && rem > 4; ++idx) {
                        const auto& ev = events[idx];
                        char symbol = '.';
                        if (ev.type == client::NetworkClient::TimelineType::Misprediction) symbol = '!';
                        else if (ev.type == client::NetworkClient::TimelineType::SentCmd) symbol = '>';
                        *ptr++ = symbol;
                        --rem;
                    }
                    std::snprintf(ptr, rem, "]");
                }

                m_telemetryHUD.Update(
                    m_telemetryCollector.GetMetrics(),
                    m_bgfxRenderer.GetMsaa(),
                    GetWindowModeStr(),
                    m_bgfxRenderer.GetAnisotropyStr(),
                    m_bgfxRenderer.IsMipmapsEnabled(),
                    timelineBuf
                );
                m_telemetryHUD.UpdateNavigation(
                    m_currentState.position.x, m_currentState.position.y, m_currentState.position.z,
                    m_currentState.velocity.x, m_currentState.velocity.y, m_currentState.velocity.z,
                    m_cameraPitch, m_cameraYaw,
                    m_freeCamMode,
                    m_freeCamSpeed
                );
            }
            m_menuSystem.Update();
            m_hudOverlay.SetConsoleOpen(m_consoleOverlay.IsOpen() || m_menuSystem.IsOpen());
            m_hudOverlay.UpdateHud(m_currentState, m_weaponFeedback.GetLocalState(), m_currentWeapon);
        }

        if (m_rmlContext) {
            ScopedPhase layoutPhase(m_telemetryCollector, CpuPhase::UiLayout);
            m_rmlContext->Update();
        }

        // 5. Render Interpolation
        const float renderAlpha = std::clamp(m_accumulator / simulation::TICK_DELTA, 0.0f, 1.0f);
        Render(renderAlpha, frameTime);

        // 6. Frame Limiter
        if (m_fpsLimit > 0) {
            ScopedPhase limiterPhase(m_telemetryCollector, CpuPhase::Limiter);
            const auto targetDuration = std::chrono::duration<double, std::milli>(1000.0 / static_cast<double>(m_fpsLimit));
            const auto targetEndTime  = frameStart + std::chrono::duration_cast<Clock::duration>(targetDuration);

            while (Clock::now() + std::chrono::microseconds(1500) < targetEndTime) {
                std::this_thread::yield();
            }
            while (Clock::now() < targetEndTime) {
                #if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
                _mm_pause();
                #else
                std::this_thread::yield();
                #endif
            }
        }
    }
}

bool ClientApp::ChangeMap(const std::string& mapName) noexcept {
    std::string cleanName = mapName;
    if (cleanName.ends_with(".bin")) {
        cleanName = cleanName.substr(0, cleanName.size() - 4);
    }
    if (cleanName.starts_with("maps/")) {
        cleanName = cleanName.substr(5);
    }

    // If the map is already loaded and active, return immediately
    if (m_bgfxRenderer.HasBinaryMap() && core::r_map_name.GetStringView() == cleanName) {
        LOG_INFO(core::LogCategory::Resource, "[ClientApp] Map '{}' is already active.", cleanName);
        return true;
    }

    const std::string fullVfsPath = "maps/" + cleanName + ".bin";
    const std::string binFileName = cleanName + ".bin";

    std::span<const uint8_t> mapMemory{};
    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        mapMemory = core::vfs::VirtualFileSystem::Get().ReadFile(fullVfsPath);
        if (mapMemory.empty()) {
            mapMemory = core::vfs::VirtualFileSystem::Get().ReadFile(binFileName);
        }
    }

    if (mapMemory.empty()) {
        LOG_ERROR(core::LogCategory::Resource, "[ClientApp] Failed to load map '{}' - binary not found in VFS.", fullVfsPath);
        return false;
    }

    // Stop simulation thread while swapping physical collision bodies
    m_simThread.Stop();

    // Clear existing static bodies from collision world and load the new map's physics
    m_collisionWorld.ClearStaticMap();

    server::ServerMapData mapData{};
    if (!server::ServerMapLoader::LoadMapFromMemory(mapMemory, m_collisionWorld, mapData)) {
        LOG_ERROR(core::LogCategory::Resource, "[ClientApp] Failed to load physics/collision data for map '{}'!", binFileName);
    }

    // Ingest into bgfx GPU renderer (LoadBinaryMapFromMemory unloads previous map internally)
    if (!m_bgfxRenderer.LoadBinaryMapFromMemory(mapMemory, binFileName)) {
        LOG_ERROR(core::LogCategory::Render, "[ClientApp] Failed to load GPU binary map for '{}'!", binFileName);
        return false;
    }
    m_useBinaryMapRenderer = true;

    // Calculate center and spawn position
    const auto& binMap = m_bgfxRenderer.GetBinaryMap();
    const auto& hdr = binMap.header;
    const float spanX = hdr.maxBounds[0] - hdr.minBounds[0];
    const float spanY = hdr.maxBounds[1] - hdr.minBounds[1];
    const float spanZ = hdr.maxBounds[2] - hdr.minBounds[2];
    m_mapCenter = simulation::Vec3{
        (hdr.minBounds[0] + hdr.maxBounds[0]) * 0.5f,
        (hdr.minBounds[1] + hdr.maxBounds[1]) * 0.5f,
        hdr.minBounds[2] + spanZ * 0.4f
    };
    m_mapHalfSpanY = spanY * 0.5f;
    m_hasMapCenter = true;

    const auto& spawns = binMap.spawnPoints;
    if (!spawns.empty()) {
        m_currentState.position = simulation::Vec3{
            spawns[0].position[0],
            spawns[0].position[1],
            spawns[0].position[2] + simulation::KinematicConfig::STAND_HALF_H + 0.5f
        };
    } else {
        m_currentState.position = simulation::Vec3{
            m_mapCenter.x,
            m_mapCenter.y,
            hdr.minBounds[2] + spanZ * 0.2f + simulation::KinematicConfig::STAND_HALF_H + 0.5f
        };
    }

    simulation::RaycastHit spawnHit{};
    if (m_collisionWorld.Raycast(
        simulation::Vec3{m_currentState.position.x, m_currentState.position.y, m_currentState.position.z + 10.0f},
        simulation::Vec3{0.0f, 0.0f, -1.0f},
        50.0f,
        spawnHit
    )) {
        m_currentState.position.z = spawnHit.hitPoint.z + simulation::KinematicConfig::STAND_HALF_H + 0.05f;
    }

    m_currentState.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
    m_previousState = m_currentState;

    // Update lighting for new map bounds
    m_sceneLights.clear();
    m_sceneLights.push_back(renderer::PointLight{
        renderer::Vec3{m_mapCenter.x, m_mapCenter.y, m_mapCenter.z + 80.0f},
        500.0f,
        renderer::Vec3{1.0f, 0.98f, 0.92f},
        14.0f
    });
    m_bgfxRenderer.SetPointLights(m_sceneLights);

    // Update CVar and MenuSystem active map
    core::r_map_name.SetString(cleanName);
    core::SaveConfigFile("config.cfg");
    m_menuSystem.SetActiveMap(cleanName);

    // Restart simulation thread
    const simulation::WeaponState initialWeapon = simulation::CreateInitialWeaponState(m_currentWeapon);
    m_simThread.SetInitialState(m_currentState, initialWeapon);
    m_simThread.SetTimingSink(&SimThreadTimingSink, &m_telemetryCollector);
    m_simThread.Start(&m_collisionWorld, &audio::AudioSystem::Get().GetCommandQueue(), 1);

    // Update network client prediction
    m_networkClient.SetCollisionWorld(&m_collisionWorld);
    m_networkClient.SetLocalPredictedState(m_currentState);

    LOG_INFO(core::LogCategory::Resource, "[ClientApp] Successfully changed map to '{}' ({:.1f}x{:.1f}x{:.1f}m).", cleanName, spanX, spanY, spanZ);
    return true;
}

} // namespace client