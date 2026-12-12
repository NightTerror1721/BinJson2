#include "json_text.hpp"

#include <binjson2/core/errors.hpp>

#include <internal/utf8.hpp>

#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>

namespace binjson2::detail {

namespace {

constexpr char Base64Alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr Size FloatTextBuffer = 64;
// .NET prints the exponent with at least two digits ("1E+05", "1E-324").
constexpr Int32 MinExponentDigits = 2;

[[nodiscard]] constexpr bool isAsciiSpace(char character) noexcept
{
    return character == ' ' || character == '\t' || character == '\r' || character == '\n' ||
           character == '\v' || character == '\f';
}

[[nodiscard]] constexpr bool isHexDigit(char character) noexcept
{
    return (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f') ||
           (character >= 'A' && character <= 'F');
}

[[nodiscard]] constexpr UInt8 hexValue(char character) noexcept
{
    if (character >= '0' && character <= '9')
    {
        return static_cast<UInt8>(character - '0');
    }
    if (character >= 'a' && character <= 'f')
    {
        return static_cast<UInt8>(character - 'a' + 10);
    }
    return static_cast<UInt8>(character - 'A' + 10);
}

// Whitespace-trimmed view; the C# Guid.TryParse and DateTime.TryParse trim their input.
[[nodiscard]] StringView trimAsciiSpace(StringView text) noexcept
{
    Size begin = 0;
    Size end = text.size();
    while (begin < end && isAsciiSpace(text[begin]))
    {
        ++begin;
    }
    while (end > begin && isAsciiSpace(text[end - 1]))
    {
        --end;
    }
    return text.substr(begin, end - begin);
}

void appendPadded(String& text, Int64 value, Int32 width);
void appendPadded(String& text, UInt64 value, Int32 width);

} // namespace

// ---------------------------------------------------------------------------- UTF-8 / UTF-16

namespace {

// True when the eight bytes at `data` are all ASCII (bit 7 clear in every byte). The mask is
// endianness independent.
[[nodiscard]] inline bool isAsciiWord(const Byte* data) noexcept
{
    UInt64 word = 0;
    std::memcpy(&word, data, sizeof word);
    return (word & 0x8080808080808080ULL) == 0;
}

// Writes `count` UTF-16 units for ASCII bytes, growing the buffer once.
void appendAscii(const Byte* data, Size count, std::u16string& out)
{
    const Size start = out.size();
    out.resize(start + count);
    for (Size index = 0; index < count; ++index)
    {
        out[start + index] = static_cast<char16_t>(data[index]);
    }
}

// True when the four UTF-16 units at `data` are all ASCII (high byte clear in every unit).
[[nodiscard]] inline bool isAsciiUnits(const char16_t* data) noexcept
{
    UInt64 word = 0;
    std::memcpy(&word, data, sizeof word);
    return (word & 0xFF80FF80FF80FF80ULL) == 0;
}

} // namespace

Utf8Conversion utf8ToUtf16(StringView utf8, std::u16string& out, Size maxUnits,
                           std::vector<Utf8UnitOffset>* offsets)
{
    out.clear();
    out.reserve(utf8.size() < maxUnits ? utf8.size() : maxUnits);
    Utf8Conversion result;
    if (offsets != nullptr)
    {
        offsets->clear();
    }

    const Bytes bytes{reinterpret_cast<const Byte*>(utf8.data()), utf8.size()};
    Size index = 0;
    while (index < bytes.size())
    {
        // Fast path: a run of ASCII bytes is one UTF-16 unit each, and the destination grows
        // once per run instead of once per byte.
        Size asciiEnd = index;
        while (asciiEnd + 8 <= bytes.size() && isAsciiWord(bytes.data() + asciiEnd))
        {
            asciiEnd += 8;
        }
        while (asciiEnd < bytes.size() && bytes[asciiEnd] < 0x80)
        {
            ++asciiEnd;
        }
        if (asciiEnd != index)
        {
            const Size count = asciiEnd - index;
            if (count > maxUnits - out.size())
            {
                appendAscii(bytes.data() + index, maxUnits - out.size(), out);
                return {Utf8Status::UnitLimit, out.size()};
            }
            appendAscii(bytes.data() + index, count, out);
            index = asciiEnd;
            continue;
        }

        const UInt8 lead = bytes[index];
        Size length = 0;
        if (lead >= 0xC2 && lead <= 0xDF)
        {
            length = 2;
        }
        else if (lead >= 0xE0 && lead <= 0xEF)
        {
            length = 3;
        }
        else if (lead >= 0xF0 && lead <= 0xF4)
        {
            length = 4;
        }
        else
        {
            return {Utf8Status::InvalidByte, index};
        }
        if (bytes.size() - index < length)
        {
            return {Utf8Status::InvalidByte, index};
        }
        if (!isValidUtf8(bytes.subspan(index, length)))
        {
            return {Utf8Status::InvalidByte, index};
        }

        UInt32 codePoint = lead;
        if (length == 2)
        {
            codePoint = (static_cast<UInt32>(lead & 0x1F) << 6) |
                        static_cast<UInt32>(bytes[index + 1] & 0x3F);
        }
        else if (length == 3)
        {
            codePoint = (static_cast<UInt32>(lead & 0x0F) << 12) |
                        (static_cast<UInt32>(bytes[index + 1] & 0x3F) << 6) |
                        static_cast<UInt32>(bytes[index + 2] & 0x3F);
        }
        else if (length == 4)
        {
            codePoint = (static_cast<UInt32>(lead & 0x07) << 18) |
                        (static_cast<UInt32>(bytes[index + 1] & 0x3F) << 12) |
                        (static_cast<UInt32>(bytes[index + 2] & 0x3F) << 6) |
                        static_cast<UInt32>(bytes[index + 3] & 0x3F);
        }

        const Size units = codePoint < 0x10000 ? 1 : 2;
        if (out.size() + units > maxUnits)
        {
            return {Utf8Status::UnitLimit, out.size()};
        }
        if (offsets != nullptr && length > units)
        {
            if (offsets->size() >= MaxUtf8UnitOffsets)
            {
                // Too dense to map cheaply: stop recording and tell the caller so it converts
                // from UTF-16 instead of pointing into the source.
                result.offsetsComplete = false;
                offsets->clear();
                offsets = nullptr;
            }
            else
            {
                offsets->push_back(Utf8UnitOffset{out.size(), length - units});
            }
        }
        if (units == 1)
        {
            out.push_back(static_cast<char16_t>(codePoint));
        }
        else
        {
            const UInt32 adjusted = codePoint - 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (adjusted >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (adjusted & 0x3FF)));
        }
        index += length;
    }
    return result;
}

bool utf16ToUtf8(std::u16string_view text, String& out)
{
    out.clear();
    out.reserve(text.size());

    Size index = 0;
    while (index < text.size())
    {
        // Fast path: copy runs of ASCII units with one grow per run. One UTF-16 unit below
        // 0x80 is exactly one UTF-8 byte, and no surrogate can be ASCII.
        Size asciiEnd = index;
        while (asciiEnd + 4 <= text.size() && isAsciiUnits(text.data() + asciiEnd))
        {
            asciiEnd += 4;
        }
        while (asciiEnd < text.size() && text[asciiEnd] < 0x80)
        {
            ++asciiEnd;
        }
        if (asciiEnd != index)
        {
            const Size start = out.size();
            const Size count = asciiEnd - index;
            out.resize(start + count);
            for (Size offset = 0; offset < count; ++offset)
            {
                out[start + offset] = static_cast<char>(text[index + offset]);
            }
            index = asciiEnd;
            continue;
        }

        UInt32 codePoint = text[index];
        if (codePoint >= 0xD800 && codePoint <= 0xDBFF)
        {
            if (index + 1 >= text.size())
            {
                return false;
            }
            const UInt32 low = text[index + 1];
            if (low < 0xDC00 || low > 0xDFFF)
            {
                return false;
            }
            codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
            ++index;
        }
        else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF)
        {
            return false;
        }

        if (codePoint < 0x80)
        {
            out.push_back(static_cast<char>(codePoint));
        }
        else if (codePoint < 0x800)
        {
            out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
            out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        }
        else if (codePoint < 0x10000)
        {
            out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
            out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
            out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
        }
        ++index;
    }
    return true;
}

