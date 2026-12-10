#include <internal/hex.hpp>
#include <internal/hmac.hpp>

#include "support/conformance_cases.hpp"
#include "support/test_support.hpp"
#include "support/vectors.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::ByteVector;
using binjson2::Bytes;
using binjson2::Size;
using binjson2::UInt32;
using binjson2::detail::fixedTimeEquals;
using binjson2::detail::HmacSha256;
using binjson2::detail::Mac;

constexpr ByteVector::size_type MacSize = HmacSha256::MacBytes;

[[nodiscard]] ByteVector bytesOf(std::string_view text)
{
    return ByteVector{text.begin(), text.end()};
}

[[nodiscard]] ByteVector repeated(Size length, Byte value)
{
    return ByteVector(length, value);
}

// The deterministic pattern used by the streaming tables.
[[nodiscard]] ByteVector pattern(Size length)
{
    ByteVector data(length);
    for (Size index = 0; index < length; ++index)
    {
        data[index] = static_cast<Byte>((index * 131 + 29) & 0xFF);
    }
    return data;
}

// KAT expected values are written as hex text; decodeHex is itself covered by binjson2.hex.
[[nodiscard]] ByteVector bytesOfHex(std::string_view text)
{
    const auto decoded = binjson2::detail::decodeHex(text);
    if (!decoded)
    {
        throw std::runtime_error{"a known-answer value is not hexadecimal"};
    }
    return *decoded;
}

[[nodiscard]] Mac macOfHex(std::string_view text)
{
    const ByteVector decoded = bytesOfHex(text);
    if (decoded.size() != MacSize)
    {
        throw std::runtime_error{"an HMAC-SHA256 known-answer value is not 32 hex bytes"};
    }
    Mac mac{};
    std::copy(decoded.begin(), decoded.end(), mac.begin());
    return mac;
}

[[nodiscard]] UInt32 loadLe32(Bytes data, Size offset)
{
    return static_cast<UInt32>(data[offset]) |
           (static_cast<UInt32>(data[offset + 1]) << 8) |
           (static_cast<UInt32>(data[offset + 2]) << 16) |
           (static_cast<UInt32>(data[offset + 3]) << 24);
}

} // namespace

// RFC 4231, section 4, cases 1-7 with the full 32-byte HMAC-SHA256 values.
BINJSON2_TEST(rfc4231_known_answer_values)
{
    struct Case final {
        ByteVector key;
        ByteVector data;
        std::string_view expected;
    };

    ByteVector key01(25);
    std::iota(key01.begin(), key01.end(), Byte{0x01});

    const ByteVector longKey = repeated(131, Byte{0xAA});

    const std::vector<Case> cases{
        {repeated(20, Byte{0x0B}), bytesOf("Hi There"),
         "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"},
        {bytesOf("Jefe"), bytesOf("what do ya want for nothing?"),
         "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"},
        {repeated(20, Byte{0xAA}), repeated(50, Byte{0xDD}),
         "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe"},
        {key01, repeated(50, Byte{0xCD}),
         "82558a389a443c0ea4cc819899f2083a85f0faa3e578f8077a2e3ff46729665b"},
        {repeated(20, Byte{0x0C}), bytesOf("Test With Truncation"),
         "a3b6167473100ee06e0c796c2955552bfa6f7c0a6a8aef8b93f860aab0cd20c5"},
        {longKey, bytesOf("Test Using Larger Than Block-Size Key - Hash Key First"),
         "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"},
        {longKey,
         bytesOf("This is a test using a larger than block-size key and a larger than "
                 "block-size data. The key needs to be hashed before being used by the HMAC "
                 "algorithm."),
         "9b09ffa71b942fcb27635fbcd5b0e944bfdc63644f0713938a7f51535c3a35e2"},
    };

    BINJSON2_REQUIRE(cases.size() == 7);

    for (Size index = 0; index < cases.size(); ++index)
    {
        const Case& testCase = cases[index];
        BINJSON2_CHECK_MSG(HmacSha256::compute(testCase.key, testCase.data) ==
                               macOfHex(testCase.expected),
                           "RFC 4231 case " + std::to_string(index + 1) + " differs");
    }

    // RFC 4231 case 5 also publishes the first 16 bytes of the MAC.
    const Mac case5 = HmacSha256::compute(repeated(20, Byte{0x0C}),
                                          bytesOf("Test With Truncation"));
    const ByteVector truncated = bytesOfHex("a3b6167473100ee06e0c796c2955552b");
    BINJSON2_REQUIRE(truncated.size() == 16);
    BINJSON2_CHECK(std::equal(truncated.begin(), truncated.end(), case5.begin()));
}

