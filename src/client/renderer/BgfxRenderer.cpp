#include "BgfxRenderer.hpp"
#include "core/GltfLoader.hpp"
#include "core/Logger.hpp"
#include "core/vfs/VirtualFileSystem.hpp"
#include "core/JobSystem.hpp"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"
#endif

#include <SDL3/SDL.h>
#include <bx/allocator.h>
#include <bx/readerwriter.h>
#include <bimg/bimg.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <cstdio>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <vector>
#include <filesystem>
#include <cmath>
#include <unordered_set>

namespace client::renderer {

namespace {

bgfx::ShaderHandle LoadShader(const char* name)
{
    const char* dir = "dx11";
    switch (bgfx::getRendererType()) {
        case bgfx::RendererType::Direct3D11:
        case bgfx::RendererType::Direct3D12: dir = "dx11";  break;
        case bgfx::RendererType::Vulkan:     dir = "spirv"; break;
        default:                             dir = "glsl";  break;
    }

    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        const std::string vfsPaths[] = {
            std::string("shaders/") + dir + "/" + name + ".bin",
            std::string("shaders/") + dir + "/" + name,
            std::string("shaders/") + name + ".bin",
            std::string("shaders/") + name
        };
        for (const auto& vp : vfsPaths) {
            auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(vp);
            if (!mem.empty()) {
                const bgfx::Memory* bgfxMem = bgfx::alloc(static_cast<uint32_t>(mem.size()) + 1);
                std::memcpy(bgfxMem->data, mem.data(), mem.size());
                bgfxMem->data[bgfxMem->size - 1] = '\0';
                bgfx::ShaderHandle h = bgfx::createShader(bgfxMem);
                bgfx::setName(h, name);
                return h;
            }
        }
    }

    std::fprintf(stderr, "[BgfxRenderer] Missing shader '%s' in mounted .pak archives!\n", name);
    return BGFX_INVALID_HANDLE;
}

} // namespace

void BgfxRenderer::Frustum::Extract(const float* vp) noexcept
{
    // The view and projection matrices in our pipeline are column-major (OpenGL/DirectX standard layout):
    // Columns are:
    // col0 = (vp[0], vp[1], vp[2], vp[3])
    // col1 = (vp[4], vp[5], vp[6], vp[7])
    // col2 = (vp[8], vp[9], vp[10], vp[11])
    // col3 = (vp[12], vp[13], vp[14], vp[15])
    //
    // For a column-major matrix, clip-space vector is v_clip = M * v_world:
    // row 0: (vp[0], vp[4], vp[8],  vp[12])
    // row 1: (vp[1], vp[5], vp[9],  vp[13])
    // row 2: (vp[2], vp[6], vp[10], vp[14])
    // row 3: (vp[3], vp[7], vp[11], vp[15])
    //
    // Frustum planes:
    // Left:   row3 + row0
    // Right:  row3 - row0
    // Bottom: row3 + row1
    // Top:    row3 - row1
    // Near:   row2 (for [0, 1] range) or row3 + row2 (for [-1, 1])
    // Far:    row3 - row2
    const float rawPlanes[6][4] = {
        { vp[3] + vp[0], vp[7] + vp[4], vp[11] + vp[8],  vp[15] + vp[12] }, // Left
        { vp[3] - vp[0], vp[7] - vp[4], vp[11] - vp[8],  vp[15] - vp[12] }, // Right
        { vp[3] + vp[1], vp[7] + vp[5], vp[11] + vp[9],  vp[15] + vp[13] }, // Bottom
        { vp[3] - vp[1], vp[7] - vp[5], vp[11] - vp[9],  vp[15] - vp[13] }, // Top
        { vp[2],         vp[6],         vp[10],          vp[14]          }, // Near [0, 1]
        { vp[3] - vp[2], vp[7] - vp[6], vp[11] - vp[10], vp[15] - vp[14] }  // Far
    };

    for (int i = 0; i < 6; ++i) {
        const float lenSq = rawPlanes[i][0] * rawPlanes[i][0] +
                            rawPlanes[i][1] * rawPlanes[i][1] +
                            rawPlanes[i][2] * rawPlanes[i][2];
        const float invLen = (lenSq > 1e-8f) ? (1.0f / std::sqrt(lenSq)) : 0.0f;
        planes[i].normal[0] = rawPlanes[i][0] * invLen;
        planes[i].normal[1] = rawPlanes[i][1] * invLen;
        planes[i].normal[2] = rawPlanes[i][2] * invLen;
        planes[i].dist      = rawPlanes[i][3] * invLen;
    }
}

bool BgfxRenderer::Frustum::IntersectsAABB(const AABB& aabb, const float* worldMtx) const noexcept
{
    // Compute center and extents in local space
    const float localCenter[3] = {
        (aabb.min[0] + aabb.max[0]) * 0.5f,
        (aabb.min[1] + aabb.max[1]) * 0.5f,
        (aabb.min[2] + aabb.max[2]) * 0.5f
    };
    const float localExtent[3] = {
        (aabb.max[0] - aabb.min[0]) * 0.5f,
        (aabb.max[1] - aabb.min[1]) * 0.5f,
        (aabb.max[2] - aabb.min[2]) * 0.5f
    };

    // In column-major format (OpenGL/Direct3D standard):
    // worldCenter = M * localCenter + translation
    // col0 = (worldMtx[0], worldMtx[1], worldMtx[2])
    // col1 = (worldMtx[4], worldMtx[5], worldMtx[6])
    // col2 = (worldMtx[8], worldMtx[9], worldMtx[10])
    // col3 = translation (worldMtx[12], worldMtx[13], worldMtx[14])
    float worldCenter[3] = {
        worldMtx ? worldMtx[12] : 0.0f,
        worldMtx ? worldMtx[13] : 0.0f,
        worldMtx ? worldMtx[14] : 0.0f
    };
    if (worldMtx) {
        worldCenter[0] += localCenter[0] * worldMtx[0] + localCenter[1] * worldMtx[4] + localCenter[2] * worldMtx[8];
        worldCenter[1] += localCenter[0] * worldMtx[1] + localCenter[1] * worldMtx[5] + localCenter[2] * worldMtx[9];
        worldCenter[2] += localCenter[0] * worldMtx[2] + localCenter[1] * worldMtx[6] + localCenter[2] * worldMtx[10];
    } else {
        worldCenter[0] = localCenter[0];
        worldCenter[1] = localCenter[1];
        worldCenter[2] = localCenter[2];
    }

    // Effective projected radius on plane normal:
    for (int i = 0; i < 6; ++i) {
        const float nx = planes[i].normal[0];
        const float ny = planes[i].normal[1];
        const float nz = planes[i].normal[2];

        float effectiveRadius = 0.0f;
        if (worldMtx) {
            // Projected radius along the 3 transformed box axes (columns)
            const float dotCol0 = nx * worldMtx[0] + ny * worldMtx[1] + nz * worldMtx[2];
            const float dotCol1 = nx * worldMtx[4] + ny * worldMtx[5] + nz * worldMtx[6];
            const float dotCol2 = nx * worldMtx[8] + ny * worldMtx[9] + nz * worldMtx[10];
            effectiveRadius = localExtent[0] * std::abs(dotCol0) +
                              localExtent[1] * std::abs(dotCol1) +
                              localExtent[2] * std::abs(dotCol2);
        } else {
            effectiveRadius = localExtent[0] * std::abs(nx) +
                              localExtent[1] * std::abs(ny) +
                              localExtent[2] * std::abs(nz);
        }

        const float signedDist = (nx * worldCenter[0] + ny * worldCenter[1] + nz * worldCenter[2]) + planes[i].dist;
        if (signedDist < -effectiveRadius) {
            return false; // Fully behind plane -> culled
        }
    }
    return true;
}

