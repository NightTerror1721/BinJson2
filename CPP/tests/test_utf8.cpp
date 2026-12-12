#include <internal/hex.hpp>
#include <internal/utf8.hpp>

#include "support/test_support.hpp"
#include "support/vectors.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using binjson2::Byte;
using binjson2::Bytes;
using binjson2::Size;
using binjson2::detail::encodeHex;
using binjson2::detail::isValidUtf8;
using test_support::JsonValue;
using test_support::VectorSet;

[[nodiscard]] std::vector<Byte> bytes(std::initializer_list<Byte> values)
{
    return std::vector<Byte>{values};
}

void checkValid(const std::vector<Byte>& data)
{
    BINJSON2_CHECK_MSG(isValidUtf8(data), "expected valid UTF-8: " + encodeHex(data));
}

void checkInvalid(const std::vector<Byte>& data)
{
    BINJSON2_CHECK_MSG(!isValidUtf8(data), "expected invalid UTF-8: " + encodeHex(data));
}

[[nodiscard]] const JsonValue& findVector(const VectorSet& set, std::string_view name)
{
    for (const JsonValue& vector : set.vectors)
    {
        const JsonValue* vectorName = vector.find("name");
        if (vectorName != nullptr && vectorName->isString() && vectorName->asString() == name)
        {
            return vector;
        }
    }
    throw std::runtime_error{"missing vector \"" + std::string{name} + "\" in " + set.path};
}

// The UTF-8 vectors are whole FixStr values: a tag in 0x80..0x9F followed by the payload.
// Validating the whole value would always fail on the tag, so the payload is extracted from
// the vector and checked on its own.
struct FixString final {
    Size declaredLength = 0;
    std::vector<Byte> payload;
};

[[nodiscard]] FixString extractFixString(const VectorSet& set, std::string_view name)
{
    const JsonValue& vector = findVector(set, name);
    const JsonValue* hex = vector.find("hex");
    if (hex == nullptr || !hex->isString())
    {
        throw std::runtime_error{std::string{name} + " has no hex"};
    }

    const auto decoded = binjson2::detail::decodeHex(hex->asString());
    if (!decoded.has_value() || decoded->empty())
    {
        throw std::runtime_error{std::string{name} + " is not hex"};
    }

    const Byte tag = (*decoded)[0];
    if (tag < 0x80 || tag > 0x9F)
    {
        throw std::runtime_error{std::string{name} + " is not a FixStr value"};
    }

    const Size declaredLength = static_cast<Size>(tag - 0x80);
    if (decoded->size() != declaredLength + 1)
    {
        throw std::runtime_error{std::string{name} + " has an inconsistent FixStr length"};
    }

    const Bytes payload = Bytes{*decoded}.subspan(1);
    return FixString{declaredLength, std::vector<Byte>{payload.begin(), payload.end()}};
}

} // namespace

// spec/FORMAT.md, section 10: strings and keys MUST be valid UTF-8. Every 1..4 byte boundary
// of the encoding, including U+0000, is accepted.
BINJSON2_TEST(valid_boundaries)
{
    checkValid({}); // empty input is valid
    checkValid({0x00});
    checkValid({0x7F});

    // 2-byte range: U+0080 and U+07FF.
    checkValid({0xC2, 0x80});
    checkValid({0xDF, 0xBF});

    // 3-byte range: U+0800, a non-surrogate below the surrogate block, U+E000 and U+FFFF.
    checkValid({0xE0, 0xA0, 0x80});
    checkValid({0xED, 0x9F, 0xBF}); // U+D7FF
    checkValid({0xEE, 0x80, 0x80}); // U+E000
    checkValid({0xEF, 0xBF, 0xBF}); // U+FFFF (not a surrogate)

    // 4-byte range: U+10000 and U+10FFFF.
    checkValid({0xF0, 0x90, 0x80, 0x80});
    checkValid({0xF4, 0x8F, 0xBF, 0xBF});

    // Every ASCII byte is a valid one-byte sequence, NUL included.
    for (int value = 0; value <= 0x7F; ++value)
    {
        checkValid({static_cast<Byte>(value)});
    }

    // NUL inside a longer string does not end validation early.
    checkValid({0x61, 0x00, 0x62});
    checkValid({0xC3, 0xB1, 0x00});
}