// ---------------------------------------------------------------------------- floats

namespace {

// Splits the output of to_chars(scientific) into digits and the decimal exponent. The result
// is "[-]d[.digits]e[+-]digits".
struct ScientificParts final {
    bool negative = false;
    std::array<char, 32> digits{};
    Size digitCount = 0;
    Int32 exponent = 0;
};

[[nodiscard]] bool splitScientific(const char* data, Size size, ScientificParts& parts) noexcept
{
    Size position = 0;
    if (position < size && data[position] == '-')
    {
        parts.negative = true;
        ++position;
    }
    while (position < size && data[position] != 'e' && data[position] != 'E')
    {
        const char character = data[position];
        if (character >= '0' && character <= '9')
        {
            if (parts.digitCount >= parts.digits.size())
            {
                return false;
            }
            parts.digits[parts.digitCount++] = character;
        }
        ++position;
    }
    if (position >= size)
    {
        return false;
    }
    ++position;
    bool negativeExponent = false;
    if (position < size && (data[position] == '+' || data[position] == '-'))
    {
        negativeExponent = data[position] == '-';
        ++position;
    }
    Int32 exponent = 0;
    Size exponentDigits = 0;
    while (position < size)
    {
        const char character = data[position];
        if (character < '0' || character > '9')
        {
            return false;
        }
        if (exponent > (std::numeric_limits<Int32>::max() - 9) / 10)
        {
            return false;
        }
        exponent = exponent * 10 + (character - '0');
        ++exponentDigits;
        ++position;
    }
    parts.exponent = negativeExponent ? -exponent : exponent;
    return parts.digitCount > 0 && exponentDigits > 0;
}

// The .NET "R" spelling from the shortest scientific digits.
[[nodiscard]] String formatDecimal(const ScientificParts& parts, Int32 fixedExponentLimit)
{
    String text;
    text.reserve(parts.digitCount + 8);
    if (parts.negative)
    {
        text.push_back('-');
    }

    if (parts.exponent < -4 || parts.exponent >= fixedExponentLimit)
    {
        text.push_back(parts.digits[0]);
        if (parts.digitCount > 1)
        {
            text.push_back('.');
            text.append(parts.digits.data() + 1, parts.digitCount - 1);
        }
        text.push_back('E');
        Int32 exponent = parts.exponent;
        if (exponent < 0)
        {
            text.push_back('-');
            exponent = -exponent;
        }
        else
        {
            text.push_back('+');
        }
        appendPadded(text, static_cast<UInt64>(exponent), MinExponentDigits);
        return text;
    }

    if (parts.exponent >= 0)
    {
        const Size integerDigits = static_cast<Size>(parts.exponent) + 1;
        if (parts.digitCount <= integerDigits)
        {
            text.append(parts.digits.data(), parts.digitCount);
            text.append(integerDigits - parts.digitCount, '0');
            // EnsureFloatSyntax: a float is always written with a '.' or an exponent.
            text.append(".0");
        }
        else
        {
            text.append(parts.digits.data(), integerDigits);
            text.push_back('.');
            text.append(parts.digits.data() + integerDigits, parts.digitCount - integerDigits);
        }
        return text;
    }

    text.append("0.");
    text.append(static_cast<Size>(-parts.exponent) - 1, '0');
    text.append(parts.digits.data(), parts.digitCount);
    return text;
}

template <class T>
[[nodiscard]] String formatFloating(T value, Int32 fixedExponentLimit)
{
    if (value == T{0})
    {
        return std::signbit(value) ? String{"-0.0"} : String{"0.0"};
    }
    std::array<char, FloatTextBuffer> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                                     std::chars_format::scientific);
    BINJSON2_ASSERT(result.ec == std::errc{});
    BINJSON2_ASSERT(result.ptr > buffer.data() && result.ptr <= buffer.data() + buffer.size());
    if (result.ec != std::errc{})
    {
        return {};
    }

