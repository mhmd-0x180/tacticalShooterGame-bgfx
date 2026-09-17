#include "RmlUiRenderInterface.hpp"

#include <iostream>
#include <fstream>
#include <cmath>
#include <cstring>
#include <SDL3/SDL.h>

namespace client::renderer {

namespace {

// Helper to load binary SPIR-V bytecode from multiple standard relative paths
std::vector<uint32_t> ReadSPIRV(const std::string& filename) {
    const std::string paths[] = {
        filename,
        "shaders/" + filename,
        "bin/shaders/" + filename,
        "../shaders/" + filename,
        "../../shaders/" + filename
    };

    for (const auto& path : paths) {
        std::ifstream file(path, std::ios::ate | std::ios::binary);
        if (file.is_open()) {
            const size_t fileSize = static_cast<size_t>(file.tellg());
            if (fileSize == 0 || fileSize % 4 != 0) continue;

            std::vector<uint32_t> buffer(fileSize / sizeof(uint32_t));
            file.seekg(0);
            file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(fileSize));
            return buffer;
        }
    }
    return {};
}

VkShaderModule CreateShaderModule(VkDevice device, const std::vector<uint32_t>& code) {
    if (code.empty()) return VK_NULL_HANDLE;

    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = code.size() * sizeof(uint32_t);
    createInfo.pCode    = code.data();

    VkShaderModule shaderModule = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &createInfo, nullptr, &shaderModule) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return shaderModule;
}

} // anonymous namespace

// -----------------------------------------------------------------------------
// RmlUiSystemInterface Implementation
// -----------------------------------------------------------------------------
double RmlUiSystemInterface::GetElapsedTime() {
    return static_cast<double>(SDL_GetTicksNS()) * 1e-9;
}

void RmlUiSystemInterface::SetClipboardText(const Rml::String& text) {
    SDL_SetClipboardText(text.c_str());
}

void RmlUiSystemInterface::GetClipboardText(Rml::String& text) {
    char* clipboard = SDL_GetClipboardText();
    if (clipboard) {
        text = clipboard;
        SDL_free(clipboard);
    } else {
        text.clear();
    }
}

bool RmlUiSystemInterface::LogMessage(Rml::Log::Type type, const Rml::String& message) {
    const char* prefix = "[RmlUi]";
    switch (type) {
        case Rml::Log::LT_ERROR:   prefix = "[RmlUi ERROR]"; break;
        case Rml::Log::LT_WARNING: prefix = "[RmlUi WARN]"; break;
        case Rml::Log::LT_INFO:    prefix = "[RmlUi INFO]"; break;
        case Rml::Log::LT_DEBUG:   prefix = "[RmlUi DEBUG]"; break;
        default: break;
    }
    std::cout << prefix << " " << message << std::endl;
    return true;
}

// -----------------------------------------------------------------------------
// RmlUiRenderInterface Implementation
// -----------------------------------------------------------------------------
RmlUiRenderInterface::~RmlUiRenderInterface() noexcept {
    Shutdown();
}

