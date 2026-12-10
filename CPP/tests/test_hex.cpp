#include <internal/hex.hpp>

#include "support/test_support.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace {

using binjson2::Byte;
using binjson2::ByteVector;
using binjson2::Bytes;
using binjson2::detail::decodeHex;
using binjson2::detail::encodeHex;

} // namespace

BINJSON2_TEST(empty_input)
{
    const auto decoded = decodeHex("");
    BINJSON2_REQUIRE(decoded.has_value());
    BINJSON2_CHECK(decoded->empty());
    BINJSON2_CHECK(encodeHex(Bytes{}).empty());
}

// Every byte value survives encode -> decode unchanged, including NUL and 0xFF.
BINJSON2_TEST(round_trip_every_byte_value)
{
    ByteVector original(256);
    for (int value = 0; value <= 255; ++value)
    {
        original[static_cast<std::size_t>(value)] = static_cast<Byte>(value);
    }

    const std::string text = encodeHex(original);
    BINJSON2_REQUIRE(text.size() == 512);

    const auto decoded = decodeHex(text);
    BINJSON2_REQUIRE(decoded.has_value());
    BINJSON2_CHECK(*decoded == original);
}

BINJSON2_TEST(lower_and_upper_case_are_accepted)
{
    const ByteVector expected{0x00, 0x11, 0xAB, 0xCD, 0xEF, 0xFF};

    const auto mixed = decodeHex("0011aBcDeFfF");
    BINJSON2_REQUIRE(mixed.has_value());
    BINJSON2_CHECK(*mixed == expected);

    const auto upper = decodeHex("0011ABCDEFFF");
    BINJSON2_REQUIRE(upper.has_value());
    BINJSON2_CHECK(*upper == expected);
}

BINJSON2_TEST(spec_document_example)
{
    const auto decoded = decodeHex("00ff");
    BINJSON2_REQUIRE(decoded.has_value());
    BINJSON2_CHECK(decoded->size() == 2);
    BINJSON2_CHECK((*decoded)[0] == 0x00);
    BINJSON2_CHECK((*decoded)[1] == 0xFF);

    const std::array<Byte, 2> bytes{0x00, 0xFF};
    BINJSON2_CHECK(encodeHex(Bytes{bytes}) == "00ff");
}

BINJSON2_TEST(odd_length_is_rejected)
{
    BINJSON2_CHECK(!decodeHex("0").has_value());
    BINJSON2_CHECK(!decodeHex("abc").has_value());
    BINJSON2_CHECK(!decodeHex("00f").has_value());
}

BINJSON2_TEST(non_hex_characters_are_rejected)
{
    for (const std::string_view text : {"0g", "zz", "0x", "  ", "00 0", "00-ff", "0\r0"})
    {
        BINJSON2_CHECK_MSG(!decodeHex(text).has_value(), "accepted invalid hex");
    }
}

BINJSON2_TEST(encode_is_lower_case)
{
    const std::array<Byte, 5> bytes{0x00, 0x0F, 0x10, 0xAB, 0xFF};
    BINJSON2_CHECK(encodeHex(Bytes{bytes}) == "000f10abff");
}

int main()
{
    return test_support::runAll();
}
