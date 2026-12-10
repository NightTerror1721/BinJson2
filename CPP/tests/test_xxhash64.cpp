#include <internal/xxhash64.hpp>

#include "support/test_support.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::ByteVector;
using binjson2::Bytes;
using binjson2::Size;
using binjson2::UInt64;
using binjson2::detail::XxHash64;

[[nodiscard]] ByteVector bytesOf(std::string_view text)
{
    return ByteVector{text.begin(), text.end()};
}

// The deterministic pattern used by the length table below. tools/xxh64.py produced the
// expected values with the same expression; keep the two in sync.
[[nodiscard]] ByteVector pattern(Size length)
{
    ByteVector data(length);
    for (Size index = 0; index < length; ++index)
    {
        data[index] = static_cast<Byte>((index * 131 + 29) & 0xFF);
    }
    return data;
}

} // namespace

// The published XXH64 known-answer values of tools/xxh64.py (also checked against the C#
// XxHash64 tests). A hash KAT table is explicitly allowed here; no spec/vectors payload is
// copied.
BINJSON2_TEST(known_answer_values)
{
    struct Case final {
        const char* text;
        UInt64 expected;
    };

    constexpr std::array<Case, 4> Cases{{
        {"", 0xEF46DB3751D8E999ULL},
        {"a", 0xD24EC4F1A98C6E5BULL},
        {"abc", 0x44BC2CF5AD770999ULL},
        {"Nobody inspects the spammish repetition", 0xFBCEA83C8A378BF1ULL},
    }};

    for (const Case& testCase : Cases)
    {
        const ByteVector data = bytesOf(testCase.text);
        BINJSON2_CHECK_MSG(XxHash64::hash(data) == testCase.expected,
                           "xxHash64 KAT differs for \"" + std::string{testCase.text} + "\"");
    }

    // bytes(range(100)) prints 0x6ac1e58032166597 in tools/xxh64.py.
    ByteVector range(100);
    for (Size index = 0; index < range.size(); ++index)
    {
        range[index] = static_cast<Byte>(index);
    }
    BINJSON2_CHECK(XxHash64::hash(range) == 0x6AC1E58032166597ULL);
}

// One-shot hash of the deterministic pattern for lengths 0..64 and 100; crossing the 32-byte
// stripe boundary and every remainder length is where a streaming implementation breaks.
BINJSON2_TEST(length_table)
{
    constexpr std::array<UInt64, 66> Expected{{
        0xEF46DB3751D8E999ULL, // len 0
        0x72E2A190A8928FCFULL, // len 1
        0x4621AA4436BE399DULL, // len 2
        0xB6C297CBCF9A22EBULL, // len 3
        0xC24AB501BE39D7BAULL, // len 4
        0x42037B54379842FEULL, // len 5
        0xF86103EF89B455F9ULL, // len 6
        0x503A990D1EB1999DULL, // len 7
        0x04B5102BCA6BD658ULL, // len 8
        0xBB14287A448203A8ULL, // len 9
        0x8EAB1183B591BB35ULL, // len 10
        0x5BAA52FA819D05C1ULL, // len 11
        0x03D4F8BFBFC38A37ULL, // len 12
        0xFAF9DC0E03E1C219ULL, // len 13
        0x18A6713A5BD01E98ULL, // len 14
        0x0C36647DA247A025ULL, // len 15
        0xB3E5ECFE9F9F5A1FULL, // len 16
        0xFD0AFFA210AF0ACAULL, // len 17
        0x6A0F269E6A03B99DULL, // len 18
        0x027F1A615132B647ULL, // len 19
        0xEADBCA1D3D296EFFULL, // len 20
        0x307BB45306F8A955ULL, // len 21
        0xEB88C886C98453DEULL, // len 22
        0x8F49219DC733B0ACULL, // len 23
        0x2649ABA87B46E48DULL, // len 24
        0x0F743CC736F611C5ULL, // len 25
        0xDEF398A9A9AF3BEFULL, // len 26
        0xB305FDD77623EFE0ULL, // len 27
        0xDA58BFDB40498D0DULL, // len 28
        0x2B7EE1D025B109D4ULL, // len 29
        0x3B3607C2E4CBD970ULL, // len 30
        0x1EFF31DD5AE38698ULL, // len 31
        0x2DC0678232473B56ULL, // len 32
        0x6EF8A558508FA1B4ULL, // len 33
        0x74BA81D9611D23C2ULL, // len 34
        0x131522A554394E8FULL, // len 35
        0xF49A75D11F41D0FDULL, // len 36
        0xEDCD03CB2E27D0C3ULL, // len 37
        0x6912FF88500A6C7FULL, // len 38
        0x7A16B912332D88EEULL, // len 39
        0x7673F20FF1AF1594ULL, // len 40
        0xF1A398F204F94B5AULL, // len 41
        0x337F5120CC4FE0A2ULL, // len 42
        0xDC09ECFFF7C68E11ULL, // len 43
        0x33806EB472F22027ULL, // len 44
        0xEAA9A80924A21DF3ULL, // len 45
        0xF8242404200149C3ULL, // len 46
        0xE9D15FEDC6628C90ULL, // len 47
        0x767622C46072A7B3ULL, // len 48
        0x540741FBA86A6FFCULL, // len 49
        0x8EB577E7EB281092ULL, // len 50
        0x4FA4DE1B0B51F9E2ULL, // len 51
        0x5B9CD65C6E367D07ULL, // len 52
        0x50ECE230B784A367ULL, // len 53
        0x5D140D6A6100595CULL, // len 54
        0x3F56E193CC11F910ULL, // len 55
        0x2F45AACE5C98E73EULL, // len 56
        0xE95EDC95A5498A99ULL, // len 57
        0x46107FD57D47DAB2ULL, // len 58
        0xDB4DE8CE7CCC0EF9ULL, // len 59
        0xE2BB0835F421199CULL, // len 60
        0xB2E62620C6E6B572ULL, // len 61
        0x11DA772DF14BF1C4ULL, // len 62
        0xF9E4540FC59CEAB5ULL, // len 63
        0x5F9B2FD5BE1E8A11ULL, // len 64
        0x04669ACF907D1F1DULL, // len 100
    }};

    for (Size index = 0; index < Expected.size(); ++index)
    {
        const Size length = index < 65 ? index : 100;
        const ByteVector data = pattern(length);
        BINJSON2_CHECK_MSG(XxHash64::hash(data) == Expected[index],
                           "xxHash64 differs at length " + std::to_string(length));
    }
}

