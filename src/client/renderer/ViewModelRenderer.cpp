#include "ViewModelRenderer.hpp"

#include <iostream>
#include <fstream>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <string>

namespace client::renderer {

// -----------------------------------------------------------------------------
// Matrix Math Helpers (Column-Major 4x4)
// -----------------------------------------------------------------------------
static void MatrixMultiply(float out[16], const float a[16], const float b[16]) noexcept {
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

static void SetIdentity(float m[16]) noexcept {
    std::fill_n(m, 16, 0.0f);
    m[0] = 1.0f; m[5] = 1.0f; m[10] = 1.0f; m[15] = 1.0f;
}

static void ComputeTranslation(float tx, float ty, float tz, float outTrans[16]) noexcept {
    SetIdentity(outTrans);
    outTrans[12] = tx;
    outTrans[13] = ty;
    outTrans[14] = tz;
}

static void ComputeRotation(float pitchDeg, float yawDeg, float rollDeg, float outRot[16]) noexcept {
    constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
    const float p = pitchDeg * DEG2RAD;
    const float y = yawDeg   * DEG2RAD;
    const float r = rollDeg  * DEG2RAD;

    const float cp = std::cos(p), sp = std::sin(p);
    const float cy = std::cos(y), sy = std::sin(y);
    const float cr = std::cos(r), sr = std::sin(r);

    // Combined rotation in view space: R = Ry * Rx * Rz (Yaw, Pitch, Roll)
    // Column 0
    outRot[0]  = cy * cr + sy * sp * sr;
    outRot[1]  = cp * sr;
    outRot[2]  = -sy * cr + cy * sp * sr;
    outRot[3]  = 0.0f;

    // Column 1
    outRot[4]  = -cy * sr + sy * sp * cr;
    outRot[5]  = cp * cr;
    outRot[6]  = sy * sr + cy * sp * cr;
    outRot[7]  = 0.0f;

    // Column 2
    outRot[8]  = sy * cp;
    outRot[9]  = -sp;
    outRot[10] = cy * cp;
    outRot[11] = 0.0f;

    // Column 3
    outRot[12] = 0.0f;
    outRot[13] = 0.0f;
    outRot[14] = 0.0f;
    outRot[15] = 1.0f;
}

static void ComputeProjection(
    float fovDegrees,
    float aspect,
    float zNear,
    float zFar,
    float outProj[16]
) noexcept {
    constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
    const float fovRad = fovDegrees * DEG2RAD;
    const float f = 1.0f / std::tan(fovRad * 0.5f);

    std::fill_n(outProj, 16, 0.0f);
    outProj[0]  = f / aspect;
    outProj[5]  = -f; // Vulkan Y-down flip
    outProj[10] = zFar / (zNear - zFar);
    outProj[11] = -1.0f;
    outProj[14] = (zNear * zFar) / (zNear - zFar);
}

static std::vector<uint32_t> LoadSPIRV(const char* filepath) {
    const std::array<std::string, 6> candidatePaths = {
        std::string(filepath),
        std::string("shaders/") + filepath,
        std::string("../../") + filepath,
        std::string("../") + filepath,
        std::string("bin/") + filepath,
        std::string("build/bin/") + filepath
    };

    for (const auto& path : candidatePaths) {
        std::ifstream file(path, std::ios::ate | std::ios::binary);
        if (file.is_open()) {
            const auto tellPos = file.tellg();
            if (tellPos <= 0) continue;
            const size_t fileSize = static_cast<size_t>(tellPos);
            std::vector<uint32_t> buffer(fileSize / sizeof(uint32_t));
            file.seekg(0);
            file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(fileSize));
            return buffer;
        }
    }

    std::cerr << "[ViewModelRenderer] Fatal Error: Could not locate SPIR-V shader: " << filepath << std::endl;
    return {};
}

// -----------------------------------------------------------------------------
// ViewModelRenderer Lifecycle & Implementation
// -----------------------------------------------------------------------------
ViewModelRenderer::~ViewModelRenderer() noexcept {
    Shutdown();
}

ViewModelRenderer::ViewModelRenderer(ViewModelRenderer&& other) noexcept
    : m_device(other.m_device)
    , m_pipeline(other.m_pipeline)
    , m_mesh(other.m_mesh)
    , m_config(other.m_config)
    , m_sway(other.m_sway)
    , m_bob(other.m_bob)
    , m_recoilKick(other.m_recoilKick)
    , m_bobTimer(other.m_bobTimer)
    , m_walkWeight(other.m_walkWeight)
{
    other.m_device   = VK_NULL_HANDLE;
    other.m_pipeline = VK_NULL_HANDLE;
    other.m_mesh     = nullptr;
}

ViewModelRenderer& ViewModelRenderer::operator=(ViewModelRenderer&& other) noexcept {
    if (this != &other) {
        Shutdown();
        m_device     = other.m_device;
        m_pipeline   = other.m_pipeline;
        m_mesh       = other.m_mesh;
        m_config     = other.m_config;
        m_sway       = other.m_sway;
        m_bob        = other.m_bob;
        m_recoilKick = other.m_recoilKick;
        m_bobTimer   = other.m_bobTimer;
        m_walkWeight = other.m_walkWeight;

        other.m_device   = VK_NULL_HANDLE;
        other.m_pipeline = VK_NULL_HANDLE;
        other.m_mesh     = nullptr;
    }
    return *this;
}

VkShaderModule ViewModelRenderer::CreateShaderModule(const uint32_t* code, size_t sizeBytes) noexcept {
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = sizeBytes;
    createInfo.pCode    = code;

    VkShaderModule shaderModule{VK_NULL_HANDLE};
    if (vkCreateShaderModule(m_device, &createInfo, nullptr, &shaderModule) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return shaderModule;
}

bool ViewModelRenderer::Init(
    VkDevice device,
    VkRenderPass renderPass,
    VkPipelineLayout pipelineLayout
) noexcept {
    m_device = device;

    // Load vertex & fragment shaders
    const auto vertSpv = LoadSPIRV("shaders/forward_opaque.vert.spv");
    const auto fragSpv = LoadSPIRV("shaders/forward_opaque.frag.spv");

    if (vertSpv.empty() || fragSpv.empty()) {
        std::cerr << "[ViewModelRenderer] Failed to load forward_opaque shader binaries!" << std::endl;
        return false;
    }

    VkShaderModule vertModule = CreateShaderModule(vertSpv.data(), vertSpv.size() * sizeof(uint32_t));
    VkShaderModule fragModule = CreateShaderModule(fragSpv.data(), fragSpv.size() * sizeof(uint32_t));

    if (vertModule == VK_NULL_HANDLE || fragModule == VK_NULL_HANDLE) {
        if (vertModule != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, vertModule, nullptr);
        if (fragModule != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, fragModule, nullptr);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage  = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertModule;
    stages[0].pName  = "main";

    stages[1].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragModule;
    stages[1].pName  = "main";

    // Vertex Input Layout (matching VertexPosNormCol from MeshBuffer.hpp)
    const VkVertexInputBindingDescription bindingDesc{
        0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX
    };

    const std::array<VkVertexInputAttributeDescription, 5> attrDescs = {{
        { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, pos) },
        { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal) },
        { 2, 0, VK_FORMAT_R32G32_SFLOAT,    offsetof(Vertex, uv) },
        { 3, 0, VK_FORMAT_R32G32_SFLOAT,    offsetof(Vertex, uv2) },
        { 4, 0, VK_FORMAT_R8G8B8A8_UNORM,   offsetof(Vertex, color) }
    }};

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType                           = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount   = 1;
    vertexInput.pVertexBindingDescriptions      = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrDescs.size());
    vertexInput.pVertexAttributeDescriptions    = attrDescs.data();

