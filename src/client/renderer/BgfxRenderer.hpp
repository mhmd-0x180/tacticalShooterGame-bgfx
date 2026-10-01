#pragma once
// Drop-in replacement for VulkanContext + ForwardRenderer + ViewModelRenderer +
// DebugLinePass + MeshBuffer + GpuProfiler, backed by bgfx instead of raw Vulkan.
// Consumes core::LoadedModel (GltfLoader.hpp) directly - no format conversion needed.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif

#include <bgfx/bgfx.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <cstdint>
#include <string>
#include <vector>
#include <span>

#include "core/MapFormat.hpp"

struct SDL_Window;

namespace core { struct LoadedModel; struct MeshChunk; }

namespace client::renderer {

struct Vec3 { float x, y, z; };

struct DirectionalLight {
    Vec3  direction{0.45f, -0.65f, 0.75f};
    float intensity{2.0f};
    Vec3  color{1.0f, 0.98f, 0.92f};
    float specular{0.30f};
};

struct PointLight { Vec3 pos; float radius; Vec3 color; float intensity; };

// One CPU-side debug line. Call PushLine() every frame before Render(); the
// buffer is cleared automatically each frame (replaces DebugLinePass's ring buffer).
struct DebugLine { Vec3 a, b; uint32_t rgba; };

class BgfxRenderer {
public:
    bool Init(SDL_Window* window, int width, int height, bgfx::RendererType::Enum backend = bgfx::RendererType::Direct3D11);
    void Shutdown();
    [[nodiscard]] const char* GetBackendStr() const noexcept;
    void Resize(int width, int height);
    void SetVsync(bool enabled);
    void ToggleMsaa();
    [[nodiscard]] int GetMsaa() const noexcept { return mMsaa; }
    void ToggleAnisotropy();
    [[nodiscard]] int GetAnisotropy() const noexcept { return mAnisotropy; }
    [[nodiscard]] const char* GetAnisotropyStr() const noexcept;
    void ToggleMipmaps();
    [[nodiscard]] bool IsMipmapsEnabled() const noexcept { return mMipmapsEnabled; }
    void ToggleCull();
    [[nodiscard]] const char* GetCullModeStr() const noexcept;
    [[nodiscard]] uint32_t GetSamplerFlags() const noexcept;

    // Uploads a core::LoadedModel (props/characters/weapons) as GPU buffers.
    uint32_t UploadModel(const core::LoadedModel& model);

    // Binary TACM Map Support
    struct BinaryMapData {
        core::MapHeader                   header{};
        bgfx::VertexBufferHandle          vertexBuffer{BGFX_INVALID_HANDLE};
        bgfx::IndexBufferHandle           indexBuffer{BGFX_INVALID_HANDLE};
        std::vector<core::DrawBatch>      batches{};
        std::vector<core::MaterialEntry>  materials{};
        std::vector<bgfx::TextureHandle>  materialTextures{};
        std::vector<core::SpawnPoint>     spawnPoints{};
        std::vector<core::BombSiteVolume> bombSites{};
        bool                              isLoaded{false};
    };

    /// Ingests cooked TACM binary map (.bin) directly into GPU buffers from disk or memory.
    bool LoadBinaryMap(const std::string& binaryMapPath);
    bool LoadBinaryMapFromMemory(std::span<const uint8_t> buffer, const std::string& mapName = "");

    /// Unloads active binary map resources.
    void UnloadBinaryMap() noexcept;

    /// Renders active binary map batches using camera view frustum culling.
    void DrawBinaryMap(const float* worldMtx4x4 = nullptr);

    [[nodiscard]] bool HasBinaryMap() const noexcept { return mBinaryMap.isLoaded; }
    [[nodiscard]] const BinaryMapData& GetBinaryMap() const noexcept { return mBinaryMap; }

    void SetDirLight(const DirectionalLight& light) { mDirLight = light; }
    void SetPointLights(std::vector<PointLight> lights) { mPointLights = std::move(lights); }

    void PushLine(const Vec3& a, const Vec3& b, uint32_t rgba);