bool BgfxRenderer::Frustum::IntersectsAABB(const float minBounds[3], const float maxBounds[3]) const noexcept
{
    const float center[3] = {
        (minBounds[0] + maxBounds[0]) * 0.5f,
        (minBounds[1] + maxBounds[1]) * 0.5f,
        (minBounds[2] + maxBounds[2]) * 0.5f
    };
    const float extent[3] = {
        (maxBounds[0] - minBounds[0]) * 0.5f,
        (maxBounds[1] - minBounds[1]) * 0.5f,
        (maxBounds[2] - minBounds[2]) * 0.5f
    };

    for (int i = 0; i < 6; ++i) {
        const float nx = planes[i].normal[0];
        const float ny = planes[i].normal[1];
        const float nz = planes[i].normal[2];

        const float effectiveRadius = extent[0] * std::abs(nx) +
                                      extent[1] * std::abs(ny) +
                                      extent[2] * std::abs(nz);

        const float signedDist = (nx * center[0] + ny * center[1] + nz * center[2]) + planes[i].dist;
        if (signedDist < -effectiveRadius) {
            return false;
        }
    }
    return true;
}

bool BgfxRenderer::Init(SDL_Window* window, int w, int h, bgfx::RendererType::Enum backend)
{
    mW = w; mH = h;

    bgfx::renderFrame();   // caller pumps SDL events on the main thread; bgfx gets its own render thread after init()

    bgfx::Init init;
    init.type = backend;
#if defined(_WIN32)
    init.swapChain.nwh = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#elif defined(__linux__)
    init.swapChain.ndt = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    init.swapChain.nwh = (void*)SDL_GetNumberProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
#endif
    init.swapChain.width   = (uint32_t)w;
    init.swapChain.height  = (uint32_t)h;
    init.swapChain.flags   = BGFX_RESET_VSYNC | BGFX_RESET_MSAA_X4 | BGFX_RESET_MAXANISOTROPY;
    init.reset             = BGFX_RESET_VSYNC | BGFX_RESET_MSAA_X4 | BGFX_RESET_MAXANISOTROPY;
    if (!bgfx::init(init)) return false;

    bgfx::setViewClear(VIEW_MAIN, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x202030ff, 1.0f, 0);
    bgfx::setViewClear(VIEW_VIEWMODEL, BGFX_CLEAR_DEPTH, 0, 1.0f, 0);   // depth-only clear: viewmodel never clips into world
    bgfx::setViewClear(VIEW_UI, BGFX_CLEAR_NONE, 0, 1.0f, 0);           // UI renders directly over 3D & viewmodel
    const bgfx::ViewId viewOrder[3] = { VIEW_MAIN, VIEW_VIEWMODEL, VIEW_UI };
    bgfx::setViewOrder(0, 3, viewOrder);
    bgfx::setDebug(BGFX_DEBUG_NONE);

    // Reserve index 0 as null/invalid model handle
    mModels.clear();
    mModels.emplace_back(); // index 0 is invalid/empty model

    mLayout.begin()
        .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal,    3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0,    4, bgfx::AttribType::Uint8, true)
        .end();

    mMapLayout.begin()
        .add(bgfx::Attrib::Position,  3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal,    3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .end();

    bgfx::ShaderHandle vs = LoadShader("vs_forward");
    bgfx::ShaderHandle fs = LoadShader("fs_forward");
    if (!bgfx::isValid(vs) || !bgfx::isValid(fs)) { bgfx::shutdown(); return false; }
    mProgram = bgfx::createProgram(vs, fs, true);

    // Load dedicated map shader (vs_map/fs_map) with fallback to forward shader
    bgfx::ShaderHandle mapVs = LoadShader("vs_map");
    bgfx::ShaderHandle mapFs = LoadShader("fs_map");
    if (bgfx::isValid(mapVs) && bgfx::isValid(mapFs)) {
        mMapProgram = bgfx::createProgram(mapVs, mapFs, true);
    } else {
        mMapProgram = mProgram;
    }

    bgfx::ShaderHandle lvs = LoadShader("vs_line");
    bgfx::ShaderHandle lfs = LoadShader("fs_line");
    if (bgfx::isValid(lvs) && bgfx::isValid(lfs)) mLineProgram = bgfx::createProgram(lvs, lfs, true);

    uSampler    = bgfx::createUniform("s_diffuse",   bgfx::UniformType::Sampler);
    uLightDir   = bgfx::createUniform("u_lightDir",  bgfx::UniformType::Vec4);
    uLightColor = bgfx::createUniform("u_lightColor",bgfx::UniformType::Vec4);

    const uint8_t white[4] = {255, 255, 255, 255};
    mWhiteTex = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_NONE, bgfx::copy(white, 4));
    return true;
}