    // Input Assembly
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    // Dynamic Viewport & Scissor
    const std::array<VkDynamicState, 2> dynamicStates = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR
    };
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates    = dynamicStates.data();

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount  = 1;

    // Rasterization: Explicitly enforce VK_CULL_MODE_BACK_BIT
    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType       = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode    = VK_CULL_MODE_BACK_BIT;
    rasterizer.frontFace   = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.lineWidth   = 1.0f;

    // Multisampling: Explicitly match 4x MSAA
    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_4_BIT;
    multisampling.sampleShadingEnable  = VK_FALSE;

    // Depth Stencil: Explicitly enforce depth testing and writing with LESS_OR_EQUAL
    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable  = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp   = VK_COMPARE_OP_LESS_OR_EQUAL;

    // Color Blending
    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
                                          VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT |
                                          VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable    = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments    = &colorBlendAttachment;

    // Graphics Pipeline Creation
    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.stageCount          = 2;
    pipelineInfo.pStages             = stages;
    pipelineInfo.pVertexInputState   = &vertexInput;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState      = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState   = &multisampling;
    pipelineInfo.pDepthStencilState  = &depthStencil;
    pipelineInfo.pColorBlendState    = &colorBlending;
    pipelineInfo.pDynamicState       = &dynamicState;
    pipelineInfo.layout              = pipelineLayout;
    pipelineInfo.renderPass          = renderPass;
    pipelineInfo.subpass             = 0;

    const VkResult result = vkCreateGraphicsPipelines(
        m_device,
        VK_NULL_HANDLE,
        1,
        &pipelineInfo,
        nullptr,
        &m_pipeline
    );

    vkDestroyShaderModule(m_device, vertModule, nullptr);
    vkDestroyShaderModule(m_device, fragModule, nullptr);

    if (result != VK_SUCCESS) {
        std::cerr << "[ViewModelRenderer] Failed to create viewmodel graphics pipeline: " << result << std::endl;
        return false;
    }

    return true;
}