bool RmlUiRenderInterface::Initialize(
    VkDevice device,
    VkPhysicalDevice physicalDevice,
    VmaAllocator allocator,
    VkRenderPass renderPass,
    VkCommandPool commandPool,
    VkQueue graphicsQueue,
    VkSampleCountFlagBits sampleCount
) noexcept {
    m_device         = device;
    m_physicalDevice = physicalDevice;
    m_allocator      = allocator;
    m_commandPool    = commandPool;
    m_graphicsQueue  = graphicsQueue;

    // 1. Create Bilinear Clamping Sampler
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter    = VK_FILTER_LINEAR;
    samplerInfo.minFilter    = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.maxLod       = 1.0f;

    if (vkCreateSampler(m_device, &samplerInfo, nullptr, &m_sampler) != VK_SUCCESS) {
        std::cerr << "[RmlUiRenderInterface] Failed to create UI sampler!" << std::endl;
        return false;
    }

    // 2. Create Combined Image Sampler Descriptor Set Layout
    VkDescriptorSetLayoutBinding binding{};
    binding.binding         = 0;
    binding.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings    = &binding;

    if (vkCreateDescriptorSetLayout(m_device, &layoutInfo, nullptr, &m_descriptorSetLayout) != VK_SUCCESS) {
        std::cerr << "[RmlUiRenderInterface] Failed to create descriptor set layout!" << std::endl;
        return false;
    }

    // 3. Create Descriptor Pool for Textures
    VkDescriptorPoolSize poolSize{};
    poolSize.type            = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = 256;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags         = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets       = 256;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes    = &poolSize;

    if (vkCreateDescriptorPool(m_device, &poolInfo, nullptr, &m_descriptorPool) != VK_SUCCESS) {
        std::cerr << "[RmlUiRenderInterface] Failed to create descriptor pool!" << std::endl;
        return false;
    }

    // 4. Create UI Pipeline
    if (!CreatePipeline(renderPass, sampleCount)) {
        return false;
    }

    // 5. Create Default 1x1 White Texture for untextured geometry
    if (!CreateDefaultWhiteTexture()) {
        return false;
    }

    SetViewport(1920, 1080);
    return true;
}

bool RmlUiRenderInterface::CreatePipeline(VkRenderPass renderPass, VkSampleCountFlagBits sampleCount) noexcept {
    const std::vector<uint32_t> vertCode = ReadSPIRV("rmlui.vert.spv");
    const std::vector<uint32_t> fragCode = ReadSPIRV("rmlui.frag.spv");

    VkShaderModule vertModule = CreateShaderModule(m_device, vertCode);
    VkShaderModule fragModule = CreateShaderModule(m_device, fragCode);

    if (vertModule == VK_NULL_HANDLE || fragModule == VK_NULL_HANDLE) {
        std::cerr << "[RmlUiRenderInterface] Warning: Failed to load rmlui shaders from disk." << std::endl;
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

    // Vertex Input Layout for Rml::Vertex
    VkVertexInputBindingDescription bindingDesc{};
    bindingDesc.binding   = 0;
    bindingDesc.stride    = sizeof(Rml::Vertex);
    bindingDesc.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attribDescs[3]{};
    // Position (Vector2f)
    attribDescs[0].location = 0;
    attribDescs[0].binding  = 0;
    attribDescs[0].format   = VK_FORMAT_R32G32_SFLOAT;
    attribDescs[0].offset   = offsetof(Rml::Vertex, position);

    // Colour (ColourbPremultiplied - 4 bytes RGBA)
    attribDescs[1].location = 1;
    attribDescs[1].binding  = 0;
    attribDescs[1].format   = VK_FORMAT_R8G8B8A8_UNORM;
    attribDescs[1].offset   = offsetof(Rml::Vertex, colour);

    // TexCoord (Vector2f)
    attribDescs[2].location = 2;
    attribDescs[2].binding  = 0;
    attribDescs[2].format   = VK_FORMAT_R32G32_SFLOAT;
    attribDescs[2].offset   = offsetof(Rml::Vertex, tex_coord);

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType                           = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount   = 1;
    vertexInput.pVertexBindingDescriptions      = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = 3;
    vertexInput.pVertexAttributeDescriptions    = attribDescs;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount  = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType       = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode    = VK_CULL_MODE_NONE;
    rasterizer.frontFace   = VK_FRONT_FACE_CLOCKWISE;
    rasterizer.lineWidth   = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = sampleCount;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable  = VK_FALSE;
    depthStencil.depthWriteEnable = VK_FALSE;

    // Standard Premultiplied Alpha Blending (matches Rml::ColourbPremultiplied)
    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.blendEnable         = VK_TRUE;
    blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.colorBlendOp        = VK_BLEND_OP_ADD;
    blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.alphaBlendOp        = VK_BLEND_OP_ADD;
    blendAttachment.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments    = &blendAttachment;

    const VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = 2;
    dynamicState.pDynamicStates    = dynamicStates;

    VkPushConstantRange pushConstantRange{};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pushConstantRange.offset     = 0;
    pushConstantRange.size       = sizeof(PushConstants);

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayoutInfo.setLayoutCount         = 1;
    pipelineLayoutInfo.pSetLayouts            = &m_descriptorSetLayout;
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges    = &pushConstantRange;

    if (vkCreatePipelineLayout(m_device, &pipelineLayoutInfo, nullptr, &m_pipelineLayout) != VK_SUCCESS) {
        std::cerr << "[RmlUiRenderInterface] Failed to create pipeline layout!" << std::endl;
        return false;
    }

    VkGraphicsPipelineCreateInfo pipelineCreateInfo{};
    pipelineCreateInfo.sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineCreateInfo.stageCount          = 2;
    pipelineCreateInfo.pStages             = stages;
    pipelineCreateInfo.pVertexInputState   = &vertexInput;
    pipelineCreateInfo.pInputAssemblyState = &inputAssembly;
    pipelineCreateInfo.pViewportState      = &viewportState;
    pipelineCreateInfo.pRasterizationState = &rasterizer;
    pipelineCreateInfo.pMultisampleState   = &multisampling;
    pipelineCreateInfo.pDepthStencilState  = &depthStencil;
    pipelineCreateInfo.pColorBlendState    = &colorBlending;
    pipelineCreateInfo.pDynamicState       = &dynamicState;
    pipelineCreateInfo.layout              = m_pipelineLayout;
    pipelineCreateInfo.renderPass          = renderPass;
    pipelineCreateInfo.subpass             = 0;

    const VkResult pipeRes = vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pipelineCreateInfo, nullptr, &m_pipeline);

    if (vertModule != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, vertModule, nullptr);
    if (fragModule != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, fragModule, nullptr);

    if (pipeRes != VK_SUCCESS) {
        std::cerr << "[RmlUiRenderInterface] Failed to create graphics pipeline!" << std::endl;
        return false;
    }

    return true;
}

