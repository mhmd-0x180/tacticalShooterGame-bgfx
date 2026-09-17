#include "core/EntityRegistry.hpp"

namespace core {

EntityRegistry::EntityRegistry() noexcept {
    for (uint32_t i = 0; i < MAX_ENTITIES; ++i) {
        m_generations[i] = 1;
        m_active[i]      = false;
        m_componentMasks[i].reset();
    }

    m_activeCount   = 0;
    m_highWaterMark = 0;
    m_freeListCount = 0;

    // Populate free-list in descending order so index 0 is popped first
    for (uint32_t i = MAX_ENTITIES; i > 0; --i) {
        m_freeList[m_freeListCount++] = i - 1u;
    }
}

EntityId EntityRegistry::CreateEntity() noexcept {
    if (m_freeListCount == 0) {
        return EntityId{}; // Pool exhausted
    }

    const uint32_t slot = m_freeList[--m_freeListCount];
    m_active[slot] = true;
    m_componentMasks[slot].reset();
    ++m_activeCount;

    if (slot + 1u > m_highWaterMark) {
        m_highWaterMark = slot + 1u;
    }

    return EntityId{ slot, m_generations[slot] };
}

void EntityRegistry::DestroyEntity(EntityId id) noexcept {
    if (!IsValid(id)) {
        return;
    }

    const uint32_t slot = id.index;
    m_active[slot] = false;
    m_componentMasks[slot].reset();

    // Increment slot generation to invalidate existing handles
    ++m_generations[slot];

    if (m_activeCount > 0) {
        --m_activeCount;
    }

    if (m_freeListCount < MAX_ENTITIES) {
        m_freeList[m_freeListCount++] = slot;
    }

    // Shrink high-water mark if the top entity was freed
    while (m_highWaterMark > 0 && !m_active[m_highWaterMark - 1u]) {
        --m_highWaterMark;
    }
}

bool EntityRegistry::IsValid(EntityId id) const noexcept {
    if (id.index >= MAX_ENTITIES) {
        return false;
    }
    return m_active[id.index] && (m_generations[id.index] == id.generation);
}

void EntityRegistry::Clear() noexcept {
    m_activeCount   = 0;
    m_highWaterMark = 0;
    m_freeListCount = 0;

    for (uint32_t i = 0; i < MAX_ENTITIES; ++i) {
        m_active[i] = false;
        m_componentMasks[i].reset();
        // Invalidate all existing handles
        ++m_generations[i];
    }

    // Re-populate free list
    for (uint32_t i = MAX_ENTITIES; i > 0; --i) {
        m_freeList[m_freeListCount++] = i - 1u;
    }
}

uint32_t EntityRegistry::GetActiveEntityCount() const noexcept {
    return m_activeCount;
}

} // namespace core