// Generate box-filtered mipmap pyramid for RGBA8 textures
static std::vector<uint8_t> GenerateMipmapsRGBA8(const uint8_t* srcRgba, int width, int height, uint8_t numMips)
{
    // Calculate total buffer size across all mip levels
    size_t totalBytes = 0;
    int currW = width;
    int currH = height;
    for (uint8_t i = 0; i < numMips; ++i) {
        totalBytes += static_cast<size_t>(currW) * static_cast<size_t>(currH) * 4;
        currW = std::max(1, currW / 2);
        currH = std::max(1, currH / 2);
    }

    std::vector<uint8_t> mipData;
    mipData.resize(totalBytes);

    // Copy level 0 directly
    const size_t level0Bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    std::memcpy(mipData.data(), srcRgba, level0Bytes);

    // Downsample subsequent levels using 2x2 box filter
    const uint8_t* prevLevel = mipData.data();
    uint8_t* nextLevel = mipData.data() + level0Bytes;
    int prevW = width;
    int prevH = height;

    for (uint8_t mip = 1; mip < numMips; ++mip) {
        const int nextW = std::max(1, prevW / 2);
        const int nextH = std::max(1, prevH / 2);

        for (int y = 0; y < nextH; ++y) {
            const int srcY0 = y * 2;
            const int srcY1 = std::min(srcY0 + 1, prevH - 1);

            for (int x = 0; x < nextW; ++x) {
                const int srcX0 = x * 2;
                const int srcX1 = std::min(srcX0 + 1, prevW - 1);

                const uint8_t* p00 = prevLevel + (srcY0 * prevW + srcX0) * 4;
                const uint8_t* p10 = prevLevel + (srcY0 * prevW + srcX1) * 4;
                const uint8_t* p01 = prevLevel + (srcY1 * prevW + srcX0) * 4;
                const uint8_t* p11 = prevLevel + (srcY1 * prevW + srcX1) * 4;

                uint8_t* dst = nextLevel + (y * nextW + x) * 4;
                dst[0] = static_cast<uint8_t>((static_cast<uint32_t>(p00[0]) + p10[0] + p01[0] + p11[0] + 2) / 4);
                dst[1] = static_cast<uint8_t>((static_cast<uint32_t>(p00[1]) + p10[1] + p01[1] + p11[1] + 2) / 4);
                dst[2] = static_cast<uint8_t>((static_cast<uint32_t>(p00[2]) + p10[2] + p01[2] + p11[2] + 2) / 4);
                dst[3] = static_cast<uint8_t>((static_cast<uint32_t>(p00[3]) + p10[3] + p01[3] + p11[3] + 2) / 4);
            }
        }

        const size_t currLevelBytes = static_cast<size_t>(nextW) * static_cast<size_t>(nextH) * 4;
        prevLevel = nextLevel;
        nextLevel += currLevelBytes;
        prevW = nextW;
        prevH = nextH;
    }

    return mipData;
}

uint32_t BgfxRenderer::UploadModel(const core::LoadedModel& model)
{
    GpuModel gm;
    gm.submeshes.reserve(model.renderChunks.size());

    const float inf = std::numeric_limits<float>::max();
    gm.aabb.min[0] = gm.aabb.min[1] = gm.aabb.min[2] = inf;
    gm.aabb.max[0] = gm.aabb.max[1] = gm.aabb.max[2] = -inf;

    for (const core::MeshChunk& sm : model.renderChunks) {
        if (sm.indices.empty()) continue;
        GpuSubmesh gs;
        gs.vb = bgfx::createVertexBuffer(
            bgfx::copy(sm.vertices.data(), (uint32_t)(sm.vertices.size() * sizeof(core::Vertex))), mLayout);
        gs.ib = bgfx::createIndexBuffer(
            bgfx::copy(sm.indices.data(), (uint32_t)(sm.indices.size() * sizeof(uint32_t))), BGFX_BUFFER_INDEX32);
        if (sm.imageIndex >= 0 && (size_t)sm.imageIndex < model.images.size()) {
            const core::ImageData& img = model.images[sm.imageIndex];

            // Calculate total mip levels: 1 + floor(log2(max(w, h)))
            const int maxDim = std::max(img.width, img.height);
            uint8_t numMips = 1;
            if (maxDim > 1) {
                numMips = static_cast<uint8_t>(1 + static_cast<int>(std::floor(std::log2(static_cast<float>(maxDim)))));
            }

            const std::vector<uint8_t> mipChain = GenerateMipmapsRGBA8(img.rgba.data(), img.width, img.height, numMips);

            gs.diffuse = bgfx::createTexture2D(
                static_cast<uint16_t>(img.width),
                static_cast<uint16_t>(img.height),
                numMips > 1,
                1,
                bgfx::TextureFormat::RGBA8,
                BGFX_TEXTURE_NONE,
                bgfx::copy(mipChain.data(), static_cast<uint32_t>(mipChain.size()))
            );
        } else {
            gs.diffuse = mWhiteTex;
        }
        gs.hasAlpha = sm.hasAlpha;

        // Calculate submesh local AABB
        gs.aabb.min[0] = gs.aabb.min[1] = gs.aabb.min[2] = inf;
        gs.aabb.max[0] = gs.aabb.max[1] = gs.aabb.max[2] = -inf;
        for (const auto& v : sm.vertices) {
            for (int k = 0; k < 3; ++k) {
                gs.aabb.min[k] = std::min(gs.aabb.min[k], v.pos[k]);
                gs.aabb.max[k] = std::max(gs.aabb.max[k], v.pos[k]);
                gm.aabb.min[k] = std::min(gm.aabb.min[k], v.pos[k]);
                gm.aabb.max[k] = std::max(gm.aabb.max[k], v.pos[k]);
            }
        }

        gm.submeshes.push_back(gs);
    }
    mModels.push_back(std::move(gm));
    return (uint32_t)mModels.size() - 1;
}

void BgfxRenderer::PushLine(const Vec3& a, const Vec3& b, uint32_t rgba)
{
    mLines.push_back({a, b, rgba});
}