bool RmlUiRenderInterface::CreateDefaultWhiteTexture() noexcept {
    const uint8_t whitePixel[4] = { 255, 255, 255, 255 };
    Rml::TextureHandle handle = GenerateTexture(Rml::Span<const Rml::byte>(reinterpret_cast<const Rml::byte*>(whitePixel), 4), Rml::Vector2i(1, 1));
    if (handle == 0) return false;

    auto it = m_textures.find(handle);
    if (it != m_textures.end()) {
        m_whiteTexture = it->second;
    }
    return true;
}

void RmlUiRenderInterface::Shutdown() noexcept {
    if (m_device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_device);

        for (auto& [id, geom] : m_geometries) {
            if (geom.vertexBuffer != VK_NULL_HANDLE) vmaDestroyBuffer(m_allocator, geom.vertexBuffer, geom.vertexAlloc);
            if (geom.indexBuffer != VK_NULL_HANDLE)  vmaDestroyBuffer(m_allocator, geom.indexBuffer, geom.indexAlloc);
        }
        m_geometries.clear();

        for (auto& [id, tex] : m_textures) {
            if (tex.imageView != VK_NULL_HANDLE) vkDestroyImageView(m_device, tex.imageView, nullptr);
            if (tex.image != VK_NULL_HANDLE)     vmaDestroyImage(m_allocator, tex.image, tex.allocation);
        }
        m_textures.clear();

        if (m_pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(m_device, m_pipeline, nullptr);
            m_pipeline = VK_NULL_HANDLE;
        }
        if (m_pipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(m_device, m_pipelineLayout, nullptr);
            m_pipelineLayout = VK_NULL_HANDLE;
        }
        if (m_descriptorPool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(m_device, m_descriptorPool, nullptr);
            m_descriptorPool = VK_NULL_HANDLE;
        }
        if (m_descriptorSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(m_device, m_descriptorSetLayout, nullptr);
            m_descriptorSetLayout = VK_NULL_HANDLE;
        }
        if (m_sampler != VK_NULL_HANDLE) {
            vkDestroySampler(m_device, m_sampler, nullptr);
            m_sampler = VK_NULL_HANDLE;
        }

        m_device         = VK_NULL_HANDLE;
        m_physicalDevice = VK_NULL_HANDLE;
        m_allocator      = VK_NULL_HANDLE;
        m_commandPool    = VK_NULL_HANDLE;
        m_graphicsQueue  = VK_NULL_HANDLE;
        m_whiteTexture   = {};
    }
}

