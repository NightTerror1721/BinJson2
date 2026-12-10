#include <internal/varint.hpp>

#include "support/test_support.hpp"

#include <array>

namespace {

using binjson2::Byte;
using binjson2::Bytes;
using binjson2::Int64;
using binjson2::MutableBytes;
using binjson2::Size;
using binjson2::UInt64;
using binjson2::detail::tryReadVarint;
using binjson2::detail::varintSize;
using binjson2::detail::VarintMaxBytes;
using binjson2::detail::VarintStatus;
using binjson2::detail::writeVarint;
using binjson2::detail::zigzag;
using binjson2::detail::unZigzag;

// Largest room a shortest-form varint can need plus one sentinel byte, so a test can verify
// that the writer stops at the exact size instead of clearing the rest of the buffer.
constexpr Size BufferRoom = VarintMaxBytes + 1;
constexpr Byte Sentinel = 0xA5;

struct Encoded final {
    std::array<Byte, BufferRoom> bytes{};
    Size length = 0;
};

// Encodes into a window of exactly varintSize(value) bytes; the trailing byte stays a
// sentinel and is checked by the exactness test.
Encoded encode(UInt64 value)
{
    Encoded encoded{};
    encoded.bytes.fill(Sentinel);

    const Size expected = varintSize(value);
    const MutableBytes window{encoded.bytes.data(), expected};
    encoded.length = writeVarint(window, value);
    return encoded;
}

bool sameBytes(Bytes actual, Bytes expected)
{
    if (actual.size() != expected.size())
    {
        return false;
    }
    for (Size index = 0; index < actual.size(); ++index)
    {
        if (actual[index] != expected[index])
        {
            return false;
        }
    }
    return true;
}

// Encodes value, checks the shortest form against the expected bytes and reads it back.
void checkRoundTrip(UInt64 value, Bytes expectedBytes)
{
    const Encoded encoded = encode(value);

    BINJSON2_CHECK_MSG(encoded.length == expectedBytes.size(), "writer length differs from the spec");
    BINJSON2_CHECK_MSG(varintSize(value) == expectedBytes.size(), "varintSize differs from the spec");
    BINJSON2_CHECK_MSG(sameBytes(Bytes{encoded.bytes.data(), encoded.length}, expectedBytes),
                       "encoded bytes differ from the spec");

    const Bytes encodedView{encoded.bytes.data(), encoded.length};
    Size position = 0;
    UInt64 decoded = 0;
    BINJSON2_REQUIRE(tryReadVarint(encodedView, position, decoded) == VarintStatus::Ok);
    BINJSON2_CHECK(decoded == value);
    BINJSON2_CHECK(position == encoded.length);
}

} // namespace