    // view/proj as row-major float[16] (glm::value_ptr compatible).
    // modelHandles: uploaded models to draw this frame with their world transform.
    struct DrawItem { uint32_t modelHandle; const float* worldMtx4x4; };

    // Backend-agnostic per-frame stats from bgfx::getStats(), pre-converted to plain
    // fields so callers don't need <bgfx/bgfx.h> to read them.
    struct FrameStats {
        float    cpuTimeMs{0.0f};      // bgfx's own CPU frame time (cross-check against your own phase timing)
        float    gpuTimeMs{0.0f};      // backend-agnostic GPU busy time for the submitted frame
        float    waitRenderMs{0.0f};   // main thread waited for the render thread -> main-thread-bound
        float    waitSubmitMs{0.0f};   // main thread waited for the render thread/GPU to catch up -> GPU/backend-bound
        uint32_t maxGpuLatencyFrames{0};
        uint32_t numDrawCalls{0};
        uint32_t numComputeCalls{0};
        uint32_t numBlits{0};
    };

    /// Snapshot of bgfx::getStats() for the frame just submitted. Call once, right after EndFrame() returns.
    [[nodiscard]] FrameStats GetFrameStats() const noexcept;

    void BeginFrame(const float* viewMtx4x4, const float* projMtx4x4);
    void DrawModel(uint32_t modelHandle, const float* worldMtx4x4);
    void DrawViewModel(uint32_t modelHandle, const float* viewModelMtx4x4, float fovYRadians);
    void EndFrame(const char* hudText = nullptr);

    static constexpr bgfx::ViewId VIEW_MAIN      = 0;
    static constexpr bgfx::ViewId VIEW_VIEWMODEL = 1;   // drawn after main with cleared depth to avoid clipping into walls
    static constexpr bgfx::ViewId VIEW_UI        = 2;   // 2D RmlUi orthographic HUD/menus

    struct AABB {
        float min[3]{0.0f, 0.0f, 0.0f};
        float max[3]{0.0f, 0.0f, 0.0f};
    };

    struct Plane {
        float normal[3]{0.0f, 0.0f, 0.0f};
        float dist{0.0f};
    };

    struct Frustum {
        Plane planes[6]; // Left, Right, Bottom, Top, Near, Far

        void Extract(const float* viewProjMtx) noexcept;
        [[nodiscard]] bool IntersectsAABB(const AABB& aabb, const float* worldMtx) const noexcept;
        [[nodiscard]] bool IntersectsAABB(const float minBounds[3], const float maxBounds[3]) const noexcept;
    };

private:
    struct GpuSubmesh {
        bgfx::VertexBufferHandle vb{BGFX_INVALID_HANDLE};
        bgfx::IndexBufferHandle  ib{BGFX_INVALID_HANDLE};
        bgfx::TextureHandle      diffuse{BGFX_INVALID_HANDLE};
        AABB                     aabb{};
        bool                     hasAlpha{false};
    };
    struct GpuModel {
        std::vector<GpuSubmesh> submeshes;
        AABB                    aabb{};
    };

    int  mW = 0, mH = 0;
    bool mVsync = true;
    int  mMsaa  = 4; // 0, 2, 4, 8, 16
    int  mAnisotropy = 16; // 0 (Trilinear), 2, 4, 8, 16
    bool mMipmapsEnabled = true;
    int  mCullMode = 2; // 0 = None, 1 = CCW, 2 = CW (default)
    Frustum mFrustum{};
    bgfx::VertexLayout  mLayout;
    bgfx::VertexLayout  mMapLayout;
    bgfx::ProgramHandle mProgram      = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle mMapProgram   = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle mLineProgram  = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle uSampler      = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle uLightDir     = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle uLightColor   = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle mWhiteTex     = BGFX_INVALID_HANDLE;

    BinaryMapData           mBinaryMap{};
    std::vector<GpuModel>   mModels;
    std::vector<DebugLine>  mLines;
    DirectionalLight        mDirLight;
    std::vector<PointLight> mPointLights;   // sampled in shader as a uniform array (see fs_forward.sc)
};

} // namespace client::renderer