void BgfxRenderer::BeginFrame(const float* viewMtx, const float* projMtx)
{
    bgfx::setViewRect(VIEW_MAIN, 0, 0, (uint16_t)mW, (uint16_t)mH);
    bgfx::setViewTransform(VIEW_MAIN, viewMtx, projMtx);
    bgfx::setViewRect(VIEW_VIEWMODEL, 0, 0, (uint16_t)mW, (uint16_t)mH);
    bgfx::setViewTransform(VIEW_VIEWMODEL, viewMtx, projMtx);   // proj overridden per-call in DrawViewModel
    bgfx::touch(VIEW_MAIN);

    // Compute View-Projection Matrix (Column-Major: VP = Proj * View) and extract frustum planes
    if (viewMtx && projMtx) {
        float vp[16];
        // Column-major matrix multiplication: C = A * B
        // C[c*4 + r] = sum_k(A[k*4 + r] * B[c*4 + k]) where A = projMtx, B = viewMtx
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                vp[c * 4 + r] = projMtx[0 * 4 + r] * viewMtx[c * 4 + 0] +
                                projMtx[1 * 4 + r] * viewMtx[c * 4 + 1] +
                                projMtx[2 * 4 + r] * viewMtx[c * 4 + 2] +
                                projMtx[3 * 4 + r] * viewMtx[c * 4 + 3];
            }
        }
        mFrustum.Extract(vp);
    }
}

void BgfxRenderer::DrawModel(uint32_t handle, const float* worldMtx)
{
    if (handle >= mModels.size()) return;
    const GpuModel& model = mModels[handle];

    // Quick early-out rejection: test entire model bounding box against view frustum
    if (!mFrustum.IntersectsAABB(model.aabb, worldMtx)) {
        return;
    }

    const float light[4] = {mDirLight.direction.x, mDirLight.direction.y, mDirLight.direction.z, mDirLight.intensity};
    const float color[4] = {mDirLight.color.x, mDirLight.color.y, mDirLight.color.z, mDirLight.specular};
    uint64_t cullFlag = 0;
    if (mCullMode == 1) cullFlag = BGFX_STATE_CULL_CCW;
    else if (mCullMode == 2) cullFlag = BGFX_STATE_CULL_CW;

    const uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z |
                           BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA | cullFlag;

    for (const GpuSubmesh& sm : model.submeshes) {
        // Fine-grained frustum culling per submesh chunk
        if (model.submeshes.size() > 1 && !mFrustum.IntersectsAABB(sm.aabb, worldMtx)) {
            continue;
        }

        bgfx::setTransform(worldMtx);
        bgfx::setVertexBuffer(0, sm.vb);
        bgfx::setIndexBuffer(sm.ib);
        bgfx::setTexture(0, uSampler, sm.diffuse, GetSamplerFlags());
        bgfx::setUniform(uLightDir, light);
        bgfx::setUniform(uLightColor, color);
        bgfx::setState(sm.hasAlpha ? (state | BGFX_STATE_BLEND_ALPHA) : state);
        bgfx::submit(VIEW_MAIN, mProgram);
    }
}

void BgfxRenderer::DrawViewModel(uint32_t handle, const float* worldMtx, float fovYRadians)
{
    if (handle >= mModels.size()) return;

    // Build dedicated ViewModel projection matrix (60 deg FOV, near 0.02, far 10.0)
    const float aspect = (mH > 0) ? (static_cast<float>(mW) / static_cast<float>(mH)) : 1.0f;
    const float f = 1.0f / std::tan(fovYRadians * 0.5f);
    const float zNear = 0.02f;
    const float zFar  = 10.0f;

    float proj[16];
    std::fill_n(proj, 16, 0.0f);
    proj[0]  = f / aspect;
    proj[5]  = f;
    proj[10] = zFar / (zNear - zFar);
    proj[11] = -1.0f;
    proj[14] = (zNear * zFar) / (zNear - zFar);

    bgfx::setViewRect(VIEW_VIEWMODEL, 0, 0, (uint16_t)mW, (uint16_t)mH);
    bgfx::setViewTransform(VIEW_VIEWMODEL, nullptr, proj); // View matrix is Identity; worldMtx is in view-space

    uint64_t cullFlag = 0;
    if (mCullMode == 1) cullFlag = BGFX_STATE_CULL_CCW;
    else if (mCullMode == 2) cullFlag = BGFX_STATE_CULL_CW;

    const uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z |
                           BGFX_STATE_DEPTH_TEST_LEQUAL | BGFX_STATE_MSAA | cullFlag;

    // View-space lighting for weapon viewmodel
    const float light[4] = {0.35f, 0.55f, 0.75f, 1.8f};
    const float color[4] = {1.0f, 0.98f, 0.94f, 0.6f};

    for (const GpuSubmesh& sm : mModels[handle].submeshes) {
        bgfx::setTransform(worldMtx);
        bgfx::setVertexBuffer(0, sm.vb);
        bgfx::setIndexBuffer(sm.ib);
        bgfx::setTexture(0, uSampler, sm.diffuse, GetSamplerFlags());
        bgfx::setUniform(uLightDir, light);
        bgfx::setUniform(uLightColor, color);
        bgfx::setState(sm.hasAlpha ? (state | BGFX_STATE_BLEND_ALPHA) : state);
        bgfx::submit(VIEW_VIEWMODEL, mProgram);
    }
}

void BgfxRenderer::EndFrame(const char* /*hudText*/)
{
    // Debug lines (transient vertex buffer submission)
    if (bgfx::isValid(mLineProgram) && !mLines.empty()) {
        bgfx::VertexLayout lineLayout;
        lineLayout.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
                          .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true).end();
        uint32_t vtxCount = (uint32_t)mLines.size() * 2;
        if (bgfx::getAvailTransientVertexBuffer(vtxCount, lineLayout) >= vtxCount) {
            bgfx::TransientVertexBuffer tvb;
            bgfx::allocTransientVertexBuffer(&tvb, vtxCount, lineLayout);
            struct LV { float x, y, z; uint32_t rgba; };
            auto* out = (LV*)tvb.data;
            for (const DebugLine& l : mLines) {
                *out++ = {l.a.x, l.a.y, l.a.z, l.rgba};
                *out++ = {l.b.x, l.b.y, l.b.z, l.rgba};
            }
            bgfx::setVertexBuffer(0, &tvb);
            bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_PT_LINES | BGFX_STATE_DEPTH_TEST_LESS);
            bgfx::submit(VIEW_MAIN, mLineProgram);
        }
    }
    mLines.clear();

    bgfx::frame();
}

