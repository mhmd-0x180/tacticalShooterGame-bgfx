#pragma once

#include "PakTypes.hpp"

#include <cstdint>
#include <span>
#include <string_view>
#include <filesystem>
#include <unordered_map>
#include <vector>
#include <string>

namespace core::vfs {

class VirtualFileSystem {
public:
    static VirtualFileSystem& Get() noexcept;

    VirtualFileSystem() noexcept = default;
    ~VirtualFileSystem() noexcept;

    // Non-copyable, non-movable singleton
    VirtualFileSystem(const VirtualFileSystem&) = delete;
    VirtualFileSystem& operator=(const VirtualFileSystem&) = delete;
    VirtualFileSystem(VirtualFileSystem&&) = delete;
    VirtualFileSystem& operator=(VirtualFileSystem&&) = delete;

    /// Mounts a single memory-mapped .pak archive. Successive mounts overlay/override earlier entries.
    bool Mount(const std::filesystem::path& pakPath) noexcept;

    /// Scans a directory (e.g. "paks/") and mounts all .pak files in alphabetical order.
    size_t MountDirectory(const std::filesystem::path& dirPath) noexcept;

    /// Unmaps all archives and closes OS file handles.
    void Shutdown() noexcept;

    /// Returns true if at least one .pak archive is actively memory-mapped.
    [[nodiscard]] bool IsMounted() const noexcept;

    /// Zero-copy read from memory-mapped archives. Returns empty span if not found or on error.
    [[nodiscard]] std::span<const uint8_t> ReadFile(uint64_t pathHash) const noexcept;
    [[nodiscard]] std::span<const uint8_t> ReadFile(std::string_view path) const noexcept;

    /// Checks if a file exists in any mounted archive.
    [[nodiscard]] bool Exists(uint64_t pathHash) const noexcept;
    [[nodiscard]] bool Exists(std::string_view path) const noexcept;

    /// Number of distinct entries indexed.
    [[nodiscard]] size_t GetEntryCount() const noexcept;

private:
    struct MountedArchive {
        std::string path;
        void* fileHandle{nullptr};        // HANDLE (Windows) or file descriptor (POSIX)
        void* mapHandle{nullptr};         // HANDLE (CreateFileMappingW)
        const uint8_t* mappedBase{nullptr};
        size_t archiveSize{0};
    };

    struct ResolvedEntry {
        PakEntry entry;
        size_t archiveIndex{0};
    };

    std::vector<MountedArchive> m_archives;
    std::unordered_map<uint64_t, ResolvedEntry> m_entries;
};

} // namespace core::vfs
