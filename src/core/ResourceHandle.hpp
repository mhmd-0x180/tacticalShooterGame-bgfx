#pragma once

#include <cstdint>

namespace core {

// -----------------------------------------------------------------------------
// Opaque, Generational Resource Handle
// -----------------------------------------------------------------------------
struct ResourceHandle {
    uint32_t id{0};         // 0 represents an invalid handle
    uint32_t generation{0}; // Incremented when a slot is recycled

    [[nodiscard]] constexpr bool IsValid() const noexcept {
        return id != 0;
    }

    constexpr bool operator==(const ResourceHandle& other) const noexcept = default;
};

} // namespace core
