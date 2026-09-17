#pragma once

#include <cstddef>
#include <cstdint>
#include <cassert>
#include <type_traits>
#include <utility>
#include <span>

#if defined(_WIN32) || defined(_WIN64)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <memoryapi.h>
#else
    #include <sys/mman.h>
    #include <unistd.h>
#endif

namespace core {

class ArenaAllocator {
public:
    static constexpr size_t DEFAULT_CAPACITY = 4ULL * 1024ULL * 1024ULL; // 4 MB

    explicit ArenaAllocator(size_t capacity = DEFAULT_CAPACITY) noexcept
        : m_capacity(AlignUpPage(capacity)), m_offset(0) {
        AllocateVirtualMemory();
    }

    ~ArenaAllocator() noexcept {
        FreeVirtualMemory();
    }

    // Non-copyable (owns virtual memory allocation)
    ArenaAllocator(const ArenaAllocator&) = delete;
    ArenaAllocator& operator=(const ArenaAllocator&) = delete;

    // Movable
    ArenaAllocator(ArenaAllocator&& other) noexcept
        : m_memory(other.m_memory),
          m_capacity(other.m_capacity),
          m_offset(other.m_offset) {
        other.m_memory = nullptr;
        other.m_capacity = 0;
        other.m_offset = 0;
    }

    ArenaAllocator& operator=(ArenaAllocator&& other) noexcept {
        if (this != &other) {
            FreeVirtualMemory();
            m_memory = other.m_memory;
            m_capacity = other.m_capacity;
            m_offset = other.m_offset;
            other.m_memory = nullptr;
            other.m_capacity = 0;
            other.m_offset = 0;
        }
        return *this;
    }

    /// Allocates an array of count standard layout objects of type T.
    /// Alignment is naturally respected based on alignof(T).
    template <typename T>
    [[nodiscard]] T* Push(size_t count = 1) noexcept {
        static_assert(std::is_standard_layout_v<T>, "Push<T> requires standard layout types!");
        if (count == 0) [[unlikely]] {
            return nullptr;
        }

        const size_t alignment = alignof(T);
        const uintptr_t current_addr = reinterpret_cast<uintptr_t>(m_memory + m_offset);
        const uintptr_t aligned_addr = (current_addr + (alignment - 1)) & ~(alignment - 1);
        const size_t bytes_needed = sizeof(T) * count;
        const size_t new_offset = static_cast<size_t>(aligned_addr - reinterpret_cast<uintptr_t>(m_memory)) + bytes_needed;

        if (new_offset > m_capacity) [[unlikely]] {
            assert(false && "ArenaAllocator: Virtual memory capacity exceeded!");
            return nullptr;
        }

        m_offset = new_offset;
        return reinterpret_cast<T*>(aligned_addr);
    }

    /// Resets the allocation offset pointer back to zero without deallocating pages.
    void Reset() noexcept {
        m_offset = 0;
    }

    [[nodiscard]] uint8_t* Data() const noexcept { return m_memory; }
    [[nodiscard]] size_t GetOffset() const noexcept { return m_offset; }
    [[nodiscard]] size_t GetCapacity() const noexcept { return m_capacity; }
    [[nodiscard]] size_t GetRemaining() const noexcept { return m_capacity - m_offset; }

private:
    uint8_t* m_memory{nullptr};
    size_t   m_capacity{0};
    size_t   m_offset{0};

    static size_t AlignUpPage(size_t size) noexcept {
#if defined(_WIN32) || defined(_WIN64)
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        const size_t pageSize = si.dwPageSize ? si.dwPageSize : 4096;
#else
        const long scPageSize = sysconf(_SC_PAGESIZE);
        const size_t pageSize = scPageSize > 0 ? static_cast<size_t>(scPageSize) : 4096;
#endif
        return (size + pageSize - 1) & ~(pageSize - 1);
    }

    void AllocateVirtualMemory() noexcept {
        if (m_capacity == 0) return;

#if defined(_WIN32) || defined(_WIN64)
        m_memory = static_cast<uint8_t*>(
            VirtualAlloc(nullptr, m_capacity, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)
        );
#else
        void* ptr = mmap(nullptr, m_capacity, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (ptr == MAP_FAILED) {
            m_memory = nullptr;
        } else {
            m_memory = static_cast<uint8_t*>(ptr);
        }
#endif
        assert(m_memory != nullptr && "ArenaAllocator: Virtual memory allocation failed!");
    }

    void FreeVirtualMemory() noexcept {
        if (!m_memory) return;

#if defined(_WIN32) || defined(_WIN64)
        VirtualFree(m_memory, 0, MEM_RELEASE);
#else
        munmap(m_memory, m_capacity);
#endif
        m_memory = nullptr;
        m_capacity = 0;
        m_offset = 0;
    }
};

} // namespace core
