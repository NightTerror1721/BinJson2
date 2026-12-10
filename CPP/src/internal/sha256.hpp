#pragma once

// Incremental SHA-256 (FIPS 180-4), the hash under the container HMAC-SHA256
// (spec/FORMAT.md, section 9.2). Header-only and inline like xxhash64.hpp: the MAC of a stored
// body is computed once per file, so the block function should inline into the caller's loop.
//
// The message schedule and the length field are explicit big-endian loads/stores; there is no
// struct copy and no type punning. The 64-byte block buffer is fixed, so a hasher is a small
// value type with no allocation and a copy of it is an independent stream.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

#include <algorithm>
#include <array>
#include <bit>

namespace binjson2::detail {

class Sha256 final {
public:
    static constexpr Size DigestBytes = 32;
    static constexpr Size BlockBytes = 64;

    Sha256() noexcept = default;
    Sha256(const Sha256&) = default;
    Sha256& operator=(const Sha256&) = default;
    Sha256(Sha256&&) noexcept = default;
    Sha256& operator=(Sha256&&) noexcept = default;
    ~Sha256() = default;

    // Appends without consuming; an empty span is a no-op. Full blocks are compressed in
    // place from the input, so a large body never passes through the buffer.
    void append(Bytes data) noexcept
    {
        _total += data.size();

        if (_blockLength > 0)
        {
            const Size take = std::min(BlockBytes - _blockLength, data.size());
            for (Size index = 0; index < take; ++index)
            {
                _block[_blockLength + index] = data[index];
            }
            _blockLength += take;
            data = data.subspan(take);
            if (_blockLength < BlockBytes)
            {
                return;
            }
            compress(_state, Bytes{_block});
            _blockLength = 0;
        }

        while (data.size() >= BlockBytes)
        {
            compress(_state, data.first(BlockBytes));
            data = data.subspan(BlockBytes);
        }

        for (Size index = 0; index < data.size(); ++index)
        {
            _block[index] = data[index];
        }
        _blockLength = data.size();
    }

    // Pad and finalize a copy of the state, so the hasher keeps streaming: calling digest()
    // twice returns the same value and append() after it continues the message.
    [[nodiscard]] std::array<UInt8, DigestBytes> digest() const noexcept
    {
        BINJSON2_ASSERT(_blockLength < BlockBytes);

        std::array<UInt32, 8> state = _state;
        std::array<Byte, BlockBytes> block = _block;
        Size length = _blockLength;

        block[length++] = 0x80;
        if (length > BlockBytes - LengthBytes)
        {
            for (Size index = length; index < BlockBytes; ++index)
            {
                block[index] = 0;
            }
            compress(state, Bytes{block});
            length = 0;
        }
        for (Size index = length; index < BlockBytes - LengthBytes; ++index)
        {
            block[index] = 0;
        }
        // The length field counts bits, not bytes (FIPS 180-4, section 5.1.1).
        storeBigEndian64(block, BlockBytes - LengthBytes, _total * BitsPerByte);

        compress(state, Bytes{block});

        std::array<UInt8, DigestBytes> result{};
        for (Size index = 0; index < state.size(); ++index)
        {
            result[WordBytes * index] = static_cast<UInt8>(state[index] >> 24);
            result[WordBytes * index + 1] = static_cast<UInt8>(state[index] >> 16);
            result[WordBytes * index + 2] = static_cast<UInt8>(state[index] >> 8);
            result[WordBytes * index + 3] = static_cast<UInt8>(state[index]);
        }
        return result;
    }

    [[nodiscard]] static std::array<UInt8, DigestBytes> hash(Bytes data) noexcept
    {
        Sha256 hasher;
        hasher.append(data);
        return hasher.digest();
    }

private:
    static constexpr Size WordBytes = 4;
    static constexpr Size LengthBytes = 8;
    static constexpr Size BitsPerByte = 8;
    static constexpr Size MessageWords = 16;
    static constexpr Size ScheduleWords = 64;

    // FIPS 180-4, section 4.2.2 (the initial hash value).
    static constexpr std::array<UInt32, 8> InitialState{
        0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U, 0xA54FF53AU,
        0x510E527FU, 0x9B05688CU, 0x1F83D9ABU, 0x5BE0CD19U,
    };

