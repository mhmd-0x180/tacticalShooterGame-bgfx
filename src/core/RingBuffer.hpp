#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace core {

template <typename T, size_t N>
class RingBuffer {
    static_assert(N > 0, "RingBuffer capacity must be greater than 0!");
    static_assert((N & (N - 1)) == 0, "RingBuffer capacity N must be a power of two!");
    static_assert(std::is_standard_layout_v<T>, "RingBuffer element type T must be standard layout!");

public:
    static constexpr size_t CAPACITY = N;
    static constexpr size_t MASK = N - 1;

    constexpr RingBuffer() noexcept = default;

    /// Direct bitmasked indexing.
    /// Safely wraps any monotonic tick or sequence index into the circular range [0, N-1].
    [[nodiscard]] constexpr T& operator[](size_t index) noexcept {
        return m_data[index & MASK];
    }

    [[nodiscard]] constexpr const T& operator[](size_t index) const noexcept {
        return m_data[index & MASK];
    }

    /// Appends an item to the buffer at the head pointer, advancing the head.
    /// If capacity is reached, older entries are overwritten seamlessly.
    constexpr void Push(const T& item) noexcept {
        m_data[m_head & MASK] = item;
        ++m_head;
        if (m_count < N) {
            ++m_count;
        }
    }

    constexpr void Push(T&& item) noexcept {
        m_data[m_head & MASK] = std::move(item);
        ++m_head;
        if (m_count < N) {
            ++m_count;
        }
    }

    template <typename... Args>
    constexpr T& Emplace(Args&&... args) noexcept {
        const size_t slot = m_head & MASK;
        m_data[slot] = T{std::forward<Args>(args)...};
        ++m_head;
        if (m_count < N) {
            ++m_count;
        }
        return m_data[slot];
    }

    /// Resets head and count without heap operations.
    constexpr void Clear() noexcept {
        m_head = 0;
        m_count = 0;
    }

    /// Pops the oldest element from the buffer.
    constexpr void Pop() noexcept {
        if (m_count > 0) {
            --m_count;
        }
    }

    [[nodiscard]] constexpr size_t Size() const noexcept {
        return m_count;
    }

    [[nodiscard]] constexpr size_t Capacity() const noexcept {
        return N;
    }

    [[nodiscard]] constexpr bool Empty() const noexcept {
        return m_count == 0;
    }

    [[nodiscard]] constexpr bool Full() const noexcept {
        return m_count == N;
    }

    [[nodiscard]] constexpr size_t HeadIndex() const noexcept {
        return m_head;
    }

    [[nodiscard]] constexpr size_t TailIndex() const noexcept {
        return m_head - m_count;
    }

    /// Returns the most recently inserted item. Undefined behavior if Empty().
    [[nodiscard]] constexpr T& Latest() noexcept {
        return m_data[(m_head - 1) & MASK];
    }

    [[nodiscard]] constexpr const T& Latest() const noexcept {
        return m_data[(m_head - 1) & MASK];
    }

    /// Returns the oldest item currently preserved. Undefined behavior if Empty().
    [[nodiscard]] constexpr T& Oldest() noexcept {
        return m_data[(m_head - m_count) & MASK];
    }

    [[nodiscard]] constexpr const T& Oldest() const noexcept {
        return m_data[(m_head - m_count) & MASK];
    }

    [[nodiscard]] constexpr T* Data() noexcept {
        return m_data;
    }

    [[nodiscard]] constexpr const T* Data() const noexcept {
        return m_data;
    }

private:
    T      m_data[N]{};
    size_t m_head{0};
    size_t m_count{0};
};

// Strict static assert verifying RingBuffer itself is standard layout
template <typename T, size_t N>
inline constexpr bool is_ring_buffer_standard_layout_v = std::is_standard_layout_v<RingBuffer<T, N>>;

static_assert(is_ring_buffer_standard_layout_v<uint32_t, 128>, "RingBuffer must maintain standard layout!");

} // namespace core