    ScientificParts parts;
    if (!splitScientific(buffer.data(), static_cast<Size>(result.ptr - buffer.data()), parts))
    {
        // Unreachable for a finite value and a 64-byte buffer.
        BINJSON2_ASSERT(false);
        return {};
    }
    return formatDecimal(parts, fixedExponentLimit);
}

} // namespace

String formatFloat32(Float32 value)
{
    // .NET uses 9 significant digits as the fixed/scientific cutoff for Single (FormatGeneral
    // with nMaxDigits = 9); the shortest digits themselves come from the value.
    return formatFloating(value, 9);
}

String formatFloat64(Float64 value)
{
    // .NET uses 17 significant digits as the fixed/scientific cutoff for Double.
    return formatFloating(value, 17);
}

bool readsAsFloat32(Float64 value)
{
    const Float32 single = static_cast<Float32>(value);
    if (!std::isfinite(single))
    {
        return false;
    }
    const String text = formatFloat32(single);
    Float64 back = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), back,
                                        std::chars_format::general);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() &&
           std::bit_cast<UInt64>(back) == std::bit_cast<UInt64>(value);
}

// ---------------------------------------------------------------------------- guid

namespace {

// .NET's X form accepts whitespace between its tokens (after "0x", around commas and
// braces). The port accepts ASCII whitespace there; non-ASCII Unicode whitespace is part of
// the documented Q-013 narrower subset.
void skipXFormWhitespace(StringView text, Size& position) noexcept
{
    while (position < text.size() && isAsciiSpace(text[position]))
    {
        ++position;
    }
}

// Parses any number of hex digits after an optional run of leading zeros, as long as the
// value fits `maxValue`. .NET's X form accepts ASCII whitespace between the hex digits
// ("0x1 2" is 0x12) and between the "0" and the "x"; the skip is linear and the value check
// rejects as soon as the field cannot hold another digit.
[[nodiscard]] bool parseHexValue(StringView text, Size& position, UInt32 maxValue,
                                 UInt32& value) noexcept
{
    value = 0;
    Size digits = 0;
    while (true)
    {
        skipXFormWhitespace(text, position);
        if (position >= text.size() || !isHexDigit(text[position]))
        {
            break;
        }
        const UInt32 digit = hexValue(text[position]);
        if (value > (maxValue - digit) / 16)
        {
            return false;
        }
        value = value * 16 + digit;
        ++digits;
        ++position;
    }
    return digits > 0;
}

[[nodiscard]] bool parseHexSpan(StringView text, Size position, Size count, UInt64& value) noexcept
{
    if (position + count > text.size())
    {
        return false;
    }
    value = 0;
    for (Size index = 0; index < count; ++index)
    {
        if (!isHexDigit(text[position + index]))
        {
            return false;
        }
        value = (value << 4) | hexValue(text[position + index]);
    }
    return true;
}

[[nodiscard]] bool isDashForm(StringView text) noexcept
{
    if (text.size() != 36)
    {
        return false;
    }
    return text[8] == '-' && text[13] == '-' && text[18] == '-' && text[23] == '-';
}

[[nodiscard]] bool parseDashForm(StringView text, Guid& value) noexcept
{
    if (!isDashForm(text))
    {
        return false;
    }
    UInt64 a = 0;
    UInt64 b = 0;
    UInt64 c = 0;
    UInt64 d = 0;
    UInt64 e = 0;
    if (!parseHexSpan(text, 0, 8, a) || !parseHexSpan(text, 9, 4, b) ||
        !parseHexSpan(text, 14, 4, c) || !parseHexSpan(text, 19, 4, d) ||
        !parseHexSpan(text, 24, 12, e))
    {
        return false;
    }
    std::array<Byte, Guid::ByteCount> bytes{
        static_cast<Byte>(a), static_cast<Byte>(a >> 8), static_cast<Byte>(a >> 16),
        static_cast<Byte>(a >> 24), static_cast<Byte>(b), static_cast<Byte>(b >> 8),
        static_cast<Byte>(c), static_cast<Byte>(c >> 8), static_cast<Byte>(d >> 8),
        static_cast<Byte>(d), static_cast<Byte>(e >> 40), static_cast<Byte>(e >> 32),
        static_cast<Byte>(e >> 24), static_cast<Byte>(e >> 16), static_cast<Byte>(e >> 8),
        static_cast<Byte>(e),
    };
    value = Guid::fromBytes(Bytes{bytes.data(), bytes.size()});
    return true;
}

[[nodiscard]] bool parseCompactForm(StringView text, Guid& value) noexcept
{
    if (text.size() != 32)
    {
        return false;
    }
    UInt64 a = 0;
    UInt64 b = 0;
    UInt64 c = 0;
    UInt64 d = 0;
    UInt64 e = 0;
    if (!parseHexSpan(text, 0, 8, a) || !parseHexSpan(text, 8, 4, b) ||
        !parseHexSpan(text, 12, 4, c) || !parseHexSpan(text, 16, 4, d) ||
        !parseHexSpan(text, 20, 12, e))
    {
        return false;
    }
    std::array<Byte, Guid::ByteCount> bytes{
        static_cast<Byte>(a), static_cast<Byte>(a >> 8), static_cast<Byte>(a >> 16),
        static_cast<Byte>(a >> 24), static_cast<Byte>(b), static_cast<Byte>(b >> 8),
        static_cast<Byte>(c), static_cast<Byte>(c >> 8), static_cast<Byte>(d >> 8),
        static_cast<Byte>(d), static_cast<Byte>(e >> 40), static_cast<Byte>(e >> 32),
        static_cast<Byte>(e >> 24), static_cast<Byte>(e >> 16), static_cast<Byte>(e >> 8),
        static_cast<Byte>(e),
    };
    value = Guid::fromBytes(Bytes{bytes.data(), bytes.size()});
    return true;
}

// {0x...,0x...,0x...,{0x..,0x..,0x..,0x..,0x..,0x..,0x..,0x..}}
[[nodiscard]] bool parseXForm(StringView text, Guid& value) noexcept
{
    Size position = 0;
    auto expect = [&text, &position](char character) {
        skipXFormWhitespace(text, position);
        if (position >= text.size() || text[position] != character)
        {
            return false;
        }
        ++position;
        return true;
    };
    auto parsePrefixed = [&text, &position](UInt32 maxValue, UInt32& number) {
        skipXFormWhitespace(text, position);
        if (position >= text.size() || text[position] != '0')
        {
            return false;
        }
        ++position;
        // .NET allows whitespace between the "0" and the "x" as well.
        skipXFormWhitespace(text, position);
        if (position >= text.size() || (text[position] != 'x' && text[position] != 'X'))
        {
            return false;
        }
        ++position;
        return parseHexValue(text, position, maxValue, number);
    };

    if (!expect('{'))
    {
        return false;
    }
    UInt32 a = 0;
    UInt32 b = 0;
    UInt32 c = 0;
    if (!parsePrefixed(0xFFFFFFFFu, a) || !expect(',') || !parsePrefixed(0xFFFFu, b) ||
        !expect(',') || !parsePrefixed(0xFFFFu, c) || !expect(',') || !expect('{'))
    {
        return false;
    }
    std::array<UInt32, 8> tail{};
    for (Size index = 0; index < tail.size(); ++index)
    {
        if (index > 0 && !expect(','))
        {
            return false;
        }
        if (!parsePrefixed(0xFFu, tail[index]))
        {
            return false;
        }
    }
    if (!expect('}') || !expect('}'))
    {
        return false;
    }
    skipXFormWhitespace(text, position);
    if (position != text.size())
    {
        return false;
    }

    std::array<Byte, Guid::ByteCount> bytes{
        static_cast<Byte>(a), static_cast<Byte>(a >> 8), static_cast<Byte>(a >> 16),
        static_cast<Byte>(a >> 24), static_cast<Byte>(b), static_cast<Byte>(b >> 8),
        static_cast<Byte>(c), static_cast<Byte>(c >> 8),
        static_cast<Byte>(tail[0]),
        static_cast<Byte>(tail[1]),
        static_cast<Byte>(tail[2]),
        static_cast<Byte>(tail[3]),
        static_cast<Byte>(tail[4]),
        static_cast<Byte>(tail[5]),
        static_cast<Byte>(tail[6]),
        static_cast<Byte>(tail[7]),
    };
    value = Guid::fromBytes(Bytes{bytes.data(), bytes.size()});
    return true;
}

} // namespace

