#include "ClientApp.hpp"

#include "core/GltfImporter.hpp"
#include "core/Logger.hpp"

#include <iostream>
#include <algorithm>
#include <cmath>
#include <thread>
#include <filesystem>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#endif

namespace client {

namespace {

// Helper: Generates a wide testing ground plane with visible grid lines and axes
void BuildTestingGroundGrid(
    std::vector<renderer::Vertex>& vertices,
    std::vector<uint32_t>& indices,
    std::vector<float>& rawPhysicsVerts,
    std::vector<uint32_t>& rawPhysicsIndices,
    float halfSize = 2500.0f,
    float cellSize = 100.0f,
    float groundZ = 0.0f
) {
    auto addQuad = [&](const renderer::Vertex& v0, const renderer::Vertex& v1,
                       const renderer::Vertex& v2, const renderer::Vertex& v3) {
        const uint32_t baseIdx = static_cast<uint32_t>(vertices.size());
        vertices.push_back(v0);
        vertices.push_back(v1);
        vertices.push_back(v2);
        vertices.push_back(v3);

        indices.push_back(baseIdx + 0);
        indices.push_back(baseIdx + 1);
        indices.push_back(baseIdx + 2);
        indices.push_back(baseIdx + 2);
        indices.push_back(baseIdx + 3);
        indices.push_back(baseIdx + 0);

        const uint32_t physBase = static_cast<uint32_t>(rawPhysicsVerts.size() / 3);
        const renderer::Vertex quadVerts[4] = { v0, v1, v2, v3 };
        for (const auto& qv : quadVerts) {
            rawPhysicsVerts.push_back(qv.pos[0]);
            rawPhysicsVerts.push_back(qv.pos[1]);
            rawPhysicsVerts.push_back(qv.pos[2]);
        }
        rawPhysicsIndices.push_back(physBase + 0);
        rawPhysicsIndices.push_back(physBase + 1);
        rawPhysicsIndices.push_back(physBase + 2);
        rawPhysicsIndices.push_back(physBase + 2);
        rawPhysicsIndices.push_back(physBase + 3);
        rawPhysicsIndices.push_back(physBase + 0);
    };

    const int numCells = static_cast<int>(std::round((halfSize * 2.0f) / cellSize));
    const float startX = -halfSize;
    const float startY = -halfSize;

    const uint32_t darkTileColor  = renderer::PackRGBA(34, 38, 46);
    const uint32_t lightTileColor = renderer::PackRGBA(40, 45, 54);
    const uint32_t gridLineColor  = renderer::PackRGBA(70, 82, 98);
    const uint32_t axisXColor     = renderer::PackRGBA(210, 65, 45);  // Red-orange X-axis
    const uint32_t axisYColor     = renderer::PackRGBA(45, 190, 100); // Green Y-axis
    const uint32_t majorLineColor = renderer::PackRGBA(0, 180, 220);  // Cyan major grid lines

    const float lineThickness = 2.5f;

    for (int ix = 0; ix < numCells; ++ix) {
        const float x0 = startX + static_cast<float>(ix) * cellSize;
        const float x1 = x0 + cellSize;
        const bool isAxisY = (std::abs((x0 + x1) * 0.5f) < (cellSize * 0.5f));
        const bool isMajorX = (static_cast<int>(std::abs(std::round(x0))) % 500 == 0);

        for (int iy = 0; iy < numCells; ++iy) {
            const float y0 = startY + static_cast<float>(iy) * cellSize;
            const float y1 = y0 + cellSize;
            const bool isAxisX = (std::abs((y0 + y1) * 0.5f) < (cellSize * 0.5f));
            const bool isMajorY = (static_cast<int>(std::abs(std::round(y0))) % 500 == 0);

            // Alternating checker tile
            const uint32_t tileColor = ((ix + iy) & 1) ? darkTileColor : lightTileColor;

            uint32_t borderColor = gridLineColor;
            if (isAxisY) {
                borderColor = axisYColor;
            } else if (isAxisX) {
                borderColor = axisXColor;
            } else if (isMajorX || isMajorY) {
                borderColor = majorLineColor;
            }

            // Inset cell body
            const float bx0 = x0 + lineThickness;
            const float bx1 = x1 - lineThickness;
            const float by0 = y0 + lineThickness;
            const float by1 = y1 - lineThickness;

            // Main cell
            addQuad(
                renderer::Vertex{{bx0, by0, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, tileColor},
                renderer::Vertex{{bx1, by0, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, tileColor},
                renderer::Vertex{{bx1, by1, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, tileColor},
                renderer::Vertex{{bx0, by1, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, tileColor}
            );

            // North border line
            addQuad(
                renderer::Vertex{{x0, by1, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, borderColor},
                renderer::Vertex{{x1, by1, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, borderColor},
                renderer::Vertex{{x1, y1,  groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, borderColor},
                renderer::Vertex{{x0, y1,  groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, borderColor}
            );

            // East border line
            addQuad(
                renderer::Vertex{{bx1, y0, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, borderColor},
                renderer::Vertex{{x1,  y0, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, borderColor},
                renderer::Vertex{{x1,  by1,groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, borderColor},
                renderer::Vertex{{bx1, by1,groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, borderColor}
            );
        }
    }
}

// Helper: Generates the 40m x 40m x 8m greybox arena geometry for both graphics and physics
void BuildArenaGeometry(
    std::vector<renderer::Vertex>& vertices,
    std::vector<uint32_t>& indices,
    std::vector<float>& rawPhysicsVerts,
    std::vector<uint32_t>& rawPhysicsIndices
) {
    auto addQuad = [&](const renderer::Vertex& v0, const renderer::Vertex& v1,
                       const renderer::Vertex& v2, const renderer::Vertex& v3) {
        const uint32_t baseIdx = static_cast<uint32_t>(vertices.size());
        vertices.push_back(v0);
        vertices.push_back(v1);
        vertices.push_back(v2);
        vertices.push_back(v3);

        indices.push_back(baseIdx + 0);
        indices.push_back(baseIdx + 1);
        indices.push_back(baseIdx + 2);
        indices.push_back(baseIdx + 2);
        indices.push_back(baseIdx + 3);
        indices.push_back(baseIdx + 0);

        // Append to raw physics buffers
        const renderer::Vertex quadVerts[4] = { v0, v1, v2, v3 };
        for (const auto& qv : quadVerts) {
            rawPhysicsVerts.push_back(qv.pos[0]);
            rawPhysicsVerts.push_back(qv.pos[1]);
            rawPhysicsVerts.push_back(qv.pos[2]);
        }
        rawPhysicsIndices.push_back(baseIdx + 0);
        rawPhysicsIndices.push_back(baseIdx + 1);
        rawPhysicsIndices.push_back(baseIdx + 2);
        rawPhysicsIndices.push_back(baseIdx + 2);
        rawPhysicsIndices.push_back(baseIdx + 3);
        rawPhysicsIndices.push_back(baseIdx + 0);
    };

    auto addBox = [&](float minX, float maxX, float minY, float maxY, float minZ, float maxZ, uint32_t color) {
        // Top (+Z)
        addQuad(
            renderer::Vertex{{minX, minY, maxZ}, { 0.0f,  0.0f,  1.0f}, {0.0f, 0.0f}, color},
            renderer::Vertex{{maxX, minY, maxZ}, { 0.0f,  0.0f,  1.0f}, {1.0f, 0.0f}, color},
            renderer::Vertex{{maxX, maxY, maxZ}, { 0.0f,  0.0f,  1.0f}, {1.0f, 1.0f}, color},
            renderer::Vertex{{minX, maxY, maxZ}, { 0.0f,  0.0f,  1.0f}, {0.0f, 1.0f}, color}
        );
        // Bottom (-Z)
        addQuad(
            renderer::Vertex{{minX, maxY, minZ}, { 0.0f,  0.0f, -1.0f}, {0.0f, 0.0f}, color},
            renderer::Vertex{{maxX, maxY, minZ}, { 0.0f,  0.0f, -1.0f}, {1.0f, 0.0f}, color},
            renderer::Vertex{{maxX, minY, minZ}, { 0.0f,  0.0f, -1.0f}, {1.0f, 1.0f}, color},
            renderer::Vertex{{minX, minY, minZ}, { 0.0f,  0.0f, -1.0f}, {0.0f, 1.0f}, color}
        );
        // North (+Y)
        addQuad(
            renderer::Vertex{{minX, maxY, minZ}, { 0.0f,  1.0f,  0.0f}, {0.0f, 0.0f}, color},
            renderer::Vertex{{maxX, maxY, minZ}, { 0.0f,  1.0f,  0.0f}, {1.0f, 0.0f}, color},
            renderer::Vertex{{maxX, maxY, maxZ}, { 0.0f,  1.0f,  0.0f}, {1.0f, 1.0f}, color},
            renderer::Vertex{{minX, maxY, maxZ}, { 0.0f,  1.0f,  0.0f}, {0.0f, 1.0f}, color}
        );
        // South (-Y)
        addQuad(
            renderer::Vertex{{maxX, minY, minZ}, { 0.0f, -1.0f,  0.0f}, {0.0f, 0.0f}, color},
            renderer::Vertex{{minX, minY, minZ}, { 0.0f, -1.0f,  0.0f}, {1.0f, 0.0f}, color},
            renderer::Vertex{{minX, minY, maxZ}, { 0.0f, -1.0f,  0.0f}, {1.0f, 1.0f}, color},
            renderer::Vertex{{maxX, minY, maxZ}, { 0.0f, -1.0f,  0.0f}, {0.0f, 1.0f}, color}
        );
        // East (+X)
        addQuad(
            renderer::Vertex{{maxX, minY, minZ}, { 1.0f,  0.0f,  0.0f}, {0.0f, 0.0f}, color},
            renderer::Vertex{{maxX, maxY, minZ}, { 1.0f,  0.0f,  0.0f}, {1.0f, 0.0f}, color},
            renderer::Vertex{{maxX, maxY, maxZ}, { 1.0f,  0.0f,  0.0f}, {1.0f, 1.0f}, color},
            renderer::Vertex{{maxX, minY, maxZ}, { 1.0f,  0.0f,  0.0f}, {0.0f, 1.0f}, color}
        );
        // West (-X)
        addQuad(
            renderer::Vertex{{minX, maxY, minZ}, {-1.0f,  0.0f,  0.0f}, {0.0f, 0.0f}, color},
            renderer::Vertex{{minX, minY, minZ}, {-1.0f,  0.0f,  0.0f}, {1.0f, 0.0f}, color},
            renderer::Vertex{{minX, minY, maxZ}, {-1.0f,  0.0f,  0.0f}, {1.0f, 1.0f}, color},
            renderer::Vertex{{minX, maxY, maxZ}, {-1.0f,  0.0f,  0.0f}, {0.0f, 1.0f}, color}
        );
    };

    constexpr float halfW = 600.0f;
    constexpr float halfL = 600.0f;
    constexpr float height = 240.0f;

    const uint32_t floorColor   = renderer::PackRGBA(48, 52, 58);
    const uint32_t ceilingColor = renderer::PackRGBA(32, 35, 40);
    const uint32_t wallColorX   = renderer::PackRGBA(92, 98, 106);
    const uint32_t wallColorY   = renderer::PackRGBA(84, 90, 98);

    // Floor (z = 0, normal +Z)
    addQuad(
        renderer::Vertex{{-halfW, -halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, { 0.0f,  0.0f}, floorColor},
        renderer::Vertex{{ halfW, -halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, {20.0f,  0.0f}, floorColor},
        renderer::Vertex{{ halfW,  halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, {20.0f, 20.0f}, floorColor},
        renderer::Vertex{{-halfW,  halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, { 0.0f, 20.0f}, floorColor}
    );

    // Ceiling (z = height, normal -Z)
    addQuad(
        renderer::Vertex{{-halfW,  halfL, height}, {0.0f, 0.0f, -1.0f}, { 0.0f,  0.0f}, ceilingColor},
        renderer::Vertex{{ halfW,  halfL, height}, {0.0f, 0.0f, -1.0f}, {20.0f,  0.0f}, ceilingColor},
        renderer::Vertex{{ halfW, -halfL, height}, {0.0f, 0.0f, -1.0f}, {20.0f, 20.0f}, ceilingColor},
        renderer::Vertex{{-halfW, -halfL, height}, {0.0f, 0.0f, -1.0f}, { 0.0f, 20.0f}, ceilingColor}
    );

    // 4 Enclosing Walls (Inward pointing normals)
    addQuad(
        renderer::Vertex{{-halfW, -halfL, 0.0f},   {0.0f, 1.0f, 0.0f}, { 0.0f, 0.0f}, wallColorY},
        renderer::Vertex{{ halfW, -halfL, 0.0f},   {0.0f, 1.0f, 0.0f}, {20.0f, 0.0f}, wallColorY},
        renderer::Vertex{{ halfW, -halfL, height}, {0.0f, 1.0f, 0.0f}, {20.0f, 4.0f}, wallColorY},
        renderer::Vertex{{-halfW, -halfL, height}, {0.0f, 1.0f, 0.0f}, { 0.0f, 4.0f}, wallColorY}
    );

    addQuad(
        renderer::Vertex{{ halfW, halfL, 0.0f},   {0.0f, -1.0f, 0.0f}, { 0.0f, 0.0f}, wallColorY},
        renderer::Vertex{{-halfW, halfL, 0.0f},   {0.0f, -1.0f, 0.0f}, {20.0f, 0.0f}, wallColorY},
        renderer::Vertex{{-halfW, halfL, height}, {0.0f, -1.0f, 0.0f}, {20.0f, 4.0f}, wallColorY},
        renderer::Vertex{{ halfW, halfL, height}, {0.0f, -1.0f, 0.0f}, { 0.0f, 4.0f}, wallColorY}
    );

    addQuad(
        renderer::Vertex{{-halfW,  halfL, 0.0f},   {1.0f, 0.0f, 0.0f}, { 0.0f, 0.0f}, wallColorX},
        renderer::Vertex{{-halfW, -halfL, 0.0f},   {1.0f, 0.0f, 0.0f}, {20.0f, 0.0f}, wallColorX},
        renderer::Vertex{{-halfW, -halfL, height}, {1.0f, 0.0f, 0.0f}, {20.0f, 4.0f}, wallColorX},
        renderer::Vertex{{-halfW,  halfL, height}, {1.0f, 0.0f, 0.0f}, { 0.0f, 4.0f}, wallColorX}
    );

    addQuad(
        renderer::Vertex{{halfW, -halfL, 0.0f},   {-1.0f, 0.0f, 0.0f}, { 0.0f, 0.0f}, wallColorX},
        renderer::Vertex{{halfW,  halfL, 0.0f},   {-1.0f, 0.0f, 0.0f}, {20.0f, 0.0f}, wallColorX},
        renderer::Vertex{{halfW,  halfL, height}, {-1.0f, 0.0f, 0.0f}, {20.0f, 4.0f}, wallColorX},
        renderer::Vertex{{halfW, -halfL, height}, {-1.0f, 0.0f, 0.0f}, { 0.0f, 4.0f}, wallColorX}
    );

    // 3 Tactical Obstacles
    addBox(-200.0f, -120.0f, -180.0f, -100.0f, 0.0f, 72.0f, renderer::PackRGBA(210, 120, 40));
    addBox( 120.0f,  200.0f,  100.0f,  180.0f, 0.0f, 72.0f, renderer::PackRGBA(40, 140, 210));
    addBox( -50.0f,   50.0f,  150.0f,  250.0f, 0.0f, 96.0f, renderer::PackRGBA(120, 128, 138));
}

} // anonymous namespace

ClientApp::~ClientApp() noexcept {
    Shutdown();
}

bool ClientApp::Initialize(const char* title, int width, int height) noexcept {
    m_isShutdown   = false;
    m_windowWidth  = width;
    m_windowHeight = height;

    // 1. Initialize SDL3 Window
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::cerr << "[ClientApp] SDL_Init failed: " << SDL_GetError() << std::endl;
        return false;
    }

    // Force zero OS pointer acceleration / warping hints
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_WARP_MOTION, "0");

    const SDL_WindowFlags winFlags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    m_window = SDL_CreateWindow(title, width, height, winFlags);
    if (!m_window) {
        std::cerr << "[ClientApp] SDL_CreateWindow failed: " << SDL_GetError() << std::endl;
        return false;
    }

    // Enable high-rate raw mouse input
    SDL_SetWindowRelativeMouseMode(m_window, true);

    // 2. Initialize Vulkan 1.3 Context
    if (!m_vulkanContext.Initialize(m_window, "TacticalShooter")) {
        return false;
    }

    // 3. Initialize Deterministic Jolt Physics World
    if (!m_collisionWorld.Initialize()) {
        return false;
    }

    // 4. Command Pool & Double-Buffered Synchronization Primitives
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = m_vulkanContext.GetQueueFamilies().graphicsFamily;

    if (vkCreateCommandPool(m_vulkanContext.GetDevice(), &poolInfo, nullptr, &m_commandPool) != VK_SUCCESS) {
        std::cerr << "[ClientApp] Failed to create graphics command pool!" << std::endl;
        return false;
    }

    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool        = m_commandPool;
    allocInfo.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = static_cast<uint32_t>(MAX_FRAMES_IN_FLIGHT);

    if (vkAllocateCommandBuffers(m_vulkanContext.GetDevice(), &allocInfo, m_commandBuffers.data()) != VK_SUCCESS) {
        std::cerr << "[ClientApp] Failed to allocate double-buffered command buffers!" << std::endl;
        return false;
    }

    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        vkCreateSemaphore(m_vulkanContext.GetDevice(), &semInfo, nullptr, &m_imageAvailableSemaphores[i]);
        vkCreateSemaphore(m_vulkanContext.GetDevice(), &semInfo, nullptr, &m_renderFinishedSemaphores[i]);
        vkCreateFence(m_vulkanContext.GetDevice(), &fenceInfo, nullptr, &m_inFlightFences[i]);
    }

    // 5. Initialize Forward+ Clustered 4x MSAA Renderer
    const uint32_t uWidth = static_cast<uint32_t>(std::max(0, width));
    const uint32_t uHeight = static_cast<uint32_t>(std::max(0, height));
    if (!m_forwardRenderer.Initialize(m_vulkanContext, uWidth, uHeight)) {
        return false;
    }

    // 5b. Initialize Dedicated 4x MSAA ViewModel Pipeline
    if (!m_viewModelRenderer.Init(
            m_vulkanContext.GetDevice(),
            m_forwardRenderer.GetRenderPass().GetRenderPass(),
            m_forwardRenderer.GetGraphicsPipelineLayout())) {
        LOG_WARN(core::LogCategory::Resource, "ClientApp: Failed to initialize ViewModelRenderer pipeline");
    }

    // 6. Build Geometry and Synchronize Physics & Visual Colliders
    std::vector<renderer::Vertex> visualVerts;
    std::vector<uint32_t>         visualIndices;
    std::vector<float>            physicsVerts;
    std::vector<uint32_t>         physicsIndices;

    std::string mapPath = "assets/maps/testMap.glb";
    if (!std::filesystem::exists(mapPath)) {
        if (std::filesystem::exists("../assets/maps/testMap.glb")) {
            mapPath = "../assets/maps/testMap.glb";
        }
    }

    bool loadedRealMap = false;
    if (std::filesystem::exists(mapPath)) {
        core::ImportedMesh mapData = core::ImportGltfMeshAll(mapPath);
        if (!mapData.success) {
            LOG_ERROR(core::LogCategory::Resource, "ClientApp: Failed to import map '{}': {}", mapPath, mapData.errorMessage);
        } else if (!mapData.vertices.empty()) {
            // 1. Scan raw bounds
            float rawMinX = 1e9f, rawMinY = 1e9f, rawMinZ = 1e9f;
            float rawMaxX = -1e9f, rawMaxY = -1e9f, rawMaxZ = -1e9f;
            for (const auto& v : mapData.vertices) {
                rawMinX = std::min(rawMinX, v.pos[0]);
                rawMinY = std::min(rawMinY, v.pos[1]);
                rawMinZ = std::min(rawMinZ, v.pos[2]);
                rawMaxX = std::max(rawMaxX, v.pos[0]);
                rawMaxY = std::max(rawMaxY, v.pos[1]);
                rawMaxZ = std::max(rawMaxZ, v.pos[2]);
            }
            const float rawSpanX = rawMaxX - rawMinX;
            const float rawSpanY = rawMaxY - rawMinY;
            const float rawSpanZ = rawMaxZ - rawMinZ;
            const float rawMaxSpan = std::max({rawSpanX, rawSpanY, rawSpanZ});

            // If coordinates are in meters (e.g. Y from -8 to 8 = 16m), scale to tactical game units.
            // Player standing height = 72 units (1.8m -> 40 units/m).
            // Scale by 60x makes a 16m map 960 units wide with 240 unit ceilings.
            float scaleFactor = 1.0f;
            if (rawMaxSpan < 150.0f) {
                scaleFactor = 120.0f;
            }

            const float centerRawX = (rawMinX + rawMaxX) * 0.5f;
            const float centerRawY = (rawMinY + rawMaxY) * 0.5f;

            // Check if model has materials / textures / vertex colors:
            bool modelHasColors = false;
            for (const auto& v : mapData.vertices) {
                if (v.color != 0xFFFFFFFFu && v.color != 0) {
                    modelHasColors = true;
                    break;
                }
            }

            visualVerts.reserve(mapData.vertices.size() + 35000);
            physicsVerts.reserve((mapData.vertices.size() + 35000) * 3);

            for (const auto& v : mapData.vertices) {
                renderer::Vertex rv{};
                // Center horizontally at (0, 0) and place bottom flat on ground at Z = 0
                rv.pos[0]    = (v.pos[0] - centerRawX) * scaleFactor;
                rv.pos[1]    = (v.pos[1] - centerRawY) * scaleFactor;
                rv.pos[2]    = (v.pos[2] - rawMinZ)    * scaleFactor;
                rv.normal[0] = v.normal[0];
                rv.normal[1] = v.normal[1];
                rv.normal[2] = v.normal[2];
                rv.uv[0]     = v.uv[0];
                rv.uv[1]     = v.uv[1];

                // Rich tactical surface shading:
                // Only if model vertex color is default untextured white, shade by surface normal & position
                uint32_t c = v.color;
                if (!modelHasColors && (c == 0xFFFFFFFFu || c == 0)) {
                    const float nz = v.normal[2];
                    const float ny = v.normal[1];
                    const float nx = v.normal[0];

                    if (nz > 0.6f) {
                        // Floors / Top surfaces (dark tactical charcoal with subtle 40-unit tiling)
                        const int tile = (static_cast<int>(std::floor(rv.pos[0] / 40.0f)) +
                                          static_cast<int>(std::floor(rv.pos[1] / 40.0f))) & 1;
                        c = tile ? renderer::PackRGBA(62, 68, 78) : renderer::PackRGBA(52, 57, 66);
                    } else if (nz < -0.6f) {
                        // Ceilings (industrial dark metal)
                        c = renderer::PackRGBA(38, 42, 48);
                    } else if (std::abs(ny) > std::abs(nx)) {
                        // North / South walls (light architectural concrete with orientation contrast)
                        const uint8_t s = (ny > 0.0f) ? 142 : 126;
                        c = renderer::PackRGBA(s, s + 2, s + 6);
                    } else {
                        // East / West walls (tactical steel grey)
                        const uint8_t s = (nx > 0.0f) ? 116 : 102;
                        c = renderer::PackRGBA(s, s + 3, s + 5);
                    }
                }
                rv.color = c;
                visualVerts.push_back(rv);

                physicsVerts.push_back(rv.pos[0]);
                physicsVerts.push_back(rv.pos[1]);
                physicsVerts.push_back(rv.pos[2]);
            }
            visualIndices  = std::move(mapData.indices);
            physicsIndices = visualIndices;
            loadedRealMap  = true;

            const float mapHeight = (rawMaxZ - rawMinZ) * scaleFactor;
            m_mapCenter = simulation::Vec3{0.0f, 0.0f, mapHeight * 0.5f};
            m_hasMapCenter = true;
            m_mapHalfSpanY = rawSpanY * scaleFactor * 0.5f;

            LOG_INFO(
                core::LogCategory::Resource,
                "ClientApp: Loaded real map '{}' (raw span: {:.1f}x{:.1f}x{:.1f}m, scale: {:.1f}x, scaled size: {:.0f}x{:.0f}x{:.0f} units)",
                mapPath, rawSpanX, rawSpanY, rawSpanZ, scaleFactor,
                rawSpanX * scaleFactor, rawSpanY * scaleFactor, mapHeight
            );
        }
    }

    if (!loadedRealMap) {
        LOG_INFO(core::LogCategory::Resource, "ClientApp: testMap.glb not found or empty, loading fallback greybox arena");
        BuildArenaGeometry(visualVerts, visualIndices, physicsVerts, physicsIndices);
    }

    // Always append the fixed testing ground with grid lines underneath (spanning 5000 x 5000 units at Z = 0)
    BuildTestingGroundGrid(visualVerts, visualIndices, physicsVerts, physicsIndices, 2500.0f, 100.0f, 0.0f);

    // Upload to GPU mesh buffer
    m_arenaMesh.Upload(
        m_vulkanContext.GetAllocator(),
        m_vulkanContext.GetDevice(),
        m_vulkanContext.GetGraphicsQueue(),
        m_commandPool,
        visualVerts.data(),
        visualVerts.size(),
        visualIndices.data(),
        visualIndices.size()
    );

    // Upload static triangle mesh to Jolt Physics
    m_collisionWorld.LoadStaticMesh(
        physicsVerts.data(),
        physicsVerts.size() / 3,
        physicsIndices.data(),
        physicsIndices.size()
    );

    // 6c. Load First-Person Weapon Model (desert-eagle.glb)
    std::string gunPath = "assets/models/desert-eagle.glb";
    if (!std::filesystem::exists(gunPath)) {
        if (std::filesystem::exists("../assets/models/desert-eagle.glb")) {
            gunPath = "../assets/models/desert-eagle.glb";
        } else if (std::filesystem::exists("assets/models/korth.glb")) {
            gunPath = "assets/models/korth.glb";
        } else if (std::filesystem::exists("../assets/models/korth.glb")) {
            gunPath = "../assets/models/korth.glb";
        }
    }

    if (std::filesystem::exists(gunPath)) {
        core::ImportedMesh gunData = core::ImportGltfMeshAll(gunPath);
        if (gunData.success && !gunData.vertices.empty()) {
            float rawMinX = 1e9f, rawMinY = 1e9f, rawMinZ = 1e9f;
            float rawMaxX = -1e9f, rawMaxY = -1e9f, rawMaxZ = -1e9f;
            for (const auto& v : gunData.vertices) {
                rawMinX = std::min(rawMinX, v.pos[0]);
                rawMinY = std::min(rawMinY, v.pos[1]);
                rawMinZ = std::min(rawMinZ, v.pos[2]);
                rawMaxX = std::max(rawMaxX, v.pos[0]);
                rawMaxY = std::max(rawMaxY, v.pos[1]);
                rawMaxZ = std::max(rawMaxZ, v.pos[2]);
            }
            const float spanX = rawMaxX - rawMinX;
            const float spanY = rawMaxY - rawMinY;
            const float spanZ = rawMaxZ - rawMinZ;
            const float maxSpan = std::max({spanX, spanY, spanZ});

            // Target gun length: 0.28m (28 cm - Desert Eagle .50 AE scale)
            constexpr float TARGET_GUN_LENGTH = 0.28f;
            const float gunScale = (maxSpan > 0.0001f) ? (TARGET_GUN_LENGTH / maxSpan) : 1.0f;

            const float centerX = (rawMinX + rawMaxX) * 0.5f;
            const float centerZ = (rawMinZ + rawMaxZ) * 0.5f;

            // Check if model has pre-baked distinct vertex colors (not just uniform glTF default white)
            bool modelHasCustomColors = false;
            size_t coloredVertCount = 0;
            for (const auto& v : gunData.vertices) {
                const uint8_t r = static_cast<uint8_t>(v.color & 0xFF);
                const uint8_t g = static_cast<uint8_t>((v.color >> 8) & 0xFF);
                const uint8_t b = static_cast<uint8_t>((v.color >> 16) & 0xFF);
                // glTF default without textures is white (255, 255, 255) or light gray.
                // Count vertices that have distinct non-white colors:
                if ((r < 235 || g < 235 || b < 235) && (r + g + b > 30)) {
                    ++coloredVertCount;
                }
            }
            // Only use raw glTF vertex colors if at least 25% of vertices have diverse colors
            if (coloredVertCount > (gunData.vertices.size() / 4)) {
                modelHasCustomColors = true;
            }

            std::vector<renderer::Vertex> gunVerts;
            gunVerts.reserve(gunData.vertices.size());

            for (const auto& v : gunData.vertices) {
                renderer::Vertex gv{};
                // Convert Engine Space (X right, Y fwd, Z up) to View Space (X right, Y up, -Z forward):
                // Pivot at rear beaver tail / hammer: (v.pos[1] - rawMinY) goes forward along barrel
                gv.pos[0]    = (v.pos[0] - centerX) * gunScale;
                gv.pos[1]    = (v.pos[2] - centerZ) * gunScale;
                gv.pos[2]    = -(v.pos[1] - rawMinY) * gunScale;

                // Transformed normals
                gv.normal[0] = v.normal[0];
                gv.normal[1] = v.normal[2];
                gv.normal[2] = -v.normal[1];

                gv.uv[0]     = v.uv[0];
                gv.uv[1]     = v.uv[1];

                if (modelHasCustomColors) {
                    gv.color = v.color;
                } else {
                    // High-fidelity Desert Eagle .50 AE materials matching reference image:
                    // Upper Section: Chrome / Satin Silver Slide & Barrel with ribbed serrations
                    // Lower Section: Deep Tactical Matte Black Frame & Trigger Guard
                    // Handle: Ergonomic textured / stippled black polymer grip
                    // Controls: Matte black ordnance steel (hammer, safety, takedown lever, sights)
                    const float localX = gv.pos[0]; // lateral: negative = left (toward player eye), positive = right
                    const float localY = gv.pos[1]; // height: > 0 = slide/barrel, < 0 = frame/grip
                    const float localZ = gv.pos[2]; // length: 0 = rear hammer, negative along barrel to -0.28m
                    const float nx     = gv.normal[0]; // side normal
                    const float ny     = gv.normal[1]; // upward normal
                    const float nz     = gv.normal[2]; // rearward normal

                    // 1. Iron Sights
                    if (localZ > -0.055f && localY > 0.032f) {
                        // Rear sight notch (matte black steel with crisp tritium dots)
                        if (nz > 0.40f && std::abs(localX) > 0.003f && std::abs(localX) < 0.008f) {
                            gv.color = renderer::PackRGBA(245, 250, 255); // White tritium night-sight dot
                        } else {
                            gv.color = renderer::PackRGBA(20, 22, 26);    // Matte black sight housing
                        }
                    } else if (localZ < -0.220f && localY > 0.024f) {
                        // Front sight post
                        if ((nz > 0.35f || ny > 0.40f) && std::abs(localX) < 0.003f) {
                            gv.color = renderer::PackRGBA(255, 175, 30);  // High-visibility amber/orange front dot
                        } else {
                            gv.color = renderer::PackRGBA(20, 22, 26);    // Matte black front post base
                        }
                    }
                    // 2. Controls & Levers (Matte Black Steel matching reference)
                    else if (localZ > -0.038f && localY > 0.004f && localY < 0.038f && std::abs(localX) < 0.009f) {
                        // Hammer
                        gv.color = renderer::PackRGBA(25, 28, 32);
                    } else if (localZ > -0.070f && localZ < -0.020f && localY > 0.012f && localY < 0.036f && std::abs(localX) > 0.0135f) {
                        // Ambidextrous safety switches on slide
                        gv.color = renderer::PackRGBA(22, 24, 28);
                    } else if (localZ > -0.145f && localZ < -0.085f && localY > -0.018f && localY < 0.010f && std::abs(localX) > 0.0130f) {
                        // Slide release lever & takedown lever
                        gv.color = renderer::PackRGBA(26, 28, 32);
                    }
                    // 3. Lower Frame & Grip (Black Section: localY <= 0.000f)
                    else if (localY <= 0.000f) {
                        if (localY < -0.040f) {
                            // Ergonomic textured polymer/rubber grip
                            if (localY < -0.074f) {
                                // Magazine floorplate
                                gv.color = renderer::PackRGBA(20, 22, 26);
                            } else {
                                // Stippled non-slip grip texture
                                const int stipple = (static_cast<int>(std::floor((localY + 0.1f) * 500.0f)) ^
                                                     static_cast<int>(std::floor((localZ + 0.2f) * 500.0f))) & 1;
                                gv.color = stipple ? renderer::PackRGBA(24, 26, 30) : renderer::PackRGBA(16, 18, 22);
                            }
                        } else {
                            // Lower receiver / frame & trigger guard (Tactical Matte Black)
                            if (localZ < -0.075f && localZ > -0.150f && localY < -0.008f) {
                                // Trigger & trigger guard
                                gv.color = renderer::PackRGBA(22, 24, 28);
                            } else {
                                // Frame body and beavertail
                                gv.color = renderer::PackRGBA(30, 33, 38);
                            }
                        }
                    }
                    // 4. Upper Section: Slide & Barrel (Chrome / Satin Silver Stainless Steel: localY > 0.000f)
                    else {
                        // Cocking Serrations on rear slide flanks
                        if (localZ > -0.105f && localZ < -0.015f && std::abs(nx) > 0.35f) {
                            const int serration = static_cast<int>(std::floor((localZ + 0.02f) * 650.0f)) & 1;
                            gv.color = serration ? renderer::PackRGBA(125, 130, 142) : renderer::PackRGBA(212, 220, 230);
                        }
                        // Top Picatinny Rail / Barrel Fluting
                        else if (localY > 0.022f && ny > 0.45f) {
                            const int railCut = static_cast<int>(std::floor((localZ + 0.12f) * 350.0f)) & 1;
                            gv.color = railCut ? renderer::PackRGBA(140, 145, 155) : renderer::PackRGBA(200, 208, 218);
                        }
                        // Slide bevels and chamfers (bright reflective edge highlight)
                        else if (ny > 0.25f && std::abs(nx) > 0.25f) {
                            gv.color = renderer::PackRGBA(225, 232, 242);
                        }
                        // Slide and barrel side flats
                        else if (std::abs(nx) > 0.40f) {
                            // Satin chrome with slight specular face variance
                            const uint8_t s = (nx < 0.0f) ? 210 : 198;
                            gv.color = renderer::PackRGBA(s, s + 6, s + 14);
                        }
                        // Barrel body and contours
                        else {
                            gv.color = renderer::PackRGBA(192, 198, 208);
                        }
                    }
                }
                gunVerts.push_back(gv);
            }

            m_weaponMesh.Upload(
                m_vulkanContext.GetAllocator(),
                m_vulkanContext.GetDevice(),
                m_vulkanContext.GetGraphicsQueue(),
                m_commandPool,
                gunVerts.data(),
                gunVerts.size(),
                gunData.indices.data(),
                gunData.indices.size()
            );
            m_viewModelRenderer.SetMesh(&m_weaponMesh);

            LOG_INFO(
                core::LogCategory::Resource,
                "ClientApp: Successfully loaded weapon '{}' ({} verts, {} indices, raw span: {:.2f}x{:.2f}x{:.2f}, scale: {:.4f})",
                gunPath, gunVerts.size(), gunData.indices.size(), spanX, spanY, spanZ, gunScale
            );
        } else {
            LOG_ERROR(core::LogCategory::Resource, "ClientApp: Failed to parse gun model '{}': {}", gunPath, gunData.errorMessage);
        }
    } else {
        LOG_WARN(core::LogCategory::Resource, "ClientApp: Gun model not found at '{}'", gunPath);
    }

    // 7. Initial Player State Setup
    if (m_hasMapCenter) {
        // Spawn standing safely on the open ground outside the South arena wall looking North (+Y)
        const float spawnY = -(m_mapHalfSpanY + 150.0f);
        m_currentState.position = simulation::Vec3{0.0f, spawnY, simulation::KinematicConfig::STAND_HALF_H + 5.0f};
        m_cameraPitch = 5.0f;   // Look slightly upward towards building
        m_cameraYaw   = 90.0f;  // Face North (+Y)
        m_freeCamMode = false;  // Standard ground walk mode active
    } else {
        m_currentState.position = simulation::Vec3{0.0f, -200.0f, simulation::KinematicConfig::STAND_HALF_H};
        m_cameraPitch = 0.0f;
        m_cameraYaw   = 90.0f;
    }
    m_currentState.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
    m_currentState.health   = 100;
    m_currentState.armor    = 100;
    m_currentState.onGround = true;
    m_previousState         = m_currentState;
    m_duckAmount            = 0.0f;

    // 8. Dynamic Clustered Point Lights (Sunlight + Center Core + Player Flashlight)
    m_sceneLights.clear();
    if (m_hasMapCenter) {
        // High sunlight
        m_sceneLights.push_back(renderer::PointLight{
            simulation::Vec3{m_mapCenter.x, m_mapCenter.y, m_mapCenter.z + 2000.0f},
            80000.0f,
            simulation::Vec3{1.0f, 0.98f, 0.92f},
            12.0f
        });
        // Core map light
        m_sceneLights.push_back(renderer::PointLight{
            m_mapCenter,
            40000.0f,
            simulation::Vec3{0.88f, 0.92f, 1.0f},
            8.0f
        });
    } else {
        m_sceneLights.push_back(renderer::PointLight{
            simulation::Vec3{0.0f, 0.0f, 160.0f}, 2000.0f, simulation::Vec3{0.9f, 0.95f, 1.0f}, 4.0f
        });
    }
    // Dynamic Headlight anchored to camera position
    m_sceneLights.push_back(renderer::PointLight{
        m_currentState.position,
        25000.0f,
        simulation::Vec3{1.0f, 1.0f, 1.0f},
        6.0f
    });

    // 9. Initialize Non-Blocking GPU Profiler
    m_gpuProfiler.Initialize(m_vulkanContext.GetDevice(), m_vulkanContext.GetPhysicalDevice());

    // 10. Initialize RmlUi 2D HUD System
    Rml::SetSystemInterface(&m_rmlSystemInterface);
    Rml::SetRenderInterface(&m_rmlRenderInterface);
    if (Rml::Initialise()) {
        const std::string regularFonts[] = {
            "assets/fonts/RobotoMono-Regular.ttf",
            "bin/assets/fonts/RobotoMono-Regular.ttf",
            "../assets/fonts/RobotoMono-Regular.ttf",
            "../../assets/fonts/RobotoMono-Regular.ttf",
            "extern/RmlUi/Samples/assets/RobotoMono-Regular.ttf",
            "../extern/RmlUi/Samples/assets/RobotoMono-Regular.ttf",
            "../../extern/RmlUi/Samples/assets/RobotoMono-Regular.ttf"
        };
        for (const auto& path : regularFonts) {
            if (Rml::LoadFontFace(path, true)) {
                Rml::LoadFontFace(path, "Roboto Mono", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, true);
                Rml::LoadFontFace(path, "monospace", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, true);
                std::cout << "[ClientApp] Successfully loaded font: " << path << std::endl;
                break;
            }
        }

        const std::string boldFonts[] = {
            "assets/fonts/RobotoMono-Bold.ttf",
            "bin/assets/fonts/RobotoMono-Bold.ttf",
            "../assets/fonts/RobotoMono-Bold.ttf",
            "../../assets/fonts/RobotoMono-Bold.ttf",
            "extern/RmlUi/Samples/assets/RobotoMono-Bold.ttf",
            "../extern/RmlUi/Samples/assets/RobotoMono-Bold.ttf",
            "../../extern/RmlUi/Samples/assets/RobotoMono-Bold.ttf"
        };
        for (const auto& path : boldFonts) {
            if (Rml::LoadFontFace(path, "Roboto Mono", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Bold, false)) {
                std::cout << "[ClientApp] Successfully loaded bold font: " << path << std::endl;
                break;
            }
        }

        m_rmlRenderInterface.Initialize(
            m_vulkanContext.GetDevice(),
            m_vulkanContext.GetPhysicalDevice(),
            m_vulkanContext.GetAllocator(),
            m_forwardRenderer.GetRenderPass().GetRenderPass(),
            m_commandPool,
            m_vulkanContext.GetGraphicsQueue(),
            VK_SAMPLE_COUNT_4_BIT
        );
        m_rmlRenderInterface.SetViewport(static_cast<uint32_t>(m_windowWidth), static_cast<uint32_t>(m_windowHeight));

        m_rmlContext = Rml::CreateContext("main", Rml::Vector2i(m_windowWidth, m_windowHeight));
        if (m_rmlContext) {
            m_telemetryHUD.Initialize(m_rmlContext, "assets/ui/perf_metrics.rml");
            m_telemetryCollector.GetMetricsMutable().frame.fpsLimit = m_fpsLimit;
            m_telemetryHUD.Update(m_telemetryCollector.GetMetrics());
            m_telemetryHUD.UpdateNavigation(
                m_currentState.position.x, m_currentState.position.y, m_currentState.position.z,
                m_currentState.velocity.x, m_currentState.velocity.y, m_currentState.velocity.z,
                m_cameraPitch, m_cameraYaw,
                m_freeCamMode,
                m_freeCamSpeed
            );
        }
    }

    m_running = true;

    // 11. Connect to Authoritative Dedicated Server at 127.0.0.1:27015
    m_networkClient.Connect("127.0.0.1", 27015);
    m_networkClient.SetCollisionWorld(&m_collisionWorld);
    m_networkClient.SetLocalPredictedState(m_currentState);

    std::cout << "[ClientApp] Client application initialized successfully." << std::endl;
    return true;
}

void ClientApp::Shutdown() noexcept {
    if (m_isShutdown) return;
    m_isShutdown = true;
    m_running = false;

    if (m_vulkanContext.GetDevice() != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_vulkanContext.GetDevice());

        for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
            if (m_imageAvailableSemaphores[i] != VK_NULL_HANDLE) {
                vkDestroySemaphore(m_vulkanContext.GetDevice(), m_imageAvailableSemaphores[i], nullptr);
                m_imageAvailableSemaphores[i] = VK_NULL_HANDLE;
            }
            if (m_renderFinishedSemaphores[i] != VK_NULL_HANDLE) {
                vkDestroySemaphore(m_vulkanContext.GetDevice(), m_renderFinishedSemaphores[i], nullptr);
                m_renderFinishedSemaphores[i] = VK_NULL_HANDLE;
            }
            if (m_inFlightFences[i] != VK_NULL_HANDLE) {
                vkDestroyFence(m_vulkanContext.GetDevice(), m_inFlightFences[i], nullptr);
                m_inFlightFences[i] = VK_NULL_HANDLE;
            }
        }

        if (m_commandPool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(m_vulkanContext.GetDevice(), m_commandPool, nullptr);
            m_commandPool = VK_NULL_HANDLE;
        }
    }

    m_telemetryHUD.Shutdown();
    if (m_rmlContext) {
        Rml::RemoveContext(m_rmlContext->GetName());
        m_rmlContext = nullptr;
    }
    m_rmlRenderInterface.Shutdown();
    Rml::Shutdown();
    m_gpuProfiler.Shutdown();

    m_arenaMesh.Destroy();
    m_weaponMesh.Destroy();
    m_viewModelRenderer.Shutdown();
    m_forwardRenderer.Shutdown();
    m_collisionWorld.Shutdown();
    m_networkClient.Disconnect();
    m_vulkanContext.Shutdown();

    if (m_window) {
        SDL_SetWindowRelativeMouseMode(m_window, false);
        SDL_DestroyWindow(m_window);
        m_window = nullptr;
    }
    SDL_Quit();
}

void ClientApp::ProcessInput(float dt) noexcept {
    (void)dt;

    // 1. Process OS window events
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
            case SDL_EVENT_QUIT:
                m_running = false;
                break;
            case SDL_EVENT_KEY_DOWN:
                if (event.key.key == SDLK_ESCAPE) {
                    m_running = false;
                } else if (!event.key.repeat && (event.key.key == SDLK_F3 || event.key.key == SDLK_F1)) {
                    ToggleFpsLock();
                } else if (!event.key.repeat && (event.key.key == SDLK_V || event.key.key == SDLK_F4)) {
                    ToggleFreeCam();
                } else if (!event.key.repeat && (event.key.key == SDLK_H || event.key.key == SDLK_F5)) {
                    TeleportToMapCenter();
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (m_freeCamMode) {
                    if (event.wheel.y > 0) {
                        m_freeCamSpeed = std::min(m_freeCamSpeed * 1.3f, 50000.0f);
                    } else if (event.wheel.y < 0) {
                        m_freeCamSpeed = std::max(m_freeCamSpeed * 0.77f, 50.0f);
                    }
                    m_telemetryHUD.UpdateNavigation(
                        m_currentState.position.x, m_currentState.position.y, m_currentState.position.z,
                        m_currentState.velocity.x, m_currentState.velocity.y, m_currentState.velocity.z,
                        m_cameraPitch, m_cameraYaw,
                        m_freeCamMode,
                        m_freeCamSpeed
                    );
                    std::cout << "[ClientApp] FreeCam Speed: " << static_cast<int>(m_freeCamSpeed) << " u/s" << std::endl;
                }
                break;
            default:
                break;
        }
    }

    // 2. Sample raw hardware mouse delta
    float mouseX = 0.0f, mouseY = 0.0f;
    SDL_GetRelativeMouseState(&mouseX, &mouseY);

    m_cameraYaw   -= mouseX * m_mouseSensitivity;
    m_cameraPitch -= mouseY * m_mouseSensitivity;

    // Pitch clamped strictly to [-89, +89] degrees
    m_cameraPitch = std::clamp(m_cameraPitch, -89.0f, 89.0f);

    // Yaw wrapped to [0, 360)
    while (m_cameraYaw >= 360.0f) m_cameraYaw -= 360.0f;
    while (m_cameraYaw < 0.0f)    m_cameraYaw += 360.0f;

    // Update procedural viewmodel inertia, sway, and walking bobbing
    const float speed2D = std::sqrt(
        m_currentState.velocity.x * m_currentState.velocity.x +
        m_currentState.velocity.y * m_currentState.velocity.y
    );
    m_viewModelRenderer.Update(mouseX, mouseY, speed2D, dt);

    // 3. Sample keyboard state for WASD and tactical modifiers
    const bool* keys = SDL_GetKeyboardState(nullptr);
    int moveFwd   = 0;
    int moveRight = 0;
    uint8_t buttons = 0;

    if (keys) {
        if (keys[SDL_SCANCODE_W]) moveFwd   += 127;
        if (keys[SDL_SCANCODE_S]) moveFwd   -= 127;
        if (keys[SDL_SCANCODE_D]) moveRight += 127;
        if (keys[SDL_SCANCODE_A]) moveRight -= 127;

        if (keys[SDL_SCANCODE_SPACE])                                        buttons |= simulation::ButtonFlags::JUMP;
        if (keys[SDL_SCANCODE_LCTRL]  || keys[SDL_SCANCODE_RCTRL])          buttons |= simulation::ButtonFlags::DUCK;
        if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT])         buttons |= simulation::ButtonFlags::WALK;
        if (keys[SDL_SCANCODE_R])                                            buttons |= simulation::ButtonFlags::RELOAD;
        if (keys[SDL_SCANCODE_E])                                            buttons |= simulation::ButtonFlags::USE;
    }

    // Sample mouse buttons
    const SDL_MouseButtonFlags mouseButtons = SDL_GetMouseState(nullptr, nullptr);
    if (mouseButtons & SDL_BUTTON_LMASK) buttons |= simulation::ButtonFlags::ATTACK;
    if (mouseButtons & SDL_BUTTON_RMASK) buttons |= simulation::ButtonFlags::SECONDARY;

    // 4. Construct compact 16-byte UserCommand for the current tick
    constexpr float DEG2INT16 = 32767.0f / 180.0f;

    m_currentCmd.sequenceNumber = ++m_cmdSequence;
    m_currentCmd.clientTick     = m_clientTick;
    m_currentCmd.pitch          = static_cast<int16_t>(std::round(m_cameraPitch * DEG2INT16));
    m_currentCmd.yaw            = static_cast<int16_t>(std::round(m_cameraYaw   * DEG2INT16));
    m_currentCmd.buttons        = buttons;
    m_currentCmd.moveForward    = static_cast<int8_t>(std::clamp(moveFwd, -127, 127));
    m_currentCmd.moveRight      = static_cast<int8_t>(std::clamp(moveRight, -127, 127));
    m_currentCmd._padding       = 0;

    // Stream UserCommand via live 128 Hz GNS connection (redundant multi-packet)
    if (m_networkClient.IsConnected()) {
        m_networkClient.SendTickInput(m_currentCmd);
    }
}

void ClientApp::UpdateSimulation(float frameTime) noexcept {
    // Poll incoming snapshots from authoritative server
    if (m_networkClient.IsConnected()) {
        m_networkClient.PollIncomingPackets();
    }

    if (m_freeCamMode) {
        // Freecam flight mode: 6-DOF fly camera without gravity or collision
        const bool* keys = SDL_GetKeyboardState(nullptr);
        if (keys) {
            constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
            const float pitchRad = m_cameraPitch * DEG2RAD;
            const float yawRad   = m_cameraYaw * DEG2RAD;

            // 3D forward vector matching look orientation (including pitch up/down)
            const simulation::Vec3 forward{
                std::cos(pitchRad) * std::cos(yawRad),
                std::cos(pitchRad) * std::sin(yawRad),
                std::sin(pitchRad)
            };

            const simulation::Vec3 worldUp{0.0f, 0.0f, 1.0f};
            simulation::Vec3 right = forward.Cross(worldUp);
            if (right.LengthSq() > 1e-4f) {
                right = right.Normalized();
            } else {
                right = simulation::Vec3{1.0f, 0.0f, 0.0f};
            }

            simulation::Vec3 moveDir{0.0f, 0.0f, 0.0f};
            if (keys[SDL_SCANCODE_W]) moveDir = moveDir + forward;
            if (keys[SDL_SCANCODE_S]) moveDir = moveDir - forward;
            if (keys[SDL_SCANCODE_D]) moveDir = moveDir + right;
            if (keys[SDL_SCANCODE_A]) moveDir = moveDir - right;
            if (keys[SDL_SCANCODE_SPACE]) moveDir = moveDir + worldUp;
            if (keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL] || keys[SDL_SCANCODE_C]) moveDir = moveDir - worldUp;

            float speed = m_freeCamSpeed;
            if (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]) {
                speed *= 3.5f; // Turbo sprint boost
            }
            if (keys[SDL_SCANCODE_LALT] || keys[SDL_SCANCODE_RALT]) {
                speed *= 0.25f; // Precision slow crawl
            }

            if (moveDir.LengthSq() > 1e-4f) {
                moveDir = moveDir.Normalized();
            }

            m_currentState.position = m_currentState.position + moveDir * (speed * frameTime);
        }

        m_currentState.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
        m_currentState.onGround = false;
        m_previousState = m_currentState;
        m_accumulator = 0.0f;

        if (m_networkClient.IsConnected()) {
            m_networkClient.SetLocalPredictedState(m_currentState);
        }
        return;
    }

    // Clamp frame time to prevent accumulator spiral if interrupted
    const float clampedFrameTime = std::min(frameTime, 0.05f);
    m_accumulator += clampedFrameTime;

    // Fixed 128 Hz Monotonic Simulation Stepper (bounded to max 4 ticks per render frame)
    constexpr int MAX_PHYSICS_SUBSTEPS = 4;
    int substeps = 0;
    while (m_accumulator >= simulation::TICK_DELTA && substeps < MAX_PHYSICS_SUBSTEPS) {
        m_previousState = m_currentState;

        // Advance local kinematic physics with Jolt swept capsule collision & step-up
        m_currentState = simulation::StepPlayer(
            m_currentState,
            m_currentCmd,
            m_collisionWorld,
            simulation::TICK_DELTA
        );

        if (m_networkClient.IsConnected()) {
            m_networkClient.PredictLocalTick(m_currentCmd);
        }

        ++m_clientTick;
        m_accumulator -= simulation::TICK_DELTA;
        ++substeps;
    }

    // Discard any residual lag backlog to prevent spiral of death
    if (m_accumulator >= simulation::TICK_DELTA) {
        m_accumulator = 0.0f;
    }

    // Smoothly transition crouch amount towards target stance (duck rate ~8.0/sec => ~125ms smooth transition)
    const float targetDuck = (m_currentState.flags & simulation::PlayerFlags::DUCKING) != 0 ? 1.0f : 0.0f;
    constexpr float DUCK_TRANSITION_SPEED = 8.0f;
    if (m_duckAmount < targetDuck) {
        m_duckAmount = std::min(targetDuck, m_duckAmount + DUCK_TRANSITION_SPEED * clampedFrameTime);
    } else if (m_duckAmount > targetDuck) {
        m_duckAmount = std::max(targetDuck, m_duckAmount - DUCK_TRANSITION_SPEED * clampedFrameTime);
    }
}

void ClientApp::Render(float renderAlpha) noexcept {
    const VkDevice device = m_vulkanContext.GetDevice();

    // 1. Wait for preceding frame execution on this flight slot
    vkWaitForFences(device, 1, &m_inFlightFences[m_currentFrame], VK_TRUE, UINT64_MAX);

    // 2. Acquire Next Swapchain Image
    uint32_t imageIndex = 0;
    const VkResult acquireRes = vkAcquireNextImageKHR(
        device,
        m_vulkanContext.GetSwapchain().swapchain,
        UINT64_MAX,
        m_imageAvailableSemaphores[m_currentFrame],
        VK_NULL_HANDLE,
        &imageIndex
    );

    if (acquireRes != VK_SUCCESS && acquireRes != VK_SUBOPTIMAL_KHR) {
        if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) {
            int w = 0, h = 0;
            SDL_GetWindowSizeInPixels(m_window, &w, &h);
            HandleResize(w, h);
        }
        return;
    }

    vkResetFences(device, 1, &m_inFlightFences[m_currentFrame]);

    // 3. Interpolate View Matrix between ticks
    // P_render = lerp(prev.pos, curr.pos, alpha) + EyeOffset
    const simulation::Vec3 renderPos = m_previousState.position +
        (m_currentState.position - m_previousState.position) * renderAlpha;

    // Dynamic eye offset based on stance:
    // On ground: camera smoothly glides between 28.0f (standing) and 18.0f (crouching).
    // In mid-air: legs pull UP in physics (capsule center rises by +9.0f), so eye offset relative to center
    // is (28.0f - m_duckAmount * 9.0f), keeping the world camera elevation completely level and stable without dipping!
    const bool onGround = (m_currentState.flags & simulation::PlayerFlags::ON_GROUND) != 0;
    const float eyeHeight = onGround
        ? (28.0f - m_duckAmount * 10.0f)
        : (28.0f - m_duckAmount * 9.0f);

    renderer::Camera cam;
    cam.position   = simulation::Vec3{renderPos.x, renderPos.y, renderPos.z + eyeHeight};
    cam.viewAngles = simulation::Vec2{m_cameraPitch, m_cameraYaw};
    cam.fovDegrees = 90.0f;
    cam.zNear      = 0.5f;
    cam.zFar       = 25000.0f;
    cam.aspect     = static_cast<float>(m_windowWidth) / static_cast<float>(m_windowHeight);

    // 4. Record Command Buffer
    VkCommandBuffer cmd = m_commandBuffers[m_currentFrame];
    vkResetCommandBuffer(cmd, 0);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    vkBeginCommandBuffer(cmd, &beginInfo);

    // Start GPU profiler query
    m_gpuProfiler.Reset(cmd, m_currentFrame);
    m_gpuProfiler.WriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0);

    // Keep dynamic camera headlight anchored to view position
    if (!m_sceneLights.empty()) {
        m_sceneLights.back().position = cam.position;
    }

    // Execute Clustered Forward+ RenderPass with 4x MSAA, ViewModel and RmlUi Overlay
    m_forwardRenderer.RenderFrame(
        cmd,
        imageIndex,
        cam,
        m_arenaMesh,
        m_sceneLights.data(),
        static_cast<uint32_t>(m_sceneLights.size()),
        &m_dirLight,
        [&](VkCommandBuffer vkCmd, VkPipelineLayout layout) {
            m_viewModelRenderer.PrepareDepth(
                vkCmd,
                static_cast<uint32_t>(m_windowWidth),
                static_cast<uint32_t>(m_windowHeight)
            );
            m_viewModelRenderer.Render(
                vkCmd,
                layout,
                m_cameraPitch,
                m_cameraYaw,
                cam.aspect
            );
        },
        [&]() {
            float uiDuration = 0.0f;
            {
                CpuScopeTimer uiTimer(uiDuration);
                m_rmlRenderInterface.BeginFrame(cmd);
                if (m_rmlContext) {
                    m_rmlContext->Render();
                }
                m_rmlRenderInterface.EndFrame();
            }
            m_telemetryCollector.GetMetricsMutable().frame.uiTimeMs = uiDuration;
        }
    );

    // End GPU profiler query
    m_gpuProfiler.WriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 1);

    vkEndCommandBuffer(cmd);

    // 5. Submit Command Buffer to Graphics Queue
    const VkPipelineStageFlags waitStages[] = { VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
    VkSubmitInfo submitInfo{};
    submitInfo.sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount   = 1;
    submitInfo.pWaitSemaphores      = &m_imageAvailableSemaphores[m_currentFrame];
    submitInfo.pWaitDstStageMask    = waitStages;
    submitInfo.commandBufferCount   = 1;
    submitInfo.pCommandBuffers      = &cmd;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores    = &m_renderFinishedSemaphores[m_currentFrame];

    vkQueueSubmit(m_vulkanContext.GetGraphicsQueue(), 1, &submitInfo, m_inFlightFences[m_currentFrame]);

    // 6. Present Resolved 1x Image to Swapchain
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores    = &m_renderFinishedSemaphores[m_currentFrame];
    presentInfo.swapchainCount     = 1;
    presentInfo.pSwapchains        = &m_vulkanContext.GetSwapchain().swapchain;
    presentInfo.pImageIndices      = &imageIndex;

    const VkResult presentRes = vkQueuePresentKHR(m_vulkanContext.GetPresentQueue(), &presentInfo);
    if (presentRes == VK_ERROR_OUT_OF_DATE_KHR || presentRes == VK_SUBOPTIMAL_KHR) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(m_window, &w, &h);
        HandleResize(w, h);
    }

    // Advance Double-Buffering Flight Slot
    m_forwardRenderer.AdvanceFrame();
    m_currentFrame = (m_currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
}

void ClientApp::HandleResize(int newWidth, int newHeight) noexcept {
    if (newWidth <= 0 || newHeight <= 0) return;
    m_windowWidth  = newWidth;
    m_windowHeight = newHeight;

    m_vulkanContext.RecreateSwapchain(newWidth, newHeight);
    m_forwardRenderer.OnResize(static_cast<uint32_t>(newWidth), static_cast<uint32_t>(newHeight));
    m_rmlRenderInterface.SetViewport(static_cast<uint32_t>(newWidth), static_cast<uint32_t>(newHeight));
    if (m_rmlContext) {
        m_rmlContext->SetDimensions(Rml::Vector2i(newWidth, newHeight));
    }
}

void ClientApp::ToggleFpsLock() noexcept {
    if (m_fpsLimit > 0) {
        m_fpsLimit = 0; // Unlock / Unlimited
    } else {
        m_fpsLimit = 240; // Default limit
    }

    auto& metrics = m_telemetryCollector.GetMetricsMutable();
    metrics.frame.fpsLimit = m_fpsLimit;
    m_telemetryHUD.Update(m_telemetryCollector.GetMetrics());

    std::cout << "[ClientApp] FPS Limit toggled: "
              << (m_fpsLimit > 0 ? (std::to_string(m_fpsLimit) + " FPS") : "UNLIMITED")
              << " [Press F3 or F1 to toggle]"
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

    m_telemetryHUD.UpdateNavigation(
        m_currentState.position.x, m_currentState.position.y, m_currentState.position.z,
        m_currentState.velocity.x, m_currentState.velocity.y, m_currentState.velocity.z,
        m_cameraPitch, m_cameraYaw,
        m_freeCamMode,
        m_freeCamSpeed
    );

    std::cout << "[ClientApp] Freecam / Fly Mode "
              << (m_freeCamMode ? "ENABLED [V/F4: toggle | WASD: fly | Space: up | Ctrl/C: down | Shift: boost | Scroll: speed | H/F5: home]"
                                : "DISABLED [Kinematic Gravity & Collision active]")
              << " | Current Pos: ("
              << m_currentState.position.x << ", "
              << m_currentState.position.y << ", "
              << m_currentState.position.z << ")"
              << std::endl;
}

void ClientApp::TeleportToMapCenter() noexcept {
    const float teleportZ = m_hasMapCenter
        ? (m_mapCenter.z * 2.0f + simulation::KinematicConfig::STAND_HALF_H + 15.0f)
        : (simulation::KinematicConfig::STAND_HALF_H + 5.0f);
    m_currentState.position = simulation::Vec3{0.0f, 0.0f, teleportZ};
    m_currentState.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
    m_previousState = m_currentState;
    m_accumulator = 0.0f;

    m_telemetryHUD.UpdateNavigation(
        m_currentState.position.x, m_currentState.position.y, m_currentState.position.z,
        m_currentState.velocity.x, m_currentState.velocity.y, m_currentState.velocity.z,
        m_cameraPitch, m_cameraYaw,
        m_freeCamMode,
        m_freeCamSpeed
    );

    std::cout << "[ClientApp] Teleported to: ("
              << m_currentState.position.x << ", "
              << m_currentState.position.y << ", "
              << m_currentState.position.z << ")"
              << std::endl;
}

void ClientApp::Run() noexcept {
    using Clock = std::chrono::steady_clock;
    auto prevTime = Clock::now();

    while (m_running) {
        const auto currentTime = Clock::now();
        const float frameTime  = std::chrono::duration<float>(currentTime - prevTime).count();
        prevTime = currentTime;

        const float frameTimeMs = frameTime * 1000.0f;
        m_telemetryCollector.PushFrameTime(frameTimeMs);

        float cpuDuration = 0.0f;
        {
            CpuScopeTimer cpuTimer(cpuDuration);

            // 1. Raw input sampling
            ProcessInput(frameTime);

            // 2. 128 Hz Monotonic Physics & Movement Step
            UpdateSimulation(frameTime);
        }

        // Update Network Metrics & Advance Remote Entity Interpolation Timeline (240 FPS)
        if (m_networkClient.IsConnected()) {
            m_telemetryCollector.UpdateNetwork(m_networkClient.GetConnection());
        }
        m_networkClient.GetRemoteEntityManager().AdvanceTime(frameTime);

        // Read GPU profiling timestamps from previous frame on this flight slot
        const float gpuTimeMs = m_gpuProfiler.GetTimeDifferenceMs(m_currentFrame, 0, 1);
        auto& metrics = m_telemetryCollector.GetMetricsMutable();
        metrics.frame.cpuTotalMs = cpuDuration;
        metrics.frame.gpuTotalMs = (gpuTimeMs > 0.0f) ? gpuTimeMs : 0.0f;
        metrics.frame.fpsLimit   = m_fpsLimit;

        // 3. Throttle visual HUD updates to 10 Hz (10 times per second / 100 ms interval)
        m_hudUpdateTimer += frameTime;
        if (m_hudUpdateTimer >= HUD_UPDATE_INTERVAL) {
            m_hudUpdateTimer = 0.0f;
            m_telemetryHUD.Update(m_telemetryCollector.GetMetrics());
            m_telemetryHUD.UpdateNavigation(
                m_currentState.position.x, m_currentState.position.y, m_currentState.position.z,
                m_currentState.velocity.x, m_currentState.velocity.y, m_currentState.velocity.z,
                m_cameraPitch, m_cameraYaw,
                m_freeCamMode,
                m_freeCamSpeed
            );
        }

        if (m_rmlContext) {
            m_rmlContext->Update();
        }

        // 4. Render interpolation: alpha = accumulator / TICK_DELTA
        const float renderAlpha = std::clamp(m_accumulator / simulation::TICK_DELTA, 0.0f, 1.0f);

        // 5. Render frame with Clustered Forward+ & 4x MSAA
        Render(renderAlpha);

        // 6. Microsecond-Accurate Frame Limiter (Zero VSync Latency)
        if (m_fpsLimit > 0) {
            const auto targetDuration = std::chrono::duration<double, std::milli>(1000.0 / static_cast<double>(m_fpsLimit));
            const auto targetEndTime  = currentTime + std::chrono::duration_cast<Clock::duration>(targetDuration);

            // Yield thread quantum while far from target (> 1.5 ms)
            while (Clock::now() + std::chrono::microseconds(1500) < targetEndTime) {
                std::this_thread::yield();
            }
            // Microsecond spinwait with CPU pause for precision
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

} // namespace client