    // FIPS 180-4, section 4.2.2 (the first 32 bits of the fractional parts of the cube roots of
    // the first 64 primes).
    static constexpr std::array<UInt32, ScheduleWords> RoundConstants{
        0x428A2F98U, 0x71374491U, 0xB5C0FBCFU, 0xE9B5DBA5U, 0x3956C25BU, 0x59F111F1U,
        0x923F82A4U, 0xAB1C5ED5U, 0xD807AA98U, 0x12835B01U, 0x243185BEU, 0x550C7DC3U,
        0x72BE5D74U, 0x80DEB1FEU, 0x9BDC06A7U, 0xC19BF174U, 0xE49B69C1U, 0xEFBE4786U,
        0x0FC19DC6U, 0x240CA1CCU, 0x2DE92C6FU, 0x4A7484AAU, 0x5CB0A9DCU, 0x76F988DAU,
        0x983E5152U, 0xA831C66DU, 0xB00327C8U, 0xBF597FC7U, 0xC6E00BF3U, 0xD5A79147U,
        0x06CA6351U, 0x14292967U, 0x27B70A85U, 0x2E1B2138U, 0x4D2C6DFCU, 0x53380D13U,
        0x650A7354U, 0x766A0ABBU, 0x81C2C92EU, 0x92722C85U, 0xA2BFE8A1U, 0xA81A664BU,
        0xC24B8B70U, 0xC76C51A3U, 0xD192E819U, 0xD6990624U, 0xF40E3585U, 0x106AA070U,
        0x19A4C116U, 0x1E376C08U, 0x2748774CU, 0x34B0BCB5U, 0x391C0CB3U, 0x4ED8AA4AU,
        0x5B9CCA4FU, 0x682E6FF3U, 0x748F82EEU, 0x78A5636FU, 0x84C87814U, 0x8CC70208U,
        0x90BEFFFAU, 0xA4506CEBU, 0xBEF9A3F7U, 0xC67178F2U,
    };

    // Precondition: block.size() == BlockBytes.
    static void compress(std::array<UInt32, 8>& state, Bytes block) noexcept
    {
        BINJSON2_ASSERT(block.size() == BlockBytes);

        std::array<UInt32, ScheduleWords> schedule{};
        for (Size index = 0; index < MessageWords; ++index)
        {
            schedule[index] = loadBigEndian32(block, index * WordBytes);
        }
        for (Size index = MessageWords; index < ScheduleWords; ++index)
        {
            const UInt32 previous15 = schedule[index - 15];
            const UInt32 previous2 = schedule[index - 2];
            const UInt32 sigma0 = std::rotr(previous15, 7) ^ std::rotr(previous15, 18) ^
                                  (previous15 >> 3);
            const UInt32 sigma1 = std::rotr(previous2, 17) ^ std::rotr(previous2, 19) ^
                                  (previous2 >> 10);
            schedule[index] = schedule[index - 16] + sigma0 + schedule[index - 7] + sigma1;
        }

        UInt32 a = state[0];
        UInt32 b = state[1];
        UInt32 c = state[2];
        UInt32 d = state[3];
        UInt32 e = state[4];
        UInt32 f = state[5];
        UInt32 g = state[6];
        UInt32 h = state[7];

        for (Size index = 0; index < ScheduleWords; ++index)
        {
            const UInt32 sum1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
            const UInt32 choose = (e & f) ^ (~e & g);
            const UInt32 temp1 = h + sum1 + choose + RoundConstants[index] + schedule[index];
            const UInt32 sum0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
            const UInt32 majority = (a & b) ^ (a & c) ^ (b & c);
            const UInt32 temp2 = sum0 + majority;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }

    // Preconditions are enforced by the callers: offset + 4 (or + 8) is in range.
    [[nodiscard]] static UInt32 loadBigEndian32(Bytes data, Size offset) noexcept
    {
        return (static_cast<UInt32>(data[offset]) << 24) |
               (static_cast<UInt32>(data[offset + 1]) << 16) |
               (static_cast<UInt32>(data[offset + 2]) << 8) |
               static_cast<UInt32>(data[offset + 3]);
    }

    static void storeBigEndian64(std::array<Byte, BlockBytes>& block, Size offset,
                                 UInt64 value) noexcept
    {
        for (Size index = 0; index < LengthBytes; ++index)
        {
            const Size shift = BitsPerByte * (LengthBytes - 1 - index);
            block[offset + index] = static_cast<Byte>(value >> shift);
        }
    }

    std::array<UInt32, 8> _state = InitialState;
    std::array<Byte, BlockBytes> _block{};
    UInt64 _total = 0;
    Size _blockLength = 0;
};

} // namespace binjson2::detail