// spec/FORMAT.md, section 2.1: the normative table, byte for byte.
BINJSON2_TEST(spec_section_2_varint_table)
{
    constexpr std::array<Byte, 1> Zero{0x00};
    constexpr std::array<Byte, 1> OneTwentySeven{0x7F};
    constexpr std::array<Byte, 2> OneTwentyEight{0x80, 0x01};
    constexpr std::array<Byte, 2> ThreeHundred{0xAC, 0x02};
    constexpr std::array<Byte, 10> MaxValue{
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01,
    };

    checkRoundTrip(0, Zero);
    checkRoundTrip(127, OneTwentySeven);
    checkRoundTrip(128, OneTwentyEight);
    checkRoundTrip(300, ThreeHundred);
    checkRoundTrip(0xFFFF'FFFF'FFFF'FFFFULL, MaxValue);
}

BINJSON2_TEST(size_and_round_trip_across_boundaries)
{
    struct Case final {
        UInt64 value;
        Size length;
    };

    // length = ceil(bit width / 7), minimum 1.
    constexpr std::array<Case, 15> Cases{{
        {0, 1},
        {1, 1},
        {63, 1},
        {64, 1},
        {127, 1},
        {128, 2},
        {255, 2},
        {256, 2},
        {16383, 2},
        {16384, 3},
        {0xFFFF'FFFFULL, 5},
        {0x1'0000'0000ULL, 5},
        {0x7FFF'FFFF'FFFF'FFFFULL, 9},
        {0x8000'0000'0000'0000ULL, 10},
        {0xFFFF'FFFF'FFFF'FFFFULL, 10},
    }};

    for (const Case& testCase : Cases)
    {
        const Encoded encoded = encode(testCase.value);
        BINJSON2_CHECK_MSG(encoded.length == testCase.length, "unexpected shortest-form length");
        BINJSON2_CHECK_MSG(varintSize(testCase.value) == testCase.length, "unexpected varintSize");

        const Bytes encodedView{encoded.bytes.data(), encoded.length};
        Size position = 0;
        UInt64 decoded = 0;
        BINJSON2_REQUIRE(tryReadVarint(encodedView, position, decoded) == VarintStatus::Ok);
        BINJSON2_CHECK(decoded == testCase.value);
        BINJSON2_CHECK(position == testCase.length);
    }
}

// spec/FORMAT.md, section 2.1: readers MUST accept non-minimal forms.
BINJSON2_TEST(non_minimal_forms_are_accepted)
{
    struct Case final {
        std::array<Byte, 5> bytes;
        Size length;
        UInt64 value;
    };

    constexpr std::array<Case, 5> Cases{{
        {{0x80, 0x00}, 2, 0},
        {{0x81, 0x00}, 2, 1},
        {{0xFF, 0x00}, 2, 127},
        {{0x80, 0x80, 0x00}, 3, 0},
        {{0x80, 0x80, 0x80, 0x80, 0x00}, 5, 0},
    }};

    for (const Case& testCase : Cases)
    {
        const Bytes data{testCase.bytes.data(), testCase.length};
        Size position = 0;
        UInt64 value = 0xDEAD'BEEF'DEAD'BEEFULL;
        BINJSON2_REQUIRE(tryReadVarint(data, position, value) == VarintStatus::Ok);
        BINJSON2_CHECK(value == testCase.value);
        BINJSON2_CHECK(position == testCase.length);
    }

    // Nine redundant groups and a zero terminator: still legal, and exactly the 10-byte limit.
    constexpr std::array<Byte, 10> TenBytesOfZero{
        0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00,
    };
    Size position = 0;
    UInt64 value = 0xDEAD'BEEF'DEAD'BEEFULL;
    BINJSON2_REQUIRE(tryReadVarint(Bytes{TenBytesOfZero}, position, value) == VarintStatus::Ok);
    BINJSON2_CHECK(value == 0);
    BINJSON2_CHECK(position == 10);
}

BINJSON2_TEST(truncated_input_before_the_terminator)
{
    constexpr std::array<Byte, 1> OneContinuation{0x80};
    constexpr std::array<Byte, 1> OneFullByte{0xFF};
    constexpr std::array<Byte, 2> TwoFullBytes{0xFF, 0xFF};
    constexpr std::array<Byte, 9> NineContinuations{
        0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80,
    };

    const std::array<Bytes, 5> inputs{
        Bytes{},
        Bytes{OneContinuation},
        Bytes{OneFullByte},
        Bytes{TwoFullBytes},
        Bytes{NineContinuations},
    };

    for (const Bytes& input : inputs)
    {
        Size position = 0;
        UInt64 value = 0xDEAD'BEEF'DEAD'BEEFULL;
        BINJSON2_CHECK_MSG(tryReadVarint(input, position, value) == VarintStatus::Truncated,
                           "expected Truncated");
        BINJSON2_CHECK(position == 0);
        BINJSON2_CHECK(value == 0);
    }
}

BINJSON2_TEST(overflow_at_the_tenth_byte)
{
    // 0x02 in the 10th byte does not fit in 64 bits; ten 0x80 bytes have the continuation bit
    // set in the 10th byte; ten continuations plus an 11th byte is the same failure.
    constexpr std::array<Byte, 10> TenByteOverflow{
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02,
    };
    constexpr std::array<Byte, 10> TenContinuations{
        0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80,
    };
    constexpr std::array<Byte, 11> TenContinuationsThenTerminator{
        0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00,
    };

    const std::array<Bytes, 3> inputs{
        Bytes{TenByteOverflow},
        Bytes{TenContinuations},
        Bytes{TenContinuationsThenTerminator},
    };

    for (const Bytes& input : inputs)
    {
        Size position = 0;
        UInt64 value = 0xDEAD'BEEF'DEAD'BEEFULL;
        BINJSON2_CHECK_MSG(tryReadVarint(input, position, value) == VarintStatus::Overflow,
                           "expected Overflow");
        BINJSON2_CHECK(position == 0);
        BINJSON2_CHECK(value == 0);
    }
}

BINJSON2_TEST(failure_keeps_position_and_value_unchanged)
{
    // A valid zero byte followed by a truncated varint: the failure must not consume the
    // first byte either, because the caller decides where to start.
    constexpr std::array<Byte, 2> TruncatedAfterPrefix{0x00, 0x80};
    Size position = 1;
    UInt64 value = 0xDEAD'BEEF'DEAD'BEEFULL;
    BINJSON2_REQUIRE(tryReadVarint(Bytes{TruncatedAfterPrefix}, position, value) ==
                     VarintStatus::Truncated);
    BINJSON2_CHECK(position == 1);
    BINJSON2_CHECK(value == 0);

    constexpr std::array<Byte, 11> OverflowAfterPrefix{
        0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02,
    };
    position = 1;
    value = 0xDEAD'BEEF'DEAD'BEEFULL;
    BINJSON2_REQUIRE(tryReadVarint(Bytes{OverflowAfterPrefix}, position, value) ==
                     VarintStatus::Overflow);
    BINJSON2_CHECK(position == 1);
    BINJSON2_CHECK(value == 0);

    // Success advances exactly past the varint and leaves the following bytes alone.
    constexpr std::array<Byte, 3> SuccessAfterPrefix{0x00, 0x2A, 0x00};
    position = 1;
    value = 0;
    BINJSON2_REQUIRE(tryReadVarint(Bytes{SuccessAfterPrefix}, position, value) == VarintStatus::Ok);
    BINJSON2_CHECK(value == 0x2A);
    BINJSON2_CHECK(position == 2);
}

BINJSON2_TEST(writer_stops_at_the_exact_size)
{
    constexpr std::array<UInt64, 6> Values{
        0, 127, 128, 16384, 0x8000'0000'0000'0000ULL, 0xFFFF'FFFF'FFFF'FFFFULL,
    };

    for (const UInt64 value : Values)
    {
        const Encoded encoded = encode(value);
        const Size expected = varintSize(value);

        BINJSON2_CHECK(encoded.length == expected);
        BINJSON2_CHECK(encoded.bytes[expected] == Sentinel);
        for (Size index = expected + 1; index < encoded.bytes.size(); ++index)
        {
            BINJSON2_CHECK(encoded.bytes[index] == Sentinel);
        }
    }
}

// spec/FORMAT.md, section 2.2.
BINJSON2_TEST(zigzag_matches_the_spec)
{
    BINJSON2_CHECK(zigzag(0) == 0);
    BINJSON2_CHECK(zigzag(-1) == 1);
    BINJSON2_CHECK(zigzag(1) == 2);
    BINJSON2_CHECK(zigzag(-2) == 3);
    BINJSON2_CHECK(zigzag(2) == 4);
    BINJSON2_CHECK(zigzag(0x7FFF'FFFF'FFFF'FFFFLL) == 0xFFFF'FFFF'FFFF'FFFEULL);
    BINJSON2_CHECK(zigzag(static_cast<Int64>(0x8000'0000'0000'0000ULL)) ==
                   0xFFFF'FFFF'FFFF'FFFFULL);

    BINJSON2_CHECK(unZigzag(0) == 0);
    BINJSON2_CHECK(unZigzag(1) == -1);
    BINJSON2_CHECK(unZigzag(2) == 1);
    BINJSON2_CHECK(unZigzag(3) == -2);
    BINJSON2_CHECK(unZigzag(4) == 2);
    BINJSON2_CHECK(unZigzag(0xFFFF'FFFF'FFFF'FFFEULL) == 0x7FFF'FFFF'FFFF'FFFFLL);
    BINJSON2_CHECK(unZigzag(0xFFFF'FFFF'FFFF'FFFFULL) ==
                   static_cast<Int64>(0x8000'0000'0000'0000ULL));
}

BINJSON2_TEST(zigzag_round_trips_across_boundaries)
{
    constexpr std::array<Int64, 13> Values{
        0,
        1,
        -1,
        63,
        -64,
        64,
        -65,
        0x7FFF'FFFFLL,
        -0x8000'0000LL,
        0x7FFF'FFFF'FFFF'FFFFLL,
        static_cast<Int64>(0x8000'0000'0000'0000ULL),
        1234567890123LL,
        -9876543210987LL,
    };

    for (const Int64 value : Values)
    {
        const UInt64 bits = zigzag(value);
        BINJSON2_CHECK(unZigzag(bits) == value);

        // The zigzag mapping is exactly what the writer puts on the wire.
        const Encoded encoded = encode(bits);
        const Bytes encodedView{encoded.bytes.data(), encoded.length};
        Size position = 0;
        UInt64 decoded = 0;
        BINJSON2_REQUIRE(tryReadVarint(encodedView, position, decoded) == VarintStatus::Ok);
        BINJSON2_CHECK(unZigzag(decoded) == value);
        BINJSON2_CHECK(position == encoded.length);
    }

    // The inverse direction for the unsigned boundaries of the mapping.
    for (const UInt64 bits : {UInt64{0}, UInt64{1}, UInt64{0xFFFF'FFFF'FFFF'FFFEULL},
                              UInt64{0xFFFF'FFFF'FFFF'FFFFULL}})
    {
        BINJSON2_CHECK(zigzag(unZigzag(bits)) == bits);
    }
}

int main()
{
    return test_support::runAll();
}
