#include "ClientApp.hpp"

#include <iostream>
#include <algorithm>
#include <cmath>
#include <thread>

namespace client {

namespace {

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
    constexpr float height = 8.0f;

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
    addBox(-9.5f, -7.0f, -8.5f, -6.0f, 0.0f, 5.0f, renderer::PackRGBA(210, 120, 40));
    addBox( 6.0f,  8.5f,  4.5f,  7.0f, 0.0f, 5.0f, renderer::PackRGBA(40, 140, 210));
    addBox(-1.5f,  1.5f,  8.0f, 11.5f, 0.0f, 6.0f, renderer::PackRGBA(120, 128, 138));
}

} // anonymous namespace

ClientApp::~ClientApp() noexcept {
    Shutdown();
}

bool ClientApp::Initialize(const char* title, int width, int height) noexcept {
    m_windowWidth  = width;
    m_windowHeight = height;

    // 1. Initialize SDL3 Window
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::cerr << "[ClientApp] SDL_Init failed: " << SDL_GetError() << std::endl;
        return false;
    }

    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_MODE_WARP, "0");

    const SDL_WindowFlags winFlags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    m_window = SDL_CreateWindow(title, width, height, winFlags);
    if (!m_window) {
        std::cerr << "[ClientApp] SDL_CreateWindow failed: " << SDL_GetError() << std::endl;
        return false;
    }

    // Enable high-rate raw mouse input
    SDL_SetRelativeMouseMode(m_window, true);

    // 2. Initialize Vulkan 1.3 Context
    if (!m_vulkanContext.Initialize(m_window, "TacticalShooter")) {
        return false;
    }

    // 3. Initialize Deterministic Jolt Physics World
    if (!m_collisionWorld.Initialize()) {
        return false;
    }

    // 4. Create Vulkan Command Pool and Synchronization Primitives
    const uint32_t graphicsQueueFamily = m_vulkanContext.GetQueueFamilies().graphicsFamily;
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = graphicsQueueFamily;
    poolInfo.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

    if (vkCreateCommandPool(m_vulkanContext.GetDevice(), &poolInfo, nullptr, &m_commandPool) != VK_SUCCESS) {
        return false;
    }

    VkCommandBufferAllocateInfo cmdAllocInfo{};
    cmdAllocInfo.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdAllocInfo.commandPool        = m_commandPool;
    cmdAllocInfo.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdAllocInfo.commandBufferCount = static_cast<uint32_t>(m_commandBuffers.size());

    if (vkAllocateCommandBuffers(m_vulkanContext.GetDevice(), &cmdAllocInfo, m_commandBuffers.data()) != VK_SUCCESS) {
        return false;
    }

    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT; // Initially signaled

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        vkCreateSemaphore(m_vulkanContext.GetDevice(), &semInfo, nullptr, &m_imageAvailableSemaphores[i]);
        vkCreateSemaphore(m_vulkanContext.GetDevice(), &semInfo, nullptr, &m_renderFinishedSemaphores[i]);
        vkCreateFence(m_vulkanContext.GetDevice(), &fenceInfo, nullptr, &m_inFlightFences[i]);
    }

    // 5. Initialize Forward+ Clustered 4x MSAA Renderer
    if (!m_forwardRenderer.Initialize(m_vulkanContext, width, height)) {
        return false;
    }

    // 6. Build Geometry and Synchronize Physics & Visual Colliders
    std::vector<renderer::Vertex> visualVerts;
    std::vector<uint32_t>         visualIndices;
    std::vector<float>            physicsVerts;
    std::vector<uint32_t>         physicsIndices;

    BuildArenaGeometry(visualVerts, visualIndices, physicsVerts, physicsIndices);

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

    // 7. Initial Player State Setup
    m_currentState.position = simulation::Vec3{0.0f, -12.0f, simulation::KinematicConfig::STAND_HALF_H};
    m_currentState.velocity = simulation::Vec3{0.0f, 0.0f, 0.0f};
    m_currentState.health   = 100;
    m_currentState.armor    = 100;
    m_currentState.onGround = true;
    m_previousState         = m_currentState;

    m_cameraPitch = 0.0f;
    m_cameraYaw   = 90.0f; // Facing North towards arena mid

    // 8. Dynamic Clustered Point Lights
    m_sceneLights.push_back(renderer::PointLight{
        simulation::Vec3{-8.25f, -7.25f, 4.5f}, 16.0f, simulation::Vec3{1.0f, 0.55f, 0.15f}, 3.5f
    });
    m_sceneLights.push_back(renderer::PointLight{
        simulation::Vec3{7.25f, 5.75f, 4.5f},   16.0f, simulation::Vec3{0.15f, 0.65f, 1.0f}, 3.5f
    });
    m_sceneLights.push_back(renderer::PointLight{
        simulation::Vec3{0.0f, 0.0f, 7.5f},     28.0f, simulation::Vec3{0.9f, 0.95f, 1.0f},  4.0f
    });

    m_running = true;

    // 9. Connect to Authoritative Dedicated Server at 127.0.0.1:27015
    m_networkClient.Connect("127.0.0.1", 27015);
    m_networkClient.SetCollisionWorld(&m_collisionWorld);
    m_networkClient.SetLocalPredictedState(m_currentState);

    std::cout << "[ClientApp] Client application initialized successfully." << std::endl;
    return true;
}

