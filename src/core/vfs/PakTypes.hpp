#pragma once

#include <cstdint>
#include <string_view>
#include <cstddef>

namespace core::vfs {

inline constexpr uint32_t PAK_MAGIC   = 0x4B415054; // "TPAK" in little-endian
inline constexpr uint32_t PAK_VERSION = 1;
inline constexpr size_t   PAK_ALIGNMENT = 64; // 64-byte boundary for SIMD and GPU DMA

enum class CompressionType : uint8_t {
    None = 0,
    Zstd = 1,
    LZ4  = 2
};

#pragma pack(push, 1)

struct PakHeader {
    uint32_t magic{PAK_MAGIC};
    uint32_t version{PAK_VERSION};
    uint64_t entryCount{0};
    uint64_t tocOffset{0};      // Byte offset where PakEntry array starts
    uint8_t  reserved[40]{};    // Pad to 64 bytes
};
static_assert(sizeof(PakHeader) == 64, "PakHeader must be exactly 64 bytes");

struct PakEntry {
    uint64_t pathHash{0};           // 64-bit FNV-1a hash of normalized path
    uint64_t byteOffset{0};         // Offset to payload within .pak archive
    uint64_t compressedSize{0};     // Size on disk
    uint64_t uncompressedSize{0};   // Decompressed size (same as compressedSize if None)
    uint8_t  compression{0};        // CompressionType
    uint8_t  reserved[31]{};        // Pad to 64 bytes
};
static_assert(sizeof(PakEntry) == 64, "PakEntry must be exactly 64 bytes");

#pragma pack(pop)

// -----------------------------------------------------------------------------
// Path Normalization and 64-bit FNV-1a Hashing
// -----------------------------------------------------------------------------
constexpr uint64_t FNV1A_64_OFFSET_BASIS = 14695981039346656037ULL;
constexpr uint64_t FNV1A_64_PRIME        = 1099511628211ULL;

constexpr char ToLowerAscii(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c + ('a' - 'A'));
    }
    return c;
}

constexpr std::string_view NormalizePathPrefix(std::string_view path) noexcept {
    // Strip leading "./" or ".\\"
    while (path.size() >= 2 && path[0] == '.' && (path[1] == '/' || path[1] == '\\')) {
        path.remove_prefix(2);
    }
    // Strip leading '/' or '\\'
    while (!path.empty() && (path.front() == '/' || path.front() == '\\')) {
        path.remove_prefix(1);
    }
    // Strip leading "assets/" or "assets\\" if present (case-insensitive)
    if (path.size() >= 7) {
        bool matchAssets = (ToLowerAscii(path[0]) == 'a' &&
                            ToLowerAscii(path[1]) == 's' &&
                            ToLowerAscii(path[2]) == 's' &&
                            ToLowerAscii(path[3]) == 'e' &&
                            ToLowerAscii(path[4]) == 't' &&
                            ToLowerAscii(path[5]) == 's' &&
                            (path[6] == '/' || path[6] == '\\'));
        if (matchAssets) {
            path.remove_prefix(7);
        }
    }
    // Strip leading '/' or '\\'
    while (!path.empty() && (path.front() == '/' || path.front() == '\\')) {
        path.remove_prefix(1);
    }
    // Strip leading "baked/" or "baked\\" if present (case-insensitive)
    if (path.size() >= 6) {
        bool matchBaked = (ToLowerAscii(path[0]) == 'b' &&
                           ToLowerAscii(path[1]) == 'a' &&
                           ToLowerAscii(path[2]) == 'k' &&
                           ToLowerAscii(path[3]) == 'e' &&
                           ToLowerAscii(path[4]) == 'd' &&
                           (path[5] == '/' || path[5] == '\\'));
        if (matchBaked) {
            path.remove_prefix(6);
        }
    }
    // Strip leading '/' or '\\' again if any remain
    while (!path.empty() && (path.front() == '/' || path.front() == '\\')) {
        path.remove_prefix(1);
    }
    return path;
}

constexpr uint64_t HashPath(std::string_view path) noexcept {
    path = NormalizePathPrefix(path);
    uint64_t hash = FNV1A_64_OFFSET_BASIS;
    for (char c : path) {
        char norm = (c == '\\') ? '/' : ToLowerAscii(c);
        hash ^= static_cast<uint64_t>(static_cast<unsigned char>(norm));
        hash *= FNV1A_64_PRIME;
    }
    return hash;
}

} // namespace core::vfs