void RmlUiRenderInterface::SetViewport(uint32_t width, uint32_t height) noexcept {
    m_viewportWidth  = std::max(1u, width);
    m_viewportHeight = std::max(1u, height);

    // Standard Vulkan orthographic projection: [0, W] -> [-1, 1], [0, H] -> [-1, 1], Z -> [0, 1]
    m_orthoMatrix.fill(0.0f);
    m_orthoMatrix[0]  =  2.0f / static_cast<float>(m_viewportWidth);
    m_orthoMatrix[5]  =  2.0f / static_cast<float>(m_viewportHeight);
    m_orthoMatrix[10] =  1.0f;
    m_orthoMatrix[12] = -1.0f;
    m_orthoMatrix[13] = -1.0f;
    m_orthoMatrix[15] =  1.0f;
}

void RmlUiRenderInterface::BeginFrame(VkCommandBuffer cmd) noexcept {
    m_activeCmd = cmd;
    m_scissorEnabled = false;

    if (m_activeCmd == VK_NULL_HANDLE || m_pipeline == VK_NULL_HANDLE) return;

    vkCmdBindPipeline(m_activeCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);

    VkViewport viewport{};
    viewport.x        = 0.0f;
    viewport.y        = 0.0f;
    viewport.width    = static_cast<float>(m_viewportWidth);
    viewport.height   = static_cast<float>(m_viewportHeight);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(m_activeCmd, 0, 1, &viewport);

    VkRect2D defaultScissor{};
    defaultScissor.offset = { 0, 0 };
    defaultScissor.extent = { m_viewportWidth, m_viewportHeight };
    vkCmdSetScissor(m_activeCmd, 0, 1, &defaultScissor);
}

void RmlUiRenderInterface::EndFrame() noexcept {
    m_activeCmd = VK_NULL_HANDLE;
}

Rml::CompiledGeometryHandle RmlUiRenderInterface::CompileGeometry(
    Rml::Span<const Rml::Vertex> vertices,
    Rml::Span<const int> indices
) {
    if (vertices.empty() || indices.empty() || m_allocator == VK_NULL_HANDLE) {
        return 0;
    }

    const VkDeviceSize vertSize  = vertices.size() * sizeof(Rml::Vertex);
    const VkDeviceSize indexSize = indices.size() * sizeof(uint32_t);

    // Convert indices to uint32_t
    std::vector<uint32_t> uIndices(indices.size());
    for (size_t i = 0; i < indices.size(); ++i) {
        uIndices[i] = static_cast<uint32_t>(indices[i]);
    }

    // Allocate host-visible staging buffer
    VkBufferCreateInfo stagingBufInfo{};
    stagingBufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingBufInfo.size  = vertSize + indexSize;
    stagingBufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo stagingResult{};

    if (vmaCreateBuffer(m_allocator, &stagingBufInfo, &stagingAllocInfo, &stagingBuffer, &stagingAlloc, &stagingResult) != VK_SUCCESS) {
        return 0;
    }

    uint8_t* mappedData = static_cast<uint8_t*>(stagingResult.pMappedData);
    std::memcpy(mappedData, vertices.data(), vertSize);
    std::memcpy(mappedData + vertSize, uIndices.data(), indexSize);
    vmaFlushAllocation(m_allocator, stagingAlloc, 0, vertSize + indexSize);

    // Allocate Device-Local Vertex Buffer
    VkBufferCreateInfo vBufInfo{};
    vBufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    vBufInfo.size  = vertSize;
    vBufInfo.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    VmaAllocationCreateInfo devAllocInfo{};
    devAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    GeometryBuffer geom{};
    geom.indexCount = static_cast<uint32_t>(indices.size());

    vmaCreateBuffer(m_allocator, &vBufInfo, &devAllocInfo, &geom.vertexBuffer, &geom.vertexAlloc, nullptr);

    // Allocate Device-Local Index Buffer
    VkBufferCreateInfo iBufInfo{};
    iBufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    iBufInfo.size  = indexSize;
    iBufInfo.usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    vmaCreateBuffer(m_allocator, &iBufInfo, &devAllocInfo, &geom.indexBuffer, &geom.indexAlloc, nullptr);

    // One-time Transfer Command
    VkCommandBufferAllocateInfo cmdAlloc{};
    cmdAlloc.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdAlloc.commandPool        = m_commandPool;
    cmdAlloc.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdAlloc.commandBufferCount = 1;

    VkCommandBuffer xferCmd = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(m_device, &cmdAlloc, &xferCmd);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(xferCmd, &beginInfo);

    VkBufferCopy copyV{};
    copyV.srcOffset = 0;
    copyV.dstOffset = 0;
    copyV.size      = vertSize;
    vkCmdCopyBuffer(xferCmd, stagingBuffer, geom.vertexBuffer, 1, &copyV);

    VkBufferCopy copyI{};
    copyI.srcOffset = vertSize;
    copyI.dstOffset = 0;
    copyI.size      = indexSize;
    vkCmdCopyBuffer(xferCmd, stagingBuffer, geom.indexBuffer, 1, &copyI);

    vkEndCommandBuffer(xferCmd);

    VkSubmitInfo submitInfo{};
    submitInfo.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers    = &xferCmd;

    vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
    vkQueueWaitIdle(m_graphicsQueue);

    vkFreeCommandBuffers(m_device, m_commandPool, 1, &xferCmd);
    vmaDestroyBuffer(m_allocator, stagingBuffer, stagingAlloc);

    const uintptr_t id = m_nextGeometryId++;
    m_geometries[id] = geom;
    return static_cast<Rml::CompiledGeometryHandle>(id);
}

