#include "ForwardRenderer.hpp"
#include "VulkanTextureUpload.hpp"

#include <iostream>
#include <fstream>
#include <cmath>
#include <cstring>
#include <algorithm>

namespace client::renderer {

// -----------------------------------------------------------------------------
// Matrix Math Helpers
// -----------------------------------------------------------------------------
static void MatrixMultiply(float out[16], const float a[16], const float b[16]) {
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

static void SetIdentity(float m[16]) {
    std::fill_n(m, 16, 0.0f);
    m[0] = 1.0f; m[5] = 1.0f; m[10] = 1.0f; m[15] = 1.0f;
}

void Camera::ComputeMatrices(
    float outView[16],
    float outProj[16],
    float outViewProj[16]
) const noexcept {
    constexpr float DEG2RAD = 3.14159265358979323846f / 180.0f;
    const float pitchRad = viewAngles.x * DEG2RAD;
    const float yawRad   = viewAngles.y * DEG2RAD;

    // View Direction Vectors
    const simulation::Vec3 forward{
        std::cos(pitchRad) * std::cos(yawRad),
        std::cos(pitchRad) * std::sin(yawRad),
        std::sin(pitchRad)
    };

    const simulation::Vec3 worldUp{0.0f, 0.0f, 1.0f};
    const simulation::Vec3 right = forward.Cross(worldUp).Normalized();
    const simulation::Vec3 up    = right.Cross(forward).Normalized();

    // 1. Column-major LookAt View Matrix
    outView[0]  = right.x;
    outView[1]  = up.x;
    outView[2]  = -forward.x;
    outView[3]  = 0.0f;

    outView[4]  = right.y;
    outView[5]  = up.y;
    outView[6]  = -forward.y;
    outView[7]  = 0.0f;

    outView[8]  = right.z;
    outView[9]  = up.z;
    outView[10] = -forward.z;
    outView[11] = 0.0f;

    outView[12] = -right.Dot(position);
    outView[13] = -up.Dot(position);
    outView[14] = forward.Dot(position);
    outView[15] = 1.0f;

    // 2. Vulkan Perspective Projection (Depth [0, 1], Inverted Y)
    const float fovRad = fovDegrees * DEG2RAD;
    const float f = 1.0f / std::tan(fovRad * 0.5f);

    std::fill_n(outProj, 16, 0.0f);
    outProj[0]  = f / aspect;
    outProj[5]  = -f; // Vulkan Y-flip
    outProj[10] = zFar / (zNear - zFar);
    outProj[11] = -1.0f;
    outProj[14] = (zNear * zFar) / (zNear - zFar);

    // 3. View-Projection Compound
    MatrixMultiply(outViewProj, outProj, outView);
}

// -----------------------------------------------------------------------------
// ForwardRenderer Implementation
// -----------------------------------------------------------------------------
ForwardRenderer::~ForwardRenderer() noexcept {
    Shutdown();
}

bool ForwardRenderer::Initialize(
    VulkanContext& context,
    uint32_t width,
    uint32_t height
) noexcept {
    m_context   = &context;
    m_device    = context.GetDevice();
    m_allocator = context.GetAllocator();
    m_extent    = VkExtent2D{width, height};

    // 1. Initialize RenderPass (4x MSAA Color/Depth + Resolve)
    const VkFormat colorFormat = context.GetSwapchain().imageFormat;
    if (!m_renderPass.Initialize(m_device, colorFormat)) {
        return false;
    }

    if (!m_renderPass.CreateMsaaTargets(m_allocator, m_extent, colorFormat)) {
        return false;
    }

    // 2. Initialize Clustered Lighting SSBO Buffers
    m_clusteredLighting.Init(m_device, m_allocator, width, height);

    // 3. Create Descriptor Sets and Layouts
    if (!CreateDescriptorSetLayout()) {
        return false;
    }

    if (!CreateDescriptorPoolAndSets()) {
        return false;
    }

    UpdateDescriptorSets();

    // 4. Create Compute and Graphics Pipelines
    if (!CreatePipelines()) {
        return false;
    }

    // 5. Build Framebuffers for each Swapchain Image
    if (!CreateFramebuffers()) {
        return false;
    }

    std::cout << "[ForwardRenderer] Initialized Forward+ pipeline (Double-buffered, 4x MSAA)." << std::endl;
    return true;
}

void ForwardRenderer::Shutdown() noexcept {
    if (m_device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_device);

        DestroyFramebuffers();

        if (m_graphicsPipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(m_device, m_graphicsPipeline, nullptr);
            m_graphicsPipeline = VK_NULL_HANDLE;
        }
        if (m_graphicsPipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(m_device, m_graphicsPipelineLayout, nullptr);
            m_graphicsPipelineLayout = VK_NULL_HANDLE;
        }

        if (m_cullPipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(m_device, m_cullPipeline, nullptr);
            m_cullPipeline = VK_NULL_HANDLE;
        }
        if (m_cullPipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(m_device, m_cullPipelineLayout, nullptr);
            m_cullPipelineLayout = VK_NULL_HANDLE;
        }

        // Clean up fallback textures & sampler
        if (m_whiteImageView != VK_NULL_HANDLE) {
            vkDestroyImageView(m_device, m_whiteImageView, nullptr);
            m_whiteImageView = VK_NULL_HANDLE;
        }
        if (m_whiteImage != VK_NULL_HANDLE) {
            vmaDestroyImage(m_allocator, m_whiteImage, m_whiteAllocation);
            m_whiteImage = VK_NULL_HANDLE;
            m_whiteAllocation = VK_NULL_HANDLE;
        }
        if (m_flatNormalImageView != VK_NULL_HANDLE) {
            vkDestroyImageView(m_device, m_flatNormalImageView, nullptr);
            m_flatNormalImageView = VK_NULL_HANDLE;
        }
        if (m_flatNormalImage != VK_NULL_HANDLE) {
            vmaDestroyImage(m_allocator, m_flatNormalImage, m_flatNormalAllocation);
            m_flatNormalImage = VK_NULL_HANDLE;
            m_flatNormalAllocation = VK_NULL_HANDLE;
        }
        if (m_materialSampler != VK_NULL_HANDLE) {
            vkDestroySampler(m_device, m_materialSampler, nullptr);
            m_materialSampler = VK_NULL_HANDLE;
        }

        // Clean up Camera UBO buffers
        for (size_t f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
            if (m_cameraBuffers[f] != VK_NULL_HANDLE) {
                vmaDestroyBuffer(m_allocator, m_cameraBuffers[f], m_cameraAllocations[f]);
                m_cameraBuffers[f] = VK_NULL_HANDLE;
                m_cameraAllocations[f] = VK_NULL_HANDLE;
                m_cameraMapped[f] = nullptr;
            }
        }

        if (m_descriptorPool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(m_device, m_descriptorPool, nullptr);
            m_descriptorPool = VK_NULL_HANDLE;
        }

        if (m_materialSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(m_device, m_materialSetLayout, nullptr);
            m_materialSetLayout = VK_NULL_HANDLE;
        }
        if (m_lightingSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(m_device, m_lightingSetLayout, nullptr);
            m_lightingSetLayout = VK_NULL_HANDLE;
        }
        if (m_cameraSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(m_device, m_cameraSetLayout, nullptr);
            m_cameraSetLayout = VK_NULL_HANDLE;
        }
    }

    m_clusteredLighting.Shutdown();
    m_renderPass.DestroyMsaaTargets(m_allocator);
    m_renderPass.Shutdown();

    m_device    = VK_NULL_HANDLE;
    m_allocator = VK_NULL_HANDLE;
    m_context   = nullptr;
}

bool ForwardRenderer::OnResize(uint32_t newWidth, uint32_t newHeight) noexcept {
    if (newWidth == 0 || newHeight == 0) return false;
    if (m_device == VK_NULL_HANDLE) return false;

    vkDeviceWaitIdle(m_device);
    m_extent = VkExtent2D{newWidth, newHeight};

    // Re-create MSAA targets and Clustered Lighting grids
    const VkFormat colorFormat = m_context->GetSwapchain().imageFormat;
    m_renderPass.CreateMsaaTargets(m_allocator, m_extent, colorFormat);
    m_clusteredLighting.OnResize(newWidth, newHeight);

    // Update descriptors to point to resized SSBOs
    UpdateDescriptorSets();

    // Re-create swapchain framebuffers
    DestroyFramebuffers();
    return CreateFramebuffers();
}

bool ForwardRenderer::CreateDescriptorSetLayout() noexcept {
    // -------------------------------------------------------------------------
    // Set 0: Camera UBO (Vertex & Fragment)
    // -------------------------------------------------------------------------
    const VkDescriptorSetLayoutBinding cameraBinding{
        0,
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        1,
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        nullptr
    };

    VkDescriptorSetLayoutCreateInfo cameraLayoutInfo{};
    cameraLayoutInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    cameraLayoutInfo.bindingCount = 1;
    cameraLayoutInfo.pBindings    = &cameraBinding;

    if (vkCreateDescriptorSetLayout(m_device, &cameraLayoutInfo, nullptr, &m_cameraSetLayout) != VK_SUCCESS) {
        return false;
    }

    // -------------------------------------------------------------------------
    // Set 1: Clustered Lighting 5 Storage Buffers (Compute & Fragment)
    // -------------------------------------------------------------------------
    const std::array<VkDescriptorSetLayoutBinding, 5> lightingBindings = {{
        { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
        { 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
        { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
        { 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
        { 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }
    }};

    VkDescriptorSetLayoutCreateInfo lightingLayoutInfo{};
    lightingLayoutInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    lightingLayoutInfo.bindingCount = static_cast<uint32_t>(lightingBindings.size());
    lightingLayoutInfo.pBindings    = lightingBindings.data();

    if (vkCreateDescriptorSetLayout(m_device, &lightingLayoutInfo, nullptr, &m_lightingSetLayout) != VK_SUCCESS) {
        return false;
    }

    // -------------------------------------------------------------------------
    // Set 2: Material Albedo Map (Binding 0) & Normal Map (Binding 1)
    // -------------------------------------------------------------------------
    const std::array<VkDescriptorSetLayoutBinding, 2> materialBindings = {{
        { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
        { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr }
    }};

    VkDescriptorSetLayoutCreateInfo materialLayoutInfo{};
    materialLayoutInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    materialLayoutInfo.bindingCount = static_cast<uint32_t>(materialBindings.size());
    materialLayoutInfo.pBindings    = materialBindings.data();

    return vkCreateDescriptorSetLayout(m_device, &materialLayoutInfo, nullptr, &m_materialSetLayout) == VK_SUCCESS;
}

bool ForwardRenderer::CreateDescriptorPoolAndSets() noexcept {
    const std::array<VkDescriptorPoolSize, 3> poolSizes = {{
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, static_cast<uint32_t>(MAX_FRAMES_IN_FLIGHT) },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 5 * static_cast<uint32_t>(MAX_FRAMES_IN_FLIGHT) },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 256 }
    }};

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes    = poolSizes.data();
    poolInfo.maxSets       = static_cast<uint32_t>(MAX_FRAMES_IN_FLIGHT * 2 + 128);

    if (vkCreateDescriptorPool(m_device, &poolInfo, nullptr, &m_descriptorPool) != VK_SUCCESS) {
        return false;
    }

    // Allocate Set 0 (Camera UBO) sets
    const std::array<VkDescriptorSetLayout, MAX_FRAMES_IN_FLIGHT> cameraLayouts = {
        m_cameraSetLayout,
        m_cameraSetLayout
    };
    VkDescriptorSetAllocateInfo camAllocInfo{};
    camAllocInfo.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    camAllocInfo.descriptorPool     = m_descriptorPool;
    camAllocInfo.descriptorSetCount = static_cast<uint32_t>(cameraLayouts.size());
    camAllocInfo.pSetLayouts        = cameraLayouts.data();

    if (vkAllocateDescriptorSets(m_device, &camAllocInfo, m_cameraDescriptorSets.data()) != VK_SUCCESS) {
        return false;
    }

    // Allocate Set 1 (Lighting SSBOs) sets
    const std::array<VkDescriptorSetLayout, MAX_FRAMES_IN_FLIGHT> lightingLayouts = {
        m_lightingSetLayout,
        m_lightingSetLayout
    };
    VkDescriptorSetAllocateInfo lightAllocInfo{};
    lightAllocInfo.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    lightAllocInfo.descriptorPool     = m_descriptorPool;
    lightAllocInfo.descriptorSetCount = static_cast<uint32_t>(lightingLayouts.size());
    lightAllocInfo.pSetLayouts        = lightingLayouts.data();

    if (vkAllocateDescriptorSets(m_device, &lightAllocInfo, m_lightingDescriptorSets.data()) != VK_SUCCESS) {
        return false;
    }

    // Create double-buffered persistently mapped Camera UBO buffers
    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size  = sizeof(CameraUBO);
    bufInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
    allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

    for (size_t f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        VmaAllocationInfo allocResult{};
        if (vmaCreateBuffer(m_allocator, &bufInfo, &allocInfo, &m_cameraBuffers[f], &m_cameraAllocations[f], &allocResult) != VK_SUCCESS) {
            return false;
        }
        m_cameraMapped[f] = allocResult.pMappedData;
    }

    // Create fallback textures using a transient command pool
    VkCommandPool tempPool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo cmdPoolInfo{};
    cmdPoolInfo.sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cmdPoolInfo.flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    cmdPoolInfo.queueFamilyIndex = m_context->GetQueueFamilies().graphicsFamily;
    if (vkCreateCommandPool(m_device, &cmdPoolInfo, nullptr, &tempPool) != VK_SUCCESS) {
        return false;
    }

    const bool whiteTexOk = CreateDefaultWhiteTexture(
        m_device,
        m_allocator,
        tempPool,
        m_context->GetGraphicsQueue(),
        m_whiteImage,
        m_whiteAllocation,
        m_whiteImageView
    );

    const bool normalTexOk = CreateDefaultFlatNormalTexture(
        m_device,
        m_allocator,
        tempPool,
        m_context->GetGraphicsQueue(),
        m_flatNormalImage,
        m_flatNormalAllocation,
        m_flatNormalImageView
    );

    vkDestroyCommandPool(m_device, tempPool, nullptr);

    if (!whiteTexOk || !normalTexOk) {
        return false;
    }

    // Create material linear sampler
    m_materialSampler = CreateBilinearSampler(m_device);
    if (m_materialSampler == VK_NULL_HANDLE) {
        return false;
    }

    // Create Set 2 fallback white descriptor set
    m_whiteDescriptorSet = CreateMaterialDescriptorSet(
        m_device,
        m_descriptorPool,
        m_materialSetLayout,
        m_whiteImageView,
        m_flatNormalImageView,
        m_materialSampler
    );

    return m_whiteDescriptorSet != VK_NULL_HANDLE;
}

void ForwardRenderer::UpdateDescriptorSets() noexcept {
    // 1. Update Set 0 (Camera UBO)
    for (size_t f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        const VkDescriptorBufferInfo camBufInfo{
            m_cameraBuffers[f],
            0,
            sizeof(CameraUBO)
        };

        VkWriteDescriptorSet write{};
        write.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet          = m_cameraDescriptorSets[f];
        write.dstBinding      = 0;
        write.dstArrayElement = 0;
        write.descriptorType  = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.descriptorCount = 1;
        write.pBufferInfo     = &camBufInfo;

        vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
    }

    // 2. Update Set 1 (Lighting SSBOs)
    const VkDescriptorBufferInfo bufferInfos[5] = {
        { m_clusteredLighting.GetClusterAABBBuffer(),          0, VK_WHOLE_SIZE },
        { m_clusteredLighting.GetLightBuffer(),                0, VK_WHOLE_SIZE },
        { m_clusteredLighting.GetLightGridBuffer(),            0, VK_WHOLE_SIZE },
        { m_clusteredLighting.GetGlobalLightIndexListBuffer(), 0, VK_WHOLE_SIZE },
        { m_clusteredLighting.GetGlobalLightIndexCounter(),    0, VK_WHOLE_SIZE }
    };

    for (size_t f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        std::array<VkWriteDescriptorSet, 5> writes{};
        for (uint32_t b = 0; b < 5; ++b) {
            writes[b].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[b].dstSet          = m_lightingDescriptorSets[f];
            writes[b].dstBinding      = b;
            writes[b].dstArrayElement = 0;
            writes[b].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[b].descriptorCount = 1;
            writes[b].pBufferInfo     = &bufferInfos[b];
        }
        vkUpdateDescriptorSets(m_device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }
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

    std::cerr << "[ForwardRenderer] Fatal Error: Could not locate SPIR-V shader: " << filepath << std::endl;
    return {};
}

VkShaderModule ForwardRenderer::CreateShaderModule(const uint32_t* code, size_t sizeBytes) noexcept {
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = sizeBytes;
    createInfo.pCode    = code;

    VkShaderModule shaderModule{VK_NULL_HANDLE};
    vkCreateShaderModule(m_device, &createInfo, nullptr, &shaderModule);
    return shaderModule;
}

bool ForwardRenderer::CreatePipelines() noexcept {
    // -------------------------------------------------------------------------
    // 1. Compute Pipeline: Light Culling (cluster_cull.comp)
    // -------------------------------------------------------------------------
    const VkPushConstantRange cullPCRange{
        VK_SHADER_STAGE_COMPUTE_BIT,
        0,
        sizeof(CullPushConstants)
    };

    VkPipelineLayoutCreateInfo cullLayoutInfo{};
    cullLayoutInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    cullLayoutInfo.setLayoutCount         = 1;
    cullLayoutInfo.pSetLayouts            = &m_lightingSetLayout;
    cullLayoutInfo.pushConstantRangeCount = 1;
    cullLayoutInfo.pPushConstantRanges    = &cullPCRange;

    if (vkCreatePipelineLayout(m_device, &cullLayoutInfo, nullptr, &m_cullPipelineLayout) != VK_SUCCESS) {
        return false;
    }

    const auto cullSpv = LoadSPIRV("shaders/cluster_cull.comp.spv");
    if (cullSpv.empty()) {
        std::cerr << "[ForwardRenderer] Failed to load compute shader: shaders/cluster_cull.comp.spv" << std::endl;
        return false;
    }

    VkShaderModule cullModule = CreateShaderModule(cullSpv.data(), cullSpv.size() * sizeof(uint32_t));
    if (cullModule == VK_NULL_HANDLE) {
        return false;
    }

    VkComputePipelineCreateInfo computePipelineInfo{};
    computePipelineInfo.sType  = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    computePipelineInfo.layout = m_cullPipelineLayout;
    computePipelineInfo.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    computePipelineInfo.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
    computePipelineInfo.stage.module = cullModule;
    computePipelineInfo.stage.pName  = "main";

    const VkResult compRes = vkCreateComputePipelines(m_device, VK_NULL_HANDLE, 1, &computePipelineInfo, nullptr, &m_cullPipeline);
    vkDestroyShaderModule(m_device, cullModule, nullptr);

    if (compRes != VK_SUCCESS) {
        std::cerr << "[ForwardRenderer] Failed to create compute pipeline! Result: " << compRes << std::endl;
        return false;
    }

    // -------------------------------------------------------------------------
    // 2. Graphics Pipeline: Forward+ Opaque Pass with 4x MSAA
    // -------------------------------------------------------------------------
    const VkPushConstantRange graphicsPCRange{
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        sizeof(ScenePushConstants)
    };

    const std::array<VkDescriptorSetLayout, 3> graphicsLayouts = {
        m_cameraSetLayout,
        m_lightingSetLayout,
        m_materialSetLayout
    };

    VkPipelineLayoutCreateInfo graphicsLayoutInfo{};
    graphicsLayoutInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    graphicsLayoutInfo.setLayoutCount         = static_cast<uint32_t>(graphicsLayouts.size());
    graphicsLayoutInfo.pSetLayouts            = graphicsLayouts.data();
    graphicsLayoutInfo.pushConstantRangeCount = 1;
    graphicsLayoutInfo.pPushConstantRanges    = &graphicsPCRange;

    if (vkCreatePipelineLayout(m_device, &graphicsLayoutInfo, nullptr, &m_graphicsPipelineLayout) != VK_SUCCESS) {
        return false;
    }

    // Vertex Input Definition (16-byte aligned Vertex with dual UVs: uv for diffuse, uv2 for normal)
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

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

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

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType       = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode    = VK_CULL_MODE_NONE; // Disable backface culling to ensure imported models are visible from all angles
    rasterizer.frontFace   = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.lineWidth   = 1.0f;

    // 4x MSAA State configuration
    const VkPipelineMultisampleStateCreateInfo multisampling = RenderPassForward::CreateMultisampleState4x();

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable  = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp   = VK_COMPARE_OP_LESS_OR_EQUAL;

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

    const auto vertSpv = LoadSPIRV("shaders/forward_opaque.vert.spv");
    const auto fragSpv = LoadSPIRV("shaders/forward_opaque.frag.spv");

    if (vertSpv.empty() || fragSpv.empty()) {
        std::cerr << "[ForwardRenderer] Failed to load vertex/fragment shaders for forward pass!" << std::endl;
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
    pipelineInfo.layout              = m_graphicsPipelineLayout;
    pipelineInfo.renderPass          = m_renderPass.GetRenderPass();
    pipelineInfo.subpass             = 0;

    const VkResult graphRes = vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_graphicsPipeline);

    vkDestroyShaderModule(m_device, vertModule, nullptr);
    vkDestroyShaderModule(m_device, fragModule, nullptr);

    if (graphRes != VK_SUCCESS) {
        std::cerr << "[ForwardRenderer] Failed to create graphics pipeline! Result: " << graphRes << std::endl;
        return false;
    }

    return true;
}

bool ForwardRenderer::CreateFramebuffers() noexcept {
    const auto& swapchain = m_context->GetSwapchain();
    const size_t imageCount = swapchain.imageViews.size();
    m_framebuffers.resize(imageCount);

    const auto& msaaTargets = m_renderPass.GetMsaaTargets();

    for (size_t i = 0; i < imageCount; ++i) {
        // Attachment 0: 4x MSAA Color
        // Attachment 1: 4x MSAA Depth
        // Attachment 2: 1x Swapchain Target (Resolve)
        const std::array<VkImageView, 3> attachments = {
            msaaTargets.colorImageView,
            msaaTargets.depthImageView,
            swapchain.imageViews[i]
        };

        VkFramebufferCreateInfo fbInfo{};
        fbInfo.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbInfo.renderPass      = m_renderPass.GetRenderPass();
        fbInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
        fbInfo.pAttachments    = attachments.data();
        fbInfo.width           = m_extent.width;
        fbInfo.height          = m_extent.height;
        fbInfo.layers          = 1;

        if (vkCreateFramebuffer(m_device, &fbInfo, nullptr, &m_framebuffers[i]) != VK_SUCCESS) {
            std::cerr << "[ForwardRenderer] Failed to create framebuffer " << i << std::endl;
            return false;
        }
    }

    return true;
}

void ForwardRenderer::DestroyFramebuffers() noexcept {
    for (auto fb : m_framebuffers) {
        if (fb != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(m_device, fb, nullptr);
        }
    }
    m_framebuffers.clear();
}

void ForwardRenderer::RenderFrame(
    VkCommandBuffer cmd,
    uint32_t imageIndex,
    const Camera& cam,
    const MeshBuffer& testArena,
    const PointLight* lights,
    uint32_t lightCount,
    const DirectionalLight* dirLight,
    std::function<void(VkCommandBuffer, const float[16])> onRenderDebug,
    std::function<void(VkCommandBuffer, VkPipelineLayout)> onRenderViewModel,
    std::function<void()> onRenderUI
) noexcept {
    // Synchronize and stream dynamic lights into persistently mapped VMA buffer
    if (lights && lightCount > 0) {
        m_clusteredLighting.UpdateLights(lights, lightCount);
    }

    // 1. Pipeline Barrier: Host Write -> Compute Shader Visibility
    VkMemoryBarrier hostToComputeBarrier{};
    hostToComputeBarrier.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    hostToComputeBarrier.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    hostToComputeBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;

    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_HOST_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0,
        1, &hostToComputeBarrier,
        0, nullptr,
        0, nullptr
    );

    // Reset atomic index allocator counter
    vkCmdFillBuffer(cmd, m_clusteredLighting.GetGlobalLightIndexCounter(), 0, sizeof(uint32_t), 0);

    VkMemoryBarrier fillBarrier{};
    fillBarrier.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    fillBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    fillBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;

    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0,
        1, &fillBarrier,
        0, nullptr,
        0, nullptr
    );

    // Compute Camera Matrices
    float view[16], proj[16], viewProj[16];
    cam.ComputeMatrices(view, proj, viewProj);

    // Update persistently mapped Camera UBO (Set 0)
    if (m_cameraMapped[m_currentFrame]) {
        CameraUBO ubo{};
        std::memcpy(ubo.viewProj, viewProj, sizeof(viewProj));
        std::memcpy(ubo.view, view, sizeof(view));
        ubo.cameraPos[0] = cam.position.x;
        ubo.cameraPos[1] = cam.position.y;
        ubo.cameraPos[2] = cam.position.z;
        ubo.cameraPos[3] = 1.0f;
        std::memcpy(m_cameraMapped[m_currentFrame], &ubo, sizeof(CameraUBO));
    }

    // 2. Dispatch Compute Shader: Culls Dynamic Lights into 3D Grid Clusters
    if (m_cullPipeline != VK_NULL_HANDLE) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_cullPipeline);
        vkCmdBindDescriptorSets(
            cmd,
            VK_PIPELINE_BIND_POINT_COMPUTE,
            m_cullPipelineLayout,
            0, 1,
            &m_lightingDescriptorSets[m_currentFrame],
            0, nullptr
        );

        CullPushConstants cullPC{};
        std::memcpy(cullPC.viewMatrix, view, sizeof(view));
        cullPC.gridDimensions[0] = m_clusteredLighting.GetGridDimX();
        cullPC.gridDimensions[1] = m_clusteredLighting.GetGridDimY();
        cullPC.gridDimensions[2] = m_clusteredLighting.GetGridDimZ();
        cullPC.lightCount        = lightCount;

        vkCmdPushConstants(
            cmd,
            m_cullPipelineLayout,
            VK_SHADER_STAGE_COMPUTE_BIT,
            0,
            sizeof(CullPushConstants),
            &cullPC
        );

        const uint32_t groupX = (m_clusteredLighting.GetGridDimX() + 15) / 16;
        const uint32_t groupY = (m_clusteredLighting.GetGridDimY() + 15) / 16;
        vkCmdDispatch(cmd, groupX, groupY, 1);
    }

