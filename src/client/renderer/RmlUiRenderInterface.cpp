#include "RmlUiRenderInterface.hpp"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wfloat-conversion"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif

#include <bx/math.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_iostream.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <cstdio>
#include <fstream>
#include <filesystem>
#include "core/vfs/VirtualFileSystem.hpp"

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

    std::fprintf(stderr, "[RmlUiRenderInterface] Missing shader '%s' in mounted .pak archives!\n", name);
    return BGFX_INVALID_HANDLE;
}

} // namespace

bool RmlUiRenderInterface::Init()
{
    mLayout.begin()
        .add(bgfx::Attrib::Position,  2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0,    4, bgfx::AttribType::Uint8, true)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .end();

    bgfx::ShaderHandle vs = LoadShader("vs_rmlui");
    bgfx::ShaderHandle fs = LoadShader("fs_rmlui");
    if (!bgfx::isValid(vs) || !bgfx::isValid(fs)) {
        std::fprintf(stderr, "[RmlUiRenderInterface] Failed to load vs_rmlui/fs_rmlui shaders!\n");
        return false;
    }
    mProgram = bgfx::createProgram(vs, fs, true);

    uSampler = bgfx::createUniform("s_diffuse", bgfx::UniformType::Sampler);

    const uint8_t white[4] = {255, 255, 255, 255};
    mWhiteTex = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_NONE, bgfx::copy(white, 4));

    return true;
}

void RmlUiRenderInterface::Shutdown()
{
    for (auto& [id, geo] : mGeometries) {
        if (bgfx::isValid(geo.vb)) bgfx::destroy(geo.vb);
        if (bgfx::isValid(geo.ib)) bgfx::destroy(geo.ib);
    }
    mGeometries.clear();

    for (auto& [id, tex] : mTextures) {
        if (bgfx::isValid(tex)) bgfx::destroy(tex);
    }
    mTextures.clear();

    if (bgfx::isValid(mWhiteTex)) bgfx::destroy(mWhiteTex);
    if (bgfx::isValid(uSampler))  bgfx::destroy(uSampler);
    if (bgfx::isValid(mProgram))  bgfx::destroy(mProgram);
}

void RmlUiRenderInterface::SetViewport(int width, int height)
{
    mWidth  = width;
    mHeight = height;

    if (width <= 0 || height <= 0) return;

    bgfx::setViewRect(VIEW_UI, 0, 0, (uint16_t)width, (uint16_t)height);

    float ortho[16];
    bx::mtxOrtho(ortho, 0.0f, (float)width, (float)height, 0.0f, -1000.0f, 1000.0f, 0.0f, bgfx::getCaps()->homogeneousDepth);
    bgfx::setViewTransform(VIEW_UI, nullptr, ortho);
}

Rml::CompiledGeometryHandle RmlUiRenderInterface::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices)
{
    if (vertices.empty() || indices.empty()) return 0;

    // Convert int indices to uint16_t or uint32_t. Using uint32_t indices:
    std::vector<uint32_t> idx32;
    idx32.reserve(indices.size());
    for (int idx : indices) {
        idx32.push_back((uint32_t)idx);
    }

    Geometry geo;
    geo.vb = bgfx::createVertexBuffer(
        bgfx::copy(vertices.data(), (uint32_t)(vertices.size() * sizeof(Rml::Vertex))),
        mLayout
    );
    geo.ib = bgfx::createIndexBuffer(
        bgfx::copy(idx32.data(), (uint32_t)(idx32.size() * sizeof(uint32_t))),
        BGFX_BUFFER_INDEX32
    );
    geo.numIndices = (uint32_t)indices.size();

    uintptr_t handle = mNextGeoId++;
    mGeometries[handle] = geo;
    return (Rml::CompiledGeometryHandle)handle;
}

void RmlUiRenderInterface::RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation, Rml::TextureHandle texture)
{
    auto it = mGeometries.find((uintptr_t)geometry);
    if (it == mGeometries.end()) return;
    const Geometry& geo = it->second;

    float transMtx[16];
    bx::mtxTranslate(transMtx, translation.x, translation.y, 0.0f);

    float finalMtx[16];
    if (mHasTransform) {
        bx::mtxMul(finalMtx, transMtx, mTransform);
    } else {
        std::memcpy(finalMtx, transMtx, sizeof(transMtx));
    }

    bgfx::setTransform(finalMtx);
    bgfx::setVertexBuffer(0, geo.vb);
    bgfx::setIndexBuffer(geo.ib);

    bgfx::TextureHandle texHandle = mWhiteTex;
    if (texture != 0) {
        auto texIt = mTextures.find((uintptr_t)texture);
        if (texIt != mTextures.end() && bgfx::isValid(texIt->second)) {
            texHandle = texIt->second;
        }
    }
    bgfx::setTexture(0, uSampler, texHandle);

    if (mScissorEnabled) {
        bgfx::setScissor(mScissorX, mScissorY, mScissorW, mScissorH);
    }

    // Alpha blending with premultiplied alpha (RmlUi vertex colors and textures are premultiplied)
    const uint64_t blendState = BGFX_STATE_BLEND_FUNC_SEPARATE(
        BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA,
        BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA
    );
    const uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
                           blendState |
                           BGFX_STATE_DEPTH_TEST_ALWAYS;
    bgfx::setState(state);
    bgfx::submit(VIEW_UI, mProgram);
}

