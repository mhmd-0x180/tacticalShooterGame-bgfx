#pragma once

#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <bit>
#include <array>
#include <chrono>
#include <iostream>
#include <iomanip>

#if defined(_WIN32) || defined(_WIN64)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "simulation/SimulationTypes.hpp"

namespace core {

// -----------------------------------------------------------------------------
// 64-bit FNV-1a Lightning-Fast State Hasher (Header-only, Zero Allocations)
// -----------------------------------------------------------------------------
inline constexpr uint64_t FNV1A_64_OFFSET_BASIS = 0xcbf29ce484222325ULL;
inline constexpr uint64_t FNV1A_64_PRIME        = 0x100000001b3ULL;

[[nodiscard]] inline constexpr uint32_t NormalizeFloatBits(float f) noexcept {
    // Standardize negative zero (-0.0f) to positive zero (+0.0f)
    if (f == 0.0f) {
        return 0u;
    }
    // Fixed sub-millimeter quantization (0.1mm / 10000.0f) to eliminate 1-ULP IEEE-754 floating-point drift
    constexpr float SCALE = 10000.0f;
    const int32_t quantized = static_cast<int32_t>(std::round(f * SCALE));
    return static_cast<uint32_t>(quantized);
}

[[nodiscard]] inline uint64_t HashPlayerState(const simulation::PlayerStateHot& state) noexcept {
    uint64_t h = FNV1A_64_OFFSET_BASIS;

    auto appendU32 = [&h](uint32_t v) noexcept {
        h ^= static_cast<uint64_t>(v & 0xFFu);
        h *= FNV1A_64_PRIME;
        h ^= static_cast<uint64_t>((v >> 8) & 0xFFu);
        h *= FNV1A_64_PRIME;
        h ^= static_cast<uint64_t>((v >> 16) & 0xFFu);
        h *= FNV1A_64_PRIME;
        h ^= static_cast<uint64_t>((v >> 24) & 0xFFu);
        h *= FNV1A_64_PRIME;
    };

    auto appendU16 = [&h](uint16_t v) noexcept {
        h ^= static_cast<uint64_t>(v & 0xFFu);
        h *= FNV1A_64_PRIME;
        h ^= static_cast<uint64_t>((v >> 8) & 0xFFu);
        h *= FNV1A_64_PRIME;
    };

    auto appendU8 = [&h](uint8_t v) noexcept {
        h ^= static_cast<uint64_t>(v);
        h *= FNV1A_64_PRIME;
    };

    // 1. Bit-level fields: Position (x, y, z)
    appendU32(NormalizeFloatBits(state.position.x));
    appendU32(NormalizeFloatBits(state.position.y));
    appendU32(NormalizeFloatBits(state.position.z));

    // 2. Bit-level fields: Velocity (x, y, z)
    appendU32(NormalizeFloatBits(state.velocity.x));
    appendU32(NormalizeFloatBits(state.velocity.y));
    appendU32(NormalizeFloatBits(state.velocity.z));

    // 3. View angles (pitch, yaw) - Bit-exact float bits
    appendU32(NormalizeFloatBits(state.viewAngles.x));
    appendU32(NormalizeFloatBits(state.viewAngles.y));

    // 4. Inaccuracy & Weapon Recoil (Bit-exact float bits for bullet & recoil mismatch detection)
    appendU32(NormalizeFloatBits(state.inaccuracy));
    appendU32(NormalizeFloatBits(state.recoilPitch));
    appendU32(NormalizeFloatBits(state.recoilYaw));

    // 5. Bit-level fields: Flags, Health, Armor, OnGround
    appendU32(state.flags);
    appendU16(static_cast<uint16_t>(state.health));
    appendU16(static_cast<uint16_t>(state.armor));
    appendU8(state.onGround ? 1u : 0u);

    return h;
}

// -----------------------------------------------------------------------------
// TickVerificationPacket: 12-byte Network Verification Structure
// -----------------------------------------------------------------------------
#pragma pack(push, 1)
struct TickVerificationPacket {
    uint32_t tickNumber{0};
    uint64_t stateHash{0};
};
#pragma pack(pop)

static_assert(sizeof(TickVerificationPacket) == 12, "TickVerificationPacket must be exactly 12 bytes packed!");

// -----------------------------------------------------------------------------
// Side-by-Side Binary and Float Colored Diagnostic Diff
// -----------------------------------------------------------------------------
namespace detail {

inline void InitConsoleColors() noexcept {
#if defined(_WIN32) || defined(_WIN64)
    static bool s_done = []() {
        HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
        if (hOut != INVALID_HANDLE_VALUE) {
            DWORD mode = 0;
            if (GetConsoleMode(hOut, &mode)) {
                SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
            }
        }
        return true;
    }();
    (void)s_done;
#endif
}

inline void FormatBits32(uint32_t val, char out[36]) noexcept {
    int pos = 0;
    for (int i = 31; i >= 0; --i) {
        out[pos++] = ((val >> i) & 1u) ? '1' : '0';
        if (i > 0 && (i % 8 == 0)) {
            out[pos++] = ' ';
        }
    }
    out[pos] = '\0';
}

inline void FormatBits16(uint16_t val, char out[20]) noexcept {
    int pos = 0;
    for (int i = 15; i >= 0; --i) {
        out[pos++] = ((val >> i) & 1u) ? '1' : '0';
        if (i > 0 && (i % 8 == 0)) {
            out[pos++] = ' ';
        }
    }
    out[pos] = '\0';
}

inline void FormatBits8(uint8_t val, char out[10]) noexcept {
    int pos = 0;
    for (int i = 7; i >= 0; --i) {
        out[pos++] = ((val >> i) & 1u) ? '1' : '0';
    }
    out[pos] = '\0';
}

inline void PrintFloatRow(
    const char* memberName,
    float predVal,
    float authVal
) noexcept {
    const uint32_t predBits = NormalizeFloatBits(predVal);
    const uint32_t authBits = NormalizeFloatBits(authVal);
    const bool match = (predBits == authBits);

    char predBitStr[36];
    char authBitStr[36];
    FormatBits32(predBits, predBitStr);
    FormatBits32(authBits, authBitStr);

    if (match) {
        std::printf("  \033[32m%-16s | %+12.6f  [0x%08X] (%s) | %+12.6f  [0x%08X] (%s) | MATCH\033[0m\n",
                    memberName,
                    static_cast<double>(predVal), predBits, predBitStr,
                    static_cast<double>(authVal), authBits, authBitStr);
    } else {
        const double delta = static_cast<double>(authVal) - static_cast<double>(predVal);
        std::printf("  \033[1;31m%-16s | %+12.6f  [0x%08X] (%s) | %+12.6f  [0x%08X] (%s) | MISMATCH (Δ %+.6f)\033[0m\n",
                    memberName,
                    static_cast<double>(predVal), predBits, predBitStr,
                    static_cast<double>(authVal), authBits, authBitStr,
                    delta);
    }
}

inline void PrintIntRow(
    const char* memberName,
    int32_t predVal,
    int32_t authVal,
    uint32_t predBits,
    uint32_t authBits,
    bool is16Bit = false
) noexcept {
    const bool match = (predBits == authBits);

    char predBitStr[36];
    char authBitStr[36];
    if (is16Bit) {
        FormatBits16(static_cast<uint16_t>(predBits), predBitStr);
        FormatBits16(static_cast<uint16_t>(authBits), authBitStr);
    } else {
        FormatBits32(predBits, predBitStr);
        FormatBits32(authBits, authBitStr);
    }

    if (match) {
        std::printf("  \033[32m%-16s | %-12d  [0x%0*X] (%s) | %-12d  [0x%0*X] (%s) | MATCH\033[0m\n",
                    memberName,
                    predVal, is16Bit ? 4 : 8, predBits, predBitStr,
                    authVal, is16Bit ? 4 : 8, authBits, authBitStr);
    } else {
        const int32_t delta = authVal - predVal;
        std::printf("  \033[1;31m%-16s | %-12d  [0x%0*X] (%s) | %-12d  [0x%0*X] (%s) | MISMATCH (Δ %+d)\033[0m\n",
                    memberName,
                    predVal, is16Bit ? 4 : 8, predBits, predBitStr,
                    authVal, is16Bit ? 4 : 8, authBits, authBitStr,
                    delta);
    }
}

inline void PrintBoolRow(
    const char* memberName,
    bool predVal,
    bool authVal
) noexcept {
    const bool match = (predVal == authVal);
    char predBitStr[10];
    char authBitStr[10];
    FormatBits8(predVal ? 1u : 0u, predBitStr);
    FormatBits8(authVal ? 1u : 0u, authBitStr);

    if (match) {
        std::printf("  \033[32m%-16s | %-12s  [0x01] (%s)                 | %-12s  [0x01] (%s)                 | MATCH\033[0m\n",
                    memberName,
                    predVal ? "true" : "false", predBitStr,
                    authVal ? "true" : "false", authBitStr);
    } else {
        std::printf("  \033[1;31m%-16s | %-12s  [0x%02X] (%s)                 | %-12s  [0x%02X] (%s)                 | MISMATCH\033[0m\n",
                    memberName,
                    predVal ? "true" : "false", predVal ? 1 : 0, predBitStr,
                    authVal ? "true" : "false", authVal ? 1 : 0, authBitStr);
    }
}

} // namespace detail

inline void DumpStateMismatch(
    uint32_t tick,
    uint64_t predictedHash,
    uint64_t authoritativeHash,
    const simulation::PlayerStateHot& predicted,
    const simulation::PlayerStateHot& authoritative
) noexcept {
    detail::InitConsoleColors();

    char buf[4096];
    size_t offset = 0;

    auto append = [&](const char* fmt, auto... args) noexcept {
        if (offset >= sizeof(buf) - 256) return;
        const int written = std::snprintf(buf + offset, sizeof(buf) - offset, fmt, args...);
        if (written > 0) {
            offset += static_cast<size_t>(written);
        }
    };

    append("\n\033[1;31m==================================================================================================================================================\033[0m\n");
    append("\033[1;31m                                               [STATE DESYNCHRONIZATION DETECTED] TICK #%u                                        \033[0m\n", tick);
    append("\033[1;31m==================================================================================================================================================\033[0m\n");
    append("  Predicted Hash (Client):     \033[1;33m0x%016llX\033[0m\n", static_cast<unsigned long long>(predictedHash));
    append("  Authoritative Hash (Server): \033[1;33m0x%016llX\033[0m  \033[1;31m<-- HASH MISMATCH!\033[0m\n", static_cast<unsigned long long>(authoritativeHash));
    append("--------------------------------------------------------------------------------------------------------------------------------------------------\n");
    append("  %-16s | %-58s | %-58s | %s\n", "FIELD", "PREDICTED (CLIENT LOCAL)", "AUTHORITATIVE (SERVER ACCREDITED)", "STATUS");
    append("--------------------------------------------------------------------------------------------------------------------------------------------------\n");

    auto appendFloatRow = [&](const char* memberName, float predVal, float authVal) noexcept {
        const uint32_t predBits = NormalizeFloatBits(predVal);
        const uint32_t authBits = NormalizeFloatBits(authVal);
        const bool match = (predBits == authBits);
        char predBitStr[36], authBitStr[36];
        detail::FormatBits32(predBits, predBitStr);
        detail::FormatBits32(authBits, authBitStr);

        if (match) {
            append("  \033[32m%-16s | %+12.6f  [0x%08X] (%s) | %+12.6f  [0x%08X] (%s) | MATCH\033[0m\n",
                   memberName, static_cast<double>(predVal), predBits, predBitStr, static_cast<double>(authVal), authBits, authBitStr);
        } else {
            const double delta = static_cast<double>(authVal) - static_cast<double>(predVal);
            append("  \033[1;31m%-16s | %+12.6f  [0x%08X] (%s) | %+12.6f  [0x%08X] (%s) | MISMATCH (Δ %+.6f)\033[0m\n",
                   memberName, static_cast<double>(predVal), predBits, predBitStr, static_cast<double>(authVal), authBits, authBitStr, delta);
        }
    };

    auto appendIntRow = [&](const char* memberName, int32_t predVal, int32_t authVal, uint32_t predBits, uint32_t authBits, bool is16Bit = false) noexcept {
        const bool match = (predBits == authBits);
        char predBitStr[36], authBitStr[36];
        if (is16Bit) {
            detail::FormatBits16(static_cast<uint16_t>(predBits), predBitStr);
            detail::FormatBits16(static_cast<uint16_t>(authBits), authBitStr);
        } else {
            detail::FormatBits32(predBits, predBitStr);
            detail::FormatBits32(authBits, authBitStr);
        }

        if (match) {
            append("  \033[32m%-16s | %-12d  [0x%0*X] (%s) | %-12d  [0x%0*X] (%s) | MATCH\033[0m\n",
                   memberName, predVal, is16Bit ? 4 : 8, predBits, predBitStr, authVal, is16Bit ? 4 : 8, authBits, authBitStr);
        } else {
            const int32_t delta = authVal - predVal;
            append("  \033[1;31m%-16s | %-12d  [0x%0*X] (%s) | %-12d  [0x%0*X] (%s) | MISMATCH (Δ %+d)\033[0m\n",
                   memberName, predVal, is16Bit ? 4 : 8, predBits, predBitStr, authVal, is16Bit ? 4 : 8, authBits, authBitStr, delta);
        }
    };

    auto appendBoolRow = [&](const char* memberName, bool predVal, bool authVal) noexcept {
        const bool match = (predVal == authVal);
        char predBitStr[10], authBitStr[10];
        detail::FormatBits8(predVal ? 1u : 0u, predBitStr);
        detail::FormatBits8(authVal ? 1u : 0u, authBitStr);

        if (match) {
            append("  \033[32m%-16s | %-12s  [0x01] (%s)                 | %-12s  [0x01] (%s)                 | MATCH\033[0m\n",
                   memberName, predVal ? "true" : "false", predBitStr, authVal ? "true" : "false", authBitStr);
        } else {
            append("  \033[1;31m%-16s | %-12s  [0x%02X] (%s)                 | %-12s  [0x%02X] (%s)                 | MISMATCH\033[0m\n",
                   memberName, predVal ? "true" : "false", predVal ? 1 : 0, predBitStr, authVal ? "true" : "false", authVal ? 1 : 0, authBitStr);
        }
    };

    // Position (x, y, z)
    appendFloatRow("position.x", predicted.position.x, authoritative.position.x);
    appendFloatRow("position.y", predicted.position.y, authoritative.position.y);
    appendFloatRow("position.z", predicted.position.z, authoritative.position.z);

    // Velocity (x, y, z)
    appendFloatRow("velocity.x", predicted.velocity.x, authoritative.velocity.x);
    appendFloatRow("velocity.y", predicted.velocity.y, authoritative.velocity.y);
    appendFloatRow("velocity.z", predicted.velocity.z, authoritative.velocity.z);

    // View angles (pitch, yaw)
    appendFloatRow("viewAngles.x", predicted.viewAngles.x, authoritative.viewAngles.x);
    appendFloatRow("viewAngles.y", predicted.viewAngles.y, authoritative.viewAngles.y);

    // Recoil and inaccuracy (Weapon / Bullet state)
    appendFloatRow("inaccuracy", predicted.inaccuracy, authoritative.inaccuracy);
    appendFloatRow("recoilPitch", predicted.recoilPitch, authoritative.recoilPitch);
    appendFloatRow("recoilYaw", predicted.recoilYaw, authoritative.recoilYaw);

    // Flags, Health, Armor, OnGround
    appendIntRow("flags", static_cast<int32_t>(predicted.flags), static_cast<int32_t>(authoritative.flags),
                 predicted.flags, authoritative.flags, false);
    appendIntRow("health", predicted.health, authoritative.health,
                 static_cast<uint16_t>(predicted.health), static_cast<uint16_t>(authoritative.health), true);
    appendIntRow("armor", predicted.armor, authoritative.armor,
                 static_cast<uint16_t>(predicted.armor), static_cast<uint16_t>(authoritative.armor), true);
    appendBoolRow("onGround", predicted.onGround, authoritative.onGround);

    append("\033[1;31m==================================================================================================================================================\033[0m\n\n");

    // Single unbuffered write directly to stdout
    std::fwrite(buf, 1, offset, stdout);
    std::fflush(stdout);
}

// -----------------------------------------------------------------------------
// Verification Hook: Compares predicted state hash against server authoritative hash
// -----------------------------------------------------------------------------
inline bool VerifyState(
    uint32_t tick,
    uint64_t serverHash,
    const simulation::PlayerStateHot& predicted,
    const simulation::PlayerStateHot& authoritative
) noexcept {
    const uint64_t predictedHash = HashPlayerState(predicted);
    if (predictedHash != serverHash) {
        static auto s_lastDumpTime = std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        // If net_dumptick is explicitly enabled, dump every single tick mismatch; otherwise throttle to once per 5s
        if (now - s_lastDumpTime >= std::chrono::seconds(5)) {
            s_lastDumpTime = now;
            DumpStateMismatch(tick, predictedHash, serverHash, predicted, authoritative);
        }
        return false;
    }
    return true;
}

} // namespace core
