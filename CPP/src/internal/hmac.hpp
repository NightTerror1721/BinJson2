#pragma once

// HMAC-SHA256 (RFC 2104) of the container: header bytes 0…31 followed by the stored body
// (spec/FORMAT.md, section 9.2), plus the constant-time comparison the reader needs.
//
// The container passes a 32-byte key, but HMAC itself is defined for any key length: a key
// longer than the 64-byte block is hashed first and a shorter one is zero-padded. Empty keys
// and empty messages are valid. Header-only and inline like xxhash64.hpp; no allocation.

#include <binjson2/core/types.hpp>

#include <internal/sha256.hpp>

#include <array>

namespace binjson2::detail {

using Mac = std::array<UInt8, 32>;

class HmacSha256 final {
public:
    static constexpr Size BlockBytes = 64;
    static constexpr Size MacBytes = 32;

    explicit HmacSha256(Bytes key) noexcept
    {
        std::array<Byte, BlockBytes> paddedKey{};
        if (key.size() > BlockBytes)
        {
            const std::array<UInt8, Sha256::DigestBytes> hashed = Sha256::hash(key);
            for (Size index = 0; index < hashed.size(); ++index)
            {
                paddedKey[index] = hashed[index];
            }
        }
        else
        {
            for (Size index = 0; index < key.size(); ++index)
            {
                paddedKey[index] = key[index];
            }
        }

        std::array<Byte, BlockBytes> innerKey{};
        for (Size index = 0; index < BlockBytes; ++index)
        {
            innerKey[index] = static_cast<Byte>(paddedKey[index] ^ InnerPad);
            _outerKey[index] = static_cast<Byte>(paddedKey[index] ^ OuterPad);
        }
        _inner.append(Bytes{innerKey});
    }

    HmacSha256(const HmacSha256&) = default;
    HmacSha256& operator=(const HmacSha256&) = default;
    HmacSha256(HmacSha256&&) noexcept = default;
    HmacSha256& operator=(HmacSha256&&) noexcept = default;
    ~HmacSha256() = default;

    // Appends message bytes to the inner hash; an empty span is a no-op.
    void append(Bytes data) noexcept { _inner.append(data); }

    // Finalizes a copy of the inner state, so the MAC is repeatable and appending after a
    // digest keeps working.
    [[nodiscard]] Mac digest() const noexcept
    {
        Sha256 outer;
        outer.append(Bytes{_outerKey});
        const std::array<UInt8, Sha256::DigestBytes> innerDigest = _inner.digest();
        outer.append(Bytes{innerDigest});
        return outer.digest();
    }

    [[nodiscard]] static Mac compute(Bytes key, Bytes data) noexcept
    {
        HmacSha256 hasher{key};
        hasher.append(data);
        return hasher.digest();
    }

private:
    // RFC 2104 padding bytes.
    static constexpr Byte InnerPad = 0x36;
    static constexpr Byte OuterPad = 0x5C;

    Sha256 _inner{};
    std::array<Byte, BlockBytes> _outerKey{};
};

// True when both spans hold the same bytes. A length mismatch is false; otherwise every byte
// is folded into one accumulator, with no early exit. std::equal is deliberately not used: it
// may stop at the first difference.
[[nodiscard]] inline bool fixedTimeEquals(Bytes a, Bytes b) noexcept
{
    if (a.size() != b.size())
    {
        return false;
    }

    UInt32 difference = 0;
    for (Size index = 0; index < a.size(); ++index)
    {
        difference |= static_cast<UInt32>(a[index] ^ b[index]);
    }
    return difference == 0;
}

} // namespace binjson2::detail