BINJSON2_TEST(stray_continuation_and_truncation_are_rejected)
{
    checkInvalid({0x80});
    checkInvalid({0xBF});

    checkInvalid({0xC2});
    checkInvalid({0xE0, 0xA0});
    checkInvalid({0xF0, 0x90, 0x80});

    // A valid prefix is not valid on its own, and a bad continuation byte fails even when the
    // sequence length is right.
    checkInvalid({0xC2, 0x00});
    checkInvalid({0xE1, 0x80, 0x00});
    checkInvalid({0xF1, 0x80, 0x80, 0x00});
}

// Every overlong form is rejected: the shortest encoding is the only accepted one.
BINJSON2_TEST(overlong_forms_are_rejected)
{
    checkInvalid({0xC0, 0xAF}); // overlong '/'
    checkInvalid({0xC1, 0xBF}); // overlong U+007F
    checkInvalid({0xE0, 0x80, 0xAF});
    checkInvalid({0xE0, 0x9F, 0xBF});
    checkInvalid({0xF0, 0x80, 0x80, 0xAF});
    checkInvalid({0xF0, 0x8F, 0xBF, 0xBF});
}

BINJSON2_TEST(surrogates_are_rejected)
{
    checkInvalid({0xED, 0xA0, 0x80}); // U+D800
    checkInvalid({0xED, 0xBF, 0xBF}); // U+DFFF
}

BINJSON2_TEST(values_above_u10ffff_and_56_byte_leads_are_rejected)
{
    checkInvalid({0xF4, 0x90, 0x80, 0x80}); // U+110000
    checkInvalid({0xF5, 0x80, 0x80, 0x80});
    checkInvalid({0xF7, 0xBF, 0xBF, 0xBF});
    checkInvalid({0xF8, 0x80, 0x80, 0x80, 0x80});
    checkInvalid({0xFC, 0x80, 0x80, 0x80, 0x80, 0x80});
    checkInvalid({0xFE});
    checkInvalid({0xFF});
}

// Every byte 0x80..0xFF on its own is an invalid sequence: a lone continuation byte or a
// lead byte whose continuation is missing.
BINJSON2_TEST(every_high_single_byte_is_rejected)
{
    for (int value = 0x80; value <= 0xFF; ++value)
    {
        checkInvalid({static_cast<Byte>(value)});
    }
}

BINJSON2_TEST(every_proper_prefix_of_a_multibyte_sequence_is_rejected)
{
    // 2-byte U+00F1 (C3 B1), 3-byte U+65E5 (E6 97 A5), 4-byte U+1F600 (F0 9F 98 80).
    const std::array<std::vector<Byte>, 3> full{
        bytes({0xC3, 0xB1}),
        bytes({0xE6, 0x97, 0xA5}),
        bytes({0xF0, 0x9F, 0x98, 0x80}),
    };

    for (const std::vector<Byte>& sequence : full)
    {
        checkValid(sequence);
        for (std::size_t length = 1; length < sequence.size(); ++length)
        {
            const Bytes prefix{sequence.data(), length};
            BINJSON2_CHECK_MSG(!isValidUtf8(prefix),
                               "expected a truncated sequence to be invalid: " + encodeHex(prefix));
        }
    }
}