void RmlUiRenderInterface::RenderGeometry(
    Rml::CompiledGeometryHandle geometry,
    Rml::Vector2f translation,
    Rml::TextureHandle texture
) {
    if (m_activeCmd == VK_NULL_HANDLE || geometry == 0) return;

    auto itGeom = m_geometries.find(static_cast<uintptr_t>(geometry));
    if (itGeom == m_geometries.end()) return;

    const GeometryBuffer& geom = itGeom->second;

    // 1. Push Constants
    PushConstants pc{};
    pc.orthoProj   = m_orthoMatrix;
    pc.translation = { translation.x, translation.y };
    vkCmdPushConstants(m_activeCmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(PushConstants), &pc);

    // 2. Bind Texture Descriptor Set
    VkDescriptorSet set = m_whiteTexture.descriptorSet;
    if (texture != 0) {
        auto itTex = m_textures.find(static_cast<uintptr_t>(texture));
        if (itTex != m_textures.end() && itTex->second.descriptorSet != VK_NULL_HANDLE) {
            set = itTex->second.descriptorSet;
        }
    }
    if (set != VK_NULL_HANDLE) {
        vkCmdBindDescriptorSets(m_activeCmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, 1, &set, 0, nullptr);
    }

    // 3. Bind Vertex & Index Buffers and Draw
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(m_activeCmd, 0, 1, &geom.vertexBuffer, &offset);
    vkCmdBindIndexBuffer(m_activeCmd, geom.indexBuffer, 0, VK_INDEX_TYPE_UINT32);

    vkCmdDrawIndexed(m_activeCmd, geom.indexCount, 1, 0, 0, 0);
}

void RmlUiRenderInterface::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) {
    if (geometry == 0) return;

    auto it = m_geometries.find(static_cast<uintptr_t>(geometry));
    if (it != m_geometries.end()) {
        if (it->second.vertexBuffer != VK_NULL_HANDLE) vmaDestroyBuffer(m_allocator, it->second.vertexBuffer, it->second.vertexAlloc);
        if (it->second.indexBuffer != VK_NULL_HANDLE)  vmaDestroyBuffer(m_allocator, it->second.indexBuffer, it->second.indexAlloc);
        m_geometries.erase(it);
    }
}

