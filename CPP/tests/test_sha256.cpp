#include <internal/hex.hpp>
#include <internal/sha256.hpp>

#include "support/test_support.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::ByteVector;
using binjson2::Bytes;
using binjson2::Size;
using binjson2::UInt8;
using binjson2::detail::Sha256;

using Digest = std::array<UInt8, Sha256::DigestBytes>;

constexpr ByteVector::size_type DigestSize = Sha256::DigestBytes;

[[nodiscard]] ByteVector bytesOf(std::string_view text)
{
    return ByteVector{text.begin(), text.end()};
}

// The deterministic pattern used by the streaming and padding tables.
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
[[nodiscard]] Digest digestOfHex(std::string_view text)
{
    const auto decoded = binjson2::detail::decodeHex(text);
    if (!decoded || decoded->size() != DigestSize)
    {
        throw std::runtime_error{"a SHA-256 known-answer value is not 32 hex bytes"};
    }
    Digest digest{};
    std::copy(decoded->begin(), decoded->end(), digest.begin());
    return digest;
}

} // namespace

// The FIPS 180-4 / NIST known-answer values, including the 55/56/64-byte padding boundaries.
BINJSON2_TEST(known_answer_values)
{
    struct Case final {
        std::string_view message;
        std::string_view expected;
    };

    constexpr std::array<Case, 3> Cases{{
        {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
         "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
    }};

    for (const Case& testCase : Cases)
    {
        const ByteVector message = bytesOf(testCase.message);
        BINJSON2_CHECK_MSG(Sha256::hash(message) == digestOfHex(testCase.expected),
                           "SHA-256 KAT differs for \"" + std::string{testCase.message} + "\"");
    }

    // One million 'a', streamed: a 1000-byte block appended a thousand times.
    const ByteVector block(1000, Byte{0x61});
    Sha256 hasher;
    for (Size index = 0; index < 1000; ++index)
    {
        hasher.append(block);
    }
    BINJSON2_CHECK(hasher.digest() ==
                   digestOfHex("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
}

// A one-shot hash must equal every two-part split and every chunked append of the input,
// across the lengths where the padding block changes (55/56 and 63/64/65).
BINJSON2_TEST(streaming_equals_one_shot)
{
    constexpr std::array<Size, 18> Lengths{
        0, 1, 2, 54, 55, 56, 57, 63, 64, 65, 119, 120, 127, 128, 129, 191, 192, 1000,
    };

    for (const Size length : Lengths)
    {
        const ByteVector data = pattern(length);
        const Digest expected = Sha256::hash(data);

        for (Size split = 0; split <= length; ++split)
        {
            Sha256 hasher;
            hasher.append(Bytes{data}.first(split));
            hasher.append(Bytes{data}.subspan(split));
            BINJSON2_CHECK_MSG(hasher.digest() == expected,
                               "two-part split differs at length " + std::to_string(length) +
                                   ", split " + std::to_string(split));
        }

        // Chunk sizes 0..64. Zero is the degenerate size: it appends empty spans and then the
        // whole message, which must still match the one-shot hash.
        for (Size chunk = 0; chunk <= 64; ++chunk)
        {
            Sha256 hasher;
            if (chunk == 0)
            {
                hasher.append(Bytes{});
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
                               "chunked append differs at length " + std::to_string(length) +
                                   ", chunk " + std::to_string(chunk));
        }
    }
}

BINJSON2_TEST(empty_appends_are_no_ops)
{
    const ByteVector first = pattern(17);
    const ByteVector second = pattern(40);

    Sha256 plain;
    plain.append(first);
    plain.append(second);

    Sha256 withEmpty;
    withEmpty.append(Bytes{});
    withEmpty.append(first);
    withEmpty.append(Bytes{});
    withEmpty.append(Bytes{});
    withEmpty.append(second);
    withEmpty.append(Bytes{});

    BINJSON2_CHECK(withEmpty.digest() == plain.digest());

    ByteVector joined = first;
    joined.insert(joined.end(), second.begin(), second.end());
    BINJSON2_CHECK(withEmpty.digest() == Sha256::hash(joined));
}

BINJSON2_TEST(digest_is_repeatable_and_streaming_continues)
{
    const ByteVector first = pattern(37);
    const ByteVector second = pattern(91);

    Sha256 hasher;
    hasher.append(first);
    const Digest afterFirst = hasher.digest();
    BINJSON2_CHECK(hasher.digest() == afterFirst);

    hasher.append(second);
    ByteVector joined = first;
    joined.insert(joined.end(), second.begin(), second.end());
    BINJSON2_CHECK(hasher.digest() == Sha256::hash(joined));
}

BINJSON2_TEST(copy_is_an_independent_stream)
{
    const ByteVector data = pattern(100);

    Sha256 original;
    original.append(Bytes{data}.first(37));
    const Digest beforeCopy = original.digest();

    Sha256 copy = original;
    original.append(Bytes{data}.subspan(37));
    copy.append(Bytes{});

    BINJSON2_CHECK(copy.digest() == beforeCopy);
    BINJSON2_CHECK(original.digest() == Sha256::hash(data));
}

int main()
{
    return test_support::runAll();
}
