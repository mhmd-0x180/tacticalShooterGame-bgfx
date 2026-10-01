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
#include <RmlUi/Core/FileInterface.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include "core/vfs/VirtualFileSystem.hpp"
#include <vector>
#include <cstring>

namespace client::renderer {

class RmlUiFileInterface final : public Rml::FileInterface {
public:
    RmlUiFileInterface() = default;
    ~RmlUiFileInterface() override = default;

    Rml::FileHandle Open(const Rml::String& path) override {
        // Look up in VFS
        if (core::vfs::VirtualFileSystem::Get().IsMounted()) {
            auto mem = core::vfs::VirtualFileSystem::Get().ReadFile(path);
            if (!mem.empty()) {
                auto* stream = new MemoryFileStream{ mem.data(), mem.size(), 0 };
                return reinterpret_cast<Rml::FileHandle>(stream);
            }
        }
        return 0;
    }

    void Close(Rml::FileHandle file) override {
        if (!file) return;
        auto* stream = reinterpret_cast<MemoryFileStream*>(file);
        delete stream;
    }

    size_t Read(void* buffer, size_t size, Rml::FileHandle file) override {
        if (!file || !buffer || size == 0) return 0;
        auto* stream = reinterpret_cast<MemoryFileStream*>(file);
        if (stream->offset >= stream->size) return 0;

        const size_t bytesToRead = std::min(size, stream->size - stream->offset);
        std::memcpy(buffer, stream->data + stream->offset, bytesToRead);
        stream->offset += bytesToRead;
        return bytesToRead;
    }

    bool Seek(Rml::FileHandle file, long offset, int origin) override {
        if (!file) return false;
        auto* stream = reinterpret_cast<MemoryFileStream*>(file);

        long newOffset = 0;
        switch (origin) {
            case SEEK_SET: newOffset = offset; break;
            case SEEK_CUR: newOffset = static_cast<long>(stream->offset) + offset; break;
            case SEEK_END: newOffset = static_cast<long>(stream->size) + offset; break;
            default: return false;
        }

        if (newOffset < 0 || static_cast<size_t>(newOffset) > stream->size) {
            return false;
        }
        stream->offset = static_cast<size_t>(newOffset);
        return true;
    }

    size_t Tell(Rml::FileHandle file) override {
        if (!file) return 0;
        auto* stream = reinterpret_cast<MemoryFileStream*>(file);
        return stream->offset;
    }

    size_t Length(Rml::FileHandle file) override {
        if (!file) return 0;
        auto* stream = reinterpret_cast<MemoryFileStream*>(file);
        return stream->size;
    }

private:
    struct MemoryFileStream {
        const uint8_t* data{nullptr};
        size_t size{0};
        size_t offset{0};
    };
};

} // namespace client::renderer