BgfxRenderer::FrameStats BgfxRenderer::GetFrameStats() const noexcept
{
    FrameStats out{};
    const bgfx::Stats* s = bgfx::getStats();
    if (!s || s->cpuTimerFreq == 0) return out;

    const double toMsCpu = 1000.0 / static_cast<double>(s->cpuTimerFreq);
    const double toMsGpu = (s->gpuTimerFreq != 0) ? (1000.0 / static_cast<double>(s->gpuTimerFreq)) : 0.0;

    out.cpuTimeMs           = static_cast<float>(static_cast<double>(s->cpuTimeFrame) * toMsCpu);
    out.gpuTimeMs           = static_cast<float>(static_cast<double>(s->gpuTimeEnd - s->gpuTimeBegin) * toMsGpu);
    out.waitRenderMs        = static_cast<float>(static_cast<double>(s->waitRender) * toMsCpu);
    out.waitSubmitMs        = static_cast<float>(static_cast<double>(s->waitSubmit) * toMsCpu);
    out.maxGpuLatencyFrames = static_cast<uint32_t>(s->maxGpuLatency);
    out.numDrawCalls        = static_cast<uint32_t>(s->numDraw);
    out.numComputeCalls     = static_cast<uint32_t>(s->numCompute);
    out.numBlits            = static_cast<uint32_t>(s->numBlit);
    return out;
}

uint32_t BgfxRenderer::GetSamplerFlags() const noexcept
{
    uint32_t flags = BGFX_SAMPLER_NONE;

    if (!mMipmapsEnabled) {
        // Force mip level 0 sampling by disabling mip filtering / clamping to base level or point sampling without mips
        flags |= BGFX_SAMPLER_MIP_POINT;
        // In bgfx, if anisotropy is off and mip is point, we get Bilinear (no mip blend) or Point
        return flags;
    }

    if (mAnisotropy == 16)      flags |= (BGFX_SAMPLER_MIN_ANISOTROPIC | BGFX_SAMPLER_MAG_ANISOTROPIC);
    else if (mAnisotropy == 8)  flags |= BGFX_SAMPLER_MIN_ANISOTROPIC;
    else if (mAnisotropy == 4)  flags |= BGFX_SAMPLER_MIN_ANISOTROPIC;
    else if (mAnisotropy == 2)  flags |= BGFX_SAMPLER_MIN_ANISOTROPIC;

    // Wrap mode is default (0x0 in bgfx).
    return flags;
}

void BgfxRenderer::Resize(int w, int h)
{
    mW = w; mH = h;
    bgfx::SwapChain sc{};
    sc.width  = (uint32_t)w;
    sc.height = (uint32_t)h;
    uint32_t msaaFlag = 0;
    if (mMsaa == 16) msaaFlag = BGFX_RESET_MSAA_X16;
    else if (mMsaa == 8) msaaFlag = BGFX_RESET_MSAA_X8;
    else if (mMsaa == 4) msaaFlag = BGFX_RESET_MSAA_X4;
    else if (mMsaa == 2) msaaFlag = BGFX_RESET_MSAA_X2;

    const uint32_t anisoFlag = (mAnisotropy > 0) ? BGFX_RESET_MAXANISOTROPY : 0;
    const uint32_t resetFlags = (mVsync ? BGFX_RESET_VSYNC : 0) | msaaFlag | anisoFlag;
    sc.flags  = resetFlags;
    bgfx::reset(resetFlags, &sc);
}

void BgfxRenderer::SetVsync(bool enabled)
{
    mVsync = enabled;
    Resize(mW, mH);
}

void BgfxRenderer::ToggleMsaa()
{
    // Cycle: 4x -> 8x -> OFF (0x) -> 2x -> 4x
    if (mMsaa == 4) mMsaa = 8;
    else if (mMsaa == 8) mMsaa = 0;
    else if (mMsaa == 0) mMsaa = 2;
    else mMsaa = 4;
    Resize(mW, mH);
}

void BgfxRenderer::ToggleAnisotropy()
{
    // Cycle: 16x -> OFF (Trilinear) -> 2x -> 4x -> 8x -> 16x
    if (mAnisotropy == 16)      mAnisotropy = 0;
    else if (mAnisotropy == 0)  mAnisotropy = 2;
    else if (mAnisotropy == 2)  mAnisotropy = 4;
    else if (mAnisotropy == 4)  mAnisotropy = 8;
    else                        mAnisotropy = 16;
    Resize(mW, mH);
}

void BgfxRenderer::ToggleMipmaps()
{
    mMipmapsEnabled = !mMipmapsEnabled;
}

const char* BgfxRenderer::GetAnisotropyStr() const noexcept
{
    switch (mAnisotropy) {
        case 16: return "16x";
        case 8:  return "8x";
        case 4:  return "4x";
        case 2:  return "2x";
        default: return "OFF (Trilinear)";
    }
}

void BgfxRenderer::ToggleCull()
{
    // Cycle: CW (default) -> CCW -> NONE -> CW
    if (mCullMode == 2) mCullMode = 1;
    else if (mCullMode == 1) mCullMode = 0;
    else mCullMode = 2;
}

const char* BgfxRenderer::GetCullModeStr() const noexcept
{
    switch (mCullMode) {
        case 1: return "CCW";
        case 2: return "CW";
        default: return "NONE";
    }
}

const char* BgfxRenderer::GetBackendStr() const noexcept
{
    switch (bgfx::getRendererType()) {
        case bgfx::RendererType::Direct3D11: return "Direct3D 11";
        case bgfx::RendererType::Direct3D12: return "Direct3D 12";
        case bgfx::RendererType::Vulkan:     return "Vulkan";
        case bgfx::RendererType::OpenGL:     return "OpenGL";
        default:                             return "Unknown";
    }
}

bool BgfxRenderer::LoadBinaryMap(const std::string& binaryMapPath)
{
    // 1. Try VFS first if mounted
    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(binaryMapPath);
        if (!mem.empty()) {
            return LoadBinaryMapFromMemory(mem, binaryMapPath);
        }
    }

    // 2. Direct disk fallback
    std::ifstream file(binaryMapPath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        LOG_ERROR(core::LogCategory::Resource, "BgfxRenderer: Failed to open map '{}'", binaryMapPath);
        return false;
    }

    const std::streamsize size = file.tellg();
    if (size <= 0) return false;

    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> buffer(static_cast<size_t>(size));
    file.read(reinterpret_cast<char*>(buffer.data()), size);

    return LoadBinaryMapFromMemory(buffer, binaryMapPath);
}