Rml::TextureHandle RmlUiRenderInterface::LoadTexture(
    Rml::Vector2i& texture_dimensions,
    const Rml::String& source
) {
    (void)source;
    texture_dimensions = Rml::Vector2i(1, 1);
    return static_cast<Rml::TextureHandle>(1);
}

Rml::TextureHandle RmlUiRenderInterface::GenerateTexture(
    Rml::Span<const Rml::byte> source,
    Rml::Vector2i source_dimensions
) {
    if (source.empty() || source_dimensions.x <= 0 || source_dimensions.y <= 0 || m_allocator == VK_NULL_HANDLE) {
        return 0;
    }

    const uint32_t width  = static_cast<uint32_t>(source_dimensions.x);
    const uint32_t height = static_cast<uint32_t>(source_dimensions.y);
    const VkDeviceSize imageSize = width * height * 4;

    // 1. Host-visible staging buffer
    VkBufferCreateInfo stagingBufInfo{};
    stagingBufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    stagingBufInfo.size  = imageSize;
    stagingBufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

    VmaAllocationCreateInfo stagingAllocInfo{};
    stagingAllocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    stagingAllocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VmaAllocation stagingAlloc = VK_NULL_HANDLE;
    VmaAllocationInfo stagingResult{};

    if (vmaCreateBuffer(m_allocator, &stagingBufInfo, &stagingAllocInfo, &stagingBuffer, &stagingAlloc, &stagingResult) != VK_SUCCESS) {
        return 0;
    }

    std::memcpy(stagingResult.pMappedData, source.data(), imageSize);
    vmaFlushAllocation(m_allocator, stagingAlloc, 0, imageSize);

    // 2. Allocate Device-Local Texture Image
    VkImageCreateInfo imgInfo{};
    imgInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType     = VK_IMAGE_TYPE_2D;
    imgInfo.format        = VK_FORMAT_R8G8B8A8_UNORM;
    imgInfo.extent.width  = width;
    imgInfo.extent.height = height;
    imgInfo.extent.depth  = 1;
    imgInfo.mipLevels     = 1;
    imgInfo.arrayLayers   = 1;
    imgInfo.samples       = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo devAllocInfo{};
    devAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    TextureResource tex{};
    tex.width  = width;
    tex.height = height;

    if (vmaCreateImage(m_allocator, &imgInfo, &devAllocInfo, &tex.image, &tex.allocation, nullptr) != VK_SUCCESS) {
        vmaDestroyBuffer(m_allocator, stagingBuffer, stagingAlloc);
        return 0;
    }

    // 3. Upload & Layout Transition Command
    VkCommandBufferAllocateInfo cmdAlloc{};
    cmdAlloc.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cmdAlloc.commandPool        = m_commandPool;
    cmdAlloc.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cmdAlloc.commandBufferCount = 1;

    VkCommandBuffer xferCmd = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(m_device, &cmdAlloc, &xferCmd);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(xferCmd, &beginInfo);

    // Transition Undefined -> Transfer Dst
    VkImageMemoryBarrier barrier{};
    barrier.sType                           = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout                       = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout                       = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcAccessMask                   = 0;
    barrier.dstAccessMask                   = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.image                           = tex.image;
    barrier.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel   = 0;
    barrier.subresourceRange.levelCount     = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount     = 1;

    vkCmdPipelineBarrier(xferCmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    VkBufferImageCopy copyRegion{};
    copyRegion.bufferOffset      = 0;
    copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copyRegion.imageSubresource.layerCount = 1;
    copyRegion.imageExtent       = { width, height, 1 };

    vkCmdCopyBufferToImage(xferCmd, stagingBuffer, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

    // Transition Transfer Dst -> Shader Read Optimal
    barrier.oldLayout     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout     = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(xferCmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    vkEndCommandBuffer(xferCmd);

    VkSubmitInfo submitInfo{};
    submitInfo.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers    = &xferCmd;

    vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
    vkQueueWaitIdle(m_graphicsQueue);

    vkFreeCommandBuffers(m_device, m_commandPool, 1, &xferCmd);
    vmaDestroyBuffer(m_allocator, stagingBuffer, stagingAlloc);

    // 4. Create Image View
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image                           = tex.image;
    viewInfo.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format                          = VK_FORMAT_R8G8B8A8_UNORM;
    viewInfo.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel   = 0;
    viewInfo.subresourceRange.levelCount     = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount     = 1;

    if (vkCreateImageView(m_device, &viewInfo, nullptr, &tex.imageView) != VK_SUCCESS) {
        vmaDestroyImage(m_allocator, tex.image, tex.allocation);
        return 0;
    }

    // 5. Allocate and Update Descriptor Set
    VkDescriptorSetAllocateInfo setAlloc{};
    setAlloc.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    setAlloc.descriptorPool     = m_descriptorPool;
    setAlloc.descriptorSetCount = 1;
    setAlloc.pSetLayouts        = &m_descriptorSetLayout;

    if (vkAllocateDescriptorSets(m_device, &setAlloc, &tex.descriptorSet) != VK_SUCCESS) {
        vkDestroyImageView(m_device, tex.imageView, nullptr);
        vmaDestroyImage(m_allocator, tex.image, tex.allocation);
        return 0;
    }

    VkDescriptorImageInfo descImageInfo{};
    descImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    descImageInfo.imageView   = tex.imageView;
    descImageInfo.sampler     = m_sampler;

    VkWriteDescriptorSet writeSet{};
    writeSet.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writeSet.dstSet          = tex.descriptorSet;
    writeSet.dstBinding      = 0;
    writeSet.descriptorCount = 1;
    writeSet.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writeSet.pImageInfo      = &descImageInfo;

    vkUpdateDescriptorSets(m_device, 1, &writeSet, 0, nullptr);

    const uintptr_t id = m_nextTextureId++;
    m_textures[id] = tex;
    return static_cast<Rml::TextureHandle>(id);
}

void RmlUiRenderInterface::ReleaseTexture(Rml::TextureHandle texture) {
    if (texture == 0) return;

    auto it = m_textures.find(static_cast<uintptr_t>(texture));
    if (it != m_textures.end()) {
        if (it->second.descriptorSet != VK_NULL_HANDLE && m_descriptorPool != VK_NULL_HANDLE) {
            vkFreeDescriptorSets(m_device, m_descriptorPool, 1, &it->second.descriptorSet);
        }
        if (it->second.imageView != VK_NULL_HANDLE) {
            vkDestroyImageView(m_device, it->second.imageView, nullptr);
        }
        if (it->second.image != VK_NULL_HANDLE) {
            vmaDestroyImage(m_allocator, it->second.image, it->second.allocation);
        }
        m_textures.erase(it);
    }
}

void RmlUiRenderInterface::EnableScissorRegion(bool enable) {
    m_scissorEnabled = enable;
    if (!enable && m_activeCmd != VK_NULL_HANDLE) {
        VkRect2D fullScissor{};
        fullScissor.offset = { 0, 0 };
        fullScissor.extent = { m_viewportWidth, m_viewportHeight };
        vkCmdSetScissor(m_activeCmd, 0, 1, &fullScissor);
    }
}

void RmlUiRenderInterface::SetScissorRegion(Rml::Rectanglei region) {
    if (m_activeCmd == VK_NULL_HANDLE) return;

    const int x = std::clamp(region.Left(), 0, static_cast<int>(m_viewportWidth));
    const int y = std::clamp(region.Top(), 0, static_cast<int>(m_viewportHeight));
    const int w = std::clamp(region.Width(), 0, static_cast<int>(m_viewportWidth) - x);
    const int h = std::clamp(region.Height(), 0, static_cast<int>(m_viewportHeight) - y);

    VkRect2D scissor{};
    scissor.offset = { x, y };
    scissor.extent = { static_cast<uint32_t>(w), static_cast<uint32_t>(h) };

    vkCmdSetScissor(m_activeCmd, 0, 1, &scissor);
}

} // namespace client::renderer