// The two UTF-8 cases of spec/vectors/invalid.json, read from the vector file rather than
// pasted. Each is a FixStr value whose tag 0x81/0x82 is not UTF-8; only the payload must be
// rejected, so validating the whole encoded value would prove nothing.
BINJSON2_TEST(vector_invalid_utf8_bytes)
{
    const VectorSet set = test_support::loadVectorSet("invalid.json");

    std::size_t checked = 0;
    for (const std::string_view name : {"bad_utf8", "overlong_utf8"})
    {
        FixString fixString;
        try
        {
            fixString = extractFixString(set, name);
        }
        catch (const std::exception& error)
        {
            BINJSON2_CHECK_MSG(false, error.what());
            continue;
        }

        BINJSON2_CHECK_MSG(fixString.declaredLength == fixString.payload.size(),
                           std::string{name} + ": payload length differs from the FixStr tag");
        BINJSON2_CHECK_MSG(!fixString.payload.empty(), std::string{name} + ": empty payload");
        BINJSON2_CHECK_MSG(!isValidUtf8(fixString.payload),
                           std::string{name} + " payload must be rejected: " +
                               encodeHex(fixString.payload));
        ++checked;
    }
    BINJSON2_CHECK(checked == 2);
}

// The same extraction on valid strings proves the helper strips exactly the tag: str_ascii is
// "hola" and str_utf8 is multi-byte UTF-8, and both payloads must be accepted.
BINJSON2_TEST(vector_valid_utf8_payloads)
{
    const VectorSet set = test_support::loadVectorSet("values.json");

    std::size_t checked = 0;
    for (const std::string_view name : {"str_ascii", "str_utf8"})
    {
        FixString fixString;
        try
        {
            fixString = extractFixString(set, name);
        }
        catch (const std::exception& error)
        {
            BINJSON2_CHECK_MSG(false, error.what());
            continue;
        }

        BINJSON2_CHECK_MSG(fixString.declaredLength == fixString.payload.size(),
                           std::string{name} + ": payload length differs from the FixStr tag");
        BINJSON2_CHECK_MSG(isValidUtf8(fixString.payload),
                           std::string{name} + " payload must be accepted: " +
                               encodeHex(fixString.payload));
        ++checked;
    }
    BINJSON2_CHECK(checked == 2);
}

// The word-at-a-time ASCII skip must agree with the byte rule at every boundary: an ASCII run
// of every length 0..24 with a valid multi-byte sequence at every offset must stay accepted,
// and the same sequence with one continuation byte broken must stay rejected. This catches an
// off-by-one in the 8/4/2 ladder and in the tail handling.
BINJSON2_TEST(ascii_fast_path_matches_the_byte_rule)
{
    const std::array<std::vector<Byte>, 3> sequences{
        bytes({0xC3, 0xB1}),             // U+00F1
        bytes({0xE6, 0x97, 0xA5}),       // U+65E5
        bytes({0xF0, 0x9F, 0x98, 0x80}), // U+1F600
    };

    for (Size length = 0; length <= 24; ++length)
    {
        checkValid(std::vector<Byte>(length, 0x7A));
        for (const std::vector<Byte>& sequence : sequences)
        {
            if (sequence.size() > length)
            {
                continue;
            }
            for (Size at = 0; at + sequence.size() <= length; ++at)
            {
                std::vector<Byte> data(length, 0x7A);
                std::copy(sequence.begin(), sequence.end(), data.begin() + at);
                checkValid(data);

                // Breaking a continuation byte is rejected wherever the sequence sits.
                std::vector<Byte> broken = data;
                broken[at + 1] = 0x00;
                checkInvalid(broken);
            }
        }
    }

    // Explicit tails: a high byte after one or two ASCII words, and a multi-byte sequence that
    // ends exactly at the buffer end (the ladder must not read past it).
    checkInvalid({0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x80});
    checkInvalid({0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x80});
    checkValid({0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0xC2, 0x80});
    checkValid({0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0xC2, 0x80});
    checkValid({0x61, 0x61, 0x61, 0x61, 0xF0, 0x9F, 0x98, 0x80});
}

int main()
{
    return test_support::runAll();
}