BINJSON2_TEST(empty_key_and_message)
{
    // HMAC-SHA256 with an empty key and an empty message (RFC 2104 with zero padding).
    const Mac expected =
        macOfHex("b613679a0814d9ec772f95d778c35fc5ff1697c493715653c6c712144292c5ad");
    BINJSON2_CHECK(HmacSha256::compute(Bytes{}, Bytes{}) == expected);

    HmacSha256 hasher{Bytes{}};
    hasher.append(Bytes{});
    BINJSON2_CHECK(hasher.digest() == expected);

    // An empty key with a non-empty message, and a one-byte (zero-padded) key with an empty
    // message: both exercise the padding path of the key block.
    BINJSON2_CHECK(HmacSha256::compute(Bytes{}, bytesOf("abc")) ==
                   macOfHex("fd7adb152c05ef80dccf50a1fa4c05d5a3ec6da95575fc312ae7c5d091836351"));
    BINJSON2_CHECK(HmacSha256::compute(repeated(1, Byte{0x42}), Bytes{}) ==
                   macOfHex("21af20556288bfacaa002b7e1f02f22e9a0e7c1d6bb4f87cb06788930c3704b9"));
}

// One-shot MAC equals every two-part split and every chunked append, for key lengths on both
// sides of the 64-byte block (a longer key is hashed first) and data lengths around the block.
BINJSON2_TEST(streaming_equals_one_shot)
{
    constexpr std::array<Size, 7> KeyLengths{0, 1, 32, 63, 64, 65, 131};
    constexpr std::array<Size, 8> Lengths{0, 55, 56, 64, 65, 127, 128, 200};

    for (const Size keyLength : KeyLengths)
    {
        ByteVector key(keyLength);
        for (Size index = 0; index < keyLength; ++index)
        {
            key[index] = static_cast<Byte>((index * 37 + 11) & 0xFF);
        }

        for (const Size length : Lengths)
        {
            const ByteVector data = pattern(length);
            const Mac expected = HmacSha256::compute(key, data);

            for (Size split = 0; split <= length; ++split)
            {
                HmacSha256 hasher{key};
                hasher.append(Bytes{data}.first(split));
                hasher.append(Bytes{data}.subspan(split));
                BINJSON2_CHECK_MSG(hasher.digest() == expected,
                                   "HMAC split differs at key " + std::to_string(keyLength) +
                                       ", length " + std::to_string(length) + ", split " +
                                       std::to_string(split));
            }

            // Chunk sizes 0..64; zero means empty spans and then the whole message.
            for (Size chunk = 0; chunk <= 64; ++chunk)
            {
                HmacSha256 hasher{key};
                if (chunk == 0)
                {
                    hasher.append(Bytes{});
                    hasher.append(Bytes{});
                    hasher.append(data);
                }
                else
                {
                    Size offset = 0;
                    while (offset < length)
                    {
                        const Size take = std::min(chunk, length - offset);
                        hasher.append(Bytes{data}.subspan(offset, take));
                        offset += take;
                    }
                }
                BINJSON2_CHECK_MSG(hasher.digest() == expected,
                                   "HMAC chunked append differs at key " +
                                       std::to_string(keyLength) + ", length " +
                                       std::to_string(length) + ", chunk " +
                                       std::to_string(chunk));
            }
        }
    }
}

BINJSON2_TEST(digest_is_repeatable_and_streaming_continues)
{
    const ByteVector key = repeated(32, Byte{0x3C});
    const ByteVector first = pattern(70);
    const ByteVector second = pattern(83);

    HmacSha256 hasher{key};
    hasher.append(first);
    const Mac afterFirst = hasher.digest();
    BINJSON2_CHECK(hasher.digest() == afterFirst);

    hasher.append(second);
    ByteVector joined = first;
    joined.insert(joined.end(), second.begin(), second.end());
    BINJSON2_CHECK(hasher.digest() == HmacSha256::compute(key, joined));
}