bool BgfxRenderer::LoadBinaryMapFromMemory(std::span<const uint8_t> buffer, const std::string& mapName)
{
    UnloadBinaryMap();

    if (buffer.size() < sizeof(core::MapHeader)) {
        LOG_ERROR(core::LogCategory::Resource, "BgfxRenderer: Truncated map header in '{}'", mapName);
        return false;
    }

    // 1. Read and validate MapHeader
    std::memcpy(&mBinaryMap.header, buffer.data(), sizeof(mBinaryMap.header));

    if (mBinaryMap.header.magic != core::MAP_MAGIC || mBinaryMap.header.version != core::MAP_VERSION) {
        LOG_ERROR(core::LogCategory::Resource, "BgfxRenderer: Invalid TACM header or version in '{}'", mapName);
        return false;
    }

    // 2. Vertex Buffer (Zero-Copy upload)
    if (mBinaryMap.header.vertexCount > 0 && mBinaryMap.header.vertexDataOffset > 0 && mBinaryMap.header.vertexDataSize > 0) {
        if (mBinaryMap.header.vertexDataOffset + mBinaryMap.header.vertexDataSize <= buffer.size()) {
            const bgfx::Memory* vbMem = bgfx::copy(
                buffer.data() + mBinaryMap.header.vertexDataOffset,
                static_cast<uint32_t>(mBinaryMap.header.vertexDataSize)
            );
            mBinaryMap.vertexBuffer = bgfx::createVertexBuffer(vbMem, mMapLayout);
            if (!bgfx::isValid(mBinaryMap.vertexBuffer)) {
                LOG_ERROR(core::LogCategory::Render, "BgfxRenderer: Failed to create vertex buffer for map '{}'", mapName);
                UnloadBinaryMap();
                return false;
            }
        }
    }

    // 3. Index Buffer (Zero-Copy upload)
    if (mBinaryMap.header.indexCount > 0 && mBinaryMap.header.indexDataOffset > 0 && mBinaryMap.header.indexDataSize > 0) {
        if (mBinaryMap.header.indexDataOffset + mBinaryMap.header.indexDataSize <= buffer.size()) {
            const bgfx::Memory* ibMem = bgfx::copy(
                buffer.data() + mBinaryMap.header.indexDataOffset,
                static_cast<uint32_t>(mBinaryMap.header.indexDataSize)
            );
            mBinaryMap.indexBuffer = bgfx::createIndexBuffer(ibMem, BGFX_BUFFER_INDEX32);
            if (!bgfx::isValid(mBinaryMap.indexBuffer)) {
                LOG_ERROR(core::LogCategory::Render, "BgfxRenderer: Failed to create index buffer for map '{}'", mapName);
                UnloadBinaryMap();
                return false;
            }
        }
    }

    // 4. Draw Batches
    if (mBinaryMap.header.batchCount > 0 && mBinaryMap.header.batchDataOffset > 0) {
        if (mBinaryMap.header.batchDataOffset + mBinaryMap.header.batchDataSize <= buffer.size()) {
            mBinaryMap.batches.resize(mBinaryMap.header.batchCount);
            std::memcpy(mBinaryMap.batches.data(),
                        buffer.data() + mBinaryMap.header.batchDataOffset,
                        static_cast<size_t>(mBinaryMap.header.batchDataSize));
        }
    }

    // 5. Materials & Textures
    if (mBinaryMap.header.materialCount > 0 && mBinaryMap.header.materialDataOffset > 0) {
        if (mBinaryMap.header.materialDataOffset + mBinaryMap.header.materialDataSize <= buffer.size()) {
            mBinaryMap.materials.resize(mBinaryMap.header.materialCount);
            std::memcpy(mBinaryMap.materials.data(),
                        buffer.data() + mBinaryMap.header.materialDataOffset,
                        static_cast<size_t>(mBinaryMap.header.materialDataSize));

            const std::filesystem::path mapPath(mapName.empty() ? mBinaryMap.header.mapName : mapName);
            const std::string mapDir = mapPath.parent_path().string();

            mBinaryMap.materialTextures.clear();
            mBinaryMap.materialTextures.resize(mBinaryMap.materials.size(), mWhiteTex);

            struct ParsedTextureResult {
                const uint8_t* memPtr{nullptr};
                uint32_t memSize{0};
                uint16_t width{0};
                uint16_t height{0};
                uint8_t numMips{1};
                uint8_t numLayers{1};
                bgfx::TextureFormat::Enum format{bgfx::TextureFormat::Unknown};
                std::vector<uint8_t> fallbackMem{};
                bool success{false};
            };

            std::vector<ParsedTextureResult> parsedTextures(mBinaryMap.materials.size());
            const auto tMatStart = std::chrono::high_resolution_clock::now();

            struct TexTaskParam {
                size_t matIdx{0};
                const core::MaterialEntry* mat{nullptr};
                std::string mapDir{};
                ParsedTextureResult* outResult{nullptr};
            };

            std::vector<TexTaskParam> taskParams;
            taskParams.reserve(mBinaryMap.materials.size());

            for (size_t i = 0; i < mBinaryMap.materials.size(); ++i) {
                if (mBinaryMap.materials[i].diffuseTexture[0] != '\0') {
                    taskParams.push_back({ i, &mBinaryMap.materials[i], mapDir, &parsedTextures[i] });
                }
            }

            auto parseTextureJob = [](void* userData) {
                auto* p = static_cast<TexTaskParam*>(userData);
                const auto& mat = *p->mat;
                auto& res = *p->outResult;

                std::string ddsPathStr = mat.diffuseTexture;
                const size_t dotPos = ddsPathStr.rfind('.');
                if (dotPos != std::string::npos) {
                    ddsPathStr = ddsPathStr.substr(0, dotPos) + ".dds";
                } else {
                    ddsPathStr += ".dds";
                }

                const std::vector<std::string> searchPathsDds = {
                    std::string("assets/") + ddsPathStr,
                    std::string("assets/maps/") + ddsPathStr,
                    p->mapDir + "/" + ddsPathStr,
                    p->mapDir + "/textures/" + ddsPathStr,
                    ddsPathStr
                };

                const std::vector<std::string> searchPaths = {
                    std::string("assets/") + mat.diffuseTexture,
                    std::string("assets/maps/") + mat.diffuseTexture,
                    p->mapDir + "/" + mat.diffuseTexture,
                    p->mapDir + "/textures/" + mat.diffuseTexture,
                    mat.diffuseTexture
                };

                // 1. Fast Path: Check VirtualFileSystem for DDS (Pre-compressed BC1/BC3 with baked mips)
                if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
                    for (const auto& path : searchPathsDds) {
                        auto ddsSpan = core::vfs::VirtualFileSystem::Get().ReadFile(path);
                        if (!ddsSpan.empty()) {
                            bimg::ImageContainer container;
                            bx::Error err;
                            if (bimg::imageParse(container, ddsSpan.data(), static_cast<uint32_t>(ddsSpan.size()), &err)) {
                                res.memPtr = ddsSpan.data() + container.m_offset;
                                res.memSize = static_cast<uint32_t>(ddsSpan.size() - container.m_offset);
                                res.width = static_cast<uint16_t>(container.m_width);
                                res.height = static_cast<uint16_t>(container.m_height);
                                res.numMips = container.m_numMips;
                                res.numLayers = container.m_numLayers;
                                res.format = static_cast<bgfx::TextureFormat::Enum>(container.m_format);
                                res.success = true;
                                return;
                            }
                        }
                    }
                }

                // 2. Fast Path: Check Disk for DDS
                for (const auto& path : searchPathsDds) {
                    if (std::filesystem::exists(path)) {
                        std::ifstream ddsFile(path, std::ios::binary | std::ios::ate);
                        if (ddsFile.is_open()) {
                            const std::streamsize ddsSize = ddsFile.tellg();
                            if (ddsSize > 0) {
                                ddsFile.seekg(0, std::ios::beg);
                                std::vector<uint8_t> ddsBuf(static_cast<size_t>(ddsSize));
                                ddsFile.read(reinterpret_cast<char*>(ddsBuf.data()), ddsSize);

                                bimg::ImageContainer container;
                                bx::Error err;
                                if (bimg::imageParse(container, ddsBuf.data(), static_cast<uint32_t>(ddsBuf.size()), &err)) {
                                    res.fallbackMem.assign(ddsBuf.begin() + container.m_offset, ddsBuf.end());
                                    res.memPtr = res.fallbackMem.data();
                                    res.memSize = static_cast<uint32_t>(res.fallbackMem.size());
                                    res.width = static_cast<uint16_t>(container.m_width);
                                    res.height = static_cast<uint16_t>(container.m_height);
                                    res.numMips = container.m_numMips;
                                    res.numLayers = container.m_numLayers;
                                    res.format = static_cast<bgfx::TextureFormat::Enum>(container.m_format);
                                    res.success = true;
                                    return;
                                }
                            }
                        }
                    }
                }

                // 3. Fallback: Slow PNG/JPG Uncompressed Decode Path
                SDL_Surface* surface = nullptr;
                if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
                    for (const auto& path : searchPaths) {
                        auto texSpan = core::vfs::VirtualFileSystem::Get().ReadFile(path);
                        if (!texSpan.empty()) {
                            SDL_IOStream* io = SDL_IOFromConstMem(texSpan.data(), texSpan.size());
                            if (io) {
                                surface = SDL_LoadPNG_IO(io, true);
                                if (!surface) {
                                    SDL_IOStream* retry = SDL_IOFromConstMem(texSpan.data(), texSpan.size());
                                    if (retry) surface = SDL_LoadJPG_IO(retry, true);
                                }
                            }
                            if (surface) break;
                        }
                    }
                }

                if (!surface) {
                    for (const auto& path : searchPaths) {
                        if (std::filesystem::exists(path)) {
                            surface = SDL_LoadPNG(path.c_str());
                            if (!surface) surface = SDL_LoadJPG(path.c_str());
                            if (surface) break;
                        }
                    }
                }

                if (surface) {
                    SDL_Surface* converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
                    SDL_DestroySurface(surface);
                    if (converted) {
                        const int width = converted->w;
                        const int height = converted->h;
                        const int maxDim = std::max(width, height);
                        uint8_t numMips = 1;
                        if (maxDim > 1) {
                            numMips = static_cast<uint8_t>(1 + static_cast<int>(std::floor(std::log2(static_cast<float>(maxDim)))));
                        }

                        res.fallbackMem = GenerateMipmapsRGBA8(
                            static_cast<const uint8_t*>(converted->pixels), width, height, numMips);
                        res.memPtr = res.fallbackMem.data();
                        res.memSize = static_cast<uint32_t>(res.fallbackMem.size());
                        res.width = static_cast<uint16_t>(width);
                        res.height = static_cast<uint16_t>(height);
                        res.numMips = numMips;
                        res.numLayers = 1;
                        res.format = bgfx::TextureFormat::RGBA8;
                        res.success = true;
                        SDL_DestroySurface(converted);
                    }
                }
            };

            if (core::JobSystem::Get().IsInitialized() && taskParams.size() > 1) {
                std::vector<core::JobHandle> jobHandles;
                jobHandles.reserve(taskParams.size());
                for (auto& p : taskParams) {
                    jobHandles.push_back(core::JobSystem::Get().Submit(parseTextureJob, &p));
                }
                for (const auto& h : jobHandles) {
                    core::JobSystem::Get().Wait(h);
                }
            } else {
                for (auto& p : taskParams) {
                    parseTextureJob(&p);
                }
            }

            uint32_t loadedTexCount = 0;
            for (size_t i = 0; i < parsedTextures.size(); ++i) {
                const auto& res = parsedTextures[i];
                if (res.success && res.memPtr && res.memSize > 0) {
                    const bgfx::Memory* mem = bgfx::copy(res.memPtr, res.memSize);
                    mBinaryMap.materialTextures[i] = bgfx::createTexture2D(
                        res.width,
                        res.height,
                        res.numMips > 1,
                        res.numLayers,
                        res.format,
                        BGFX_TEXTURE_NONE,
                        mem
                    );
                    if (bgfx::isValid(mBinaryMap.materialTextures[i])) {
                        loadedTexCount++;
                    }
                }
            }

            const double matMs = std::chrono::duration<double, std::milli>(std::chrono::high_resolution_clock::now() - tMatStart).count();
            LOG_INFO(core::LogCategory::Resource, "[PERF-MAP] Decoded (Parallel) & uploaded {} material textures in {:.2f} ms", loadedTexCount, matMs);
        }
    }

    // 6. Spawn Points
    if (mBinaryMap.header.spawnPointCount > 0 && mBinaryMap.header.spawnDataOffset > 0) {
        if (mBinaryMap.header.spawnDataOffset + mBinaryMap.header.spawnDataSize <= buffer.size()) {
            mBinaryMap.spawnPoints.resize(mBinaryMap.header.spawnPointCount);
            std::memcpy(mBinaryMap.spawnPoints.data(),
                        buffer.data() + mBinaryMap.header.spawnDataOffset,
                        static_cast<size_t>(mBinaryMap.header.spawnDataSize));
        }
    }

    // 7. Bomb Sites
    if (mBinaryMap.header.bombSiteCount > 0 && mBinaryMap.header.bombSiteDataOffset > 0) {
        if (mBinaryMap.header.bombSiteDataOffset + mBinaryMap.header.bombSiteDataSize <= buffer.size()) {
            mBinaryMap.bombSites.resize(mBinaryMap.header.bombSiteCount);
            std::memcpy(mBinaryMap.bombSites.data(),
                        buffer.data() + mBinaryMap.header.bombSiteDataOffset,
                        static_cast<size_t>(mBinaryMap.header.bombSiteDataSize));
        }
    }

    mBinaryMap.isLoaded = true;
    LOG_INFO(core::LogCategory::Resource,
             "BgfxRenderer: Successfully ingested map '{}' ({} verts, {} indices, {} batches, {} materials)",
             mBinaryMap.header.mapName, mBinaryMap.header.vertexCount, mBinaryMap.header.indexCount,
             mBinaryMap.batches.size(), mBinaryMap.materials.size());

    return true;
}

