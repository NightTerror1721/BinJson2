#pragma once

// Strict UTF-8 validation (spec/FORMAT.md, section 10: strings and keys MUST be valid UTF-8).
//
// This mirrors the C# BJUtf8.IsValid, which validates with
// `new UTF8Encoding(false, true)`: stray continuation bytes, truncated sequences, overlong
// forms, UTF-16 surrogates, values above U+10FFFF and 5/6-byte leads are all rejected, while
// U+0000 and every valid 1..4 byte sequence is accepted.
//
// The C# GetByteCount/Encode helpers are not ported: they exist to build a .NET `string` and
// to catch unpaired UTF-16 surrogates. A C++ string already holds UTF-8 bytes, so the reader
// only needs this boolean and maps `false` to ErrorCode::InvalidUtf8.
//
// Header-only and inline like varint.hpp: the reader calls it once per string and key, so the
// call must disappear into the tag loop.

#include <binjson2/core/types.hpp>

#include <cstring>

namespace binjson2::detail {

namespace utf8detail {

[[nodiscard]] constexpr bool isContinuation(UInt8 byte) noexcept
{
    return (byte & 0xC0) == 0x80;
}

// Only the E0/ED and F0/F4 leads carry an extra constraint beyond "continuation byte": they
// are the edges of the 3- and 4-byte ranges, where overlong forms and surrogates appear.
inline constexpr UInt8 ThreeByteSecondMin = 0xA0; // E0 80..9F would be overlong
inline constexpr UInt8 SurrogateSecondMax = 0x9F; // ED A0..BF would be a surrogate
inline constexpr UInt8 FourByteSecondMin = 0x90;  // F0 80..8F would be overlong
inline constexpr UInt8 AboveMaxSecondMax = 0x8F;  // F4 90..BF would exceed U+10FFFF

} // namespace utf8detail

[[nodiscard]] inline bool isValidUtf8(Bytes data) noexcept
{
    Size index = 0;
    while (index < data.size())
    {
        // Skip whole eight-byte ASCII words before the byte state machine: strings are mostly
        // ASCII, and one masked load per eight bytes is much cheaper than eight lead checks.
        while (index + 8 <= data.size())
        {
            UInt64 word = 0;
            std::memcpy(&word, data.data() + index, sizeof word);
            if ((word & 0x8080808080808080ULL) != 0)
            {
                break;
            }
            index += 8;
        }
        if (index + 4 <= data.size())
        {
            UInt32 word = 0;
            std::memcpy(&word, data.data() + index, sizeof word);
            if ((word & 0x80808080UL) == 0)
            {
                index += 4;
            }
        }
        if (index + 2 <= data.size())
        {
            UInt16 word = 0;
            std::memcpy(&word, data.data() + index, sizeof word);
            if ((word & 0x8080U) == 0)
            {
                index += 2;
            }
        }
        if (index >= data.size())
        {
            break;
        }

        const UInt8 lead = data[index];
        if (lead < 0x80)
        {
            ++index;
            continue;
        }

        const Size remaining = data.size() - index;
        if (lead >= 0xC2 && lead <= 0xDF)
        {
            // C0/C1 are overlong, so the valid two-byte range starts at C2.
            if (remaining < 2 || !utf8detail::isContinuation(data[index + 1]))
            {
                return false;
            }
            index += 2;
        }
        else if (lead >= 0xE0 && lead <= 0xEF)
        {
            if (remaining < 3)
            {
                return false;
            }
            const UInt8 second = data[index + 1];
            if (!utf8detail::isContinuation(second))
            {
                return false;
            }
            if (lead == 0xE0 && second < utf8detail::ThreeByteSecondMin)
            {
                return false;
            }
            if (lead == 0xED && second > utf8detail::SurrogateSecondMax)
            {
                return false;
            }
            if (!utf8detail::isContinuation(data[index + 2]))
            {
                return false;
            }
            index += 3;
        }
        else if (lead >= 0xF0 && lead <= 0xF4)
        {
            if (remaining < 4)
            {
                return false;
            }
            const UInt8 second = data[index + 1];
            if (!utf8detail::isContinuation(second))
            {
                return false;
            }
            if (lead == 0xF0 && second < utf8detail::FourByteSecondMin)
            {
                return false;
            }
            if (lead == 0xF4 && second > utf8detail::AboveMaxSecondMax)
            {
                return false;
            }
            if (!utf8detail::isContinuation(data[index + 2]) ||
                !utf8detail::isContinuation(data[index + 3]))
            {
                return false;
            }
            index += 4;
        }
        else
        {
            // 80..BF: stray continuation; C0/C1: overlong lead; F5..FF: 5/6-byte leads or
            // values above U+10FFFF.
            return false;
        }
    }
    return true;
}

} // namespace binjson2::detail