void ViewModelRenderer::Shutdown() noexcept {
    if (m_device != VK_NULL_HANDLE) {
        if (m_pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(m_device, m_pipeline, nullptr);
            m_pipeline = VK_NULL_HANDLE;
        }
        m_device = VK_NULL_HANDLE;
    }
}

void ViewModelRenderer::PrepareDepth(VkCommandBuffer cmd, uint32_t width, uint32_t height) noexcept {
    VkClearAttachment depthAttachment{};
    depthAttachment.aspectMask                  = VK_IMAGE_ASPECT_DEPTH_BIT;
    depthAttachment.colorAttachment             = 0;
    depthAttachment.clearValue.depthStencil.depth   = 1.0f;
    depthAttachment.clearValue.depthStencil.stencil = 0;

    VkClearRect clearRect{};
    clearRect.rect.offset    = { 0, 0 };
    clearRect.rect.extent    = { width, height };
    clearRect.baseArrayLayer = 0;
    clearRect.layerCount     = 1;

    vkCmdClearAttachments(cmd, 1, &depthAttachment, 1, &clearRect);
}

void ViewModelRenderer::Update(float mouseDeltaX, float mouseDeltaY, float moveSpeed2D, float dt) noexcept {
    if (dt <= 0.0f) return;

    // 1. Angular & Translational Inertia: Smooth, calibrated mouse sway
    const float targetSwayX = std::clamp(-mouseDeltaX * m_config.swayScale, -m_config.swayClamp, m_config.swayClamp);
    const float targetSwayY = std::clamp( mouseDeltaY * m_config.swayScale, -m_config.swayClamp, m_config.swayClamp);

    // Frame-rate independent exponential smoothing decay
    const float decayAlpha = 1.0f - std::exp(-m_config.swayDecay * dt);
    m_sway.x = std::lerp(m_sway.x, targetSwayX, decayAlpha);
    m_sway.y = std::lerp(m_sway.y, targetSwayY, decayAlpha);

    m_sway.x = std::clamp(m_sway.x, -m_config.swayClamp, m_config.swayClamp);
    m_sway.y = std::clamp(m_sway.y, -m_config.swayClamp, m_config.swayClamp);

    // 2. Smooth Movement Bobbing (Zero-Jitter Continuous Phase Modulated by Walk Weight)
    constexpr float TWO_PI = 6.28318530717958647692f;
    const float targetWeight = (moveSpeed2D > 15.0f) ? std::min(moveSpeed2D / 250.0f, 1.0f) : 0.0f;
    const float weightDecay = 1.0f - std::exp(-8.0f * dt);
    m_walkWeight = std::lerp(m_walkWeight, targetWeight, weightDecay);

    if (m_walkWeight > 0.001f) {
        m_bobTimer += dt * m_config.bobFreq * TWO_PI;
        if (m_bobTimer > TWO_PI) {
            m_bobTimer -= TWO_PI;
        }
    }

    // Direct, jitter-free evaluation scaled smoothly by walking weight
    m_bob.x = std::cos(m_bobTimer * 0.5f) * (m_config.bobAmp * 0.65f * m_walkWeight);
    m_bob.y = std::sin(m_bobTimer)        * (m_config.bobAmp * m_walkWeight);

    // 3. Smooth exponential decay for procedural recoil kick
    const float kickDecay = 1.0f - std::exp(-24.0f * dt);
    m_recoilKick.x = std::lerp(m_recoilKick.x, 0.0f, kickDecay);
    m_recoilKick.y = std::lerp(m_recoilKick.y, 0.0f, kickDecay);
    m_recoilKick.z = std::lerp(m_recoilKick.z, 0.0f, kickDecay);
}

void ViewModelRenderer::ApplyRecoilKick(const simulation::Vec3& impulse) noexcept {
    m_recoilKick += impulse;
}