bool tryParseGuid(StringView text, Guid& value) noexcept
{
    const StringView trimmed = trimAsciiSpace(text);
    if (trimmed.empty())
    {
        return false;
    }

    const char first = trimmed.front();
    const char last = trimmed.back();
    if (first == '{' && last == '}')
    {
        const StringView inner = trimmed.substr(1, trimmed.size() - 2);
        // The X form may have spaces after '{'; the B form must not have any inside. Allow
        // whitespace between the leading "0" and the "x" too (R4).
        Size probe = 0;
        skipXFormWhitespace(inner, probe);
        if (probe < inner.size() && inner[probe] == '0')
        {
            ++probe;
            skipXFormWhitespace(inner, probe);
            if (probe < inner.size() && (inner[probe] == 'x' || inner[probe] == 'X'))
            {
                return parseXForm(trimmed, value);
            }
        }
        return parseDashForm(inner, value);
    }
    if (first == '(' && last == ')')
    {
        return parseDashForm(trimmed.substr(1, trimmed.size() - 2), value);
    }
    if (isDashForm(trimmed))
    {
        return parseDashForm(trimmed, value);
    }
    return parseCompactForm(trimmed, value);
}

// ---------------------------------------------------------------------------- timestamp

namespace {

// Padding helpers used by the float exponent and the timestamp text.
void appendPadded(String& text, UInt64 value, Int32 width)
{
    std::array<char, 20> buffer{};
    Size digits = 0;
    do
    {
        buffer[digits++] = static_cast<char>('0' + (value % 10));
        value /= 10;
    } while (value != 0 && digits < buffer.size());
    while (static_cast<Int32>(digits) < width)
    {
        buffer[digits++] = '0';
    }
    for (Size index = 0; index < digits; ++index)
    {
        text.push_back(buffer[digits - 1 - index]);
    }
}

void appendPadded(String& text, Int64 value, Int32 width)
{
    if (value < 0)
    {
        text.push_back('-');
        appendPadded(text, static_cast<UInt64>(-(value + 1)) + 1, width);
        return;
    }
    appendPadded(text, static_cast<UInt64>(value), width);
}

[[nodiscard]] Int64 floorDivide(Int64 value, Int64 divisor) noexcept
{
    Int64 quotient = value / divisor;
    if (value % divisor != 0 && ((value < 0) != (divisor < 0)))
    {
        --quotient;
    }
    return quotient;
}

// Howard Hinnant's civil-date algorithms (days since 1970-01-01, proleptic Gregorian).
void civilFromDays(Int64 days, Int64& year, UInt32& month, UInt32& day) noexcept
{
    const Int64 shifted = days + 719468;
    const Int64 era = (shifted >= 0 ? shifted : shifted - 146096) / 146097;
    const UInt32 dayOfEra = static_cast<UInt32>(shifted - era * 146097);
    const UInt32 yearOfEra =
        (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
    const Int64 baseYear = static_cast<Int64>(yearOfEra) + era * 400;
    const UInt32 dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const UInt32 monthPrime = (5 * dayOfYear + 2) / 153;
    day = dayOfYear - (153 * monthPrime + 2) / 5 + 1;
    month = monthPrime < 10 ? monthPrime + 3 : monthPrime - 9;
    year = baseYear + (month <= 2 ? 1 : 0);
}

[[nodiscard]] Int64 daysFromCivil(Int64 year, UInt32 month, UInt32 day) noexcept
{
    year -= month <= 2 ? 1 : 0;
    const Int64 era = (year >= 0 ? year : year - 399) / 400;
    const UInt32 yearOfEra = static_cast<UInt32>(year - era * 400);
    const UInt32 dayOfYear =
        (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    const UInt32 dayOfEra =
        yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return era * 146097 + static_cast<Int64>(dayOfEra) - 719468;
}

[[nodiscard]] constexpr UInt32 daysInMonth(Int64 year, UInt32 month) noexcept
{
    constexpr std::array<UInt32, 12> Lengths{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2)
    {
        const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        return leap ? 29 : 28;
    }
    return month >= 1 && month <= 12 ? Lengths[month - 1] : 0;
}

// Reads 1..2 decimal digits at `position`.
[[nodiscard]] bool parseSmallNumber(StringView text, Size& position, UInt32& value) noexcept
{
    value = 0;
    Size digits = 0;
    while (position < text.size() && text[position] >= '0' && text[position] <= '9' &&
           digits < 2)
    {
        value = value * 10 + static_cast<UInt32>(text[position] - '0');
        ++position;
        ++digits;
    }
    return digits > 0;
}

[[nodiscard]] bool parseFixedNumber(StringView text, Size& position, Size count,
                                    UInt32& value) noexcept
{
    value = 0;
    if (position + count > text.size())
    {
        return false;
    }
    for (Size index = 0; index < count; ++index)
    {
        const char character = text[position + index];
        if (character < '0' || character > '9')
        {
            return false;
        }
        value = value * 10 + static_cast<UInt32>(character - '0');
    }
    position += count;
    return true;
}

} // namespace

String formatTimestampText(Int64 unixMilliseconds)
{
    BINJSON2_ASSERT(fitsDateTime(unixMilliseconds));

    constexpr Int64 MillisecondsPerDay = 86400000;
    const Int64 days = floorDivide(unixMilliseconds, MillisecondsPerDay);
    const Int64 ofDay = unixMilliseconds - days * MillisecondsPerDay;

    Int64 year = 0;
    UInt32 month = 0;
    UInt32 day = 0;
    civilFromDays(days, year, month, day);

    const Int64 hour = ofDay / 3600000;
    const Int64 minute = (ofDay / 60000) % 60;
    const Int64 second = (ofDay / 1000) % 60;
    const Int64 millisecond = ofDay % 1000;

    String text;
    text.reserve(24);
    appendPadded(text, year, 4);
    text.push_back('-');
    appendPadded(text, static_cast<UInt64>(month), 2);
    text.push_back('-');
    appendPadded(text, static_cast<UInt64>(day), 2);
    text.push_back('T');
    appendPadded(text, hour, 2);
    text.push_back(':');
    appendPadded(text, minute, 2);
    text.push_back(':');
    appendPadded(text, second, 2);
    text.push_back('.');
    appendPadded(text, millisecond, 3);
    text.push_back('Z');
    return text;
}

bool tryParseTimestampText(StringView text, Int64& unixMilliseconds) noexcept
{
    const StringView trimmed = trimAsciiSpace(text);
    Size position = 0;

    UInt32 year = 0;
    UInt32 month = 0;
    UInt32 day = 0;
    if (!parseFixedNumber(trimmed, position, 4, year) || position >= trimmed.size() ||
        trimmed[position] != '-')
    {
        return false;
    }
    ++position;
    if (!parseSmallNumber(trimmed, position, month) || position >= trimmed.size() ||
        trimmed[position] != '-')
    {
        return false;
    }
    ++position;
    if (!parseSmallNumber(trimmed, position, day))
    {
        return false;
    }

    UInt32 hour = 0;
    UInt32 minute = 0;
    UInt32 second = 0;
    UInt32 fractionTicks = 0;
    bool hasSeconds = false;
    if (position < trimmed.size())
    {
        if (trimmed[position] != 'T' && trimmed[position] != 't' && trimmed[position] != ' ')
        {
            return false;
        }
        ++position;
        // The C# parser requires exactly two digits for each time field.
        if (!parseFixedNumber(trimmed, position, 2, hour) || position >= trimmed.size() ||
            trimmed[position] != ':')
        {
            return false;
        }
        ++position;
        if (!parseFixedNumber(trimmed, position, 2, minute))
        {
            return false;
        }
        if (position < trimmed.size() && trimmed[position] == ':')
        {
            ++position;
            if (!parseFixedNumber(trimmed, position, 2, second))
            {
                return false;
            }
            hasSeconds = true;
        }
        // A fraction follows the seconds; C# rejects one after minutes only (qa-parity R1).
        if (hasSeconds && position < trimmed.size() && trimmed[position] == '.')
        {
            ++position;
            UInt32 value = 0;
            Size digits = 0;
            char eighth = '0';
            while (position < trimmed.size() && trimmed[position] >= '0' &&
                   trimmed[position] <= '9')
            {
                if (digits >= 9)
                {
                    return false;
                }
                if (digits < 7)
                {
                    value = value * 10 + static_cast<UInt32>(trimmed[position] - '0');
                }
                else if (digits == 7)
                {
                    eighth = trimmed[position];
                }
                ++digits;
                ++position;
            }
            if (digits == 0)
            {
                return false;
            }
            while (digits < 7)
            {
                value *= 10;
                ++digits;
            }
            // .NET rounds the fractional seconds to seven digits (ticks), half up on the
            // eighth digit, then BJTime floors the ticks to milliseconds. Digits beyond the
            // eighth do not change the tick count.
            if (eighth >= '5')
            {
                ++value;
            }
            fractionTicks = value;
        }
    }

    Int32 offsetMinutes = 0;
    if (position < trimmed.size())
    {
        const char sign = trimmed[position];
        if (sign == 'Z' || sign == 'z')
        {
            ++position;
        }
        else if (sign == '+' || sign == '-')
        {
            ++position;
            // One to four digits before an optional ':'. .NET reads a three- or four-digit
            // token as HHMM (the minutes are the last two digits) and one or two digits as
            // whole hours.
            std::array<char, 4> digits{};
            Size digitCount = 0;
            while (position < trimmed.size() && digitCount < digits.size() &&
                   trimmed[position] >= '0' && trimmed[position] <= '9')
            {
                digits[digitCount++] = trimmed[position++];
            }
            if (digitCount == 0)
            {
                return false;
            }

            UInt32 offsetHour = 0;
            UInt32 offsetMinute = 0;
            if (position < trimmed.size() && trimmed[position] == ':')
            {
                if (digitCount > 2)
                {
                    return false;
                }
                ++position;
                UInt32 minuteValue = 0;
                if (!parseSmallNumber(trimmed, position, minuteValue))
                {
                    return false;
                }
                // A third minute digit is not part of the offset.
                if (position < trimmed.size() && trimmed[position] >= '0' &&
                    trimmed[position] <= '9')
                {
                    return false;
                }
                for (Size index = 0; index < digitCount; ++index)
                {
                    offsetHour = offsetHour * 10 + static_cast<UInt32>(digits[index] - '0');
                }
                offsetMinute = minuteValue;
            }
            else
            {
                if (position < trimmed.size() && trimmed[position] >= '0' &&
                    trimmed[position] <= '9')
                {
                    return false;
                }
                UInt32 token = 0;
                for (Size index = 0; index < digitCount; ++index)
                {
                    token = token * 10 + static_cast<UInt32>(digits[index] - '0');
                }
                if (digitCount <= 2)
                {
                    offsetHour = token;
                }
                else
                {
                    offsetHour = token / 100;
                    offsetMinute = token % 100;
                }
            }

            // .NET accepts offsets up to ??14:00; at 14 the minutes must be zero.
            if (offsetHour > 14 || offsetMinute > 59 ||
                offsetHour * 60 + offsetMinute > 14 * 60)
            {
                return false;
            }
            offsetMinutes = static_cast<Int32>(offsetHour * 60 + offsetMinute);
            if (sign == '-')
            {
                offsetMinutes = -offsetMinutes;
            }
        }
        else
        {
            return false;
        }
    }
    if (position != trimmed.size())
    {
        return false;
    }

    if (year < 1 || year > 9999 || month < 1 || month > 12 || day < 1 ||
        day > daysInMonth(year, month) || hour > 23 || minute > 59 || second > 59)
    {
        return false;
    }

    const Int64 seconds = daysFromCivil(year, month, day) * 86400 +
                          static_cast<Int64>(hour) * 3600 + static_cast<Int64>(minute) * 60 +
                          static_cast<Int64>(second) -
                          static_cast<Int64>(offsetMinutes) * 60;
    // fractionTicks is 0..10,000,000; floor(ticks / 10,000) is BJTime.ToUnixMilliseconds.
    const Int64 milliseconds = seconds * 1000 + static_cast<Int64>(fractionTicks / 10000);
    if (!fitsDateTime(milliseconds))
    {
        return false;
    }
    unixMilliseconds = milliseconds;
    return true;
}

// ---------------------------------------------------------------------------- base64

namespace {

[[nodiscard]] constexpr bool isBase64Digit(char character) noexcept
{
    return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
           (character >= '0' && character <= '9') || character == '+' || character == '/';
}

[[nodiscard]] constexpr UInt8 base64Value(char character) noexcept
{
    if (character >= 'A' && character <= 'Z')
    {
        return static_cast<UInt8>(character - 'A');
    }
    if (character >= 'a' && character <= 'z')
    {
        return static_cast<UInt8>(character - 'a' + 26);
    }
    if (character >= '0' && character <= '9')
    {
        return static_cast<UInt8>(character - '0' + 52);
    }
    return character == '+' ? UInt8{62} : UInt8{63};
}

[[nodiscard]] constexpr bool isBase64Space(char character) noexcept
{
    // Convert.FromBase64String ignores space, tab, CR and LF (not \v or \f).
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

} // namespace

String encodeBase64(Bytes data)
{
    String text;
    text.reserve((data.size() + 2) / 3 * 4);
    Size index = 0;
    while (index + 3 <= data.size())
    {
        const UInt32 bits = (static_cast<UInt32>(data[index]) << 16) |
                            (static_cast<UInt32>(data[index + 1]) << 8) |
                            static_cast<UInt32>(data[index + 2]);
        text.push_back(Base64Alphabet[(bits >> 18) & 0x3F]);
        text.push_back(Base64Alphabet[(bits >> 12) & 0x3F]);
        text.push_back(Base64Alphabet[(bits >> 6) & 0x3F]);
        text.push_back(Base64Alphabet[bits & 0x3F]);
        index += 3;
    }
    const Size remaining = data.size() - index;
    if (remaining == 1)
    {
        const UInt32 bits = static_cast<UInt32>(data[index]) << 16;
        text.push_back(Base64Alphabet[(bits >> 18) & 0x3F]);
        text.push_back(Base64Alphabet[(bits >> 12) & 0x3F]);
        text.append("==");
    }
    else if (remaining == 2)
    {
        const UInt32 bits = (static_cast<UInt32>(data[index]) << 16) |
                            (static_cast<UInt32>(data[index + 1]) << 8);
        text.push_back(Base64Alphabet[(bits >> 18) & 0x3F]);
        text.push_back(Base64Alphabet[(bits >> 12) & 0x3F]);
        text.push_back(Base64Alphabet[(bits >> 6) & 0x3F]);
        text.push_back('=');
    }
    return text;
}

Base64Decode decodeBase64(StringView text, Size maxBytes, ByteVector& out)
{
    out.clear();

    // Compact the significant characters, validating the alphabet and the padding position.
    String compact;
    compact.reserve(text.size());
    for (const char character : text)
    {
        if (isBase64Space(character))
        {
            continue;
        }
        if (character != '=' && !isBase64Digit(character))
        {
            return {Base64Status::Invalid, 0};
        }
        compact.push_back(character);
    }

    if (compact.empty())
    {
        return {};
    }
    if (compact.size() % 4 != 0)
    {
        return {Base64Status::Invalid, 0};
    }

    Size pad = 0;
    if (compact.back() == '=')
    {
        ++pad;
        if (compact[compact.size() - 2] == '=')
        {
            ++pad;
        }
    }
    const Size dataCount = compact.size() - pad;
    for (Size index = 0; index < dataCount; ++index)
    {
        if (!isBase64Digit(compact[index]))
        {
            return {Base64Status::Invalid, 0};
        }
    }
    const Size remainder = dataCount % 4;
    if ((remainder == 1) || (remainder == 2 && pad != 2) || (remainder == 3 && pad != 1) ||
        (remainder == 0 && pad != 0))
    {
        return {Base64Status::Invalid, 0};
    }
    // The .NET 8 reference runtime (the one the C# tests run on) does not check the unused
    // bits of the last character, so "AB==" decodes to one zero byte. Match that.

    const Size decodedSize =
        dataCount / 4 * 3 + (remainder == 2 ? 1 : remainder == 3 ? 2 : 0);
    if (decodedSize > maxBytes)
    {
        // Report the size without allocating the decoded buffer first.
        return {Base64Status::TooLarge, decodedSize};
    }

    out.reserve(decodedSize);
    Size index = 0;
    while (index + 4 <= dataCount)
    {
        const UInt32 bits = (static_cast<UInt32>(base64Value(compact[index])) << 18) |
                            (static_cast<UInt32>(base64Value(compact[index + 1])) << 12) |
                            (static_cast<UInt32>(base64Value(compact[index + 2])) << 6) |
                            static_cast<UInt32>(base64Value(compact[index + 3]));
        out.push_back(static_cast<Byte>((bits >> 16) & 0xFF));
        out.push_back(static_cast<Byte>((bits >> 8) & 0xFF));
        out.push_back(static_cast<Byte>(bits & 0xFF));
        index += 4;
    }
    if (remainder == 2)
    {
        const UInt32 bits = (static_cast<UInt32>(base64Value(compact[index])) << 18) |
                            (static_cast<UInt32>(base64Value(compact[index + 1])) << 12);
        out.push_back(static_cast<Byte>((bits >> 16) & 0xFF));
    }
    else if (remainder == 3)
    {
        const UInt32 bits = (static_cast<UInt32>(base64Value(compact[index])) << 18) |
                            (static_cast<UInt32>(base64Value(compact[index + 1])) << 12) |
                            (static_cast<UInt32>(base64Value(compact[index + 2])) << 6);
        out.push_back(static_cast<Byte>((bits >> 16) & 0xFF));
        out.push_back(static_cast<Byte>((bits >> 8) & 0xFF));
    }
    return {Base64Status::Ok, decodedSize};
}

} // namespace binjson2::detail

