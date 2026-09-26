#pragma once

#include <cstdint>
#include <string_view>

namespace core::version {

/// Retrieves the semantic version string ("0.1.0")
[[nodiscard]] std::string_view GetSemVer() noexcept;

/// Retrieves the short commit hash + dirty indicator (e.g. "0fc2b73e-dirty")
[[nodiscard]] std::string_view GetCommitShort() noexcept;

/// Retrieves the full commit hash
[[nodiscard]] std::string_view GetCommitHash() noexcept;

/// Retrieves the Git branch name
[[nodiscard]] std::string_view GetBranch() noexcept;

/// Returns true if uncommitted local changes exist
[[nodiscard]] bool IsDirty() noexcept;

/// Retrieves the build configuration ("Release", "Debug")
[[nodiscard]] std::string_view GetBuildConfig() noexcept;

/// Retrieves the build platform ("Windows", "Linux", "macOS")
[[nodiscard]] std::string_view GetPlatform() noexcept;

/// Retrieves the architecture ("x64", "x86")
[[nodiscard]] std::string_view GetArchitecture() noexcept;

/// Retrieves the compiler string
[[nodiscard]] std::string_view GetCompiler() noexcept;

/// Retrieves the short version string (e.g. "v0.1.0-0fc2b73e-dirty")
[[nodiscard]] std::string_view GetShortString() noexcept;

/// Retrieves the full AAA diagnostic version string (e.g. "v0.1.0-0fc2b73e (Release, x64)")
[[nodiscard]] std::string_view GetFullString() noexcept;

/// Protocol version integer for network handshakes
[[nodiscard]] uint32_t GetProtocolVersion() noexcept;

} // namespace core::version
