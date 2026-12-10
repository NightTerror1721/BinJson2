#pragma once

// FNV-1a over UTF-8 bytes, shared by the reader and the writer key/string tables.
//
// The hash is a private lookup detail and never affects output order: both tables keep
// insertion order in a vector and use the hash only to find an entry (ADR 0006, section 7).
// Header-only and inline because it runs once per key or interned string.

#include <binjson2/core/types.hpp>

namespace binjson2::detail {

inline constexpr UInt64 TextHashOffsetBasis = 14695981039346656037ull;
inline constexpr UInt64 TextHashPrime = 1099511628211ull;

[[nodiscard]] inline UInt64 textHash(StringView text) noexcept
{
    UInt64 hash = TextHashOffsetBasis;
    for (const char raw : text)
    {
        hash ^= static_cast<UInt64>(static_cast<UInt8>(raw));
        hash *= TextHashPrime;
    }
    return hash;
}

} // namespace binjson2::detail
