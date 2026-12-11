#pragma once

// Explicit little-endian loads and stores (spec/FORMAT.md, section 1). The format is
// little-endian by definition and the port never depends on host byte order, so every
// multi-byte field goes through these helpers instead of a reinterpret_cast.
//
// Header-only and internal: the DOM reader and writer use them for typed-array element data.
// The io codec keeps its own local helpers, like the container layer; this header exists so
// the DOM does not add another copy.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

namespace binjson2::detail {

// Loads up to 8 bytes, little-endian, from the start of data. Precondition: data.size() <= 8.
[[nodiscard]] inline UInt64 loadLittleEndian(Bytes data) noexcept
{
    BINJSON2_ASSERT(data.size() <= 8);
    UInt64 value = 0;
    for (Size index = 0; index < data.size(); ++index)
    {
        value |= static_cast<UInt64>(data[index]) << (8 * index);
    }
    return value;
}

// Loads `byteCount` (<= 8) bytes, little-endian, at `offset`.
[[nodiscard]] inline UInt64 loadLittleEndianAt(Bytes data, Size offset, Size byteCount) noexcept
{
    BINJSON2_ASSERT(byteCount <= 8);
    BINJSON2_ASSERT(offset <= data.size() && byteCount <= data.size() - offset);
    UInt64 value = 0;
    for (Size index = 0; index < byteCount; ++index)
    {
        value |= static_cast<UInt64>(data[offset + index]) << (8 * index);
    }
    return value;
}

// Appends the low `byteCount` (<= 8) bytes of value, little-endian.
inline void appendLittleEndian(ByteVector& out, UInt64 value, Size byteCount)
{
    BINJSON2_ASSERT(byteCount <= 8);
    for (Size index = 0; index < byteCount; ++index)
    {
        out.push_back(static_cast<Byte>(value >> (8 * index)));
    }
}

// Stores the low `byteCount` (<= 8) bytes of value, little-endian.
inline void storeLittleEndian(MutableBytes out, UInt64 value) noexcept
{
    BINJSON2_ASSERT(out.size() <= 8);
    for (Size index = 0; index < out.size(); ++index)
    {
        out[index] = static_cast<Byte>(value >> (8 * index));
    }
}

} // namespace binjson2::detail
