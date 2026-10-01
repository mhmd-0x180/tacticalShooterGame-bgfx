#include "VirtualFileSystem.hpp"
#include "core/Logger.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif

#include <cstring>

namespace core::vfs {

VirtualFileSystem& VirtualFileSystem::Get() noexcept {
    static VirtualFileSystem instance;
    return instance;
}

VirtualFileSystem::~VirtualFileSystem() noexcept {
    Shutdown();
}

bool VirtualFileSystem::Mount(const std::filesystem::path& pakPath) noexcept {
    if (!std::filesystem::exists(pakPath)) {
        LOG_WARN(core::LogCategory::Resource, "VFS: Archive does not exist: '{}'", pakPath.string());
        return false;
    }

    std::error_code ec;
    const uintmax_t fileSize = std::filesystem::file_size(pakPath, ec);
    if (ec || fileSize < sizeof(PakHeader)) {
        LOG_ERROR(core::LogCategory::Resource, "VFS: Invalid or truncated archive: '{}'", pakPath.string());
        return false;
    }
    const size_t archiveSize = static_cast<size_t>(fileSize);

    void* fileHandle = nullptr;
    void* mapHandle  = nullptr;
    const uint8_t* mappedBase = nullptr;

#if defined(_WIN32)
    HANDLE hFile = CreateFileW(
        pakPath.wstring().c_str(),
        GENERIC_READ,
        FILE_SHARE_READ,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS,
        nullptr
    );

    if (hFile == INVALID_HANDLE_VALUE) {
        LOG_ERROR(core::LogCategory::Resource, "VFS: Failed to open archive file (Win32 err={})", GetLastError());
        return false;
    }

    HANDLE hMap = CreateFileMappingW(
        hFile,
        nullptr,
        PAGE_READONLY,
        0,
        0,
        nullptr
    );

    if (!hMap) {
        LOG_ERROR(core::LogCategory::Resource, "VFS: Failed to create file mapping (Win32 err={})", GetLastError());
        CloseHandle(hFile);
        return false;
    }

    const void* mapped = MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (!mapped) {
        LOG_ERROR(core::LogCategory::Resource, "VFS: Failed to map view of file (Win32 err={})", GetLastError());
        CloseHandle(hMap);
        CloseHandle(hFile);
        return false;
    }

    fileHandle = static_cast<void*>(hFile);
    mapHandle  = static_cast<void*>(hMap);
    mappedBase = static_cast<const uint8_t*>(mapped);
#else
    int fd = open(pakPath.string().c_str(), O_RDONLY);
    if (fd < 0) {
        LOG_ERROR(core::LogCategory::Resource, "VFS: Failed to open archive file '{}'", pakPath.string());
        return false;
    }

    void* mapped = mmap(nullptr, archiveSize, PROT_READ, MAP_SHARED, fd, 0);
    if (mapped == MAP_FAILED) {
        LOG_ERROR(core::LogCategory::Resource, "VFS: Failed to mmap archive '{}'", pakPath.string());
        close(fd);
        return false;
    }

    fileHandle = reinterpret_cast<void*>(static_cast<intptr_t>(fd));
    mappedBase = static_cast<const uint8_t*>(mapped);
#endif

    // Validate PakHeader
    const auto* header = reinterpret_cast<const PakHeader*>(mappedBase);
    if (header->magic != PAK_MAGIC || header->version != PAK_VERSION) {
        LOG_ERROR(core::LogCategory::Resource, "VFS: Invalid header magic/version in '{}'", pakPath.string());
#if defined(_WIN32)
        UnmapViewOfFile(mappedBase);
        CloseHandle(static_cast<HANDLE>(mapHandle));
        CloseHandle(static_cast<HANDLE>(fileHandle));
#else
        munmap(const_cast<uint8_t*>(mappedBase), archiveSize);
        close(static_cast<int>(reinterpret_cast<intptr_t>(fileHandle)));
#endif
        return false;
    }

    const uint64_t tocOffset = header->tocOffset;
    const uint64_t entryCount = header->entryCount;
    const uint64_t expectedTocSize = entryCount * sizeof(PakEntry);

    if (tocOffset + expectedTocSize > archiveSize) {
        LOG_ERROR(core::LogCategory::Resource, "VFS: Corrupt TOC offset/size in '{}'", pakPath.string());
#if defined(_WIN32)
        UnmapViewOfFile(mappedBase);
        CloseHandle(static_cast<HANDLE>(mapHandle));
        CloseHandle(static_cast<HANDLE>(fileHandle));
#else
        munmap(const_cast<uint8_t*>(mappedBase), archiveSize);
        close(static_cast<int>(reinterpret_cast<intptr_t>(fileHandle)));
#endif
        return false;
    }

    const size_t newArchiveIndex = m_archives.size();
    m_archives.push_back({
        pakPath.string(),
        fileHandle,
        mapHandle,
        mappedBase,
        archiveSize
    });

    // Build fast in-memory lookup map (overwriting earlier archives for priority patches)
    const auto* entries = reinterpret_cast<const PakEntry*>(mappedBase + tocOffset);
    for (uint64_t i = 0; i < entryCount; ++i) {
        const auto& entry = entries[i];
        if (entry.byteOffset + entry.compressedSize > archiveSize) {
            LOG_WARN(core::LogCategory::Resource, "VFS: Skipping entry {:#x} due to out-of-bounds offset/size", entry.pathHash);
            continue;
        }
        m_entries[entry.pathHash] = ResolvedEntry{ entry, newArchiveIndex };
    }

    LOG_INFO(core::LogCategory::Resource, "VFS: Mounted archive [{}] '{}' ({:.2f} MB, {} entries, total indexed: {})",
             newArchiveIndex, pakPath.string(), static_cast<double>(archiveSize) / (1024.0 * 1024.0), entryCount, m_entries.size());
    return true;
}

size_t VirtualFileSystem::MountDirectory(const std::filesystem::path& dirPath) noexcept {
    if (!std::filesystem::exists(dirPath) || !std::filesystem::is_directory(dirPath)) {
        return 0;
    }

    std::vector<std::filesystem::path> pakFiles;
    for (const auto& entry : std::filesystem::directory_iterator(dirPath)) {
        if (entry.is_regular_file()) {
            const auto ext = entry.path().extension().string();
            if (ext == ".pak" || ext == ".PAK") {
                pakFiles.push_back(entry.path());
            }
        }
    }

    // Sort alphabetically so patches (patch_01.pak) mount AFTER base (base.pak) and override entries
    std::sort(pakFiles.begin(), pakFiles.end());

    size_t mountedCount = 0;
    for (const auto& pak : pakFiles) {
        if (Mount(pak)) {
            ++mountedCount;
        }
    }
    return mountedCount;
}

void VirtualFileSystem::Shutdown() noexcept {
    for (auto& arch : m_archives) {
        if (arch.mappedBase) {
#if defined(_WIN32)
            UnmapViewOfFile(arch.mappedBase);
#else
            munmap(const_cast<uint8_t*>(arch.mappedBase), arch.archiveSize);
#endif
            arch.mappedBase = nullptr;
        }

#if defined(_WIN32)
        if (arch.mapHandle) {
            CloseHandle(static_cast<HANDLE>(arch.mapHandle));
            arch.mapHandle = nullptr;
        }
        if (arch.fileHandle) {
            CloseHandle(static_cast<HANDLE>(arch.fileHandle));
            arch.fileHandle = nullptr;
        }
#else
        if (arch.fileHandle) {
            close(static_cast<int>(reinterpret_cast<intptr_t>(arch.fileHandle)));
            arch.fileHandle = nullptr;
        }
#endif
    }

    m_archives.clear();
    m_entries.clear();
}

bool VirtualFileSystem::IsMounted() const noexcept {
    return !m_archives.empty();
}

std::span<const uint8_t> VirtualFileSystem::ReadFile(uint64_t pathHash) const noexcept {
    if (m_archives.empty()) {
        return {};
    }

    auto it = m_entries.find(pathHash);
    if (it == m_entries.end()) {
        return {};
    }

    const auto& resolved = it->second;
    if (resolved.archiveIndex >= m_archives.size()) {
        return {};
    }

    const auto& arch = m_archives[resolved.archiveIndex];
    const auto& entry = resolved.entry;

    if (entry.compressedSize == 0) {
        return {};
    }

    if (entry.byteOffset + entry.compressedSize > arch.archiveSize) {
        return {};
    }

    return std::span<const uint8_t>(arch.mappedBase + entry.byteOffset, static_cast<size_t>(entry.compressedSize));
}

std::span<const uint8_t> VirtualFileSystem::ReadFile(std::string_view path) const noexcept {
    return ReadFile(HashPath(path));
}

bool VirtualFileSystem::Exists(uint64_t pathHash) const noexcept {
    return m_entries.find(pathHash) != m_entries.end();
}

bool VirtualFileSystem::Exists(std::string_view path) const noexcept {
    return Exists(HashPath(path));
}

size_t VirtualFileSystem::GetEntryCount() const noexcept {
    return m_entries.size();
}

} // namespace core::vfs
