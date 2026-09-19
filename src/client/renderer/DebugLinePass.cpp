#include "DebugLinePass.hpp"
#include "client/RemoteEntityBuffer.hpp"
#include "core/Logger.hpp"

#include <iostream>
#include <fstream>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <string>

namespace client::renderer {

// -----------------------------------------------------------------------------
// Shader Loading Helper
// -----------------------------------------------------------------------------
static std::vector<uint32_t> LoadSPIRV(const char* filepath) {
    const std::array<std::string, 8> candidatePaths = {
        std::string(filepath),
        std::string("shaders/") + filepath,
        std::string("../shaders/") + filepath,
        std::string("bin/shaders/") + filepath,
        std::string("../bin/shaders/") + filepath,
        std::string("../../shaders/") + filepath,
        std::string("../") + filepath,
        std::string("bin/") + filepath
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

    LOG_WARN(core::LogCategory::Render, "[DebugLinePass] Could not open SPIR-V binary: {}", filepath);
    return {};
}

// -----------------------------------------------------------------------------
// DebugLinePass Implementation
// -----------------------------------------------------------------------------
DebugLinePass::~DebugLinePass() noexcept {
    Shutdown();
}

bool DebugLinePass::Initialize(
    VkDevice device,
    VmaAllocator allocator,
    VkRenderPass renderPass,
    VkSampleCountFlagBits msaaSamples
) noexcept {
    m_device    = device;
    m_allocator = allocator;

    if (!CreatePipeline(renderPass, msaaSamples)) {
        LOG_ERROR(core::LogCategory::Render, "[DebugLinePass] Failed to create debug line pipeline!");
        return false;
    }

    if (!CreateBuffers()) {
        LOG_ERROR(core::LogCategory::Render, "[DebugLinePass] Failed to pre-allocate transient vertex buffers!");
        return false;
    }

    LOG_INFO(core::LogCategory::Render, "[DebugLinePass] Debug line visualizer initialized (8 MB ring buffer, Depth Bias active).");
    return true;
}

void DebugLinePass::Shutdown() noexcept {
    if (m_device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_device);

        DestroyBuffers();

        if (m_pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(m_device, m_pipeline, nullptr);
            m_pipeline = VK_NULL_HANDLE;
        }
        if (m_pipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(m_device, m_pipelineLayout, nullptr);
            m_pipelineLayout = VK_NULL_HANDLE;
        }

        m_device = VK_NULL_HANDLE;
    }
}

VkShaderModule DebugLinePass::CreateShaderModule(const uint32_t* code, size_t sizeBytes) noexcept {
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = sizeBytes;
    createInfo.pCode    = code;

    VkShaderModule module{VK_NULL_HANDLE};
    if (vkCreateShaderModule(m_device, &createInfo, nullptr, &module) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return module;
}

bool DebugLinePass::CreatePipeline(VkRenderPass renderPass, VkSampleCountFlagBits msaaSamples) noexcept {
    // 1. Pipeline Layout: 64-byte Push Constant for ViewProj Matrix (Vertex Stage)
    const VkPushConstantRange pcRange{
        VK_SHADER_STAGE_VERTEX_BIT,
        0,
        sizeof(float) * 16
    };

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount         = 0;
    layoutInfo.pSetLayouts            = nullptr;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges    = &pcRange;

    if (vkCreatePipelineLayout(m_device, &layoutInfo, nullptr, &m_pipelineLayout) != VK_SUCCESS) {
        return false;
    }

    // 2. Load Shaders
    auto vertSpv = LoadSPIRV("debug_line.vert.spv");
    auto fragSpv = LoadSPIRV("debug_line.frag.spv");

    if (vertSpv.empty() || fragSpv.empty()) {
        LOG_ERROR(core::LogCategory::Render, "[DebugLinePass] Failed to locate debug line SPIR-V shaders!");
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

    // 3. Vertex Input State (DebugVertex: pos at loc 0, color at loc 1)
    const VkVertexInputBindingDescription bindingDesc{
        0,
        sizeof(DebugVertex),
        VK_VERTEX_INPUT_RATE_VERTEX
    };

    const std::array<VkVertexInputAttributeDescription, 2> attrDescs = {{
        { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(DebugVertex, pos) },
        { 1, 0, VK_FORMAT_R8G8B8A8_UNORM,   offsetof(DebugVertex, color) }
    }};

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType                           = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount   = 1;
    vertexInput.pVertexBindingDescriptions      = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrDescs.size());
    vertexInput.pVertexAttributeDescriptions    = attrDescs.data();

    // 4. Input Assembly: VK_PRIMITIVE_TOPOLOGY_LINE_LIST
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;

    // 5. Dynamic Viewport and Scissor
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

    // 6. Rasterization with Depth Bias to prevent Z-fighting on world surfaces
    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType                   = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode             = VK_POLYGON_MODE_LINE;
    rasterizer.cullMode                = VK_CULL_MODE_NONE;
    rasterizer.frontFace               = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.lineWidth               = 1.0f;
    rasterizer.depthBiasEnable         = VK_TRUE;
    rasterizer.depthBiasConstantFactor = -2.0f; // Negative bias pulls lines slightly toward camera
    rasterizer.depthBiasSlopeFactor    = -2.0f;
    rasterizer.depthBiasClamp          = 0.0f;

    // 7. Multisampling (MSAA 4x)
    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = msaaSamples;

    // 8. Depth / Stencil: depthTestEnable = VK_TRUE, depthCompareOp = LESS_OR_EQUAL
    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable  = VK_TRUE;
    depthStencil.depthWriteEnable = VK_FALSE; // Overlay lines do not occlude future geometry
    depthStencil.depthCompareOp   = VK_COMPARE_OP_LESS_OR_EQUAL;

    // 9. Color Blend: Alpha Blending for clean anti-aliased or transparent lines
    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable         = VK_TRUE;
    colorBlendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    colorBlendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    colorBlendAttachment.colorBlendOp        = VK_BLEND_OP_ADD;
    colorBlendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    colorBlendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    colorBlendAttachment.alphaBlendOp        = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments    = &colorBlendAttachment;

    // 10. Construct Pipeline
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
    pipelineInfo.layout              = m_pipelineLayout;
    pipelineInfo.renderPass          = renderPass;
    pipelineInfo.subpass             = 0;

    const VkResult res = vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_pipeline);

    vkDestroyShaderModule(m_device, vertModule, nullptr);
    vkDestroyShaderModule(m_device, fragModule, nullptr);

    return res == VK_SUCCESS;
}

bool DebugLinePass::CreateBuffers() noexcept {
    for (size_t f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        VkBufferCreateInfo bufInfo{};
        bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufInfo.size  = BUFFER_SIZE_BYTES;
        bufInfo.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_CPU_TO_GPU;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

        VmaAllocationInfo resultAllocInfo{};
        if (vmaCreateBuffer(
                m_allocator,
                &bufInfo,
                &allocInfo,
                &m_vertexBuffers[f],
                &m_allocations[f],
                &resultAllocInfo) != VK_SUCCESS) {
            return false;
        }

        m_mappedVertices[f] = reinterpret_cast<DebugVertex*>(resultAllocInfo.pMappedData);
        m_vertexCounts[f]   = 0;
    }

    return true;
}

void DebugLinePass::DestroyBuffers() noexcept {
    for (size_t f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        if (m_vertexBuffers[f] != VK_NULL_HANDLE) {
            vmaDestroyBuffer(m_allocator, m_vertexBuffers[f], m_allocations[f]);
            m_vertexBuffers[f]  = VK_NULL_HANDLE;
            m_allocations[f]    = VK_NULL_HANDLE;
            m_mappedVertices[f] = nullptr;
            m_vertexCounts[f]   = 0;
        }
    }
}

void DebugLinePass::BeginFrame(uint32_t frameIndex) noexcept {
    m_currentFrame = frameIndex % MAX_FRAMES_IN_FLIGHT;
    m_vertexCounts[m_currentFrame] = 0;
}

void DebugLinePass::Update(float dt) noexcept {
    if (dt <= 0.0f) return;

    // 1. Compact persistent hitscan lines
    for (size_t i = 0; i < m_persistentLineCount; ) {
        m_persistentLines[i].remainingTime -= dt;
        if (m_persistentLines[i].remainingTime <= 0.0f) {
            m_persistentLines[i] = m_persistentLines[m_persistentLineCount - 1];
            --m_persistentLineCount;
        } else {
            ++i;
        }
    }

    // 2. Compact persistent swept capsules
    for (size_t i = 0; i < m_persistentCapsuleCount; ) {
        m_persistentCapsules[i].remainingTime -= dt;
        if (m_persistentCapsules[i].remainingTime <= 0.0f) {
            m_persistentCapsules[i] = m_persistentCapsules[m_persistentCapsuleCount - 1];
            --m_persistentCapsuleCount;
        } else {
            ++i;
        }
    }

    // 3. Compact persistent bullet impact decal holes
    for (size_t i = 0; i < m_persistentImpactCount; ) {
        m_persistentImpacts[i].remainingTime -= dt;
        if (m_persistentImpacts[i].remainingTime <= 0.0f) {
            m_persistentImpacts[i] = m_persistentImpacts[m_persistentImpactCount - 1];
            --m_persistentImpactCount;
        } else {
            ++i;
        }
    }
}

void DebugLinePass::DrawLine(const simulation::Vec3& start, const simulation::Vec3& end, uint32_t color) noexcept {
    const uint32_t currentCount = m_vertexCounts[m_currentFrame];
    if (currentCount + 2 > MAX_VERTICES) {
        return; // Ring buffer full: zero heap allocations, discard excess
    }

    DebugVertex* dest = m_mappedVertices[m_currentFrame] + currentCount;
    dest[0].pos   = start;
    dest[0].color = color;
    dest[1].pos   = end;
    dest[1].color = color;

    m_vertexCounts[m_currentFrame] = currentCount + 2;
}

void DebugLinePass::DrawOBB(const simulation::OBB& obb, uint32_t color) noexcept {
    const simulation::Vec3 e0 = obb.axes[0] * obb.extents.x;
    const simulation::Vec3 e1 = obb.axes[1] * obb.extents.y;
    const simulation::Vec3 e2 = obb.axes[2] * obb.extents.z;

    const simulation::Vec3 c[8] = {
        obb.center - e0 - e1 - e2, // 0: ---
        obb.center + e0 - e1 - e2, // 1: +--
        obb.center + e0 + e1 - e2, // 2: ++-
        obb.center - e0 + e1 - e2, // 3: -+-
        obb.center - e0 - e1 + e2, // 4: --+
        obb.center + e0 - e1 + e2, // 5: +-+
        obb.center + e0 + e1 + e2, // 6: +++
        obb.center - e0 + e1 + e2  // 7: -++
    };

    // Bottom square
    DrawLine(c[0], c[1], color);
    DrawLine(c[1], c[2], color);
    DrawLine(c[2], c[3], color);
    DrawLine(c[3], c[0], color);

    // Top square
    DrawLine(c[4], c[5], color);
    DrawLine(c[5], c[6], color);
    DrawLine(c[6], c[7], color);
    DrawLine(c[7], c[4], color);

    // Vertical pillars
    DrawLine(c[0], c[4], color);
    DrawLine(c[1], c[5], color);
    DrawLine(c[2], c[6], color);
    DrawLine(c[3], c[7], color);
}

void DebugLinePass::DrawAABB(const simulation::Vec3& min, const simulation::Vec3& max, uint32_t color) noexcept {
    simulation::OBB obb{};
    obb.center     = (min + max) * 0.5f;
    obb.extents    = (max - min) * 0.5f;
    obb.axes[0]    = simulation::Vec3{1.0f, 0.0f, 0.0f};
    obb.axes[1]    = simulation::Vec3{0.0f, 1.0f, 0.0f};
    obb.axes[2]    = simulation::Vec3{0.0f, 0.0f, 1.0f};
    DrawOBB(obb, color);
}

void DebugLinePass::DrawSphere(const simulation::Vec3& center, float radius, uint32_t color, int segments) noexcept {
    if (segments < 4) segments = 4;
    constexpr float PI2 = 6.28318530717958647692f;
    const float step = PI2 / static_cast<float>(segments);

    // 1. XY Plane circle
    for (int i = 0; i < segments; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const simulation::Vec3 p0 = center + simulation::Vec3{std::cos(a0) * radius, std::sin(a0) * radius, 0.0f};
        const simulation::Vec3 p1 = center + simulation::Vec3{std::cos(a1) * radius, std::sin(a1) * radius, 0.0f};
        DrawLine(p0, p1, color);
    }

    // 2. XZ Plane circle
    for (int i = 0; i < segments; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const simulation::Vec3 p0 = center + simulation::Vec3{std::cos(a0) * radius, 0.0f, std::sin(a0) * radius};
        const simulation::Vec3 p1 = center + simulation::Vec3{std::cos(a1) * radius, 0.0f, std::sin(a1) * radius};
        DrawLine(p0, p1, color);
    }

    // 3. YZ Plane circle
    for (int i = 0; i < segments; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const simulation::Vec3 p0 = center + simulation::Vec3{0.0f, std::cos(a0) * radius, std::sin(a0) * radius};
        const simulation::Vec3 p1 = center + simulation::Vec3{0.0f, std::cos(a1) * radius, std::sin(a1) * radius};
        DrawLine(p0, p1, color);
    }
}

void DebugLinePass::DrawCapsule(const simulation::Vec3& center, float radius, float halfHeight, uint32_t color, int segments) noexcept {
    if (segments < 4) segments = 4;
    const float cylHalfH = std::max(0.0f, halfHeight - radius);
    const simulation::Vec3 topCenter    = center + simulation::Vec3{0.0f, 0.0f, cylHalfH};
    const simulation::Vec3 bottomCenter = center - simulation::Vec3{0.0f, 0.0f, cylHalfH};

    constexpr float PI2 = 6.28318530717958647692f;
    const float step = PI2 / static_cast<float>(segments);

    // Horizontal rings at cylinder top and bottom caps
    for (int i = 0; i < segments; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const simulation::Vec3 offset0{std::cos(a0) * radius, std::sin(a0) * radius, 0.0f};
        const simulation::Vec3 offset1{std::cos(a1) * radius, std::sin(a1) * radius, 0.0f};

        DrawLine(topCenter + offset0, topCenter + offset1, color);
        DrawLine(bottomCenter + offset0, bottomCenter + offset1, color);
    }

    // 4 vertical cylinder struts
    DrawLine(bottomCenter + simulation::Vec3{radius, 0.0f, 0.0f},  topCenter + simulation::Vec3{radius, 0.0f, 0.0f},  color);
    DrawLine(bottomCenter - simulation::Vec3{radius, 0.0f, 0.0f},  topCenter - simulation::Vec3{radius, 0.0f, 0.0f},  color);
    DrawLine(bottomCenter + simulation::Vec3{0.0f, radius, 0.0f},  topCenter + simulation::Vec3{0.0f, radius, 0.0f},  color);
    DrawLine(bottomCenter - simulation::Vec3{0.0f, radius, 0.0f},  topCenter - simulation::Vec3{0.0f, radius, 0.0f},  color);

    // Top dome half-arcs
    const int halfSegments = segments / 2;
    constexpr float PI = 3.14159265358979323846f;
    const float arcStep = PI / static_cast<float>(halfSegments);

    for (int i = 0; i < halfSegments; ++i) {
        const float a0 = static_cast<float>(i) * arcStep;
        const float a1 = static_cast<float>(i + 1) * arcStep;

        // XZ arc top
        DrawLine(
            topCenter + simulation::Vec3{std::cos(a0) * radius, 0.0f, std::sin(a0) * radius},
            topCenter + simulation::Vec3{std::cos(a1) * radius, 0.0f, std::sin(a1) * radius},
            color
        );
        // YZ arc top
        DrawLine(
            topCenter + simulation::Vec3{0.0f, std::cos(a0) * radius, std::sin(a0) * radius},
            topCenter + simulation::Vec3{0.0f, std::cos(a1) * radius, std::sin(a1) * radius},
            color
        );

        // XZ arc bottom
        DrawLine(
            bottomCenter + simulation::Vec3{std::cos(a0) * radius, 0.0f, -std::sin(a0) * radius},
            bottomCenter + simulation::Vec3{std::cos(a1) * radius, 0.0f, -std::sin(a1) * radius},
            color
        );
        // YZ arc bottom
        DrawLine(
            bottomCenter + simulation::Vec3{0.0f, std::cos(a0) * radius, -std::sin(a0) * radius},
            bottomCenter + simulation::Vec3{0.0f, std::cos(a1) * radius, -std::sin(a1) * radius},
            color
        );
    }
}

void DebugLinePass::DrawSweptCapsule(
    const simulation::Vec3& start,
    const simulation::Vec3& end,
    float radius,
    float halfHeight,
    uint32_t color
) noexcept {
    // 1. Draw endpoints
    DrawCapsule(start, radius, halfHeight, color, 8);
    DrawCapsule(end, radius, halfHeight, color, 8);

    // 2. Draw swept motion rails connecting the start and end positions
    const float cylHalfH = std::max(0.0f, halfHeight - radius);
    const simulation::Vec3 offsets[4] = {
        { radius,  0.0f,  cylHalfH},
        {-radius,  0.0f,  cylHalfH},
        { 0.0f,   radius, cylHalfH},
        { 0.0f,  -radius, cylHalfH}
    };
    const simulation::Vec3 bottomOffsets[4] = {
        { radius,  0.0f, -cylHalfH},
        {-radius,  0.0f, -cylHalfH},
        { 0.0f,   radius, -cylHalfH},
        { 0.0f,  -radius, -cylHalfH}
    };

    for (int i = 0; i < 4; ++i) {
        DrawLine(start + offsets[i], end + offsets[i], color);
        DrawLine(start + bottomOffsets[i], end + bottomOffsets[i], color);
    }

    // Center trajectory line
    DrawLine(start, end, color);
}

void DebugLinePass::DrawPlayerHitboxes(const simulation::PlayerStateHot& state) noexcept {
    constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
    const float yawRad   = state.viewAngles.y * DEG2RAD;
    const float pitchRad = state.viewAngles.x * DEG2RAD;

    // Body Orientation Basis Axes
    const simulation::Vec3 forward{std::cos(yawRad), std::sin(yawRad), 0.0f};
    const simulation::Vec3 right{std::sin(yawRad), -std::cos(yawRad), 0.0f};
    const simulation::Vec3 up{0.0f, 0.0f, 1.0f};

    // Stance scale (crouch compression)
    const bool isCrouched = (state.flags & simulation::PlayerFlags::DUCKING) != 0;
    const float heightScale = isCrouched ? 0.75f : 1.0f;

    // 1. Head Hitbox (Oriented with both pitch and yaw)
    {
        simulation::OBB head{};
        const float headZOffset = isCrouched ? 20.0f : 28.0f;
        head.center  = state.position + up * headZOffset;
        head.extents = simulation::Vec3{7.0f, 7.0f, 8.0f};

        const simulation::Vec3 headForward{
            std::cos(yawRad) * std::cos(pitchRad),
            std::sin(yawRad) * std::cos(pitchRad),
            std::sin(pitchRad)
        };
        head.axes[0] = headForward.Normalized();
        head.axes[1] = right;
        head.axes[2] = head.axes[1].Cross(head.axes[0]).Normalized();

        DrawOBB(head, DebugColors::Yellow);
        DrawSphere(head.center, 7.5f, DebugColors::Orange, 8); // Head sphere visualizer
    }

    // 2. Chest (Upper Torso) OBB
    {
        simulation::OBB chest{};
        const float chestZOffset = isCrouched ? 8.0f : 12.0f;
        chest.center  = state.position + up * chestZOffset;
        chest.extents = simulation::Vec3{9.0f, 13.0f, 8.0f * heightScale};
        chest.axes[0] = forward;
        chest.axes[1] = right;
        chest.axes[2] = up;

        DrawOBB(chest, DebugColors::Cyan);
    }

    // 3. Pelvis (Lower Torso) OBB
    {
        simulation::OBB pelvis{};
        const float pelvisZOffset = isCrouched ? -1.0f : 0.0f;
        pelvis.center  = state.position + up * pelvisZOffset;
        pelvis.extents = simulation::Vec3{9.5f, 12.5f, 5.0f * heightScale};
        pelvis.axes[0] = forward;
        pelvis.axes[1] = right;
        pelvis.axes[2] = up;

        DrawOBB(pelvis, DebugColors::Green);
    }

    // 4. Limbs (Arms & Legs) OBBs
    {
        // Arms
        simulation::OBB arms{};
        const float armsZOffset = isCrouched ? 5.0f : 7.0f;
        arms.center  = state.position + up * armsZOffset;
        arms.extents = simulation::Vec3{10.0f, 21.0f, 9.0f * heightScale};
        arms.axes[0] = forward;
        arms.axes[1] = right;
        arms.axes[2] = up;

        DrawOBB(arms, DebugColors::White);

        // Legs
        simulation::OBB legs{};
        const float legsZOffset = isCrouched ? -14.0f : -20.0f;
        legs.center  = state.position + up * legsZOffset;
        legs.extents = simulation::Vec3{11.0f, 12.0f, 15.0f * heightScale};
        legs.axes[0] = forward;
        legs.axes[1] = right;
        legs.axes[2] = up;

        DrawOBB(legs, DebugColors::Magenta);
    }
}

void DebugLinePass::DrawCollisionGeometry(const simulation::CollisionWorld& world, uint32_t color) noexcept {
    const float* verts          = world.GetStaticVertices();
    const size_t vertCount      = world.GetStaticVertexCount();
    const uint32_t* indices     = world.GetStaticIndices();
    const size_t indexCount     = world.GetStaticIndexCount();

    if (!verts || vertCount == 0 || !indices || indexCount < 3) {
        return;
    }

    // Wireframe all active static triangles
    for (size_t i = 0; i + 2 < indexCount; i += 3) {
        const uint32_t i0 = indices[i + 0];
        const uint32_t i1 = indices[i + 1];
        const uint32_t i2 = indices[i + 2];

        if (i0 >= vertCount || i1 >= vertCount || i2 >= vertCount) continue;

        const simulation::Vec3 v0{verts[i0 * 3 + 0], verts[i0 * 3 + 1], verts[i0 * 3 + 2]};
        const simulation::Vec3 v1{verts[i1 * 3 + 0], verts[i1 * 3 + 1], verts[i1 * 3 + 2]};
        const simulation::Vec3 v2{verts[i2 * 3 + 0], verts[i2 * 3 + 1], verts[i2 * 3 + 2]};

        DrawLine(v0, v1, color);
        DrawLine(v1, v2, color);
        DrawLine(v2, v0, color);

        // Prevent overflow if collision mesh is huge
        if (m_vertexCounts[m_currentFrame] >= MAX_VERTICES) {
            break;
        }
    }
}

void DebugLinePass::AddHitscanTrace(const simulation::Vec3& from, const simulation::Vec3& to, bool hit) noexcept {
    const uint32_t traceColor = hit ? DebugColors::Green : DebugColors::Red;

    if (m_persistentLineCount < MAX_PERSISTENT_LINES) {
        m_persistentLines[m_persistentLineCount++] = { from, to, traceColor, 2.0f };
    } else {
        // Recycle slot 0
        m_persistentLines[0] = { from, to, traceColor, 2.0f };
    }
}

void DebugLinePass::AddHitscanRay(const simulation::Vec3& from, const simulation::Vec3& to, float duration, uint32_t color) noexcept {
    if (m_persistentLineCount < MAX_PERSISTENT_LINES) {
        m_persistentLines[m_persistentLineCount++] = { from, to, color, duration };
    } else {
        // Recycle slot 0
        m_persistentLines[0] = { from, to, color, duration };
    }
}

void DebugLinePass::AddSweptCapsuleTrajectory(
    const simulation::Vec3& start,
    const simulation::Vec3& end,
    float radius,
    float halfHeight
) noexcept {
    if (m_persistentCapsuleCount < MAX_PERSISTENT_CAPSULES) {
        m_persistentCapsules[m_persistentCapsuleCount++] = { start, end, radius, halfHeight, DebugColors::Cyan, 2.0f };
    } else {
        m_persistentCapsules[0] = { start, end, radius, halfHeight, DebugColors::Cyan, 2.0f };
    }
}

void DebugLinePass::AddBulletImpact(
    const simulation::Vec3& position,
    const simulation::Vec3& normal,
    float duration,
    uint32_t color
) noexcept {
    if (m_persistentImpactCount < MAX_PERSISTENT_IMPACTS) {
        m_persistentImpacts[m_persistentImpactCount++] = { position, normal, color, duration };
    } else {
        m_persistentImpacts[0] = { position, normal, color, duration };
    }
}

void DebugLinePass::DrawBulletImpact(
    const simulation::Vec3& position,
    const simulation::Vec3& normal,
    uint32_t color,
    float radius
) noexcept {
    // 1. Build an orthonormal basis on the surface tangent plane
    simulation::Vec3 norm = normal;
    if (norm.LengthSq() < 0.001f) {
        norm = simulation::Vec3{0.0f, 0.0f, 1.0f};
    } else {
        norm = norm.Normalized();
    }

    const simulation::Vec3 upGuide = (std::abs(norm.z) < 0.9f)
        ? simulation::Vec3{0.0f, 0.0f, 1.0f}
        : simulation::Vec3{1.0f, 0.0f, 0.0f};

    const simulation::Vec3 tangent   = norm.Cross(upGuide).Normalized();
    const simulation::Vec3 bitangent = norm.Cross(tangent).Normalized();

    // Pull slightly along the normal (2mm) to guarantee zero Z-fighting on wall surfaces
    const simulation::Vec3 center = position + norm * 0.002f;

    // 2. Draw 8-segment outer circle for the bullet hole ring
    constexpr int HOLE_SEGMENTS = 8;
    constexpr float TWO_PI = 6.28318530717958647692f;
    constexpr float STEP = TWO_PI / static_cast<float>(HOLE_SEGMENTS);

    for (int i = 0; i < HOLE_SEGMENTS; ++i) {
        const float a0 = static_cast<float>(i) * STEP;
        const float a1 = static_cast<float>(i + 1) * STEP;

        const simulation::Vec3 p0 = center + (tangent * (std::cos(a0) * radius)) + (bitangent * (std::sin(a0) * radius));
        const simulation::Vec3 p1 = center + (tangent * (std::cos(a1) * radius)) + (bitangent * (std::sin(a1) * radius));

        DrawLine(p0, p1, color);
    }

    // 3. Draw high-contrast impact crosshairs inside the hole for crisp tactical visibility
    const float crossRadius = radius * 0.75f;
    DrawLine(center - tangent * crossRadius,   center + tangent * crossRadius,   color);
    DrawLine(center - bitangent * crossRadius, center + bitangent * crossRadius, color);

    // 4. Subtle normal spike pointing outward (gives 3D depth to the impact hole)
    DrawLine(center, center + norm * (radius * 0.5f), DebugColors::Orange);
}

void DebugLinePass::Render(
    VkCommandBuffer cmd,
    const float viewProj[16],
    uint32_t frameIndex,
    const simulation::CollisionWorld* collisionWorld,
    const simulation::PlayerStateHot* localPlayer,
    const client::RemoteEntityManager* remoteEntities
) noexcept {
    BeginFrame(frameIndex);

    // 1. Check lock-free Console Variables every frame (never cached across frames)
    const bool drawHitboxes      = core::cl_drawhitboxes.GetBool();
    const bool showCollision     = core::r_showCollision.GetBool();
    const bool drawBulletTracer  = core::r_drawbullettracer.GetBool();
    const bool drawBulletImpact  = core::r_drawbulletimpact.GetBool();

    // 2. Render persistent hitscan traces (gun fire rays)
    if (drawBulletTracer) {
        for (size_t i = 0; i < m_persistentLineCount; ++i) {
            DrawLine(m_persistentLines[i].start, m_persistentLines[i].end, m_persistentLines[i].color);
        }
    }

    // 3. Render persistent bullet impact decal holes (CS / Valorant style bullet holes)
    if (drawBulletImpact) {
        for (size_t i = 0; i < m_persistentImpactCount; ++i) {
            DrawBulletImpact(
                m_persistentImpacts[i].position,
                m_persistentImpacts[i].normal,
                m_persistentImpacts[i].color,
                0.035f // 35mm bullet hole diameter
            );
        }
    }

    // 4. Authoritative player hitboxes if cl_drawhitboxes is enabled
    if (drawHitboxes) {
        if (localPlayer) {
            DrawPlayerHitboxes(*localPlayer);
        }
        if (remoteEntities) {
            remoteEntities->ForEachActiveEntity([this](uint32_t /*id*/, const client::RemoteEntityInterpolatedState& state) {
                simulation::PlayerStateHot hot{};
                hot.position   = state.position;
                hot.viewAngles = state.viewAngles;
                hot.flags      = state.flags;
                DrawPlayerHitboxes(hot);
            });
        }
    }

    // 5. Render persistent swept kinematic capsule trajectories (jump/land debug)
    if (showCollision) {
        for (size_t i = 0; i < m_persistentCapsuleCount; ++i) {
            DrawSweptCapsule(
                m_persistentCapsules[i].start,
                m_persistentCapsules[i].end,
                m_persistentCapsules[i].radius,
                m_persistentCapsules[i].halfHeight,
                m_persistentCapsules[i].color
            );
        }
    }

    // 6. Wireframe active map collision hulls if r_showCollision is enabled
    if (showCollision && collisionWorld) {
        DrawCollisionGeometry(*collisionWorld, DebugColors::Orange);
    }

    const uint32_t count = m_vertexCounts[m_currentFrame];
    if (count == 0 || m_pipeline == VK_NULL_HANDLE) {
        return;
    }

    // 6. Bind Graphics Pipeline, Push Constants, and Draw Lines
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);

    vkCmdPushConstants(
        cmd,
        m_pipelineLayout,
        VK_SHADER_STAGE_VERTEX_BIT,
        0,
        sizeof(float) * 16,
        viewProj
    );

    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertexBuffers[m_currentFrame], &offset);

    vkCmdDraw(cmd, count, 1, 0, 0);
}

} // namespace client::renderer
