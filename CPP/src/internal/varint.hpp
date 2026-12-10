#pragma once

// LEB128 varints and zigzag (spec/FORMAT.md, section 2). This is the single implementation
// shared by the library and the tests; do not restate the rules in a second place.
//
// Header-only and inline: the codec touches these helpers once per value, so the cost of a
// call must disappear. The declarations are internal (binjson2::detail) and are not part of
// the public API.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

namespace binjson2::detail {

// A 64-bit varint never needs more than ten bytes (spec/FORMAT.md, section 2.1).
inline constexpr Size VarintMaxBytes = 10;

// 7 data bits per byte; bit 7 marks a following byte.
inline constexpr UInt8 VarintDataBits = 7;
inline constexpr UInt8 VarintDataMask = 0x7F;
inline constexpr UInt8 VarintContinuationBit = 0x80;

// Only the low bit may be set in the 10th byte, or the value does not fit in 64 bits.
inline constexpr UInt8 VarintLastByteMax = 0x01;

// The C# BJVarint constants are ints; the enumerators keep the same stable values.
enum class VarintStatus : UInt8 {
    Ok = 0,
    Truncated = 1,
    Overflow = 2,
};

// Unsigned two's-complement form, so no signed shift can overflow (ADR 0006, section 4).
// INT64_MIN maps to 2^64-1.
[[nodiscard]] constexpr UInt64 zigzag(Int64 value) noexcept
{
    const auto bits = static_cast<UInt64>(value);
    return (bits << 1) ^ (0 - (bits >> 63));
}

[[nodiscard]] constexpr Int64 unZigzag(UInt64 value) noexcept
{
    return static_cast<Int64>((value >> 1) ^ (0 - (value & 1)));
}

// Length of the shortest form of value; the writer never emits a longer one.
[[nodiscard]] constexpr Size varintSize(UInt64 value) noexcept
{
    Size size = 1;
    while (value >= VarintContinuationBit)
    {
        value >>= VarintDataBits;
        ++size;
    }
    return size;
}

// Writes the shortest form and returns the number of bytes written.
// Precondition: dest.size() >= varintSize(value). A smaller buffer is programmer error, not
// a data error (ADR 0005, section 7). The size is only computed for the debug assertion, so
// the release fast path never pays for the second pass that would compute it.
inline Size writeVarint(MutableBytes dest, UInt64 value) noexcept
{
    BINJSON2_ASSERT(dest.size() >= varintSize(value));

    Size written = 0;
    while (value >= VarintContinuationBit)
    {
        dest[written++] = static_cast<Byte>((value & VarintDataMask) | VarintContinuationBit);
        value >>= VarintDataBits;
    }
    dest[written++] = static_cast<Byte>(value);
    return written;
}

// Reads a varint starting at position. On Ok, position advances past the varint and value is
// the decoded number. On Truncated or Overflow, position is unchanged and value is 0, exactly
// like the C# ref/out parameters, so a caller can retry or report the offset.
//
// Non-minimal forms are accepted (spec/FORMAT.md, section 2.1): the reader stops at the first
// byte without bit 7 and never rejects a redundant group.
[[nodiscard]] inline VarintStatus tryReadVarint(Bytes data, Size& position, UInt64& value) noexcept
{
    UInt64 result = 0;
    Size cursor = position;

    for (Size index = 0; index < VarintMaxBytes; ++index)
    {
        if (cursor >= data.size())
        {
            value = 0;
            return VarintStatus::Truncated;
        }

        const Byte byte = data[cursor++];
        if (index == VarintMaxBytes - 1 && byte > VarintLastByteMax)
        {
            value = 0;
            return VarintStatus::Overflow;
        }

        result |= static_cast<UInt64>(byte & VarintDataMask) << (VarintDataBits * index);
        if (byte < VarintContinuationBit)
        {
            position = cursor;
            value = result;
            return VarintStatus::Ok;
        }
    }

    value = 0;
    return VarintStatus::Overflow;
}

} // namespace binjson2::detail