    // 3. Pipeline Barrier: Compute Shader Write -> Fragment Shader Read
    VkMemoryBarrier computeToFragBarrier{};
    computeToFragBarrier.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    computeToFragBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    computeToFragBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,
        1, &computeToFragBarrier,
        0, nullptr,
        0, nullptr
    );

    // 4. Begin 4x MSAA RenderPass
    VkRenderPassBeginInfo rpInfo{};
    rpInfo.sType             = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpInfo.renderPass        = m_renderPass.GetRenderPass();
    rpInfo.framebuffer       = m_framebuffers[imageIndex];
    rpInfo.renderArea.offset = {0, 0};
    rpInfo.renderArea.extent = m_extent;

    const VkClearValue clearValues[2] = {
        {{{0.14f, 0.18f, 0.26f, 1.0f}}}, // Sky horizon clear color
        {1.0f, 0}                           // Depth Clear
    };
    rpInfo.clearValueCount = 2;
    rpInfo.pClearValues    = clearValues;

    vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

    // Dynamic Viewport & Scissor
    const VkViewport viewport{
        0.0f, 0.0f,
        static_cast<float>(m_extent.width),
        static_cast<float>(m_extent.height),
        0.0f, 1.0f
    };
    vkCmdSetViewport(cmd, 0, 1, &viewport);

    const VkRect2D scissor{{0, 0}, m_extent};
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    // 5. Bind Graphics Pipeline
    if (m_graphicsPipeline != VK_NULL_HANDLE) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_graphicsPipeline);

        // 6. Bind Global Descriptors: Set 0 (Camera) and Set 1 (Lighting)
        vkCmdBindDescriptorSets(
            cmd,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_graphicsPipelineLayout,
            0, 1,
            &m_cameraDescriptorSets[m_currentFrame],
            0, nullptr
        );
        vkCmdBindDescriptorSets(
            cmd,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_graphicsPipelineLayout,
            1, 1,
            &m_lightingDescriptorSets[m_currentFrame],
            0, nullptr
        );

        // Bind Material Set 2 for testArena (map material texture or fallback 1x1 white texture)
        const VkDescriptorSet arenaMaterialSet = (m_arenaMaterialDescriptorSet != VK_NULL_HANDLE)
            ? m_arenaMaterialDescriptorSet
            : m_whiteDescriptorSet;

        vkCmdBindDescriptorSets(
            cmd,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            m_graphicsPipelineLayout,
            2, 1,
            &arenaMaterialSet,
            0, nullptr
        );

        ScenePushConstants scenePC{};
        std::memcpy(scenePC.viewProjMatrix, viewProj, sizeof(viewProj));
        SetIdentity(scenePC.modelMatrix);
        std::memcpy(scenePC.viewMatrix, view, sizeof(view));

        // Sky ambient fill light
        scenePC.ambientColor[0] = 0.65f;
        scenePC.ambientColor[1] = 0.70f;
        scenePC.ambientColor[2] = 0.80f;
        scenePC.ambientColor[3] = 1.8f; // Ambient intensity multiplier

        // Directional Sun Light transformed into View Space
        if (dirLight && dirLight->intensity > 0.001f) {
            const simulation::Vec3 sunWorld = dirLight->direction.Normalized();
            const float sunVx = view[0] * sunWorld.x + view[4] * sunWorld.y + view[8]  * sunWorld.z;
            const float sunVy = view[1] * sunWorld.x + view[5] * sunWorld.y + view[9]  * sunWorld.z;
            const float sunVz = view[2] * sunWorld.x + view[6] * sunWorld.y + view[10] * sunWorld.z;
            const simulation::Vec3 sunView = simulation::Vec3{sunVx, sunVy, sunVz}.Normalized();

            scenePC.sunDirection[0] = sunView.x;
            scenePC.sunDirection[1] = sunView.y;
            scenePC.sunDirection[2] = sunView.z;
            scenePC.sunDirection[3] = dirLight->intensity;

            scenePC.sunColor[0] = dirLight->color.x;
            scenePC.sunColor[1] = dirLight->color.y;
            scenePC.sunColor[2] = dirLight->color.z;
            scenePC.sunColor[3] = dirLight->specularFactor;
        } else {
            scenePC.sunDirection[0] = 0.0f;
            scenePC.sunDirection[1] = 1.0f;
            scenePC.sunDirection[2] = 0.0f;
            scenePC.sunDirection[3] = 0.0f;

            scenePC.sunColor[0] = 0.0f;
            scenePC.sunColor[1] = 0.0f;
            scenePC.sunColor[2] = 0.0f;
            scenePC.sunColor[3] = 0.0f;
        }

        scenePC.zNear = cam.zNear;
        scenePC.zFar  = cam.zFar;
        const uint32_t dimX = m_clusteredLighting.GetGridDimX();
        const uint32_t dimY = m_clusteredLighting.GetGridDimY();
        const uint32_t dimZ = m_clusteredLighting.GetGridDimZ();
        scenePC.gridDimPackedX = (dimX & 0xFFFFu) | ((dimY & 0xFFFFu) << 16u);
        scenePC.gridDimPackedZ = dimZ;

        vkCmdPushConstants(
            cmd,
            m_graphicsPipelineLayout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(ScenePushConstants),
            &scenePC
        );

        // 7. Draw Test Arena Geometry
        testArena.Draw(cmd);

        // 7a. Draw 3D Immediate-Mode Debug Lines (Hitboxes, Collision Wireframes, Traces)
        if (onRenderDebug) {
            onRenderDebug(cmd, viewProj);
        }
    }

    // 7b. Draw First-Person ViewModel (In-pass depth clear & isolated FOV)
    if (onRenderViewModel) {
        onRenderViewModel(cmd, m_graphicsPipelineLayout);
    }

    // 8. Draw RmlUi / Tactical HUD overlay within multisampled subpass
    if (onRenderUI) {
        onRenderUI();
    }

    // 9. End Render Pass (hardware resolves 4x MSAA directly into swapchain)
    vkCmdEndRenderPass(cmd);
}

} // namespace client::renderer
