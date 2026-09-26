#include "core/BuildVersion.hpp"
#include "core/BuildVersion.gen.hpp"

namespace core::version {

std::string_view GetSemVer() noexcept {
    return kSemVer;
}

std::string_view GetCommitShort() noexcept {
    return kCommitShort;
}

std::string_view GetCommitHash() noexcept {
    return kCommitHash;
}

std::string_view GetBranch() noexcept {
    return kBranch;
}

bool IsDirty() noexcept {
    return kIsDirty;
}

std::string_view GetBuildConfig() noexcept {
    return kBuildConfig;
}

std::string_view GetPlatform() noexcept {
    return kPlatform;
}

std::string_view GetArchitecture() noexcept {
    return kArchitecture;
}

std::string_view GetCompiler() noexcept {
    return kCompiler;
}

std::string_view GetShortString() noexcept {
    return kShortString;
}

std::string_view GetFullString() noexcept {
    return kFullString;
}

uint32_t GetProtocolVersion() noexcept {
    return kProtocolVersion;
}

} // namespace core::version
