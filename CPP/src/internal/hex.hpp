#pragma once

// Lower-case hexadecimal, for diagnostics, the self-test and the test harness (the C#
// BJHex counterpart).
//
// BJHex throws FormatException because it is called from diagnostic code that treats a bad
// literal as a bug. In C++ this is not a format error: decodeHex reports malformed text with
// std::optional instead of inventing an ErrorCode, so a caller that has context can say what
// was wrong while a caller that does not simply rejects the input.

#include <binjson2/core/types.hpp>

#include <optional>

namespace binjson2::detail {

namespace hexdetail {

[[nodiscard]] constexpr int nibbleValue(char digit) noexcept
{
    if (digit >= '0' && digit <= '9')
    {
        return digit - '0';
    }
    if (digit >= 'a' && digit <= 'f')
    {
        return digit - 'a' + 10;
    }
    if (digit >= 'A' && digit <= 'F')
    {
        return digit - 'A' + 10;
    }
    return -1;
}

inline constexpr char Digits[] = "0123456789abcdef";

} // namespace hexdetail

// Accepts lower and upper case. Empty text is an empty vector, not an error; an odd number of
// digits or any non-hex character yields std::nullopt. The input is validated before the
// output buffer is allocated.
[[nodiscard]] inline std::optional<ByteVector> decodeHex(StringView text)
{
    for (const char digit : text)
    {
        if (hexdetail::nibbleValue(digit) < 0)
        {
            return std::nullopt;
        }
    }
    if (text.size() % 2 != 0)
    {
        return std::nullopt;
    }

    ByteVector bytes(text.size() / 2);
    for (Size index = 0; index < bytes.size(); ++index)
    {
        const int high = hexdetail::nibbleValue(text[2 * index]);
        const int low = hexdetail::nibbleValue(text[2 * index + 1]);
        bytes[index] = static_cast<Byte>((high << 4) | low);
    }
    return bytes;
}

// Appends two lower-case hex digits.
inline void appendHexByte(String& text, Byte value)
{
    text.push_back(hexdetail::Digits[value >> 4]);
    text.push_back(hexdetail::Digits[value & 0x0F]);
}

// Appends the lower-case hex of every byte; empty input appends nothing.
inline void appendHex(String& text, Bytes data)
{
    for (const Byte value : data)
    {
        appendHexByte(text, value);
    }
}

// Lower-case, two digits per byte; empty input is an empty string.
[[nodiscard]] inline String encodeHex(Bytes data)
{
    String text;
    text.reserve(data.size() * 2);
    appendHex(text, data);
    return text;
}

} // namespace binjson2::detail