void ClientApp::Shutdown() noexcept {
    m_running = false;

    if (m_vulkanContext.GetDevice() != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_vulkanContext.GetDevice());

        for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
            if (m_imageAvailableSemaphores[i] != VK_NULL_HANDLE) {
                vkDestroySemaphore(m_vulkanContext.GetDevice(), m_imageAvailableSemaphores[i], nullptr);
            }
            if (m_renderFinishedSemaphores[i] != VK_NULL_HANDLE) {
                vkDestroySemaphore(m_vulkanContext.GetDevice(), m_renderFinishedSemaphores[i], nullptr);
            }
            if (m_inFlightFences[i] != VK_NULL_HANDLE) {
                vkDestroyFence(m_vulkanContext.GetDevice(), m_inFlightFences[i], nullptr);
            }
        }

        if (m_commandPool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(m_vulkanContext.GetDevice(), m_commandPool, nullptr);
            m_commandPool = VK_NULL_HANDLE;
        }
    }

    m_arenaMesh.Destroy();
    m_forwardRenderer.Shutdown();
    m_collisionWorld.Shutdown();
    m_networkClient.Disconnect();
    m_vulkanContext.Shutdown();

    if (m_window) {
        SDL_SetRelativeMouseMode(m_window, false);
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

    // Clamp frame time to prevent accumulator spiral if interrupted
    const float clampedFrameTime = std::min(frameTime, 0.1f);
    m_accumulator += clampedFrameTime;

    // Fixed 128 Hz Monotonic Simulation Stepper
    while (m_accumulator >= simulation::TICK_DELTA) {
        m_previousState = m_currentState;

        // Advance local kinematic physics with Jolt swept capsule collision & step-up
        m_currentState = simulation::StepPlayerPhysics(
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

    if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(m_window, &w, &h);
        HandleResize(w, h);
        return;
    }

    vkResetFences(device, 1, &m_inFlightFences[m_currentFrame]);

    // 3. Interpolate View Matrix between ticks
    // P_render = lerp(prev.pos, curr.pos, alpha) + EyeOffset
    const simulation::Vec3 renderPos = m_previousState.position +
        (m_currentState.position - m_previousState.position) * renderAlpha;

    // Dynamic eye offset based on stance
    const bool isCrouched = (m_currentState.flags & simulation::PlayerFlags::DUCKING) != 0;
    const float eyeHeight = isCrouched ? 18.0f : 28.0f;

    renderer::Camera cam;
    cam.position   = simulation::Vec3{renderPos.x, renderPos.y, renderPos.z + eyeHeight};
    cam.viewAngles = simulation::Vec2{m_cameraPitch, m_cameraYaw};
    cam.fovDegrees = 90.0f;
    cam.zNear      = 0.1f;
    cam.zFar       = 100.0f;
    cam.aspect     = static_cast<float>(m_windowWidth) / static_cast<float>(m_windowHeight);

    // 4. Record Command Buffer
    VkCommandBuffer cmd = m_commandBuffers[m_currentFrame];
    vkResetCommandBuffer(cmd, 0);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    vkBeginCommandBuffer(cmd, &beginInfo);

    // Execute Clustered Forward+ RenderPass with 4x MSAA
    m_forwardRenderer.RenderFrame(
        cmd,
        imageIndex,
        cam,
        m_arenaMesh,
        m_sceneLights.data(),
        static_cast<uint32_t>(m_sceneLights.size())
    );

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
    m_forwardRenderer.OnResize(newWidth, newHeight);
}

void ClientApp::Run() noexcept {
    using Clock = std::chrono::steady_clock;
    auto prevTime = Clock::now();

    while (m_running) {
        const auto currentTime = Clock::now();
        const float frameTime  = std::chrono::duration<float>(currentTime - prevTime).count();
        prevTime = currentTime;

        // 1. Raw input sampling
        ProcessInput(frameTime);

        // 2. 128 Hz Monotonic Physics & Movement Step
        UpdateSimulation(frameTime);

        // 3. Render interpolation: alpha = accumulator / TICK_DELTA
        const float renderAlpha = std::clamp(m_accumulator / simulation::TICK_DELTA, 0.0f, 1.0f);

        // 4. Render frame with Clustered Forward+ & 4x MSAA
        Render(renderAlpha);
    }
}

} // namespace client
