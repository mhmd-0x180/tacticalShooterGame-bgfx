#pragma once

#include <cstddef>
#include <cstdint>
#include <cassert>
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace core {

/// High-performance, zero-allocation bitstream writer operating over a flat uint8_t* buffer.
class BitWriter {
public:
    constexpr BitWriter() noexcept = default;

    constexpr BitWriter(uint8_t* buffer, size_t capacity_bytes) noexcept
        : m_buffer(buffer), m_capacity_bytes(capacity_bytes), m_bit_pos(0), m_overflow(false) {}

    /// Writes an arbitrary number of bits (0 to 32) from val (LSB-first).
    void WriteBits(uint32_t val, uint32_t num_bits) noexcept {
        assert(num_bits <= 32);
        if (num_bits == 0) return;

        if (num_bits < 32) {
            val &= (1u << num_bits) - 1u;
        }

        if (((m_bit_pos + num_bits + 7) >> 3) > m_capacity_bytes) [[unlikely]] {
            m_overflow = true;
            assert(false && "BitWriter: Buffer capacity exceeded!");
            return;
        }

        while (num_bits > 0) {
            const size_t byte_idx = m_bit_pos >> 3;
            const uint32_t bit_idx = static_cast<uint32_t>(m_bit_pos & 7);
            const uint32_t bits_to_write = std::min(num_bits, 8u - bit_idx);
            const uint32_t mask = (1u << bits_to_write) - 1u;
            const uint8_t chunk = static_cast<uint8_t>(val & mask);

            m_buffer[byte_idx] = static_cast<uint8_t>(
                (m_buffer[byte_idx] & ~(mask << bit_idx)) | (chunk << bit_idx)
            );

            val >>= bits_to_write;
            m_bit_pos += bits_to_write;
            num_bits -= bits_to_write;
        }
    }

    /// Writes a single 1-bit boolean flag.
    void WriteFlag(bool flag) noexcept {
        WriteBits(flag ? 1u : 0u, 1);
    }

    /// Writes a single boolean value (alias for WriteFlag).
    void WriteBool(bool val) noexcept {
        WriteFlag(val);
    }

    /// Writes a float clamped to [min_val, max_val] scaled into an integer of num_bits precision.
    void WriteFloat(float val, float min_val, float max_val, uint32_t num_bits) noexcept {
        assert(num_bits > 0 && num_bits <= 32);
        assert(max_val > min_val);

        const float clamped = std::clamp(val, min_val, max_val);
        const float normalized = (clamped - min_val) / (max_val - min_val);
        const uint64_t max_int = (num_bits == 32) ? 0xFFFFFFFFULL : ((1ULL << num_bits) - 1ULL);
        const uint32_t scaled = static_cast<uint32_t>(std::round(normalized * static_cast<float>(max_int)));

        WriteBits(scaled, num_bits);
    }

    /// Writes a signed float clamped to [-max_abs_val, max_abs_val] scaled into num_bits precision.
    void WriteSignedFloat(float val, float max_abs_val, uint32_t num_bits) noexcept {
        WriteFloat(val, -max_abs_val, max_abs_val, num_bits);
    }

    /// Aligns bit position to the next full byte boundary with zero bits.
    void WriteAlign() noexcept {
        const uint32_t rem = static_cast<uint32_t>(m_bit_pos & 7);
        if (rem != 0) {
            WriteBits(0, 8 - rem);
        }
    }

    /// Resets the write position to zero and clears overflow flag.
    void Reset() noexcept {
        m_bit_pos = 0;
        m_overflow = false;
    }

    [[nodiscard]] uint8_t* GetData() const noexcept { return m_buffer; }
    [[nodiscard]] size_t GetBitPosition() const noexcept { return m_bit_pos; }
    [[nodiscard]] size_t GetBitsWritten() const noexcept { return m_bit_pos; }
    [[nodiscard]] size_t GetBytesWritten() const noexcept { return (m_bit_pos + 7) >> 3; }
    [[nodiscard]] size_t GetCapacityBytes() const noexcept { return m_capacity_bytes; }
    [[nodiscard]] bool HasOverflowed() const noexcept { return m_overflow; }

private:
    uint8_t* m_buffer{nullptr};
    size_t   m_capacity_bytes{0};
    size_t   m_bit_pos{0};
    bool     m_overflow{false};
};

/// High-performance, zero-allocation bitstream reader operating over a flat uint8_t* buffer.
class BitReader {
public:
    constexpr BitReader() noexcept = default;

    constexpr BitReader(const uint8_t* buffer, size_t total_bytes) noexcept
        : m_buffer(buffer), m_total_bits(total_bytes << 3), m_bit_pos(0), m_overflow(false) {}

    /// Reads an arbitrary number of bits (0 to 32) from the buffer (LSB-first).
    [[nodiscard]] uint32_t ReadBits(uint32_t num_bits) noexcept {
        assert(num_bits <= 32);
        if (num_bits == 0) return 0;

        if (m_bit_pos + num_bits > m_total_bits) [[unlikely]] {
            m_overflow = true;
            assert(false && "BitReader: Read exceeded total bits in buffer!");
            return 0;
        }

        uint32_t result = 0;
        uint32_t bits_read = 0;

        while (bits_read < num_bits) {
            const size_t byte_idx = m_bit_pos >> 3;
            const uint32_t bit_idx = static_cast<uint32_t>(m_bit_pos & 7);
            const uint32_t bits_to_read = std::min(num_bits - bits_read, 8u - bit_idx);
            const uint32_t mask = (1u << bits_to_read) - 1u;

            const uint32_t chunk = (m_buffer[byte_idx] >> bit_idx) & mask;
            result |= (chunk << bits_read);

            m_bit_pos += bits_to_read;
            bits_read += bits_to_read;
        }

        return result;
    }

    /// Reads a 1-bit boolean flag.
    [[nodiscard]] bool ReadFlag() noexcept {
        return ReadBits(1) != 0;
    }

    /// Reads a boolean value (alias for ReadFlag).
    [[nodiscard]] bool ReadBool() noexcept {
        return ReadFlag();
    }

    /// Reads a float decoded from num_bits precision mapped to [min_val, max_val].
    [[nodiscard]] float ReadFloat(float min_val, float max_val, uint32_t num_bits) noexcept {
        assert(num_bits > 0 && num_bits <= 32);
        assert(max_val > min_val);

        const uint64_t max_int = (num_bits == 32) ? 0xFFFFFFFFULL : ((1ULL << num_bits) - 1ULL);
        const uint32_t raw = ReadBits(num_bits);
        const float normalized = static_cast<float>(raw) / static_cast<float>(max_int);

        return min_val + normalized * (max_val - min_val);
    }

    /// Reads a signed float decoded from num_bits precision mapped to [-max_abs_val, max_abs_val].
    [[nodiscard]] float ReadSignedFloat(float max_abs_val, uint32_t num_bits) noexcept {
        return ReadFloat(-max_abs_val, max_abs_val, num_bits);
    }

    /// Aligns bit position to the next full byte boundary.
    void ReadAlign() noexcept {
        const uint32_t rem = static_cast<uint32_t>(m_bit_pos & 7);
        if (rem != 0) {
            m_bit_pos += (8 - rem);
            if (m_bit_pos > m_total_bits) {
                m_overflow = true;
            }
        }
    }

    [[nodiscard]] const uint8_t* GetData() const noexcept { return m_buffer; }
    [[nodiscard]] size_t GetBitPosition() const noexcept { return m_bit_pos; }
    [[nodiscard]] size_t GetBitsRead() const noexcept { return m_bit_pos; }
    [[nodiscard]] size_t GetRemainingBits() const noexcept {
        return (m_bit_pos >= m_total_bits) ? 0 : (m_total_bits - m_bit_pos);
    }
    [[nodiscard]] size_t GetTotalBytes() const noexcept { return m_total_bits >> 3; }
    [[nodiscard]] bool HasOverflowed() const noexcept { return m_overflow; }

private:
    const uint8_t* m_buffer{nullptr};
    size_t         m_total_bits{0};
    size_t         m_bit_pos{0};
    bool           m_overflow{false};
};

static_assert(std::is_standard_layout_v<BitWriter>, "BitWriter must be standard layout!");
static_assert(std::is_standard_layout_v<BitReader>, "BitReader must be standard layout!");

} // namespace core