void ViewModelRenderer::Render(
    VkCommandBuffer cmd,
    VkPipelineLayout layout,
    float pitchDeg,
    float yawDeg,
    float aspect
) noexcept {
    Render(cmd, layout, m_mesh, pitchDeg, yawDeg, aspect);
}

void ViewModelRenderer::Render(
    VkCommandBuffer cmd,
    VkPipelineLayout layout,
    const MeshBuffer* mesh,
    float pitchDeg,
    float yawDeg,
    float aspect
) noexcept {
    (void)pitchDeg;
    (void)yawDeg;

    if (!mesh || !mesh->IsValid()) {
        return;
    }

    if (m_pipeline != VK_NULL_HANDLE) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    }

    // 1. Dedicated ViewModel Projection Matrix (60 deg FOV, near 0.02, far 10.0)
    float proj[16];
    ComputeProjection(m_config.fovDegrees, aspect, m_config.zNear, m_config.zFar, proj);

    // 2. Rest Weapon Offset relative to camera: Vec3(0.135f, -0.110f, -0.200f)
    float trans[16];
    ComputeTranslation(m_config.restOffset.x, m_config.restOffset.y, m_config.restOffset.z, trans);

    // 3. Sway + Bobbing + Recoil Kick Translation
    float sway[16];
    ComputeTranslation(m_sway.x + m_bob.x + m_recoilKick.x,
                       m_sway.y + m_bob.y + m_recoilKick.y,
                       m_recoilKick.z,
                       sway);

    // 4. Angular Rotation: Base Valorant Stance + Subtle Dynamic Mouse Inertia Sway + Recoil Pitch Kick
    const float totalPitchDeg = m_config.baseRotation.x + (m_sway.y * 3.0f) + (m_recoilKick.y * 40.0f);
    const float totalYawDeg   = m_config.baseRotation.y + (m_sway.x * 3.0f) + (m_recoilKick.x * 40.0f);
    const float totalRollDeg  = m_config.baseRotation.z - (m_sway.x * 4.0f);
    float rot[16];
    ComputeRotation(totalPitchDeg, totalYawDeg, totalRollDeg, rot);

    // Compound model matrix: Model = Translation * Sway * Rotation
    // Rotates around the weapon's local pivot (grip/hammer) and positions at rest offset
    float transSway[16];
    MatrixMultiply(transSway, trans, sway);

    float model[16];
    MatrixMultiply(model, transSway, rot);

    float mvp[16];
    MatrixMultiply(mvp, proj, model);

    // 5. Populate Push Constants (Matching ScenePushConstants 256-byte layout)
    ViewModelPushConstants pc{};
    std::memcpy(pc.viewProjMatrix, mvp, sizeof(mvp));
    SetIdentity(pc.modelMatrix);
    std::memcpy(pc.viewMatrix, model, sizeof(model));

    // Calibrated daylight illumination for weapon viewmodel:
    // Balanced ambient fill ensures deep blacks remain rich while metallic surfaces gleam
    pc.ambientColor[0] = 0.88f;
    pc.ambientColor[1] = 0.92f;
    pc.ambientColor[2] = 0.98f;
    pc.ambientColor[3] = 2.2f; // Calibrated ambient intensity (2.2 * 0.15 = 0.33 fill factor)

    // View-space sun direction: Key directional sunlight from top-right-front
    pc.sunDirection[0] = 0.35f;
    pc.sunDirection[1] = 0.75f;
    pc.sunDirection[2] = 0.55f;
    pc.sunDirection[3] = 1.30f; // Crisp directional sunlight for clear facet shading

    pc.sunColor[0] = 1.0f;
    pc.sunColor[1] = 0.98f;
    pc.sunColor[2] = 0.94f;
    pc.sunColor[3] = 0.85f; // High metallic specular highlight factor for polished chrome slide

    pc.zNear = m_config.zNear;
    pc.zFar  = m_config.zFar;
    pc.gridDimPackedX = 0;
    pc.gridDimPackedZ = 0;

    // 6. Push Constants & Draw Call
    vkCmdPushConstants(
        cmd,
        layout,
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        sizeof(ViewModelPushConstants),
        &pc
    );

    // Bind Set 2 (Material Albedo Map)
    if (m_materialDescriptorSet != VK_NULL_HANDLE) {
        vkCmdBindDescriptorSets(
            cmd,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            layout,
            2, 1,
            &m_materialDescriptorSet,
            0, nullptr
        );
    }

    mesh->Draw(cmd);
}

} // namespace client::renderer