void RmlUiRenderInterface::ReleaseGeometry(Rml::CompiledGeometryHandle geometry)
{
    auto it = mGeometries.find((uintptr_t)geometry);
    if (it != mGeometries.end()) {
        if (bgfx::isValid(it->second.vb)) bgfx::destroy(it->second.vb);
        if (bgfx::isValid(it->second.ib)) bgfx::destroy(it->second.ib);
        mGeometries.erase(it);
    }
}

Rml::TextureHandle RmlUiRenderInterface::LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source)
{
    // 1. Try VFS memory span first
    SDL_Surface* surface = nullptr;
    if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
        auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(source);
        if (mem.empty()) {
            mem = core::vfs::VirtualFileSystem::Get().ReadFile("ui/" + source);
        }
        if (!mem.empty()) {
            SDL_IOStream* io = SDL_IOFromConstMem(mem.data(), mem.size());
            if (io) {
                surface = SDL_LoadPNG_IO(io, true);
                if (!surface) {
                    SDL_IOStream* io2 = SDL_IOFromConstMem(mem.data(), mem.size());
                    if (io2) {
                        surface = SDL_LoadJPG_IO(io2, true);
                    }
                }
            }
        }
    }

    if (!surface) {
        const std::string searchPrefixes[] = {
            "",
            "ui/",
            "assets/ui/",
            "assets/",
            "bin/assets/ui/",
            "bin/assets/",
            "../assets/ui/",
            "../../assets/ui/"
        };

        std::string foundPath;
        for (const auto& prefix : searchPrefixes) {
            std::string p = prefix + source;
            if (std::filesystem::exists(p)) {
                foundPath = p;
                break;
            }
        }

        if (foundPath.empty()) {
            return 0;
        }

        surface = SDL_LoadPNG(foundPath.c_str());
        if (!surface) {
            surface = SDL_LoadJPG(foundPath.c_str());
        }
    }

    if (!surface) {
        return 0;
    }

    SDL_Surface* converted = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(surface);
    if (!converted) {
        return 0;
    }

    int w = converted->w;
    int h = converted->h;
    texture_dimensions.x = w;
    texture_dimensions.y = h;

    // Convert straight RGBA to premultiplied alpha for RmlUi
    const size_t numPixels = (size_t)w * (size_t)h;
    uint8_t* pixels = (uint8_t*)converted->pixels;
    for (size_t i = 0; i < numPixels; ++i) {
        uint8_t* p = pixels + (i * 4);
        const uint32_t a = p[3];
        p[0] = (uint8_t)((p[0] * a) / 255);
        p[1] = (uint8_t)((p[1] * a) / 255);
        p[2] = (uint8_t)((p[2] * a) / 255);
    }

    bgfx::TextureHandle th = bgfx::createTexture2D(
        (uint16_t)w, (uint16_t)h, false, 1,
        bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_NONE,
        bgfx::copy(converted->pixels, (uint32_t)(numPixels * 4))
    );

    SDL_DestroySurface(converted);

    if (!bgfx::isValid(th)) return 0;

    uintptr_t handle = mNextTexId++;
    mTextures[handle] = th;
    return (Rml::TextureHandle)handle;
}

Rml::TextureHandle RmlUiRenderInterface::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions)
{
    if (source.empty() || source_dimensions.x <= 0 || source_dimensions.y <= 0) return 0;

    bgfx::TextureHandle th = bgfx::createTexture2D(
        (uint16_t)source_dimensions.x, (uint16_t)source_dimensions.y, false, 1,
        bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_NONE,
        bgfx::copy(source.data(), (uint32_t)source.size())
    );

    if (!bgfx::isValid(th)) return 0;

    uintptr_t handle = mNextTexId++;
    mTextures[handle] = th;
    return (Rml::TextureHandle)handle;
}

void RmlUiRenderInterface::ReleaseTexture(Rml::TextureHandle texture)
{
    auto it = mTextures.find((uintptr_t)texture);
    if (it != mTextures.end()) {
        if (bgfx::isValid(it->second)) bgfx::destroy(it->second);
        mTextures.erase(it);
    }
}

void RmlUiRenderInterface::EnableScissorRegion(bool enable)
{
    mScissorEnabled = enable;
}

void RmlUiRenderInterface::SetScissorRegion(Rml::Rectanglei region)
{
    mScissorX = (uint16_t)std::max(0, region.Left());
    mScissorY = (uint16_t)std::max(0, region.Top());
    mScissorW = (uint16_t)std::max(0, region.Width());
    mScissorH = (uint16_t)std::max(0, region.Height());
}

void RmlUiRenderInterface::SetTransform(const Rml::Matrix4f* transform)
{
    if (!transform) {
        mHasTransform = false;
        bx::mtxIdentity(mTransform);
    } else {
        mHasTransform = true;
        std::memcpy(mTransform, transform->data(), sizeof(mTransform));
    }
}

} // namespace client::renderer