BINJSON2_TEST(fixed_time_equals)
{
    const ByteVector values = pattern(32);
    const Mac a = [&values]() {
        Mac mac{};
        std::copy(values.begin(), values.end(), mac.begin());
        return mac;
    }();

    const Mac same = a;
    BINJSON2_CHECK(fixedTimeEquals(a, same));
    BINJSON2_CHECK(fixedTimeEquals(Bytes{}, Bytes{}));

    for (Size index = 0; index < a.size(); ++index)
    {
        Mac changed = a;
        changed[index] = static_cast<Byte>(changed[index] ^ 0x01);
        BINJSON2_CHECK_MSG(!fixedTimeEquals(a, changed),
                           "differing at position " + std::to_string(index) + " compared equal");
    }

    Mac low{};
    Mac high{};
    high[0] = 0x80;
    BINJSON2_CHECK(!fixedTimeEquals(low, high));
    BINJSON2_CHECK(!fixedTimeEquals(Bytes{a}.first(31), Bytes{a}));
    BINJSON2_CHECK(!fixedTimeEquals(Bytes{}, Bytes{a}.first(1)));
}

// End-to-end proof of the section 9.2 contract: the MAC covers header bytes 0..31 followed by
// the stored body, so the deflated and sections-based all_flags vector verifies without
// decompressing anything. The expected value comes from the vector file, never from source.
BINJSON2_TEST(container_vectors_match_the_mac)
{
    const test_support::VectorSet set = test_support::loadVectorSet("containers.json");
    const std::vector<test_support::ContainerCase> cases =
        test_support::loadContainerCases(set);

    bool sawHmac = false;
    bool sawAllFlags = false;

    for (const test_support::ContainerCase& testCase : cases)
    {
        if (testCase.name != "hmac" && testCase.name != "all_flags")
        {
            continue;
        }

        BINJSON2_REQUIRE_MSG(testCase.hmacKey.has_value(), testCase.name + ": no hmacKey");
        const ByteVector& key = *testCase.hmacKey;
        BINJSON2_REQUIRE_MSG(key.size() == 32, testCase.name + ": the HMAC key is not 32 bytes");

        const ByteVector& file = testCase.input;
        BINJSON2_REQUIRE_MSG(file.size() >= 64,
                             testCase.name + ": the file is shorter than a signed header");
        BINJSON2_REQUIRE_MSG((file[5] & 0x02) != 0,
                             testCase.name + ": the Hmac flag is not set");

        const Size storedLength = loadLe32(Bytes{file}, 16);
        BINJSON2_REQUIRE_MSG(file.size() == 64 + storedLength,
                             testCase.name + ": the file is not 64 + stored length bytes");

        HmacSha256 hasher{Bytes{key}};
        hasher.append(Bytes{file}.first(32));
        hasher.append(Bytes{file}.subspan(64, storedLength));
        const Mac computed = hasher.digest();

        BINJSON2_CHECK_MSG(fixedTimeEquals(computed, Bytes{file}.subspan(32, 32)),
                           testCase.name + ": the HMAC does not match the stored MAC");

        // The same input as one contiguous message must produce the same MAC.
        ByteVector signedBytes(file.begin(), file.begin() + 32);
        signedBytes.insert(signedBytes.end(), file.begin() + 64,
                           file.begin() + static_cast<std::ptrdiff_t>(64 + storedLength));
        BINJSON2_CHECK_MSG(HmacSha256::compute(Bytes{key}, signedBytes) == computed,
                           testCase.name + ": the contiguous MAC differs from the streamed MAC");

        if (testCase.name == "hmac")
        {
            sawHmac = true;
        }
        else
        {
            // Deflate + Hmac + Sections: proving the MAC over the stored (compressed) body.
            BINJSON2_CHECK((file[5] & 0x01) != 0);
            BINJSON2_CHECK((file[5] & 0x04) != 0);
            sawAllFlags = true;
        }
    }

    BINJSON2_CHECK(sawHmac);
    BINJSON2_CHECK(sawAllFlags);
}

int main()
{
    return test_support::runAll();
}
