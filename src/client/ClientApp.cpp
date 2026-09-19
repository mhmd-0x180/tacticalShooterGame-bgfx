#include "ClientApp.hpp"

#include "core/GltfImporter.hpp"
#include "core/Logger.hpp"
#include "renderer/VulkanTextureUpload.hpp"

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

// Helper: Generates an expansive testing ground plane with visible grid lines, axes, and outer apron
void BuildTestingGroundGrid(
    std::vector<renderer::Vertex>& vertices,
    std::vector<uint32_t>& indices,
    std::vector<float>& rawPhysicsVerts,
    std::vector<uint32_t>& rawPhysicsIndices,
    float halfSize = 250.0f,
    float cellSize = 5.0f,
    float groundZ = 0.0f,
    float outerHalfSize = 1000.0f
) {
    auto addVisualQuad = [&](const renderer::Vertex& v0, const renderer::Vertex& v1,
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
    };

    auto addPhysicsQuad = [&](float x0, float y0, float x1, float y1, float z) {
        const uint32_t physBase = static_cast<uint32_t>(rawPhysicsVerts.size() / 3);
        const float qv[4][3] = {
            { x0, y0, z },
            { x1, y0, z },
            { x1, y1, z },
            { x0, y1, z }
        };
        for (const auto& p : qv) {
            rawPhysicsVerts.push_back(p[0]);
            rawPhysicsVerts.push_back(p[1]);
            rawPhysicsVerts.push_back(p[2]);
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

    const float lineThickness = 0.08f; // 8cm grid line

    for (int ix = 0; ix < numCells; ++ix) {
        const float x0 = startX + static_cast<float>(ix) * cellSize;
        const float x1 = x0 + cellSize;
        const bool isAxisY = (std::abs((x0 + x1) * 0.5f) < (cellSize * 0.5f));
        const bool isMajorX = (static_cast<int>(std::abs(std::round(x0))) % 25 == 0);

        for (int iy = 0; iy < numCells; ++iy) {
            const float y0 = startY + static_cast<float>(iy) * cellSize;
            const float y1 = y0 + cellSize;
            const bool isAxisX = (std::abs((y0 + y1) * 0.5f) < (cellSize * 0.5f));
            const bool isMajorY = (static_cast<int>(std::abs(std::round(y0))) % 25 == 0);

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
            addVisualQuad(
                renderer::Vertex{{bx0, by0, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, tileColor},
                renderer::Vertex{{bx1, by0, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, tileColor},
                renderer::Vertex{{bx1, by1, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, tileColor},
                renderer::Vertex{{bx0, by1, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, tileColor}
            );

            // North border line
            addVisualQuad(
                renderer::Vertex{{x0, by1, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, borderColor},
                renderer::Vertex{{x1, by1, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, borderColor},
                renderer::Vertex{{x1, y1,  groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, borderColor},
                renderer::Vertex{{x0, y1,  groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, borderColor}
            );

            // East border line
            addVisualQuad(
                renderer::Vertex{{bx1, y0, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, borderColor},
                renderer::Vertex{{x1,  y0, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, borderColor},
                renderer::Vertex{{x1,  by1,groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, borderColor},
                renderer::Vertex{{bx1, by1,groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, borderColor}
            );
        }
    }

    // Outer horizon apron (extending ground out to 60,000 x 60,000 units total span)
    const float outerSize = std::max(outerHalfSize, halfSize);
    if (outerSize > halfSize) {
        const uint32_t apronColor = renderer::PackRGBA(24, 27, 33);

        // North apron (+Y)
        addVisualQuad(
            renderer::Vertex{{-outerSize, halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, apronColor},
            renderer::Vertex{{ outerSize, halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, apronColor},
            renderer::Vertex{{ outerSize, outerSize, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, apronColor},
            renderer::Vertex{{-outerSize, outerSize, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, apronColor}
        );
        // South apron (-Y)
        addVisualQuad(
            renderer::Vertex{{-outerSize, -outerSize, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, apronColor},
            renderer::Vertex{{ outerSize, -outerSize, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, apronColor},
            renderer::Vertex{{ outerSize, -halfSize,  groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, apronColor},
            renderer::Vertex{{-outerSize, -halfSize,  groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, apronColor}
        );
        // West apron (-X)
        addVisualQuad(
            renderer::Vertex{{-outerSize, -halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, apronColor},
            renderer::Vertex{{-halfSize,  -halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, apronColor},
            renderer::Vertex{{-halfSize,   halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, apronColor},
            renderer::Vertex{{-outerSize,  halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, apronColor}
        );
        // East apron (+X)
        addVisualQuad(
            renderer::Vertex{{ halfSize,  -halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, apronColor},
            renderer::Vertex{{ outerSize, -halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, apronColor},
            renderer::Vertex{{ outerSize,  halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, apronColor},
            renderer::Vertex{{ halfSize,   halfSize, groundZ}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, apronColor}
        );
    }

    // Physical collision ground: clean, non-overlapping 2x2 grid covering the full 60,000 unit world
    // Completely eliminates coplanar triangle splitting overhead in Jolt Physics
    addPhysicsQuad(-outerSize, -outerSize, 0.0f, 0.0f, groundZ);
    addPhysicsQuad(0.0f, -outerSize, outerSize, 0.0f, groundZ);
    addPhysicsQuad(-outerSize, 0.0f, 0.0f, outerSize, groundZ);
    addPhysicsQuad(0.0f, 0.0f, outerSize, outerSize, groundZ);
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

    constexpr float halfW = 20.0f;
    constexpr float halfL = 20.0f;
    constexpr float height = 6.0f;

    const uint32_t floorColor   = renderer::PackRGBA(48, 52, 58);
    const uint32_t ceilingColor = renderer::PackRGBA(32, 35, 40);
    const uint32_t wallColorX   = renderer::PackRGBA(92, 98, 106);
    const uint32_t wallColorY   = renderer::PackRGBA(84, 90, 98);

    // Floor (z = 0, normal +Z)
    addQuad(
        renderer::Vertex{{-halfW, -halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, { 0.0f,  0.0f}, floorColor},
        renderer::Vertex{{ halfW, -halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, {10.0f,  0.0f}, floorColor},
        renderer::Vertex{{ halfW,  halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, {10.0f, 10.0f}, floorColor},
        renderer::Vertex{{-halfW,  halfL, 0.0f}, {0.0f, 0.0f, 1.0f}, { 0.0f, 10.0f}, floorColor}
    );

    // Ceiling (z = height, normal -Z)
    addQuad(
        renderer::Vertex{{-halfW,  halfL, height}, {0.0f, 0.0f, -1.0f}, { 0.0f,  0.0f}, ceilingColor},
        renderer::Vertex{{ halfW,  halfL, height}, {0.0f, 0.0f, -1.0f}, {10.0f,  0.0f}, ceilingColor},
        renderer::Vertex{{ halfW, -halfL, height}, {0.0f, 0.0f, -1.0f}, {10.0f, 10.0f}, ceilingColor},
        renderer::Vertex{{-halfW, -halfL, height}, {0.0f, 0.0f, -1.0f}, { 0.0f, 10.0f}, ceilingColor}
    );

    // 4 Enclosing Walls (Inward pointing normals)
    addQuad(
        renderer::Vertex{{-halfW, -halfL, 0.0f},   {0.0f, 1.0f, 0.0f}, { 0.0f, 0.0f}, wallColorY},
        renderer::Vertex{{ halfW, -halfL, 0.0f},   {0.0f, 1.0f, 0.0f}, {10.0f, 0.0f}, wallColorY},
        renderer::Vertex{{ halfW, -halfL, height}, {0.0f, 1.0f, 0.0f}, {10.0f, 3.0f}, wallColorY},
        renderer::Vertex{{-halfW, -halfL, height}, {0.0f, 1.0f, 0.0f}, { 0.0f, 3.0f}, wallColorY}
    );

    addQuad(
        renderer::Vertex{{ halfW, halfL, 0.0f},   {0.0f, -1.0f, 0.0f}, { 0.0f, 0.0f}, wallColorY},
        renderer::Vertex{{-halfW, halfL, 0.0f},   {0.0f, -1.0f, 0.0f}, {10.0f, 0.0f}, wallColorY},
        renderer::Vertex{{-halfW, halfL, height}, {0.0f, -1.0f, 0.0f}, {10.0f, 3.0f}, wallColorY},
        renderer::Vertex{{ halfW, halfL, height}, {0.0f, -1.0f, 0.0f}, { 0.0f, 3.0f}, wallColorY}
    );

    addQuad(
        renderer::Vertex{{-halfW,  halfL, 0.0f},   {1.0f, 0.0f, 0.0f}, { 0.0f, 0.0f}, wallColorX},
        renderer::Vertex{{-halfW, -halfL, 0.0f},   {1.0f, 0.0f, 0.0f}, {10.0f, 0.0f}, wallColorX},
        renderer::Vertex{{-halfW, -halfL, height}, {1.0f, 0.0f, 0.0f}, {10.0f, 3.0f}, wallColorX},
        renderer::Vertex{{-halfW,  halfL, height}, {1.0f, 0.0f, 0.0f}, { 0.0f, 3.0f}, wallColorX}
    );

    addQuad(
        renderer::Vertex{{halfW, -halfL, 0.0f},   {-1.0f, 0.0f, 0.0f}, { 0.0f, 0.0f}, wallColorX},
        renderer::Vertex{{halfW,  halfL, 0.0f},   {-1.0f, 0.0f, 0.0f}, {10.0f, 0.0f}, wallColorX},
        renderer::Vertex{{halfW,  halfL, height}, {-1.0f, 0.0f, 0.0f}, {10.0f, 3.0f}, wallColorX},
        renderer::Vertex{{halfW, -halfL, height}, {-1.0f, 0.0f, 0.0f}, { 0.0f, 3.0f}, wallColorX}
    );

    // 3 Tactical Obstacles (in meters)
    addBox(-6.0f, -4.0f, -5.0f, -3.0f, 0.0f, 1.80f, renderer::PackRGBA(210, 120, 40));
    addBox( 4.0f,  6.0f,  3.0f,  5.0f, 0.0f, 1.80f, renderer::PackRGBA(40, 140, 210));
    addBox(-1.5f,  1.5f,  4.0f,  7.0f, 0.0f, 2.40f, renderer::PackRGBA(120, 128, 138));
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

    // 5c. Initialize Immediate-Mode 3D Debug Line Renderer (Hitscan & Hitbox Visualizer)
    if (!m_debugLinePass.Initialize(
            m_vulkanContext.GetDevice(),
            m_vulkanContext.GetAllocator(),
            m_forwardRenderer.GetRenderPass().GetRenderPass(),
            VK_SAMPLE_COUNT_4_BIT)) {
        LOG_WARN(core::LogCategory::Render, "ClientApp: Failed to initialize DebugLinePass");
    }

    // 5d. Initialize Local Weapon Feedback Subsystem (Vandal / Phantom Prediction, Decals & Visuals)
    m_weaponFeedback.SetViewModelRenderer(&m_viewModelRenderer);
    m_weaponFeedback.SetDebugLinePass(&m_debugLinePass);
    m_weaponFeedback.SetHudOverlay(&m_hudOverlay);
    m_weaponFeedback.SetCollisionWorld(&m_collisionWorld);
    m_weaponFeedback.Initialize(simulation::CreateInitialWeaponState(m_currentWeapon));

    // 6. Build Geometry and Synchronize Physics & Visual Colliders

    // Helper: Finds model file across all common runtime search paths and mirrors to local if needed
    auto resolveAndMirrorMap = [](const std::string& filename) -> std::string {
        const std::string searchPaths[] = {
            "assets/maps/" + filename,
            "bin/assets/maps/" + filename,
            "../assets/maps/" + filename,
            "../../assets/maps/" + filename,
            "../../../assets/maps/" + filename,
            filename
        };
        for (const auto& sp : searchPaths) {
            if (std::filesystem::exists(sp)) {
                // Ensure mirrored to local assets/maps if directory exists
                if (std::filesystem::exists("assets/maps")) {
                    std::string localDst = "assets/maps/" + filename;
                    if (!std::filesystem::exists(localDst)) {
                        std::error_code ec;
                        std::filesystem::copy_file(sp, localDst, std::filesystem::copy_options::overwrite_existing, ec);
                    }
                }
                return sp;
            }
        }
        return "";
    };

    struct MapLoadState {
        std::string filename;
        std::string resolvedPath;
        core::ImportedModel model;
        float rawMinX{1e9f}, rawMinY{1e9f}, rawMinZ{1e9f};
        float rawMaxX{-1e9f}, rawMaxY{-1e9f}, rawMaxZ{-1e9f};
        float rawSpanX{0.0f}, rawSpanY{0.0f}, rawSpanZ{0.0f};
        float scaleFactor{1.0f};
        float scaledSpanX{0.0f}, scaledSpanY{0.0f}, scaledSpanZ{0.0f};
        float worldOffsetX{0.0f}, worldOffsetY{0.0f};
        float groundZ{0.0f};
        bool  loaded{false};
        bool  hasColors{false};
    };

    MapLoadState mapTest{"testMap.glb", "", {}, 1e9f, 1e9f, 1e9f, -1e9f, -1e9f, -1e9f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false, false};
    MapLoadState mapIndustrial{"industrialZone.glb", "", {}, 1e9f, 1e9f, 1e9f, -1e9f, -1e9f, -1e9f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false, false};

    auto importMapAsset = [&](MapLoadState& state) {
        state.resolvedPath = resolveAndMirrorMap(state.filename);
        if (state.resolvedPath.empty()) {
            LOG_WARN(core::LogCategory::Resource, "ClientApp: Map file '{}' not found in search paths", state.filename);
            return;
        }

        state.model = core::ImportGltfModel(state.resolvedPath);
        if (!state.model.success || state.model.submeshes.empty()) {
            LOG_ERROR(core::LogCategory::Resource, "ClientApp: Failed to import map '{}': {}", state.resolvedPath, state.model.errorMessage);
            return;
        }

        for (const auto& sub : state.model.submeshes) {
            for (const auto& v : sub.vertices) {
                state.rawMinX = std::min(state.rawMinX, v.pos[0]);
                state.rawMinY = std::min(state.rawMinY, v.pos[1]);
                state.rawMinZ = std::min(state.rawMinZ, v.pos[2]);
                state.rawMaxX = std::max(state.rawMaxX, v.pos[0]);
                state.rawMaxY = std::max(state.rawMaxY, v.pos[1]);
                state.rawMaxZ = std::max(state.rawMaxZ, v.pos[2]);
                if (v.color != 0xFFFFFFFFu && v.color != 0) {
                    state.hasColors = true;
                }
            }
        }

        state.rawSpanX = state.rawMaxX - state.rawMinX;
        state.rawSpanY = state.rawMaxY - state.rawMinY;
        state.rawSpanZ = state.rawMaxZ - state.rawMinZ;

        // Pure 1:1 Metric Map Import: Maps are authored in glTF standard meters.
        state.scaleFactor = 1.0f;
        // Ground alignment: if buildings have floor at Z=0, clamp subterranean collision bounds
        state.groundZ = (state.rawMinZ < -0.1f) ? 0.0f : state.rawMinZ;

        state.scaledSpanX = state.rawSpanX * state.scaleFactor;
        state.scaledSpanY = state.rawSpanY * state.scaleFactor;
        state.scaledSpanZ = state.rawSpanZ * state.scaleFactor;
        state.loaded = true;

        LOG_INFO(
            core::LogCategory::Resource,
            "ClientApp: Imported map '{}' ({} submeshes, dimensions: {:.2f}m x {:.2f}m x {:.2f}m at 1:1 metric scale)",
            state.filename, state.model.submeshes.size(), state.scaledSpanX, state.scaledSpanY, state.scaledSpanZ
        );
    };

    importMapAsset(mapTest);
    importMapAsset(mapIndustrial);

    // Position maps side-by-side along X-axis with a 20-meter tactical avenue
    constexpr float MAP_SEPARATION_GAP = 20.0f; // 20 meters
    if (mapTest.loaded && mapIndustrial.loaded) {
        mapTest.worldOffsetX       = -(mapTest.scaledSpanX * 0.5f + MAP_SEPARATION_GAP * 0.5f);
        mapTest.worldOffsetY       = 0.0f;
        mapIndustrial.worldOffsetX = +(mapIndustrial.scaledSpanX * 0.5f + MAP_SEPARATION_GAP * 0.5f);
        mapIndustrial.worldOffsetY = 0.0f;
    } else if (mapTest.loaded) {
        mapTest.worldOffsetX = 0.0f;
        mapTest.worldOffsetY = 0.0f;
    } else if (mapIndustrial.loaded) {
        mapIndustrial.worldOffsetX = 0.0f;
        mapIndustrial.worldOffsetY = 0.0f;
    }

    std::vector<float> physicsVerts;
    std::vector<uint32_t> physicsIndices;

    auto buildMapSubmeshes = [&](const MapLoadState& state) {
        if (!state.loaded) return;

        const float centerRawX = (state.rawMinX + state.rawMaxX) * 0.5f;
        const float centerRawY = (state.rawMinY + state.rawMaxY) * 0.5f;

        for (const auto& submesh : state.model.submeshes) {
            if (submesh.vertices.empty() || submesh.indices.empty()) continue;

            const uint32_t physBase = static_cast<uint32_t>(physicsVerts.size() / 3);
            std::vector<renderer::Vertex> submeshVerts;
            submeshVerts.reserve(submesh.vertices.size());

            for (const auto& v : submesh.vertices) {
                renderer::Vertex rv{};
                rv.pos[0]    = (v.pos[0] - centerRawX) * state.scaleFactor + state.worldOffsetX;
                rv.pos[1]    = (v.pos[1] - centerRawY) * state.scaleFactor + state.worldOffsetY;
                rv.pos[2]    = std::max(0.0f, (v.pos[2] - state.groundZ) * state.scaleFactor);
                rv.normal[0] = v.normal[0];
                rv.normal[1] = v.normal[1];
                rv.normal[2] = v.normal[2];
                rv.uv[0]     = v.uv[0];
                rv.uv[1]     = v.uv[1];
                rv.uv2[0]    = v.uv2[0];
                rv.uv2[1]    = v.uv2[1];

                uint32_t c = v.color;
                // For untextured geometry without vertex colors and without normal maps, apply procedural floor/roof/wall shading
                if (submesh.texturePixels.empty() && submesh.normalTexturePixels.empty() && (c == 0xFFFFFFFFu || c == 0)) {
                    const float nz = v.normal[2];
                    const float ny = v.normal[1];
                    const float nx = v.normal[0];

                    if (nz > 0.6f) {
                        const int tile = (static_cast<int>(std::floor(rv.pos[0] / 2.0f)) +
                                          static_cast<int>(std::floor(rv.pos[1] / 2.0f))) & 1;
                        c = tile ? renderer::PackRGBA(75, 80, 88) : renderer::PackRGBA(65, 70, 78);
                    } else if (nz < -0.6f) {
                        c = renderer::PackRGBA(40, 44, 50);
                    } else if (std::abs(ny) > std::abs(nx)) {
                        const uint8_t s = (ny > 0.0f) ? 140 : 120;
                        c = renderer::PackRGBA(s + 15, s - 10, s - 15);
                    } else {
                        const uint8_t s = (nx > 0.0f) ? 130 : 110;
                        c = renderer::PackRGBA(s - 10, s, s + 15);
                    }
                }
                rv.color = c;
                submeshVerts.push_back(rv);

                physicsVerts.push_back(rv.pos[0]);
                physicsVerts.push_back(rv.pos[1]);
                physicsVerts.push_back(rv.pos[2]);
            }

            for (uint32_t idx : submesh.indices) {
                physicsIndices.push_back(physBase + idx);
            }

            MapSubmeshRender renderSub{};
            renderSub.mesh.Upload(
                m_vulkanContext.GetAllocator(),
                m_vulkanContext.GetDevice(),
                m_vulkanContext.GetGraphicsQueue(),
                m_commandPool,
                submeshVerts.data(),
                submeshVerts.size(),
                submesh.indices.data(),
                submesh.indices.size()
            );

            VkImageView albedoView = m_forwardRenderer.GetDefaultWhiteImageView();
            if (!submesh.texturePixels.empty()) {
                if (renderer::UploadTextureRGBA8(
                        m_vulkanContext.GetDevice(),
                        m_vulkanContext.GetAllocator(),
                        m_commandPool,
                        m_vulkanContext.GetGraphicsQueue(),
                        submesh.texturePixels.data(),
                        submesh.textureWidth,
                        submesh.textureHeight,
                        renderSub.textureImage,
                        renderSub.textureAllocation,
                        renderSub.textureView)) {
                    albedoView = renderSub.textureView;
                }
            }

            VkImageView normView = m_forwardRenderer.GetDefaultFlatNormalImageView();
            if (!submesh.normalTexturePixels.empty()) {
                if (renderer::UploadTextureRGBA8(
                        m_vulkanContext.GetDevice(),
                        m_vulkanContext.GetAllocator(),
                        m_commandPool,
                        m_vulkanContext.GetGraphicsQueue(),
                        submesh.normalTexturePixels.data(),
                        submesh.normalTextureWidth,
                        submesh.normalTextureHeight,
                        renderSub.normalImage,
                        renderSub.normalAllocation,
                        renderSub.normalView)) {
                    normView = renderSub.normalView;
                }
            }

            if (albedoView != m_forwardRenderer.GetDefaultWhiteImageView() ||
                normView != m_forwardRenderer.GetDefaultFlatNormalImageView()) {
                renderSub.descriptorSet = renderer::CreateMaterialDescriptorSet(
                    m_vulkanContext.GetDevice(),
                    m_forwardRenderer.GetDescriptorPool(),
                    m_forwardRenderer.GetMaterialDescriptorSetLayout(),
                    albedoView,
                    normView,
                    m_forwardRenderer.GetMaterialSampler()
                );
            } else {
                renderSub.descriptorSet = m_forwardRenderer.GetDefaultWhiteDescriptorSet();
            }

            m_mapSubmeshes.push_back(std::move(renderSub));
        }
    };

    buildMapSubmeshes(mapTest);
    buildMapSubmeshes(mapIndustrial);

    m_hasTestMap       = mapTest.loaded;
    m_hasIndustrialMap = mapIndustrial.loaded;
    if (m_hasTestMap) {
        m_testMapCenter = simulation::Vec3{mapTest.worldOffsetX, mapTest.worldOffsetY, mapTest.scaledSpanZ * 0.5f};
    }
    if (m_hasIndustrialMap) {
        m_industrialCenter = simulation::Vec3{mapIndustrial.worldOffsetX, mapIndustrial.worldOffsetY, mapIndustrial.scaledSpanZ * 0.5f};
    }

    if (mapTest.loaded || mapIndustrial.loaded) {
        float maxSpanY = 0.0f;
        float maxHeight = 0.0f;

        if (mapTest.loaded && mapIndustrial.loaded) {
            maxSpanY  = std::max(mapTest.scaledSpanY, mapIndustrial.scaledSpanY);
            maxHeight = std::max(mapTest.scaledSpanZ, mapIndustrial.scaledSpanZ);
            m_mapCenter = simulation::Vec3{0.0f, 0.0f, maxHeight * 0.4f};
            m_mapHalfSpanY = maxSpanY * 0.5f;
        } else if (mapTest.loaded) {
            maxSpanY  = mapTest.scaledSpanY;
            maxHeight = mapTest.scaledSpanZ;
            m_mapCenter = simulation::Vec3{0.0f, 0.0f, maxHeight * 0.5f};
            m_mapHalfSpanY = mapTest.scaledSpanY * 0.5f;
        } else {
            maxSpanY  = mapIndustrial.scaledSpanY;
            maxHeight = mapIndustrial.scaledSpanZ;
            m_mapCenter = simulation::Vec3{0.0f, 0.0f, maxHeight * 0.5f};
            m_mapHalfSpanY = mapIndustrial.scaledSpanY * 0.5f;
        }
        m_hasMapCenter = true;

        LOG_INFO(
            core::LogCategory::Resource,
            "ClientApp: Dual map layout assembled with {} rendered submeshes. TestMap: [{}], IndustrialZone: [{}]. Combined HalfSpanY: {:.0f}, MaxHeight: {:.0f}",
            m_mapSubmeshes.size(),
            mapTest.loaded ? "LOADED" : "NOT FOUND",
            mapIndustrial.loaded ? "LOADED" : "NOT FOUND",
            m_mapHalfSpanY, maxHeight
        );
    } else {
        LOG_INFO(core::LogCategory::Resource, "ClientApp: No map files found, loading fallback greybox arena");
        std::vector<renderer::Vertex> arenaVisualVerts;
        std::vector<uint32_t> arenaVisualIndices;
        BuildArenaGeometry(arenaVisualVerts, arenaVisualIndices, physicsVerts, physicsIndices);
        MapSubmeshRender fallbackArena{};
        fallbackArena.mesh.Upload(
            m_vulkanContext.GetAllocator(),
            m_vulkanContext.GetDevice(),
            m_vulkanContext.GetGraphicsQueue(),
            m_commandPool,
            arenaVisualVerts.data(),
            arenaVisualVerts.size(),
            arenaVisualIndices.data(),
            arenaVisualIndices.size()
        );
        fallbackArena.descriptorSet = m_forwardRenderer.GetDefaultWhiteDescriptorSet();
        m_mapSubmeshes.push_back(std::move(fallbackArena));
    }

    // Always append the expansive testing ground with grid lines underneath (spanning 2,000 x 2,000 meters at Z = 0)
    std::vector<renderer::Vertex> gridVisualVerts;
    std::vector<uint32_t> gridVisualIndices;
    BuildTestingGroundGrid(gridVisualVerts, gridVisualIndices, physicsVerts, physicsIndices, 250.0f, 5.0f, 0.0f, 1000.0f);

    m_groundGridMesh.Upload(
        m_vulkanContext.GetAllocator(),
        m_vulkanContext.GetDevice(),
        m_vulkanContext.GetGraphicsQueue(),
        m_commandPool,
        gridVisualVerts.data(),
        gridVisualVerts.size(),
        gridVisualIndices.data(),
        gridVisualIndices.size()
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
                gv.uv2[0]    = v.uv2[0];
                gv.uv2[1]    = v.uv2[1];

                // Pure white vertex color modulates 100% with hardware-sampled diffuse texture
                gv.color     = renderer::PackRGBA(255, 255, 255, 255);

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

            // Upload embedded texture (or fallback to default white)
            if (!gunData.texturePixels.empty()) {
                if (renderer::UploadTextureRGBA8(
                        m_vulkanContext.GetDevice(),
                        m_vulkanContext.GetAllocator(),
                        m_commandPool,
                        m_vulkanContext.GetGraphicsQueue(),
                        gunData.texturePixels.data(),
                        gunData.textureWidth,
                        gunData.textureHeight,
                        m_weaponTextureImage,
                        m_weaponTextureAllocation,
                        m_weaponTextureView)) {

                    m_weaponDescriptorSet = renderer::CreateMaterialDescriptorSet(
                        m_vulkanContext.GetDevice(),
                        m_forwardRenderer.GetDescriptorPool(),
                        m_forwardRenderer.GetMaterialDescriptorSetLayout(),
                        m_weaponTextureView,
                        m_forwardRenderer.GetMaterialSampler()
                    );
                    m_viewModelRenderer.SetMaterialDescriptorSet(m_weaponDescriptorSet);
                    LOG_INFO(
                        core::LogCategory::Resource,
                        "ClientApp: Uploaded weapon texture ({}x{} RGBA8, descriptorSet: {})",
                        gunData.textureWidth, gunData.textureHeight, (void*)m_weaponDescriptorSet
                    );
                } else {
                    LOG_ERROR(core::LogCategory::Resource, "ClientApp: Failed to upload weapon texture to GPU");
                    m_viewModelRenderer.SetMaterialDescriptorSet(m_forwardRenderer.GetDefaultWhiteDescriptorSet());
                }
            } else {
                LOG_INFO(core::LogCategory::Resource, "ClientApp: Weapon has no embedded texture, using default white texture");
                m_viewModelRenderer.SetMaterialDescriptorSet(m_forwardRenderer.GetDefaultWhiteDescriptorSet());
            }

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

    // 6d. Load Character Model for Remote Entity / Bot Rendering (character.glb)
    {
        const std::vector<std::string> candidateCharPaths = {
            "assets/models/character.glb",
            "bin/assets/models/character.glb",
            "../assets/models/character.glb",
            "../../assets/models/character.glb",
            "../../../assets/models/character.glb"
        };
        std::string charPath;
        for (const auto& p : candidateCharPaths) {
            if (std::filesystem::exists(p)) {
                charPath = p;
                break;
            }
        }

        if (!charPath.empty()) {
            core::ImportedMesh charData = core::ImportGltfMeshAll(charPath);
            if (charData.success && !charData.vertices.empty()) {
                // Compute bounding box
                float cMinX = 1e9f, cMinY = 1e9f, cMinZ = 1e9f;
                float cMaxX = -1e9f, cMaxY = -1e9f, cMaxZ = -1e9f;
                for (const auto& v : charData.vertices) {
                    cMinX = std::min(cMinX, v.pos[0]);
                    cMinY = std::min(cMinY, v.pos[1]);
                    cMinZ = std::min(cMinZ, v.pos[2]);
                    cMaxX = std::max(cMaxX, v.pos[0]);
                    cMaxY = std::max(cMaxY, v.pos[1]);
                    cMaxZ = std::max(cMaxZ, v.pos[2]);
                }

                const float charSpanZ = cMaxZ - cMinZ;

                // Scale to 1.80m total height (standing human) using vertical height (charSpanZ)
                constexpr float TARGET_CHAR_HEIGHT = 1.80f;
                const float charScale = (charSpanZ > 0.0001f) ? (TARGET_CHAR_HEIGHT / charSpanZ) : 1.0f;

                const float centerX = (cMinX + cMaxX) * 0.5f;
                const float centerY = (cMinY + cMaxY) * 0.5f;

                std::vector<renderer::Vertex> charVerts;
                charVerts.reserve(charData.vertices.size());

                for (const auto& v : charData.vertices) {
                    renderer::Vertex cv{};
                    // Center on XY, keep feet at Z=0 (floor-anchored)
                    cv.pos[0]    = (v.pos[0] - centerX) * charScale;
                    cv.pos[1]    = (v.pos[1] - centerY) * charScale;
                    cv.pos[2]    = (v.pos[2] - cMinZ) * charScale;
                    cv.normal[0] = v.normal[0];
                    cv.normal[1] = v.normal[1];
                    cv.normal[2] = v.normal[2];
                    cv.uv[0]     = v.uv[0];
                    cv.uv[1]     = v.uv[1];
                    cv.uv2[0]    = v.uv2[0];
                    cv.uv2[1]    = v.uv2[1];
                    cv.color     = (v.color != 0xFFFFFFFFu && v.color != 0) ? v.color : renderer::PackRGBA(200, 200, 200, 255);
                    charVerts.push_back(cv);
                }

                m_characterMesh.Upload(
                    m_vulkanContext.GetAllocator(),
                    m_vulkanContext.GetDevice(),
                    m_vulkanContext.GetGraphicsQueue(),
                    m_commandPool,
                    charVerts.data(),
                    charVerts.size(),
                    charData.indices.data(),
                    charData.indices.size()
                );

                // Upload character texture if embedded
                if (!charData.texturePixels.empty()) {
                    if (renderer::UploadTextureRGBA8(
                            m_vulkanContext.GetDevice(),
                            m_vulkanContext.GetAllocator(),
                            m_commandPool,
                            m_vulkanContext.GetGraphicsQueue(),
                            charData.texturePixels.data(),
                            charData.textureWidth,
                            charData.textureHeight,
                            m_characterTextureImage,
                            m_characterTextureAllocation,
                            m_characterTextureView)) {
                        m_characterDescriptorSet = renderer::CreateMaterialDescriptorSet(
                            m_vulkanContext.GetDevice(),
                            m_forwardRenderer.GetDescriptorPool(),
                            m_forwardRenderer.GetMaterialDescriptorSetLayout(),
                            m_characterTextureView,
                            m_forwardRenderer.GetMaterialSampler()
                        );
                        LOG_INFO(core::LogCategory::Resource,
                            "ClientApp: Uploaded character texture ({}x{} RGBA8)",
                            charData.textureWidth, charData.textureHeight);
                    } else {
                        m_characterDescriptorSet = m_forwardRenderer.GetDefaultWhiteDescriptorSet();
                    }
                } else {
                    m_characterDescriptorSet = m_forwardRenderer.GetDefaultWhiteDescriptorSet();
                }

                LOG_INFO(core::LogCategory::Resource,
                    "ClientApp: Loaded character model '{}' ({} verts, {} indices, scale: {:.4f})",
                    charPath, charVerts.size(), charData.indices.size(), charScale);
            } else {
                LOG_ERROR(core::LogCategory::Resource, "ClientApp: Failed to parse character model '{}': {}", charPath, charData.errorMessage);
            }
        } else {
            LOG_WARN(core::LogCategory::Resource, "ClientApp: Character model not found");
        }
    }

    // 7. Initial Player State Setup
    // Central arena ground spawn facing North (+Y)
    m_currentState.position = simulation::Vec3{0.0f, -5.0f, simulation::KinematicConfig::STAND_HALF_H + 0.1f};
    m_cameraPitch = 0.0f;
    m_cameraYaw   = 90.0f;  // Face North (+Y)
    m_freeCamMode = false;  // Standard ground walk mode active
    m_currentState.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
    m_currentState.health   = 100;
    m_currentState.armor    = 100;
    m_currentState.onGround = true;
    m_previousState         = m_currentState;
    m_duckAmount            = 0.0f;

    // 8. Dynamic Clustered Point Lights (Sunlight + Center Core + Player Flashlight in metric units)
    m_sceneLights.clear();
    if (m_hasMapCenter) {
        // High sunlight spanning both maps
        m_sceneLights.push_back(renderer::PointLight{
            simulation::Vec3{m_mapCenter.x, m_mapCenter.y, m_mapCenter.z + 100.0f},
            500.0f,
            simulation::Vec3{1.0f, 0.98f, 0.92f},
            14.0f
        });
        if (m_hasTestMap) {
            m_sceneLights.push_back(renderer::PointLight{
                simulation::Vec3{m_testMapCenter.x, m_testMapCenter.y, m_testMapCenter.z + 15.0f},
                60.0f,
                simulation::Vec3{0.88f, 0.92f, 1.0f},
                8.0f
            });
        }
        if (m_hasIndustrialMap) {
            m_sceneLights.push_back(renderer::PointLight{
                simulation::Vec3{m_industrialCenter.x, m_industrialCenter.y, m_industrialCenter.z + 20.0f},
                80.0f,
                simulation::Vec3{1.0f, 0.92f, 0.82f}, // Warm industrial amber tone
                9.0f
            });
        }
        // Central connecting plaza light
        m_sceneLights.push_back(renderer::PointLight{
            simulation::Vec3{0.0f, 0.0f, 10.0f},
            50.0f,
            simulation::Vec3{0.95f, 0.95f, 1.0f},
            7.0f
        });
    } else {
        m_sceneLights.push_back(renderer::PointLight{
            simulation::Vec3{0.0f, 0.0f, 10.0f}, 40.0f, simulation::Vec3{0.9f, 0.95f, 1.0f}, 4.0f
        });
    }
    // Dynamic Headlight anchored to camera position
    m_sceneLights.push_back(renderer::PointLight{
        m_currentState.position,
        35.0f,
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
            m_consoleOverlay.Init(m_rmlContext, m_window, "assets/ui/console.rml");
            m_menuSystem.Init(m_rmlContext, m_window);
            m_hudOverlay.Init(m_rmlContext, "assets/ui/hud.rml");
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

    // 1. Close all RmlUi documents before destroying the context
    m_hudOverlay.Shutdown();
    m_consoleOverlay.Shutdown();
    m_menuSystem.Shutdown();
    m_telemetryHUD.Shutdown();

    // 2. Remove the RmlUi context and shutdown RmlUi subsystems
    if (m_rmlContext) {
        Rml::RemoveContext(m_rmlContext->GetName());
        m_rmlContext = nullptr;
    }
    m_rmlRenderInterface.Shutdown();
    Rml::Shutdown();

    // 3. Shutdown GPU Profiler
    m_gpuProfiler.Shutdown();

    // 4. Destroy Meshes, Textures, and Weapon Assets
    for (auto& sub : m_mapSubmeshes) {
        sub.mesh.Destroy();
        if (sub.textureView != VK_NULL_HANDLE) {
            vkDestroyImageView(m_vulkanContext.GetDevice(), sub.textureView, nullptr);
            sub.textureView = VK_NULL_HANDLE;
        }
        if (sub.textureImage != VK_NULL_HANDLE) {
            vmaDestroyImage(m_vulkanContext.GetAllocator(), sub.textureImage, sub.textureAllocation);
            sub.textureImage = VK_NULL_HANDLE;
            sub.textureAllocation = VK_NULL_HANDLE;
        }
        if (sub.normalView != VK_NULL_HANDLE) {
            vkDestroyImageView(m_vulkanContext.GetDevice(), sub.normalView, nullptr);
            sub.normalView = VK_NULL_HANDLE;
        }
        if (sub.normalImage != VK_NULL_HANDLE) {
            vmaDestroyImage(m_vulkanContext.GetAllocator(), sub.normalImage, sub.normalAllocation);
            sub.normalImage = VK_NULL_HANDLE;
            sub.normalAllocation = VK_NULL_HANDLE;
        }
    }
    m_mapSubmeshes.clear();
    m_groundGridMesh.Destroy();
    m_arenaMesh.Destroy();
    m_weaponMesh.Destroy();
    m_characterMesh.Destroy();
    if (m_characterTextureView != VK_NULL_HANDLE) {
        vkDestroyImageView(m_vulkanContext.GetDevice(), m_characterTextureView, nullptr);
        m_characterTextureView = VK_NULL_HANDLE;
    }
    if (m_characterTextureImage != VK_NULL_HANDLE) {
        vmaDestroyImage(m_vulkanContext.GetAllocator(), m_characterTextureImage, m_characterTextureAllocation);
        m_characterTextureImage = VK_NULL_HANDLE;
        m_characterTextureAllocation = VK_NULL_HANDLE;
    }
    m_characterDescriptorSet = VK_NULL_HANDLE;
    if (m_weaponTextureView != VK_NULL_HANDLE) {
        vkDestroyImageView(m_vulkanContext.GetDevice(), m_weaponTextureView, nullptr);
        m_weaponTextureView = VK_NULL_HANDLE;
    }
    if (m_weaponTextureImage != VK_NULL_HANDLE) {
        vmaDestroyImage(m_vulkanContext.GetAllocator(), m_weaponTextureImage, m_weaponTextureAllocation);
        m_weaponTextureImage = VK_NULL_HANDLE;
        m_weaponTextureAllocation = VK_NULL_HANDLE;
    }
    m_weaponDescriptorSet = VK_NULL_HANDLE;

    // 5. Shutdown Render Passes
    m_viewModelRenderer.Shutdown();
    m_debugLinePass.Shutdown();
    m_forwardRenderer.Shutdown();

    // 6. Physics, Network, and Vulkan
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

    // 1. Process OS window events — route through console overlay first.
    //    If the overlay consumes an event (console is open or toggle key),
    //    skip all gameplay processing for that event.
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            m_running = false;
            break;
        }

        // Always let the overlay see the event first
        const bool consumed = m_consoleOverlay.ProcessEvent(event);
        if (consumed) continue;

        // Route through settings menu shell
        const bool menuConsumed = m_menuSystem.ProcessEvent(event);
        if (m_menuSystem.ShouldQuit()) {
            m_running = false;
            break;
        }
        if (menuConsumed) continue;

        switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                m_running = false;
                break;
            case SDL_EVENT_KEY_DOWN:
                if (!event.key.repeat && (event.key.key == SDLK_F3 || event.key.key == SDLK_F1)) {
                    ToggleFpsLock();
                } else if (!event.key.repeat && (event.key.key == SDLK_V || event.key.key == SDLK_F4)) {
                    ToggleFreeCam();
                } else if (!event.key.repeat && (event.key.key == SDLK_H || event.key.key == SDLK_F5)) {
                    TeleportToMapCenter();
                } else if (!event.key.repeat && !m_consoleOverlay.IsOpen() && !m_menuSystem.IsOpen()) {
                    if (event.key.key == SDLK_SPACE)                             m_latchedButtons |= simulation::ButtonFlags::JUMP;
                    if (event.key.key == SDLK_R)                                 m_latchedButtons |= simulation::ButtonFlags::RELOAD;
                    if (event.key.key == SDLK_E)                                 m_latchedButtons |= simulation::ButtonFlags::USE;
                    if (event.key.key == SDLK_LCTRL || event.key.key == SDLK_RCTRL)   m_latchedButtons |= simulation::ButtonFlags::DUCK;
                    if (event.key.key == SDLK_LSHIFT || event.key.key == SDLK_RSHIFT) m_latchedButtons |= simulation::ButtonFlags::WALK;
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (!m_consoleOverlay.IsOpen() && !m_menuSystem.IsOpen()) {
                    if (event.button.button == SDL_BUTTON_LEFT)  m_latchedButtons |= simulation::ButtonFlags::ATTACK;
                    if (event.button.button == SDL_BUTTON_RIGHT) m_latchedButtons |= simulation::ButtonFlags::SECONDARY;
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (m_freeCamMode) {
                    if (event.wheel.y > 0) {
                        m_freeCamSpeed = std::min(m_freeCamSpeed * 1.3f, 300.0f);
                    } else if (event.wheel.y < 0) {
                        m_freeCamSpeed = std::max(m_freeCamSpeed * 0.77f, 1.0f);
                    }
                    m_telemetryHUD.UpdateNavigation(
                        m_currentState.position.x, m_currentState.position.y, m_currentState.position.z,
                        m_currentState.velocity.x, m_currentState.velocity.y, m_currentState.velocity.z,
                        m_cameraPitch, m_cameraYaw,
                        m_freeCamMode,
                        m_freeCamSpeed
                    );
                    std::cout << "[ClientApp] FreeCam Speed: " << static_cast<int>(m_freeCamSpeed) << " m/s" << std::endl;
                }
                break;
            default:
                break;
        }
    }

    if (m_menuSystem.ShouldQuit()) {
        m_running = false;
        return;
    }

    // 2. Sample raw hardware mouse delta
    //    Consume the delta every frame to avoid "snap" on console close,
    //    but only apply it to the camera when the console is closed.
    float mouseX = 0.0f, mouseY = 0.0f;
    SDL_GetRelativeMouseState(&mouseX, &mouseY);

    if (!m_consoleOverlay.IsOpen() && !m_menuSystem.IsOpen()) {
        m_cameraYaw   -= mouseX * m_mouseSensitivity;
        m_cameraPitch -= mouseY * m_mouseSensitivity;

        // Pitch clamped strictly to [-89, +89] degrees
        m_cameraPitch = std::clamp(m_cameraPitch, -89.0f, 89.0f);

        // Yaw wrapped to [0, 360)
        while (m_cameraYaw >= 360.0f) m_cameraYaw -= 360.0f;
        while (m_cameraYaw <  0.0f)   m_cameraYaw += 360.0f;
    } else {
        mouseX = 0.0f;
        mouseY = 0.0f;
    }

    // Update procedural viewmodel inertia, sway, and walking bobbing
    const float speed2D = std::sqrt(
        m_currentState.velocity.x * m_currentState.velocity.x +
        m_currentState.velocity.y * m_currentState.velocity.y
    );
    m_viewModelRenderer.Update(mouseX, mouseY, speed2D, dt);
}

void ClientApp::UpdateSimulation(float frameTime) noexcept {
    // Poll incoming snapshots and connection callbacks from authoritative server
    m_networkClient.PollIncomingPackets();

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
            if (keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL]) moveDir = moveDir - worldUp;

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
        // 1. Sample keyboard state for WASD and tactical modifiers for this 128 Hz tick
        int moveFwd   = 0;
        int moveRight = 0;
        uint8_t buttons = m_latchedButtons; // Start with edge-latched tap events accumulated across frames

        if (!m_consoleOverlay.IsOpen() && !m_menuSystem.IsOpen()) {
            const bool* keys = SDL_GetKeyboardState(nullptr);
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

            // Sample continuous held mouse button states
            const SDL_MouseButtonFlags mouseButtons = SDL_GetMouseState(nullptr, nullptr);
            if (mouseButtons & SDL_BUTTON_LMASK) buttons |= simulation::ButtonFlags::ATTACK;
            if (mouseButtons & SDL_BUTTON_RMASK) buttons |= simulation::ButtonFlags::SECONDARY;
        }

        // Reset edge-latched buttons for the next tick
        m_latchedButtons = 0;

        // 2. Construct compact 16-byte UserCommand for the current tick
        constexpr float DEG2INT16 = 32767.0f / 180.0f;

        m_currentCmd.sequenceNumber = ++m_cmdSequence;
        m_currentCmd.clientTick     = m_clientTick;
        m_currentCmd.pitch          = static_cast<int16_t>(std::round(m_cameraPitch * DEG2INT16));
        m_currentCmd.yaw            = static_cast<int16_t>(std::round(m_cameraYaw   * DEG2INT16));
        m_currentCmd.buttons        = buttons;
        m_currentCmd.moveForward    = static_cast<int8_t>(std::clamp(moveFwd, -127, 127));
        m_currentCmd.moveRight      = static_cast<int8_t>(std::clamp(moveRight, -127, 127));
        m_currentCmd._padding       = 0;

        // 3. Advance local weapon prediction & feedback (Vandal / Phantom recoil kick, hitscan rays, and state machine)
        const simulation::FireResult fireRes = m_weaponFeedback.PredictTick(
            m_currentCmd,
            m_currentState,
            m_currentWeapon,
            m_clientTick,
            false
        );

        if (fireRes.didFire) {
            m_currentState.recoilPitch += fireRes.recoilPitchDelta;
            m_currentState.recoilYaw   += fireRes.recoilYawDelta;
        }

        // 4. Ease visible camera recoil offset back to zero (gated by per-weapon grace delay).
        //    Runs AFTER PredictTick so lastFireTick is already updated for this tick,
        //    which means decay is always suppressed on any tick where a shot fired.
        simulation::ApplyRecoilRecovery(
            m_currentState,
            m_weaponFeedback.GetLocalState(),
            m_currentWeapon,
            m_clientTick,
            simulation::TICK_DELTA
        );

        // Keep m_currentState.viewAngles updated with pure mouse view angles
        m_currentState.viewAngles = simulation::Vec2{m_cameraPitch, m_cameraYaw};

        m_previousState = m_currentState;

        if (m_networkClient.IsConnected()) {
            // Stream UserCommand via live 128 Hz GNS connection (redundant multi-packet)
            m_networkClient.SendTickInput(m_currentCmd);

            // Save client-predicted recoil before prediction engine overwrites m_currentState.
            // The server doesn't simulate weapons, so its authoritative recoil is always 0;
            // recoil is purely client-predicted via WeaponFeedback / ApplyRecoilRecovery.
            const float savedRecoilPitch = m_currentState.recoilPitch;
            const float savedRecoilYaw   = m_currentState.recoilYaw;

            m_currentState = m_networkClient.PredictLocalTick(m_currentCmd);

            // Restore client-predicted recoil (server doesn't know about weapon state)
            m_currentState.recoilPitch = savedRecoilPitch;
            m_currentState.recoilYaw   = savedRecoilYaw;
        } else {
            // Advance local kinematic physics with Jolt swept capsule collision & step-up
            m_currentState = simulation::StepPlayer(
                m_currentState,
                m_currentCmd,
                m_collisionWorld,
                simulation::TICK_DELTA
            );
        }

        ++m_clientTick;
        m_accumulator -= simulation::TICK_DELTA;
        ++substeps;
    }

    if (m_networkClient.IsConnected()) {
        // Preserve client-predicted recoil across reconciled state adoption
        const float savedRecoilPitch = m_currentState.recoilPitch;
        const float savedRecoilYaw   = m_currentState.recoilYaw;
        m_currentState = m_networkClient.GetPredictedState();
        m_currentState.recoilPitch = savedRecoilPitch;
        m_currentState.recoilYaw   = savedRecoilYaw;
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

    // Kinematic Jump & Land Trajectory Visualization (Swept capsule in cyan)
    const bool currentlyOnGround = (m_currentState.flags & simulation::PlayerFlags::ON_GROUND) != 0;
    if (m_prevOnGround && !currentlyOnGround && m_currentState.velocity.z > 1.0f) {
        m_jumpStartPos = m_previousState.position;
    }
    if (!m_prevOnGround && currentlyOnGround) {
        const float capRadius = simulation::KinematicConfig::STAND_RADIUS;
        const float capHalfH  = (m_currentState.flags & simulation::PlayerFlags::DUCKING)
            ? simulation::KinematicConfig::CROUCH_HALF_H
            : simulation::KinematicConfig::STAND_HALF_H;

        m_debugLinePass.AddSweptCapsuleTrajectory(m_jumpStartPos, m_currentState.position, capRadius, capHalfH);
    }
    m_prevOnGround = currentlyOnGround;

    // Advance persistent visualizer decay timers
    m_debugLinePass.Update(clampedFrameTime);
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

    // Dynamic eye offset based on stance (in meters):
    // On ground: camera smoothly glides between 0.70m (standing, eye at 1.60m) and 0.45m (crouching, eye at 1.125m).
    // In mid-air: legs pull UP in physics (capsule center rises by +0.225m), so eye offset relative to center
    // is (0.70m - m_duckAmount * 0.225m), keeping the world camera elevation completely level and stable without dipping!
    const bool onGround = (m_currentState.flags & simulation::PlayerFlags::ON_GROUND) != 0;
    const float eyeHeight = onGround
        ? (0.70f - m_duckAmount * 0.25f)
        : (0.70f - m_duckAmount * 0.225f);

    // Interpolate visible recoil offset between ticks
    const float renderRecoilPitch = std::lerp(m_previousState.recoilPitch, m_currentState.recoilPitch, renderAlpha);
    const float renderRecoilYaw   = std::lerp(m_previousState.recoilYaw,   m_currentState.recoilYaw,   renderAlpha);

    // CS / Valorant style camera punch attenuation:
    // Bullets and weapon trajectory follow 100% of the full heavy recoil spray pattern,
    // while camera view punch is smoothly scaled (30%) to eliminate jarring jitter and screen shaking.
    constexpr float CAMERA_PUNCH_SCALE = 0.30f;
    const float effectivePitch = std::clamp(m_cameraPitch + renderRecoilPitch * CAMERA_PUNCH_SCALE, -89.0f, 89.0f);
    const float effectiveYaw   = m_cameraYaw + renderRecoilYaw * CAMERA_PUNCH_SCALE;

    renderer::Camera cam;
    cam.position   = simulation::Vec3{renderPos.x, renderPos.y, renderPos.z + eyeHeight};
    cam.viewAngles = simulation::Vec2{effectivePitch, effectiveYaw};
    cam.fovDegrees = 90.0f;
    cam.zNear      = 0.05f;
    cam.zFar       = 1000.0f;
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
        m_groundGridMesh,
        m_sceneLights.data(),
        static_cast<uint32_t>(m_sceneLights.size()),
        &m_dirLight,
        [&](VkCommandBuffer vkCmd, const float viewProj[16]) {
            // 1. Draw all multi-material map submeshes (trees, buildings, roads, props)
            for (const auto& submesh : m_mapSubmeshes) {
                if (!submesh.mesh.IsValid()) continue;

                vkCmdBindDescriptorSets(
                    vkCmd,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    m_forwardRenderer.GetGraphicsPipelineLayout(),
                    2, 1,
                    &submesh.descriptorSet,
                    0, nullptr
                );

                renderer::ScenePushConstants submeshPC{};
                std::memcpy(submeshPC.viewProjMatrix, viewProj, sizeof(submeshPC.viewProjMatrix));
                std::fill_n(submeshPC.modelMatrix, 16, 0.0f);
                submeshPC.modelMatrix[0] = 1.0f; submeshPC.modelMatrix[5] = 1.0f;
                submeshPC.modelMatrix[10] = 1.0f; submeshPC.modelMatrix[15] = 1.0f;

                float viewMat[16], projMat[16], vpMat[16];
                cam.ComputeMatrices(viewMat, projMat, vpMat);
                std::memcpy(submeshPC.viewMatrix, viewMat, sizeof(submeshPC.viewMatrix));

                submeshPC.ambientColor[0] = 0.65f;
                submeshPC.ambientColor[1] = 0.70f;
                submeshPC.ambientColor[2] = 0.80f;
                submeshPC.ambientColor[3] = 1.8f;

                if (m_dirLight.intensity > 0.001f) {
                    const simulation::Vec3 sunWorld = m_dirLight.direction.Normalized();
                    const float sunVx = viewMat[0] * sunWorld.x + viewMat[4] * sunWorld.y + viewMat[8]  * sunWorld.z;
                    const float sunVy = viewMat[1] * sunWorld.x + viewMat[5] * sunWorld.y + viewMat[9]  * sunWorld.z;
                    const float sunVz = viewMat[2] * sunWorld.x + viewMat[6] * sunWorld.y + viewMat[10] * sunWorld.z;
                    const simulation::Vec3 sunView = simulation::Vec3{sunVx, sunVy, sunVz}.Normalized();
                    submeshPC.sunDirection[0] = sunView.x;
                    submeshPC.sunDirection[1] = sunView.y;
                    submeshPC.sunDirection[2] = sunView.z;
                    submeshPC.sunDirection[3] = m_dirLight.intensity;
                    submeshPC.sunColor[0] = m_dirLight.color.x;
                    submeshPC.sunColor[1] = m_dirLight.color.y;
                    submeshPC.sunColor[2] = m_dirLight.color.z;
                    submeshPC.sunColor[3] = m_dirLight.specularFactor;
                }
                submeshPC.zNear = cam.zNear;
                submeshPC.zFar  = cam.zFar;
                submeshPC.gridDimPackedX = m_forwardRenderer.GetClusteredLighting().GetGridDimX() |
                                         (m_forwardRenderer.GetClusteredLighting().GetGridDimY() << 16u);
                submeshPC.gridDimPackedZ = m_forwardRenderer.GetClusteredLighting().GetGridDimZ();

                vkCmdPushConstants(
                    vkCmd,
                    m_forwardRenderer.GetGraphicsPipelineLayout(),
                    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                    0,
                    sizeof(renderer::ScenePushConstants),
                    &submeshPC
                );

                submesh.mesh.Draw(vkCmd);
            }

            // 2. Draw character meshes for test preview at (0,0,0) and all active remote entities (bots / other players)
            if (m_characterMesh.IsValid()) {
                auto DrawCharacterInstance = [&](float posX, float posY, float posZ, float yawDeg) {
                    constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
                    // Model authored facing -Y in Blender: add +90 degrees so character faces look orientation
                    const float yawRad = (yawDeg + 90.0f) * DEG2RAD;
                    const float cosY = std::cos(yawRad);
                    const float sinY = std::sin(yawRad);

                    // Column-major 4x4 model matrix: Yaw rotation around Z + translation
                    float modelMatrix[16];
                    std::fill_n(modelMatrix, 16, 0.0f);
                    modelMatrix[0]  = cosY;    // col0.x
                    modelMatrix[1]  = sinY;    // col0.y
                    modelMatrix[4]  = -sinY;   // col1.x
                    modelMatrix[5]  = cosY;    // col1.y
                    modelMatrix[10] = 1.0f;    // col2.z
                    modelMatrix[12] = posX;    // col3.x (translation)
                    modelMatrix[13] = posY;    // col3.y (translation)
                    modelMatrix[14] = posZ;    // col3.z (feet on floor)
                    modelMatrix[15] = 1.0f;    // col3.w

                    // Update only the model matrix portion of the push constants
                    renderer::ScenePushConstants entityPC{};
                    std::memcpy(entityPC.viewProjMatrix, viewProj, sizeof(entityPC.viewProjMatrix));
                    std::memcpy(entityPC.modelMatrix, modelMatrix, sizeof(entityPC.modelMatrix));

                    // Copy view matrix from camera for lighting
                    float viewMat[16];
                    float projMat[16];
                    float vpMat[16];
                    cam.ComputeMatrices(viewMat, projMat, vpMat);
                    std::memcpy(entityPC.viewMatrix, viewMat, sizeof(entityPC.viewMatrix));

                    entityPC.ambientColor[0] = 0.72f;
                    entityPC.ambientColor[1] = 0.76f;
                    entityPC.ambientColor[2] = 0.85f;
                    entityPC.ambientColor[3] = 4.0f;

                    // Sun light in view space
                    const auto& dl = m_dirLight;
                    if (dl.intensity > 0.001f) {
                        const simulation::Vec3 sunWorld = dl.direction.Normalized();
                        const float sunVx = viewMat[0] * sunWorld.x + viewMat[4] * sunWorld.y + viewMat[8]  * sunWorld.z;
                        const float sunVy = viewMat[1] * sunWorld.x + viewMat[5] * sunWorld.y + viewMat[9]  * sunWorld.z;
                        const float sunVz = viewMat[2] * sunWorld.x + viewMat[6] * sunWorld.y + viewMat[10] * sunWorld.z;
                        const simulation::Vec3 sunView = simulation::Vec3{sunVx, sunVy, sunVz}.Normalized();
                        entityPC.sunDirection[0] = sunView.x;
                        entityPC.sunDirection[1] = sunView.y;
                        entityPC.sunDirection[2] = sunView.z;
                        entityPC.sunDirection[3] = dl.intensity;
                        entityPC.sunColor[0] = dl.color.x;
                        entityPC.sunColor[1] = dl.color.y;
                        entityPC.sunColor[2] = dl.color.z;
                        entityPC.sunColor[3] = dl.specularFactor;
                    }
                    entityPC.zNear = cam.zNear;
                    entityPC.zFar  = cam.zFar;
                    entityPC.gridDimPackedX = m_forwardRenderer.GetClusteredLighting().GetGridDimX() |
                                             (m_forwardRenderer.GetClusteredLighting().GetGridDimY() << 16u);
                    entityPC.gridDimPackedZ = m_forwardRenderer.GetClusteredLighting().GetGridDimZ();

                    // Bind character texture
                    if (m_characterDescriptorSet != VK_NULL_HANDLE) {
                        vkCmdBindDescriptorSets(
                            vkCmd,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            m_forwardRenderer.GetGraphicsPipelineLayout(),
                            2, 1,
                            &m_characterDescriptorSet,
                            0, nullptr
                        );
                    }

                    vkCmdPushConstants(
                        vkCmd,
                        m_forwardRenderer.GetGraphicsPipelineLayout(),
                        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                        0,
                        sizeof(renderer::ScenePushConstants),
                        &entityPC
                    );

                    m_characterMesh.Draw(vkCmd);
                };

                // Render all active remote entities (other connected clients / bots)
                const auto& remoteEntities = m_networkClient.GetRemoteEntityManager();
                remoteEntities.ForEachActiveEntity([&](uint32_t /*entityId*/, const client::RemoteEntityInterpolatedState& state) {
                    const float feetZ = state.position.z - simulation::KinematicConfig::STAND_HALF_H;
                    DrawCharacterInstance(state.position.x, state.position.y, feetZ, state.viewAngles.y);
                });

                // Reset model matrix to identity and re-bind default white texture for subsequent draws
                renderer::ScenePushConstants resetPC{};
                std::memcpy(resetPC.viewProjMatrix, viewProj, sizeof(resetPC.viewProjMatrix));
                std::fill_n(resetPC.modelMatrix, 16, 0.0f);
                resetPC.modelMatrix[0] = 1.0f; resetPC.modelMatrix[5] = 1.0f;
                resetPC.modelMatrix[10] = 1.0f; resetPC.modelMatrix[15] = 1.0f;

                float viewMat[16], projMat[16], vpMat[16];
                cam.ComputeMatrices(viewMat, projMat, vpMat);
                std::memcpy(resetPC.viewMatrix, viewMat, sizeof(resetPC.viewMatrix));
                resetPC.ambientColor[0] = 0.72f; resetPC.ambientColor[1] = 0.76f;
                resetPC.ambientColor[2] = 0.85f; resetPC.ambientColor[3] = 4.0f;
                resetPC.zNear = cam.zNear; resetPC.zFar = cam.zFar;
                resetPC.gridDimPackedX = m_forwardRenderer.GetClusteredLighting().GetGridDimX() |
                                         (m_forwardRenderer.GetClusteredLighting().GetGridDimY() << 16u);
                resetPC.gridDimPackedZ = m_forwardRenderer.GetClusteredLighting().GetGridDimZ();

                vkCmdPushConstants(
                    vkCmd,
                    m_forwardRenderer.GetGraphicsPipelineLayout(),
                    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                    0,
                    sizeof(renderer::ScenePushConstants),
                    &resetPC
                );

                // Re-bind default white texture
                VkDescriptorSet whiteSet = m_forwardRenderer.GetDefaultWhiteDescriptorSet();
                vkCmdBindDescriptorSets(
                    vkCmd,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    m_forwardRenderer.GetGraphicsPipelineLayout(),
                    2, 1,
                    &whiteSet,
                    0, nullptr
                );
            }

            // Draw debug lines (hitboxes, collision wireframes, bullet holes, etc.)
            m_debugLinePass.Render(
                vkCmd,
                viewProj,
                m_currentFrame,
                &m_collisionWorld,
                &m_currentState,
                &m_networkClient.GetRemoteEntityManager()
            );
        },
        [&](VkCommandBuffer vkCmd, VkPipelineLayout layout) {
            m_viewModelRenderer.PrepareDepth(
                vkCmd,
                static_cast<uint32_t>(m_windowWidth),
                static_cast<uint32_t>(m_windowHeight)
            );
            m_viewModelRenderer.Render(
                vkCmd,
                layout,
                effectivePitch,
                effectiveYaw,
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
        ? (m_mapCenter.z + simulation::KinematicConfig::STAND_HALF_H + 0.5f)
        : (simulation::KinematicConfig::STAND_HALF_H + 0.5f);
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
        const bool showTelemetry = core::cl_showtelemetry.GetBool();
        if (m_telemetryHUD.IsVisible() != showTelemetry) {
            m_telemetryHUD.SetVisible(showTelemetry);
        }
        if (showTelemetry && m_hudUpdateTimer >= HUD_UPDATE_INTERVAL) {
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

        // Update local gameplay HUD overlay and MenuSystem
        m_menuSystem.Update();
        m_hudOverlay.SetConsoleOpen(m_consoleOverlay.IsOpen() || m_menuSystem.IsOpen());
        m_hudOverlay.UpdateHud(m_currentState, m_weaponFeedback.GetLocalState());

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
