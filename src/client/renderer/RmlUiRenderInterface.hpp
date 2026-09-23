#pragma once

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif

#include <RmlUi/Core/RenderInterface.h>
#include <bgfx/bgfx.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <vector>
#include <unordered_map>
#include <cstdint>

namespace client::renderer {

class RmlUiRenderInterface final : public Rml::RenderInterface {
public:
    RmlUiRenderInterface() = default;
    ~RmlUiRenderInterface() override = default;

    bool Init();
    void Shutdown();
    void SetViewport(int width, int height);

    // Rml::RenderInterface required implementations
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;
    void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture) override;
    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;

    Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source) override;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override;
    void ReleaseTexture(Rml::TextureHandle texture) override;

    void EnableScissorRegion(bool enable) override;
    void SetScissorRegion(Rml::Rectanglei region) override;

    // Transform support
    void SetTransform(const Rml::Matrix4f* transform) override;

private:
    struct Geometry {
        bgfx::VertexBufferHandle vb{BGFX_INVALID_HANDLE};
        bgfx::IndexBufferHandle  ib{BGFX_INVALID_HANDLE};
        uint32_t numIndices{0};
    };

    int mWidth{0};
    int mHeight{0};

    bgfx::VertexLayout  mLayout;
    bgfx::ProgramHandle mProgram{BGFX_INVALID_HANDLE};
    bgfx::UniformHandle uSampler{BGFX_INVALID_HANDLE};
    bgfx::TextureHandle mWhiteTex{BGFX_INVALID_HANDLE};

    std::unordered_map<uintptr_t, Geometry> mGeometries;
    std::unordered_map<uintptr_t, bgfx::TextureHandle> mTextures;
    uintptr_t mNextGeoId{1};
    uintptr_t mNextTexId{1};

    bool mScissorEnabled{false};
    uint16_t mScissorX{0};
    uint16_t mScissorY{0};
    uint16_t mScissorW{0};
    uint16_t mScissorH{0};

    float mTransform[16]{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    bool mHasTransform{false};

    static constexpr bgfx::ViewId VIEW_UI = 2;
};

} // namespace client::renderer