BINJSON2_TEST(non_zero_seed)
{
    const ByteVector abc = bytesOf("abc");
    BINJSON2_CHECK(XxHash64::hash(abc, 0x0123456789ABCDEFULL) == 0x1FC03EF74CEBAA7DULL);

    BINJSON2_CHECK(XxHash64::hash(Bytes{}, 0x0123456789ABCDEFULL) == 0x51E24C0E9077A48CULL);

    const ByteVector data = pattern(100);
    BINJSON2_CHECK(XxHash64::hash(data, 0x0123456789ABCDEFULL) == 0xE2AE6A5A412139B0ULL);

    // The seed is part of the state, not a post-processing step.
    XxHash64 hasher{0x0123456789ABCDEFULL};
    hasher.append(abc);
    BINJSON2_CHECK(hasher.digest() == 0x1FC03EF74CEBAA7DULL);
    BINJSON2_CHECK(hasher.digest() == XxHash64::hash(abc, 0x0123456789ABCDEFULL));
}

// A one-shot hash must equal every two-part split and every chunked append of the input.
BINJSON2_TEST(streaming_equals_one_shot_for_every_split)
{
    const ByteVector data = pattern(100);
    const UInt64 expected = XxHash64::hash(data);

    for (Size split = 0; split <= data.size(); ++split)
    {
        XxHash64 hasher;
        hasher.append(Bytes{data}.first(split));
        hasher.append(Bytes{data}.subspan(split));
        BINJSON2_CHECK_MSG(hasher.digest() == expected,
                           "two-part split differs at " + std::to_string(split));
    }

    // Chunk sizes that do not divide 32 exercise both the pending buffer and the stripe path.
    for (Size chunk = 1; chunk <= 37; ++chunk)
    {
        XxHash64 hasher;
        Size offset = 0;
        while (offset < data.size())
        {
            const Size take = std::min(chunk, data.size() - offset);
            hasher.append(Bytes{data}.subspan(offset, take));
            offset += take;
        }
        BINJSON2_CHECK_MSG(hasher.digest() == expected,
                           "chunked append differs at chunk " + std::to_string(chunk));
    }
}

BINJSON2_TEST(empty_appends_do_not_change_the_digest)
{
    const ByteVector first = pattern(17);
    const ByteVector second = pattern(40);

    XxHash64 plain;
    plain.append(first);
    plain.append(second);

    XxHash64 withEmpty;
    withEmpty.append(Bytes{});
    withEmpty.append(first);
    withEmpty.append(Bytes{});
    withEmpty.append(Bytes{});
    withEmpty.append(second);
    withEmpty.append(Bytes{});

    BINJSON2_CHECK(withEmpty.digest() == plain.digest());

    ByteVector joined = first;
    joined.insert(joined.end(), second.begin(), second.end());
    BINJSON2_CHECK(withEmpty.digest() == XxHash64::hash(joined));
}

BINJSON2_TEST(copy_is_an_independent_stream)
{
    const ByteVector data = pattern(45);

    XxHash64 original;
    original.append(Bytes{data}.first(10));
    const UInt64 beforeCopy = original.digest();

    XxHash64 copy = original;
    original.append(Bytes{data}.subspan(10));
    copy.append(Bytes{});

    BINJSON2_CHECK(copy.digest() == beforeCopy);
    BINJSON2_CHECK(original.digest() == XxHash64::hash(data));
}

int main()
{
    return test_support::runAll();
}
