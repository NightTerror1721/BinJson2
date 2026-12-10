#pragma once

// Incremental XXH64 (Yann Collet's reference algorithm), matching the C# XxHash64 and
// tools/xxh64.py. The container hashes header bytes 0..23 followed by the stored body with
// seed 0 (spec/FORMAT.md, section 9.1), so append() must be order-preserving and digest() must
// not disturb the streaming state.
//
// Header-only and inline like varint.hpp: the container hashes the body once, so the per-byte
// cost disappears into the header code. All loads are explicit little-endian shifts; there is
// no struct copy and no type punning.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

#include <algorithm>
#include <array>

namespace binjson2::detail {

class XxHash64 final {
public:
    // A 32-byte stripe is the unit of the four accumulator lanes.
    static constexpr Size StripeBytes = 32;

    explicit XxHash64(UInt64 seed = 0) noexcept
        : _seed{seed}, _v1{seed + Prime1 + Prime2}, _v2{seed + Prime2}, _v3{seed},
          _v4{seed - Prime1}
    {
    }

    XxHash64(const XxHash64&) = default;
    XxHash64& operator=(const XxHash64&) = default;
    XxHash64(XxHash64&&) noexcept = default;
    XxHash64& operator=(XxHash64&&) noexcept = default;
    ~XxHash64() = default;

    // Appends without consuming; an empty span is a no-op apart from the (unsigned) total.
    void append(Bytes data) noexcept
    {
        _total += data.size();

        if (_pending > 0)
        {
            const Size take = std::min(StripeBytes - _pending, data.size());
            for (Size index = 0; index < take; ++index)
            {
                _buffer[_pending + index] = data[index];
            }
            _pending += take;
            data = data.subspan(take);
            if (_pending < StripeBytes)
            {
                return;
            }
            stripe(Bytes{_buffer});
            _pending = 0;
        }

        while (data.size() >= StripeBytes)
        {
            stripe(data);
            data = data.subspan(StripeBytes);
        }

        for (Size index = 0; index < data.size(); ++index)
        {
            _buffer[index] = data[index];
        }
        _pending = data.size();
    }

    // Final hash of everything appended so far. Const: a caller can keep streaming afterwards
    // and get a different digest, unlike a one-shot hash.
    [[nodiscard]] UInt64 digest() const noexcept
    {
        BINJSON2_ASSERT(_pending <= StripeBytes);

        UInt64 hash = 0;
        if (_total >= StripeBytes)
        {
            hash = rotateLeft(_v1, 1) + rotateLeft(_v2, 7) + rotateLeft(_v3, 12) +
                   rotateLeft(_v4, 18);
            hash = mergeRound(hash, _v1);
            hash = mergeRound(hash, _v2);
            hash = mergeRound(hash, _v3);
            hash = mergeRound(hash, _v4);
        }
        else
        {
            hash = _seed + Prime5;
        }
        hash += _total;

        const Bytes remainder{_buffer};
        Size index = 0;
        while (_pending - index >= 8)
        {
            hash ^= round(0, load64(remainder, index));
            hash = rotateLeft(hash, 27) * Prime1 + Prime4;
            index += 8;
        }
        if (_pending - index >= 4)
        {
            hash ^= static_cast<UInt64>(load32(remainder, index)) * Prime1;
            hash = rotateLeft(hash, 23) * Prime2 + Prime3;
            index += 4;
        }
        while (index < _pending)
        {
            hash ^= static_cast<UInt64>(_buffer[index]) * Prime5;
            hash = rotateLeft(hash, 11) * Prime1;
            ++index;
        }

        hash ^= hash >> 33;
        hash *= Prime2;
        hash ^= hash >> 29;
        hash *= Prime3;
        hash ^= hash >> 32;
        return hash;
    }

    [[nodiscard]] static UInt64 hash(Bytes data, UInt64 seed = 0) noexcept
    {
        XxHash64 hasher{seed};
        hasher.append(data);
        return hasher.digest();
    }

private:
    // XXH64 primes (the reference algorithm, section 9.1 of the format uses it unforked).
    static constexpr UInt64 Prime1 = 11'400'714'785'074'694'791ULL;
    static constexpr UInt64 Prime2 = 14'029'467'366'897'019'727ULL;
    static constexpr UInt64 Prime3 = 1'609'587'929'392'839'161ULL;
    static constexpr UInt64 Prime4 = 9'650'029'242'287'828'579ULL;
    static constexpr UInt64 Prime5 = 2'870'177'450'012'600'261ULL;

    // Preconditions are enforced by the callers: offset + 8 (or + 4) is in range.
    [[nodiscard]] static UInt64 load64(Bytes data, Size offset) noexcept
    {
        return static_cast<UInt64>(data[offset]) |
               (static_cast<UInt64>(data[offset + 1]) << 8) |
               (static_cast<UInt64>(data[offset + 2]) << 16) |
               (static_cast<UInt64>(data[offset + 3]) << 24) |
               (static_cast<UInt64>(data[offset + 4]) << 32) |
               (static_cast<UInt64>(data[offset + 5]) << 40) |
               (static_cast<UInt64>(data[offset + 6]) << 48) |
               (static_cast<UInt64>(data[offset + 7]) << 56);
    }

    [[nodiscard]] static UInt32 load32(Bytes data, Size offset) noexcept
    {
        return static_cast<UInt32>(data[offset]) |
               (static_cast<UInt32>(data[offset + 1]) << 8) |
               (static_cast<UInt32>(data[offset + 2]) << 16) |
               (static_cast<UInt32>(data[offset + 3]) << 24);
    }

    [[nodiscard]] static UInt64 rotateLeft(UInt64 value, int bits) noexcept
    {
        return (value << bits) | (value >> (64 - bits));
    }

    [[nodiscard]] static UInt64 round(UInt64 accumulator, UInt64 input) noexcept
    {
        accumulator += input * Prime2;
        accumulator = rotateLeft(accumulator, 31);
        return accumulator * Prime1;
    }

    [[nodiscard]] static UInt64 mergeRound(UInt64 accumulator, UInt64 value) noexcept
    {
        return (accumulator ^ round(0, value)) * Prime1 + Prime4;
    }

    // Precondition: data.size() >= StripeBytes.
    void stripe(Bytes data) noexcept
    {
        BINJSON2_ASSERT(data.size() >= StripeBytes);

        _v1 = round(_v1, load64(data, 0));
        _v2 = round(_v2, load64(data, 8));
        _v3 = round(_v3, load64(data, 16));
        _v4 = round(_v4, load64(data, 24));
    }

    UInt64 _seed = 0;
    UInt64 _v1 = 0;
    UInt64 _v2 = 0;
    UInt64 _v3 = 0;
    UInt64 _v4 = 0;
    UInt64 _total = 0;
    // Up to 31 bytes waiting for a full 32-byte stripe. A fixed array keeps the hash value
    // type free of allocation and makes a copy of the state a plain memory copy.
    std::array<Byte, StripeBytes> _buffer{};
    Size _pending = 0;
};

} // namespace binjson2::detail