void BgfxRenderer::UnloadBinaryMap() noexcept
{
    if (bgfx::isValid(mBinaryMap.vertexBuffer)) {
        bgfx::destroy(mBinaryMap.vertexBuffer);
        mBinaryMap.vertexBuffer = BGFX_INVALID_HANDLE;
    }

    if (bgfx::isValid(mBinaryMap.indexBuffer)) {
        bgfx::destroy(mBinaryMap.indexBuffer);
        mBinaryMap.indexBuffer = BGFX_INVALID_HANDLE;
    }

    std::unordered_set<uint16_t> destroyedTextures;
    for (auto& tex : mBinaryMap.materialTextures) {
        if (bgfx::isValid(tex) && tex.idx != mWhiteTex.idx) {
            if (destroyedTextures.insert(tex.idx).second) {
                bgfx::destroy(tex);
            }
        }
    }
    mBinaryMap.materialTextures.clear();
    mBinaryMap.batches.clear();
    mBinaryMap.materials.clear();
    mBinaryMap.spawnPoints.clear();
    mBinaryMap.bombSites.clear();
    mBinaryMap.isLoaded = false;
}

void BgfxRenderer::DrawBinaryMap(const float* worldMtx)
{
    if (!mBinaryMap.isLoaded || !bgfx::isValid(mBinaryMap.vertexBuffer) ||
        !bgfx::isValid(mBinaryMap.indexBuffer) || !bgfx::isValid(mProgram)) {
        return;
    }

    static constexpr float identityMtx[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    const float* transform = worldMtx ? worldMtx : identityMtx;

    const float light[4] = {mDirLight.direction.x, mDirLight.direction.y, mDirLight.direction.z, mDirLight.intensity};
    const float color[4] = {mDirLight.color.x, mDirLight.color.y, mDirLight.color.z, mDirLight.specular};
    uint64_t cullFlag = 0;
    if (mCullMode == 1) cullFlag = BGFX_STATE_CULL_CCW;
    else if (mCullMode == 2) cullFlag = BGFX_STATE_CULL_CW;

    const uint64_t baseState = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z |
                               BGFX_STATE_DEPTH_TEST_LESS | cullFlag | BGFX_STATE_MSAA;

    const uint32_t samplerFlags = GetSamplerFlags();

    for (const auto& batch : mBinaryMap.batches) {
        if (!mFrustum.IntersectsAABB(batch.minBounds, batch.maxBounds)) {
            continue;
        }

        bgfx::setTransform(transform);
        bgfx::setVertexBuffer(0, mBinaryMap.vertexBuffer);
        bgfx::setIndexBuffer(mBinaryMap.indexBuffer, batch.startIndex, batch.indexCount);

        bgfx::TextureHandle tex = mWhiteTex;
        bool hasAlpha = false;
        if (batch.materialIndex < mBinaryMap.materialTextures.size()) {
            tex = mBinaryMap.materialTextures[batch.materialIndex];
        }
        if (batch.materialIndex < mBinaryMap.materials.size()) {
            hasAlpha = (mBinaryMap.materials[batch.materialIndex].hasAlpha != 0);
        }

        bgfx::setTexture(0, uSampler, tex, samplerFlags);
        bgfx::setUniform(uLightDir, light);
        bgfx::setUniform(uLightColor, color);

        bgfx::setState(hasAlpha ? (baseState | BGFX_STATE_BLEND_ALPHA) : baseState);
        bgfx::submit(VIEW_MAIN, mMapProgram);
    }
}

void BgfxRenderer::Shutdown()
{
    UnloadBinaryMap();

    for (GpuModel& m : mModels)
        for (GpuSubmesh& s : m.submeshes) {
            bgfx::destroy(s.vb);
            bgfx::destroy(s.ib);
            if (s.diffuse.idx != mWhiteTex.idx && bgfx::isValid(s.diffuse)) bgfx::destroy(s.diffuse);
        }
    mModels.clear();
    if (bgfx::isValid(mWhiteTex))    bgfx::destroy(mWhiteTex);
    if (bgfx::isValid(uSampler))     bgfx::destroy(uSampler);
    if (bgfx::isValid(uLightDir))    bgfx::destroy(uLightDir);
    if (bgfx::isValid(uLightColor))  bgfx::destroy(uLightColor);
    if (bgfx::isValid(mMapProgram) && mMapProgram.idx != mProgram.idx) bgfx::destroy(mMapProgram);
    if (bgfx::isValid(mProgram))     bgfx::destroy(mProgram);
    if (bgfx::isValid(mLineProgram)) bgfx::destroy(mLineProgram);
    bgfx::shutdown();
}

} // namespace client::renderer
